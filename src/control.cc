/*
 * ==========================================================================
 *         _   _      _   ____            __ __  __      _
 *        | \ | | ___| |_|  _ \ ___ _ __ / _|  \/  | ___| |_ ___ _ __
 *        |  \| |/ _ \ __| |_) / _ \ '__| |_| |\/| |/ _ \ __/ _ \ '__|
 *        | |\  |  __/ |_|  __/  __/ |  |  _| |  | |  __/ ||  __/ |
 *        |_| \_|\___|\__|_|   \___|_|  |_| |_|  |_|\___|\__\___|_|
 *
 *                  NetPerfMeter -- Network Performance Meter
 *                 Copyright (C) 2009-2026 by Thomas Dreibholz
 * ==========================================================================
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * Contact:  dreibh@simula.no
 * Homepage: https://www.nntb.no/~dreibh/netperfmeter/
 */

#include "assure.h"
#include "control.h"
#include "loglevel.h"
#include "quic.h"
#include "tools.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/time.h>


// ##########################################################################
// #### Control Timeout & Non-Blocking I/O Helpers                       ####
// ##########################################################################

#define DEFAULT_CONTROL_TIMEOUT_MS  30000
#define MIN_CONTROL_TIMEOUT_MS       1000
#define MAX_CONTROL_TIMEOUT_MS     300000

static int gControlTimeoutMs = DEFAULT_CONTROL_TIMEOUT_MS;


// ###### Get monotonic timestamp in microseconds ###########################
static uint64_t getMonotonicMicroTime()
{
   return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(
         std::chrono::steady_clock::now().time_since_epoch()).count());
}


// ###### Configure control operation timeout from heartbeat settings #######
void setControlOperationTimeout(const unsigned int hbIntervalMs,
                                const unsigned int hbAssocMaxRtx)
{
   if((hbIntervalMs == 0) || (hbAssocMaxRtx == 0)) {
      gControlTimeoutMs = DEFAULT_CONTROL_TIMEOUT_MS;
   }
   else {
      const uint64_t rawTimeoutMs =
         static_cast<uint64_t>(hbIntervalMs) * static_cast<uint64_t>(hbAssocMaxRtx);
      const uint64_t clampedMs =
         std::min<uint64_t>(std::max<uint64_t>(rawTimeoutMs, MIN_CONTROL_TIMEOUT_MS),
                            MAX_CONTROL_TIMEOUT_MS);
      gControlTimeoutMs = static_cast<int>(clampedMs);
   }
}


#if defined(__NetBSD__) || defined(__APPLE__)
// NetBSD and macOS ignore MSG_DONTWAIT on send(), although the flag is defined.
// Temporarily set O_NONBLOCK instead.
struct ScopedNonBlockingSocket
{
   int  sd{-1};
   int  savedFlags{0};
   bool modified{false};

   explicit ScopedNonBlockingSocket(const int socketFD)
      : sd(socketFD)
   {
      if(sd >= 0) {
         const int flags = fcntl(sd, F_GETFL, 0);
         if((flags >= 0) && ((flags & O_NONBLOCK) == 0)) {
            if(fcntl(sd, F_SETFL, flags | O_NONBLOCK) == 0) {
               savedFlags = flags;
               modified   = true;
            }
         }
      }
   }

   ~ScopedNonBlockingSocket()
   {
      if(modified) {
         const int savedErrno = errno;
         const int rc         = fcntl(sd, F_SETFL, savedFlags);
         (void)rc;
         errno = savedErrno;
      }
   }

   ScopedNonBlockingSocket(const ScopedNonBlockingSocket&) = delete;
   ScopedNonBlockingSocket& operator=(const ScopedNonBlockingSocket&) = delete;
};
#endif


// ###### Read one full control TLV message within a monotonic deadline #####
static ssize_t receiveControlMessageWithTimeout(MessageReader* messageReader,
                                                const int      controlSocket,
                                                void*          buffer,
                                                const size_t   bufferSize,
                                                const int      timeoutMs)
{
#if defined(__NetBSD__) || defined(__APPLE__)
   ScopedNonBlockingSocket nonBlockingGuard(controlSocket);
#endif

   const int      chosenTimeoutMs    = std::max(0, (timeoutMs >= 0) ? timeoutMs : gControlTimeoutMs);
   const uint64_t effectiveTimeoutMs = static_cast<uint64_t>(chosenTimeoutMs);
   const uint64_t deadlineUs         = getMonotonicMicroTime() + (effectiveTimeoutMs * 1000ULL);

   for(;;) {
      if(messageReader->hasReadyMessage(controlSocket)) {
#if defined(MSG_DONTWAIT)
         int flags = MSG_DONTWAIT;
#else
         int flags = 0;
#endif
         errno = 0;
         const ssize_t received =
            messageReader->receiveMessage(controlSocket, buffer, bufferSize,
                                          nullptr, nullptr, nullptr, &flags);
         if(received != MRRM_PARTIAL_READ) {
            if((received <= 0) && (errno == 0)) {
               errno = (received == MRRM_STREAM_ERROR) ? EBADMSG : ECONNRESET;
            }
            return received;
         }
      }

      const uint64_t nowUs = getMonotonicMicroTime();
      if(nowUs >= deadlineUs) {
         errno = ETIMEDOUT;
         return MRRM_SOCKET_ERROR;
      }

      const int remainingMs = static_cast<int>(
         std::min<uint64_t>(((deadlineUs - nowUs) + 999ULL) / 1000ULL,
                            static_cast<uint64_t>(INT_MAX)));
      struct pollfd pfd;
      pfd.fd      = controlSocket;
      pfd.events  = POLLIN;
      pfd.revents = 0;
      const int pr = ext_poll(&pfd, 1, remainingMs);
      if(pr == 0) {
         errno = ETIMEDOUT;
         return MRRM_SOCKET_ERROR;
      }
      if(pr < 0) {
         if(errno == EINTR) {
            continue;
         }
         return MRRM_SOCKET_ERROR;
      }
      if((pfd.revents & POLLNVAL) ||
         ((pfd.revents & (POLLERR|POLLHUP)) && !(pfd.revents & POLLIN))) {
         errno = ECONNRESET;
         return MRRM_SOCKET_ERROR;
      }

#if defined(MSG_DONTWAIT)
      int flags = MSG_DONTWAIT;
#else
      int flags = 0;
#endif
      errno = 0;
      const ssize_t received =
         messageReader->receiveMessage(controlSocket, buffer, bufferSize,
                                       nullptr, nullptr, nullptr, &flags);
      if(received == MRRM_PARTIAL_READ) {
         continue;
      }
      if((received <= 0) && (errno == 0)) {
         errno = (received == MRRM_STREAM_ERROR) ? EBADMSG : ECONNRESET;
      }
      return received;
   }
}


// ###### Send full control message within gControlTimeoutMs ################
static ssize_t sendControlMessage(const int    controlSocket,
                                  const void*  buffer,
                                  const size_t length)
{
   const bool isQuicControl =
#if defined(HAVE_QUIC)
      quicIsControlSocket(controlSocket);
#else
      false;
#endif
#if defined(__NetBSD__) || defined(__APPLE__)
   ScopedNonBlockingSocket nonBlockingGuard(isQuicControl ? -1 : controlSocket);
#endif

   const uint64_t effectiveTimeoutMs =
      static_cast<uint64_t>(std::max(0, gControlTimeoutMs));
   uint64_t deadlineUs =
      getMonotonicMicroTime() + (effectiveTimeoutMs * 1000ULL);

   const char* ptr       = static_cast<const char*>(buffer);
   size_t      totalSent = 0;
   while(totalSent < length) {
      ssize_t sent;
#if defined(HAVE_QUIC)
      if(isQuicControl) {
         const uint64_t nowUs = getMonotonicMicroTime();
         if(nowUs >= deadlineUs) {
            errno = ETIMEDOUT;
            return -1;
         }
#if defined(SO_SNDTIMEO)
         const uint64_t remMs =
            std::max<uint64_t>(1ULL, ((deadlineUs - nowUs) + 999ULL) / 1000ULL);
         timeval tv{};
         tv.tv_sec  = static_cast<decltype(tv.tv_sec)>(remMs / 1000ULL);
         tv.tv_usec = static_cast<decltype(tv.tv_usec)>((remMs % 1000ULL) * 1000ULL);
         ext_setsockopt(controlSocket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
         sent = quicSendControlMessage(controlSocket,
                                       ptr + totalSent,
                                       length - totalSent);
      }
      else
#endif
      {
#if defined(MSG_DONTWAIT)
         const int sendFlags = MSG_DONTWAIT;
#else
         const int sendFlags = 0;
#endif
         sent = ext_send(controlSocket,
                         ptr + totalSent,
                         length - totalSent,
                         sendFlags);
      }

      if(sent > 0) {
         totalSent += static_cast<size_t>(sent);
         deadlineUs = getMonotonicMicroTime() + (effectiveTimeoutMs * 1000ULL);
         continue;
      }
      if(sent < 0) {
         if(errno == EINTR) {
            continue;
         }
         if((errno == EAGAIN) || (errno == EWOULDBLOCK) ||
            (isQuicControl && (errno == ENOSPC))) {
            const bool     streamFlowBlocked = isQuicControl && (errno == ENOSPC);
            const uint64_t nowUs             = getMonotonicMicroTime();
            if(nowUs >= deadlineUs) {
               errno = ETIMEDOUT;
               return -1;
            }
            const int remainingMs = static_cast<int>(
               std::min<uint64_t>(((deadlineUs - nowUs) + 999ULL) / 1000ULL,
                                  static_cast<uint64_t>(INT_MAX)));
            struct pollfd pfd;
            pfd.fd      = controlSocket;
            pfd.events  = streamFlowBlocked ? 0 : POLLOUT;
            pfd.revents = 0;
            const int pr = ext_poll(&pfd, 1,
                                    streamFlowBlocked ? std::min(remainingMs, 5) : remainingMs);
            if((pr == 0) && (!streamFlowBlocked)) {
               errno = ETIMEDOUT;
               return -1;
            }
            if(pr < 0) {
               if(errno == EINTR) {
                  continue;
               }
               return -1;
            }
            if((pfd.revents & POLLNVAL) ||
               ((pfd.revents & (POLLERR|POLLHUP)) && !(pfd.revents & POLLOUT))) {
               errno = ECONNRESET;
               return -1;
            }
            continue;
         }
      }
      return -1;
   }
   return static_cast<ssize_t>(totalSent);
}


// ##########################################################################
// #### Active Side Control                                              ####
// ##########################################################################


#define UNRELIABLE_IDENTIFY_MAX_TRIALS     5   // UDP, DCCP
#define UNRELIABLE_IDENTIFY_TIMEOUT     2000   // UDP, DCCP
#define RELIABLE_IDENTIFY_MAX_TRIALS       1   // TCP+MPTCP, SCTP, QUIC
#define RELIABLE_IDENTIFY_TIMEOUT      10000   // TCP+MPTCP, SCTP, QUIC


// ###### Download file #####################################################
static bool downloadOutputFile(MessageReader* messageReader,
                               const int      controlSocket,
                               const char*    fileName)
{
   char                 messageBuffer[sizeof(NetPerfMeterResults) +
                                      NETPERFMETER_RESULTS_MAX_DATA_LENGTH];
   NetPerfMeterResults* resultsMsg = (NetPerfMeterResults*)&messageBuffer;
   const char*          ctrlProto  = getProtocolName(messageReader->getSocketProtocol(controlSocket));

   FILE* fh = fopen(fileName, "w");
   if(fh == nullptr) {
      LOG_ERROR
      stdlog << format("Unable to create file %s: %s!",
                       fileName, strerror(errno)) << "\n";
      LOG_END
      return false;
   }
   bool    success  = false;
   ssize_t received = receiveControlMessageWithTimeout(messageReader, controlSocket,
                                                       resultsMsg, sizeof(messageBuffer),
                                                       gControlTimeoutMs);
   while(received >= (ssize_t)sizeof(NetPerfMeterResults)) {
      const size_t bytes = be16toh(resultsMsg->Header.Length);
      if(resultsMsg->Header.Type != NETPERFMETER_RESULTS) {
         LOG_ERROR
         stdlog << format("Received unexpected message type $%02x on %s control socket %d!",
                          (unsigned int)resultsMsg->Header.Type, ctrlProto, controlSocket) << "\n";
         LOG_END
         fclose(fh);
         return false;
      }
      if(bytes != (size_t)received) {
         LOG_ERROR
         stdlog << "Received malformed NETPERFMETER_RESULTS message!" << "\n";
         LOG_END
         fclose(fh);
         return false;
      }

      if(bytes > sizeof(NetPerfMeterResults)) {
         if(fwrite((char*)&resultsMsg->Data, bytes - sizeof(NetPerfMeterResults), 1, fh) != 1) {
            LOG_ERROR
            stdlog << format("Unable to write results to file %s: %s!",
                             fileName, strerror(errno)) << "\n";
            LOG_END
            fclose(fh);
            return false;
         }
      }
      else {
         LOG_WARNING
         stdlog << format("No results received for file %s from %s control socket %d!",
                          fileName, ctrlProto, controlSocket) << "\n";
         LOG_END
      }

      if(resultsMsg->Header.Flags & NPMRF_EOF) {
         LOG_TRACE
         stdlog << "<done>" << "\n";
         LOG_END
         success = true;
         break;
      }
      received = receiveControlMessageWithTimeout(messageReader, controlSocket,
                                                  resultsMsg, sizeof(messageBuffer),
                                                  gControlTimeoutMs);
   }
   if(!success) {
      const int savedErrno = errno;
      if(savedErrno == ETIMEDOUT) {
         const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
         LOG_WARNING
         stdlog << format("Timeout (%d ms) waiting for NETPERFMETER_RESULTS [%s] on %s control socket %d from %s!",
                          gControlTimeoutMs, fileName, ctrlProto, controlSocket, peerStr.c_str()) << "\n";
         LOG_END
      }
      LOG_ERROR
      stdlog << format("Unable to download results from %s control socket %d (errno=%s)!",
                       ctrlProto, controlSocket, strerror(savedErrno)) << "\n";
      LOG_END
   }
   fclose(fh);
   return success;
}


// ###### Download statistics file ##########################################
static bool downloadResults(MessageReader*     messageReader,
                            const int          controlSocket,
                            const std::string& namePattern,
                            const Flow*        flow)
{
   const std::string outputName =
      Flow::getNodeOutputName(
         namePattern, "passive",
         format("-%08x-%04x", flow->getFlowID(), flow->getStreamID()));

   LOG_INFO
   stdlog << format("Downloading results [%s] from %s control socket %d",
                    outputName.c_str(),
                    getProtocolName(messageReader->getSocketProtocol(controlSocket)),
                    controlSocket) << "\n";
   LOG_END
   bool success = awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                               flow->getMeasurementID(),
                                               flow->getFlowID(),
                                               flow->getStreamID());
   if(success) {
      LOG_TRACE
      stdlog << "<ack>" << "\n";
      LOG_END
      success = downloadOutputFile(messageReader, controlSocket, outputName.c_str());
   }

   LOG_TRACE
   stdlog << ((success == true) ? "okay": "FAILED") << "\n";
   LOG_END
   return success;
}


// ###### Tell remote node to add new flow ##################################
bool performNetPerfMeterAddFlow(MessageReader* messageReader,
                                int            controlSocket,
                                const Flow*    flow)
{
   const char* ctrlProto = getProtocolName(messageReader->getSocketProtocol(controlSocket));

   // ====== Sent NETPERFMETER_ADD_FLOW to remote node ======================
   const size_t                addFlowMsgSize = sizeof(NetPerfMeterAddFlowMessage) +
                                                   (sizeof(NetPerfMeterOnOffEvent) * flow->getTrafficSpec().OnOffEvents.size());
   char                        addFlowMsgBuffer[addFlowMsgSize];
   NetPerfMeterAddFlowMessage* addFlowMsg = (NetPerfMeterAddFlowMessage*)&addFlowMsgBuffer;
   addFlowMsg->Header.Type   = NETPERFMETER_ADD_FLOW;
   addFlowMsg->Header.Flags  = 0x00;
   if(flow->getTrafficSpec().Debug == true) {
      addFlowMsg->Header.Flags |= NPMAFF_DEBUG;
   }
   if(flow->getTrafficSpec().NoDelay == true) {
      addFlowMsg->Header.Flags |= NPMAFF_NODELAY;
   }
   if(flow->getTrafficSpec().RepeatOnOff == true) {
      addFlowMsg->Header.Flags |= NPMAFF_REPEATONOFF;
   }

   addFlowMsg->Header.Length = htobe16(addFlowMsgSize);
   addFlowMsg->MeasurementID = htobe64(flow->getMeasurementID());
   addFlowMsg->FlowID        = htobe32(flow->getFlowID());
   addFlowMsg->StreamID      = htobe16(flow->getStreamID());
   addFlowMsg->Protocol      = htole16(flow->getTrafficSpec().Protocol);
   for(size_t i = 0;i < NETPERFMETER_RNG_INPUT_PARAMETERS;i++) {
      addFlowMsg->FrameRate[i] = doubleToNetwork(flow->getTrafficSpec().InboundFrameRate[i]);
      addFlowMsg->FrameSize[i] = doubleToNetwork(flow->getTrafficSpec().InboundFrameSize[i]);
   }
   addFlowMsg->FrameRateRng  = flow->getTrafficSpec().InboundFrameRateRng;
   addFlowMsg->FrameSizeRng  = flow->getTrafficSpec().InboundFrameSizeRng;
   addFlowMsg->RcvBufferSize = htobe32(flow->getTrafficSpec().RcvBufferSize);
   addFlowMsg->SndBufferSize = htobe32(flow->getTrafficSpec().SndBufferSize);
   addFlowMsg->MaxMsgSize    = htobe16(flow->getTrafficSpec().MaxMsgSize);
   addFlowMsg->OrderedMode   = htobe32((uint32_t)((long long)rint(flow->getTrafficSpec().OrderedMode * (double)0xffffffff)));
   addFlowMsg->ReliableMode  = htobe32((uint32_t)((long long)rint(flow->getTrafficSpec().ReliableMode * (double)0xffffffff)));
   addFlowMsg->RetransmissionTrials =
      htobe32((uint32_t)flow->getTrafficSpec().RetransmissionTrials |
            (uint32_t)(flow->getTrafficSpec().RetransmissionTrialsInMS ? NPMAF_RTX_TRIALS_IN_MILLISECONDS : 0));
   addFlowMsg->CCID          = flow->getTrafficSpec().CCID;
   addFlowMsg->CMT           = flow->getTrafficSpec().CMT;

   addFlowMsg->OnOffEvents   = htobe16(flow->getTrafficSpec().OnOffEvents.size());
   size_t i = 0;
   for(std::vector<OnOffEvent>::const_iterator iterator = flow->getTrafficSpec().OnOffEvents.begin();
       iterator != flow->getTrafficSpec().OnOffEvents.end();iterator++, i++) {
      addFlowMsg->OnOffEvent[i].RandNumGen = (*iterator).RandNumGen;
      addFlowMsg->OnOffEvent[i].Flags      = 0x00;
      if((*iterator).RelativeTime == true) {
         addFlowMsg->OnOffEvent[i].Flags |= NPOOEF_RELTIME;
      }
      addFlowMsg->OnOffEvent[i].pad = 0x00;
      for(size_t j = 0; j < NETPERFMETER_RNG_INPUT_PARAMETERS; j++) {
         addFlowMsg->OnOffEvent[i].ValueArray[j] = doubleToNetwork((*iterator).ValueArray[j]);
      }
   }
   memset((char*)&addFlowMsg->Description, 0, sizeof(addFlowMsg->Description));
   strncpy((char*)&addFlowMsg->Description, flow->getTrafficSpec().Description.c_str(),
           std::min(sizeof(addFlowMsg->Description), flow->getTrafficSpec().Description.size()));

   memset((char*)&addFlowMsg->CongestionControl, 0, sizeof(addFlowMsg->CongestionControl));
   strncpy((char*)&addFlowMsg->CongestionControl, flow->getTrafficSpec().CongestionControl.c_str(),
           std::min(sizeof(addFlowMsg->CongestionControl), flow->getTrafficSpec().CongestionControl.size()));

   // Obsolete fields (used for Linux MPTCP development version):
   memset((char*)&addFlowMsg->PathMgr,   0, sizeof(addFlowMsg->PathMgr));
   memset((char*)&addFlowMsg->Scheduler, 0, sizeof(addFlowMsg->Scheduler));
   addFlowMsg->NDiffPorts = htobe16(0);

   LOG_TRACE
   stdlog << format("<R1 sd=%d>", controlSocket) << "\n";
   LOG_END
   if(sendControlMessage(controlSocket, addFlowMsg, addFlowMsgSize) <= 0) {
      LOG_ERROR
      stdlog << format("Sending message failed on %s control socket %d: %s!",
                       ctrlProto, controlSocket, strerror(errno)) << "\n";
      LOG_END
      return false;
   }

   // ====== Wait for NETPERFMETER_ACKNOWLEDGE ==============================
   LOG_TRACE
   stdlog << format("<R2 sd=%d>", controlSocket) << "\n";
   LOG_END
   if(awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                   flow->getMeasurementID(),
                                   flow->getFlowID(), flow->getStreamID()) == false) {
      LOG_ERROR
      stdlog << format("Receiving message failed on %s control socket %d: %s!",
                       ctrlProto, controlSocket, strerror(errno)) << "\n";
      LOG_END
      return false;
   }

   // ======  Let passive side identify the new flow ========================
   return performNetPerfMeterIdentifyFlow(messageReader, controlSocket, flow);
}


// ###### Let remote identify a new flow ####################################
bool performNetPerfMeterIdentifyFlow(MessageReader* messageReader,
                                     int            controlSocket,
                                     const Flow*    flow)
{
   // ====== Sent NETPERFMETER_IDENTIFY_FLOW to remote node =================
   unsigned int maxTrials;
   int          timeout;
   if( (flow->getTrafficSpec().Protocol != IPPROTO_SCTP) &&
       (flow->getTrafficSpec().Protocol != IPPROTO_TCP)
#if defined(HAVE_MPTCP)
       && (flow->getTrafficSpec().Protocol != IPPROTO_MPTCP)
#endif
#if defined(HAVE_QUIC)
       && (flow->getTrafficSpec().Protocol != IPPROTO_QUIC)
#endif
     ) {
      maxTrials = UNRELIABLE_IDENTIFY_MAX_TRIALS;
      timeout   = UNRELIABLE_IDENTIFY_TIMEOUT;
   }
   else {
      // SCTP, TCP/MPTCP, and QUIC are reliable transport protocols
      // => no retransmissions necessary!
      maxTrials = RELIABLE_IDENTIFY_MAX_TRIALS;
      timeout   = std::min(RELIABLE_IDENTIFY_TIMEOUT, gControlTimeoutMs);
   }
   for(unsigned int trial = 1; trial <= maxTrials; trial++) {
      NetPerfMeterIdentifyMessage identifyMsg;
      identifyMsg.Header.Type   = NETPERFMETER_IDENTIFY_FLOW;
      identifyMsg.Header.Flags  = 0x00;
      if(flow->getVectorFile().getFormat() == OFF_None) {
         identifyMsg.Header.Flags |= NPMIF_NO_VECTORS;
      }
      else if(flow->getVectorFile().getFormat() == OFF_BZip2) {
         identifyMsg.Header.Flags |= NPMIF_COMPRESS_VECTORS;
      }
      identifyMsg.Header.Length = htobe16(sizeof(identifyMsg));
      identifyMsg.MagicNumber   = htobe64(NETPERFMETER_IDENTIFY_FLOW_MAGIC_NUMBER);
      identifyMsg.MeasurementID = htobe64(flow->getMeasurementID());
      identifyMsg.FlowID        = htobe32(flow->getFlowID());
      identifyMsg.StreamID      = htobe16(flow->getStreamID());

      LOG_TRACE
      stdlog << format("<R3 sd=%d trial=%u/%u>", controlSocket, trial, maxTrials) << "\n";
      LOG_END
      if(false) { }
#if defined(HAVE_SCTP)
      else if(flow->getTrafficSpec().Protocol == IPPROTO_SCTP) {
         sctp_sndrcvinfo sinfo;
         memset(&sinfo, 0, sizeof(sinfo));
         sinfo.sinfo_stream = flow->getStreamID();
         sinfo.sinfo_ppid   = htobe32(PPID_NETPERFMETER_CONTROL);
         if(sctp_send(flow->getSocketDescriptor(), &identifyMsg, sizeof(identifyMsg), &sinfo, 0) <= 0) {
            return false;
         }
      }
#endif
#if defined(HAVE_QUIC)
      else if(flow->getTrafficSpec().Protocol == IPPROTO_QUIC) {
         const int64_t sid    = (int64_t)flow->getStreamID() << 2;
         const uint32_t flags = MSG_QUIC_STREAM_NEW;
         if(quic_sendmsg(flow->getSocketDescriptor(), &identifyMsg, sizeof(identifyMsg), sid, flags) <= 0) {
            return false;
         }
      }
#endif
      else {
         if(ext_send(flow->getSocketDescriptor(), &identifyMsg, sizeof(identifyMsg), 0) <= 0) {
            return false;
         }
      }
      LOG_TRACE
      stdlog << format("<R4 sd=%d trial=%u/%u>", controlSocket, trial, maxTrials) << "\n";
      LOG_END
      if(awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                      flow->getMeasurementID(),
                                      flow->getFlowID(), flow->getStreamID(),
                                      timeout) == true) {
         return true;
      }
   }
   return false;
}


// ###### Start measurement #################################################
bool performNetPerfMeterStart(MessageReader*         messageReader,
                              int                    controlSocket,
                              const uint64_t         measurementID,
                              const char*            activeNodeName,
                              const char*            passiveNodeName,
                              const char*            configName,
                              const char*            vectorNamePattern,
                              const OutputFileFormat vectorFileFormat,
                              const char*            scalarNamePattern,
                              const OutputFileFormat scalarFileFormat)
{
   // ====== Write config file ==============================================
   FILE* configFile = nullptr;
   if(configName[0] != 0x00) {
      configFile = fopen(configName, "w");
      if(configFile == nullptr) {
         LOG_ERROR
         stdlog << format("Unable to create config file %s: %s!",
                          configName, strerror(errno)) << "\n";
         LOG_END
         return false;
      }

      FlowManager::getFlowManager()->lock();

      fprintf(configFile, "NUM_FLOWS=%u\n", (unsigned int)FlowManager::getFlowManager()->getFlowSet().size());
      fprintf(configFile, "NAME_ACTIVE_NODE=\"%s\"\n", activeNodeName);
      fprintf(configFile, "NAME_PASSIVE_NODE=\"%s\"\n", passiveNodeName);
      fprintf(configFile, "SCALAR_ACTIVE_NODE=\"%s\"\n",
                           Flow::getNodeOutputName(scalarNamePattern, "active").c_str());
      fprintf(configFile, "SCALAR_PASSIVE_NODE=\"%s\"\n",
                           Flow::getNodeOutputName(scalarNamePattern, "passive").c_str());
      fprintf(configFile, "VECTOR_ACTIVE_NODE=\"%s\"\n",
                           Flow::getNodeOutputName(vectorNamePattern, "active").c_str());
      fprintf(configFile, "VECTOR_PASSIVE_NODE=\"%s\"\n\n",
                           Flow::getNodeOutputName(vectorNamePattern, "passive").c_str());

      for(std::vector<Flow*>::iterator iterator = FlowManager::getFlowManager()->getFlowSet().begin();
         iterator != FlowManager::getFlowManager()->getFlowSet().end();
         iterator++) {
         const Flow* flow = *iterator;
         char extension[32];
         snprintf((char*)&extension, sizeof(extension), "-%08x-%04x",        flow->getFlowID(), flow->getStreamID());
         fprintf(configFile, "FLOW%u_DESCRIPTION=\"%s\"\n",                  flow->getFlowID(), flow->getTrafficSpec().Description.c_str());
         fprintf(configFile, "FLOW%u_PROTOCOL=\"%s\"\n",                     flow->getFlowID(), getProtocolName(flow->getTrafficSpec().Protocol));
         for(unsigned int i = 0;i < NETPERFMETER_RNG_INPUT_PARAMETERS;i++) {
            fprintf(configFile, "FLOW%u_OUTBOUND_FRAME_RATE_VALUE%u=%f\n",   flow->getFlowID(), i + 1, flow->getTrafficSpec().OutboundFrameRate[i]);
         }
         fprintf(configFile, "FLOW%u_OUTBOUND_FRAME_RATE_RNG_ID=%u\n",       flow->getFlowID(), flow->getTrafficSpec().OutboundFrameRateRng);
         fprintf(configFile, "FLOW%u_OUTBOUND_FRAME_RATE_RNG_NAME=\"%s\"\n", flow->getFlowID(), getRandomGeneratorName(flow->getTrafficSpec().OutboundFrameRateRng));
         for(unsigned int i = 0;i < NETPERFMETER_RNG_INPUT_PARAMETERS;i++) {
            fprintf(configFile, "FLOW%u_OUTBOUND_FRAME_SIZE_VALUE%u=%f\n",   flow->getFlowID(), i + 1, flow->getTrafficSpec().OutboundFrameSize[i]);
         }
         fprintf(configFile, "FLOW%u_OUTBOUND_FRAME_SIZE_RNG=%u\n",          flow->getFlowID(), flow->getTrafficSpec().OutboundFrameSizeRng);
         for(unsigned int i = 0;i < NETPERFMETER_RNG_INPUT_PARAMETERS;i++) {
            fprintf(configFile, "FLOW%u_INBOUND_FRAME_RATE_VALUE%u=%f\n",   flow->getFlowID(), i + 1, flow->getTrafficSpec().InboundFrameRate[i]);
         }
         fprintf(configFile, "FLOW%u_INBOUND_FRAME_RATE_RNG_ID=%u\n",        flow->getFlowID(), flow->getTrafficSpec().InboundFrameRateRng);
         fprintf(configFile, "FLOW%u_INBOUND_FRAME_RATE_RNG_NAME=\"%s\"\n",  flow->getFlowID(), getRandomGeneratorName(flow->getTrafficSpec().InboundFrameRateRng));
         for(unsigned int i = 0;i < NETPERFMETER_RNG_INPUT_PARAMETERS;i++) {
            fprintf(configFile, "FLOW%u_INBOUND_FRAME_SIZE_VALUE%u=%f\n",   flow->getFlowID(), i + 1, flow->getTrafficSpec().InboundFrameSize[i]);
         }
         fprintf(configFile, "FLOW%u_INBOUND_FRAME_SIZE_RNG=%u\n",           flow->getFlowID(), flow->getTrafficSpec().InboundFrameSizeRng);
         fprintf(configFile, "FLOW%u_RELIABLE=%f\n",                         flow->getFlowID(), flow->getTrafficSpec().ReliableMode);
         fprintf(configFile, "FLOW%u_ORDERED=%f\n",                          flow->getFlowID(), flow->getTrafficSpec().OrderedMode);
         fprintf(configFile, "FLOW%u_NODELAY=\"%s\"\n",                      flow->getFlowID(), (flow->getTrafficSpec().NoDelay == true) ? "on" : "off");
         fprintf(configFile, "FLOW%u_DEBUG=\"%s\"\n",                        flow->getFlowID(), (flow->getTrafficSpec().Debug == true) ? "on" : "off");
         fprintf(configFile, "FLOW%u_CC=\"%s\"\n",                           flow->getFlowID(), flow->getTrafficSpec().CongestionControl.c_str());
         fprintf(configFile, "FLOW%u_VECTOR_ACTIVE_NODE=\"%s\"\n",           flow->getFlowID(), flow->getVectorFile().getName().c_str());
         fprintf(configFile, "FLOW%u_VECTOR_PASSIVE_NODE=\"%s\"\n\n",        flow->getFlowID(),
                              Flow::getNodeOutputName(vectorNamePattern, "passive",
                                 format("-%08x-%04x", flow->getFlowID(), flow->getStreamID())).c_str());
      }

      FlowManager::getFlowManager()->unlock();

      fclose(configFile);
   }

   const int   controlProto  = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProtoName = getProtocolName(controlProto);

   // ====== Start flows ====================================================
   const bool success = FlowManager::getFlowManager()->beginMeasurement(
                           controlSocket, controlProto, measurementID, getMicroTime(),
                           vectorNamePattern, vectorFileFormat,
                           scalarNamePattern, scalarFileFormat);
   if(success) {
      // ====== Tell passive node to start measurement ======================
      NetPerfMeterStartMessage startMsg;
      startMsg.Header.Type   = NETPERFMETER_START;
      startMsg.Header.Length = htobe16(sizeof(startMsg));
      startMsg.Padding       = 0x00000000;
      startMsg.MeasurementID = htobe64(measurementID);
      startMsg.Header.Flags  = 0x00;
      if(scalarNamePattern[0] == 0x00) {
         startMsg.Header.Flags |= NPMSF_NO_SCALARS;
      }
      if(hasSuffix(scalarNamePattern, ".bz2")) {
         startMsg.Header.Flags |= NPMSF_COMPRESS_SCALARS;
      }
      if(vectorNamePattern[0] == 0x00) {
         startMsg.Header.Flags |= NPMSF_NO_VECTORS;
      }
      if(hasSuffix(vectorNamePattern, ".bz2")) {
         startMsg.Header.Flags |= NPMSF_COMPRESS_VECTORS;
      }

      LOG_INFO
      stdlog << format("Starting measurement $%llx on %s control socket %d ...",
                       (unsigned long long)measurementID, ctrlProtoName, controlSocket) << "\n";
      LOG_END
      if(sendControlMessage(controlSocket, &startMsg, sizeof(startMsg)) < 0) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << format("<wait sd=%d>", controlSocket) << "\n";
      LOG_END
      if(awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                      measurementID, 0, 0) == false) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << format("<okay sd=%d>", controlSocket) << "\n";
      LOG_END
      return true;
   }
   return false;
}


// ###### Tell remote node to remove a flow #################################
static bool sendNetPerfMeterRemoveFlow(MessageReader* messageReader,
                                       int            controlSocket,
                                       Measurement*   measurement,
                                       Flow*          flow)
{
   flow->getVectorFile().finish(true);

   NetPerfMeterRemoveFlowMessage removeFlowMsg;
   removeFlowMsg.Header.Type   = NETPERFMETER_REMOVE_FLOW;
   removeFlowMsg.Header.Flags  = 0x00;
   removeFlowMsg.Header.Length = htobe16(sizeof(removeFlowMsg));
   removeFlowMsg.MeasurementID = htobe64(flow->getMeasurementID());
   removeFlowMsg.FlowID        = htobe32(flow->getFlowID());
   removeFlowMsg.StreamID      = htobe16(flow->getStreamID());

   LOG_TRACE
   stdlog << format("<flow %u>", flow->getFlowID()) << "\n";
   LOG_END
   if(sendControlMessage(controlSocket, &removeFlowMsg, sizeof(removeFlowMsg)) <= 0) {
      return false;
   }
   if(measurement->getVectorNamePattern() != "") {
      return(downloadResults(messageReader, controlSocket,
                             measurement->getVectorNamePattern(), flow));
   }
   return true;
}


// ###### Stop measurement ##################################################
bool performNetPerfMeterStop(MessageReader* messageReader,
                             int            controlSocket,
                             const uint64_t measurementID)
{
   const int   controlProto  = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProtoName = getProtocolName(controlProto);

   FlowManager::getFlowManager()->lock();
   Measurement* measurement = FlowManager::getFlowManager()->findMeasurement(controlSocket,
                                                                             measurementID);
   if(measurement != nullptr) {
      // ====== Stop flows ==================================================
      std::vector<Flow*>::iterator iterator = FlowManager::getFlowManager()->getFlowSet().begin();
      while(iterator != FlowManager::getFlowManager()->getFlowSet().end()) {
         Flow* flow = *iterator;
         if(flow->getMeasurementID() == measurementID) {
            flow->deactivate(true);
         }
         iterator++;
      }
      measurement->writeScalarStatistics(getMicroTime());
   }
   FlowManager::getFlowManager()->unlock();

   if(measurement == nullptr) {
      return false;
   }

   // ====== Tell passive node to stop measurement ==========================
   NetPerfMeterStopMessage stopMsg;
   stopMsg.Header.Type   = NETPERFMETER_STOP;
   stopMsg.Header.Flags  = 0x00;
   stopMsg.Header.Length = htobe16(sizeof(stopMsg));
   stopMsg.Padding       = 0x00000000;
   stopMsg.MeasurementID = htobe64(measurementID);

   LOG_INFO
   stdlog << format("Stopping measurement $%llx on %s control socket %d ...",
                    (unsigned long long)measurementID, ctrlProtoName, controlSocket) << "\n";
   LOG_END
   if(sendControlMessage(controlSocket, &stopMsg, sizeof(stopMsg)) < 0) {
      FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
      return false;
   }
   LOG_TRACE
   stdlog << format("<wait sd=%d>", controlSocket) << "\n";
   LOG_END
   if(awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                   measurementID, 0, 0) == false) {
      FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
      return false;
   }

   // ====== Download passive node's vector file ============================
   if(measurement->getVectorNamePattern() != "") {
      const std::string vectorName = Flow::getNodeOutputName(
         measurement->getVectorNamePattern(), "passive");

      LOG_INFO
      stdlog << format("Downloading vector results [%s] from %s control socket %d",
                       vectorName.c_str(), ctrlProtoName, controlSocket) << "\n";
      LOG_END
      if(downloadOutputFile(messageReader, controlSocket, vectorName.c_str()) == false) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << format("<okay sd=%d>", controlSocket) << "\n";
      LOG_END
   }

   // ====== Download passive node's scalar file ============================
   if(measurement->getScalarNamePattern() != "") {
      const std::string scalarName = Flow::getNodeOutputName(
         measurement->getScalarNamePattern(), "passive");
      LOG_INFO
      stdlog << format("Downloading scalar results [%s] from %s control socket %d",
                       scalarName.c_str(), ctrlProtoName, controlSocket) << "\n";
      LOG_END
      if(downloadOutputFile(messageReader, controlSocket, scalarName.c_str()) == false) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << format("<okay sd=%d>", controlSocket) << "\n";
      LOG_END
   }

   // ====== Download flow results and remove the flows =====================
   FlowManager::getFlowManager()->lock();

   for(std::vector<Flow*>::iterator iterator = FlowManager::getFlowManager()->getFlowSet().begin();
      iterator != FlowManager::getFlowManager()->getFlowSet().end();
      iterator++) {
      Flow* flow = *iterator;
      if(flow->getMeasurementID() == measurementID) {
         if(sendNetPerfMeterRemoveFlow(messageReader, controlSocket,
                                       measurement, flow) == false) {
            FlowManager::getFlowManager()->unlock();
            FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
            return false;
         }
         LOG_INFO
         flow->print(stdlog, true);
         LOG_END
      }
   }

   // ====== Delete flows ===================================================
   std::vector<Flow*>::iterator iterator = FlowManager::getFlowManager()->getFlowSet().begin();
   while(iterator != FlowManager::getFlowManager()->getFlowSet().end()) {
      Flow* flow = *iterator;
      if(flow->getMeasurementID() == measurementID) {
         delete flow;
         iterator = FlowManager::getFlowManager()->getFlowSet().begin();
         continue;
      }
      iterator++;
   }

   FlowManager::getFlowManager()->finishMeasurement(controlSocket, measurementID, controlProto);

   FlowManager::getFlowManager()->unlock();

   // ====== Remove the Measurement object =================================
   delete measurement;
   return true;
}


// ###### Wait for NETPERFMETER_ACKNOWLEDGE from remote node ################
bool awaitNetPerfMeterAcknowledge(MessageReader* messageReader,
                                  int            controlSocket,
                                  const uint64_t measurementID,
                                  const uint32_t flowID,
                                  const uint16_t streamID,
                                  const int      timeout)
{
   const int   effectiveTimeoutMs = (timeout >= 0) ? timeout : gControlTimeoutMs;
   const char* ctrlProto          = getProtocolName(messageReader->getSocketProtocol(controlSocket));

   // ====== Read NETPERFMETER_ACKNOWLEDGE message ==========================
   NetPerfMeterAcknowledgeMessage ackMsg;
   const ssize_t received =
      receiveControlMessageWithTimeout(messageReader, controlSocket,
                                       &ackMsg, sizeof(ackMsg),
                                       effectiveTimeoutMs);
   if(received < (ssize_t)sizeof(ackMsg)) {
      const int savedErrno = errno;
      if(savedErrno == ETIMEDOUT) {
         const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
         LOG_WARNING
         stdlog << format("Timeout (%d ms) waiting for NETPERFMETER_ACKNOWLEDGE on %s control socket %d from %s!",
                          effectiveTimeoutMs, ctrlProto, controlSocket, peerStr.c_str()) << "\n";
         LOG_END
      }
      errno = savedErrno;
      return false;
   }
   if(ackMsg.Header.Type != NETPERFMETER_ACKNOWLEDGE) {
      LOG_WARNING
      stdlog << format("Received message type $%02x instead of NETPERFMETER_ACKNOWLEDGE on %s control socket %d!",
                       (unsigned int)ackMsg.Header.Type, ctrlProto, controlSocket) << "\n";
      LOG_END
      return false;
   }

   // ====== Check whether NETPERFMETER_ACKNOWLEDGE is okay =================
   if( (be64toh(ackMsg.MeasurementID) != measurementID) ||
       (be32toh(ackMsg.FlowID) != flowID) ||
       (be16toh(ackMsg.StreamID) != streamID) ) {
      LOG_WARNING
      stdlog << format("Received NETPERFMETER_ACKNOWLEDGE for wrong measurement/flow/stream on %s control socket %d!",
                       ctrlProto, controlSocket) << "\n";
      LOG_END
      return false;
   }

   const uint32_t status = be32toh(ackMsg.Status);
   LOG_TRACE
   stdlog << format("<status=%u sd=%d>", status, controlSocket) << "\n";
   LOG_END
   return status == NETPERFMETER_STATUS_OKAY;
}



// ##########################################################################
// #### Passive Side Control                                             ####
// ##########################################################################


// ###### Upload file #######################################################
static bool uploadOutputFile(MessageReader*    messageReader,
                             const int         controlSocket,
                             const OutputFile& outputFile)
{
   char                 messageBuffer[sizeof(NetPerfMeterResults) +
                                      NETPERFMETER_RESULTS_MAX_DATA_LENGTH];
   NetPerfMeterResults* resultsMsg = (NetPerfMeterResults*)&messageBuffer;
   const char*          ctrlProto  = getProtocolName(messageReader->getSocketProtocol(controlSocket));

   // ====== Initialize header ==============================================
   resultsMsg->Header.Type = NETPERFMETER_RESULTS;

   // ====== Transmission loop ==============================================
   LOG_DEBUG
   stdlog << format("Uploading results on %s control socket %d ...",
                    ctrlProto, controlSocket) << "\n";
   LOG_END

   bool success    = true;
   int  savedErrno = 0;
   do {
      // ====== Read chunk from file ========================================
      const size_t bytes = fread(&resultsMsg->Data, 1,
                                 NETPERFMETER_RESULTS_MAX_DATA_LENGTH,
                                 outputFile.getFile());
      resultsMsg->Header.Flags  = feof(outputFile.getFile()) ? NPMRF_EOF : 0x00;
      resultsMsg->Header.Length = htobe16(sizeof(NetPerfMeterResults) + bytes);
      if(ferror(outputFile.getFile())) {
         savedErrno = errno;
         LOG_ERROR
         stdlog << format("Unable to read results from %s: %s!",
                          outputFile.getName().c_str(), strerror(savedErrno)) << "\n";
         LOG_END
         success = false;
         break;
      }

      // ====== Transmit chunk ==============================================
      if(sendControlMessage(controlSocket, resultsMsg, sizeof(NetPerfMeterResults) + bytes) < 0) {
         savedErrno = errno;
         if(savedErrno == ETIMEDOUT) {
            const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
            LOG_WARNING
            stdlog << format("Timeout (%d ms) uploading results on %s control socket %d to %s!",
                             gControlTimeoutMs, ctrlProto, controlSocket, peerStr.c_str()) << "\n";
            LOG_END
         }
         else {
            LOG_ERROR
            stdlog << format("Unable to upload results on %s control socket %d: %s!",
                             ctrlProto, controlSocket, strerror(savedErrno)) << "\n";
            LOG_END
         }
         success = false;
         break;
      }
   } while(!(resultsMsg->Header.Flags & NPMRF_EOF));

   // ====== Check results ==================================================
   if(!success) {
      LOG_WARNING
      stdlog << format("Unable to upload results on %s control socket %d (errno=%s)!",
                       ctrlProto, controlSocket, strerror(savedErrno)) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
   }
   LOG_TRACE
   stdlog << ((success == true) ? "okay": "FAILED") << "\n";
   LOG_END
   return success;
}


// ###### Upload per-flow statistics file ###################################
static bool uploadResults(MessageReader* messageReader,
                          const int      controlSocket,
                          Flow*          flow)
{
   bool success = flow->getVectorFile().finish(false);
   if(success) {
      success = sendNetPerfMeterAcknowledge(
                   controlSocket,
                   flow->getMeasurementID(), flow->getFlowID(), flow->getStreamID(),
                   (success == true) ? NETPERFMETER_STATUS_OKAY :
                                       NETPERFMETER_STATUS_ERROR);
      if(success) {
         if(flow->getVectorFile().exists()) {
            success = uploadOutputFile(messageReader, controlSocket, flow->getVectorFile());
         }
      }
   }
   flow->getVectorFile().finish(true);
   return success;
}


// ###### Handle NETPERFMETER_ADD_FLOW ######################################
static bool handleNetPerfMeterAddFlow(MessageReader*                    messageReader,
                                      const int                         controlSocket,
                                      const NetPerfMeterAddFlowMessage* addFlowMsg,
                                      const size_t                      received)
{
   const char* ctrlProto = getProtocolName(messageReader->getSocketProtocol(controlSocket));
   if(received < sizeof(NetPerfMeterAddFlowMessage)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      stdlog << format("Received malformed NETPERFMETER_ADD_FLOW control message on %s socket %d from %s!",
                       ctrlProto, controlSocket, peerStr.c_str()) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   const uint64_t measurementID   = be64toh(addFlowMsg->MeasurementID);
   const uint32_t flowID          = be32toh(addFlowMsg->FlowID);
   const uint16_t streamID        = be16toh(addFlowMsg->StreamID);
   const size_t   startStopEvents = be16toh(addFlowMsg->OnOffEvents);
   if(received < sizeof(NetPerfMeterAddFlowMessage) + (startStopEvents * sizeof(NetPerfMeterOnOffEvent))) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      stdlog << format("Too few start/stop entries in NETPERFMETER_ADD_FLOW control message on %s socket %d from %s!",
                       ctrlProto, controlSocket, peerStr.c_str()) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   char description[sizeof(addFlowMsg->Description) + 1];
   memcpy((char*)&description, (const char*)&addFlowMsg->Description, sizeof(addFlowMsg->Description));
   description[sizeof(addFlowMsg->Description)] = 0x00;
   if(FlowManager::getFlowManager()->findFlow(measurementID, flowID, streamID)) {
      LOG_WARNING
      stdlog << format("NETPERFMETER_ADD_FLOW tried to add already-existing flow on %s control socket %d!",
                       ctrlProto, controlSocket) << "\n";
      LOG_END
      return(sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, flowID, streamID,
                                         NETPERFMETER_STATUS_ERROR));
   }
   else {
      // ====== Create new flow =============================================
      FlowTrafficSpec trafficSpec;
      trafficSpec.Protocol    = le16toh(addFlowMsg->Protocol);
      trafficSpec.Description = std::string(description);
      for(size_t i = 0;i < NETPERFMETER_RNG_INPUT_PARAMETERS;i++) {
         trafficSpec.OutboundFrameRate[i] = networkToDouble(addFlowMsg->FrameRate[i]);
         trafficSpec.OutboundFrameSize[i] = networkToDouble(addFlowMsg->FrameSize[i]);
      }
      trafficSpec.ErrorOnAbort             = false;
      trafficSpec.OutboundFrameRateRng     = addFlowMsg->FrameRateRng;
      trafficSpec.OutboundFrameSizeRng     = addFlowMsg->FrameSizeRng;
      trafficSpec.MaxMsgSize               = be16toh(addFlowMsg->MaxMsgSize);
      trafficSpec.RcvBufferSize            = be32toh(addFlowMsg->RcvBufferSize);
      trafficSpec.SndBufferSize            = be32toh(addFlowMsg->SndBufferSize);
      trafficSpec.OrderedMode              = be32toh(addFlowMsg->OrderedMode)  / (double)0xffffffff;
      trafficSpec.ReliableMode             = be32toh(addFlowMsg->ReliableMode) / (double)0xffffffff;
      trafficSpec.CMT                      = addFlowMsg->CMT;
      trafficSpec.CCID                     = addFlowMsg->CCID;
      trafficSpec.NoDelay                  = (addFlowMsg->Header.Flags & NPMAFF_NODELAY);
      trafficSpec.Debug                    = (addFlowMsg->Header.Flags & NPMAFF_DEBUG);
      trafficSpec.RepeatOnOff              = (addFlowMsg->Header.Flags & NPMAFF_REPEATONOFF);
      trafficSpec.RetransmissionTrials     = be32toh(addFlowMsg->RetransmissionTrials) & ~NPMAF_RTX_TRIALS_IN_MILLISECONDS;
      trafficSpec.RetransmissionTrialsInMS = (be32toh(addFlowMsg->RetransmissionTrials) & NPMAF_RTX_TRIALS_IN_MILLISECONDS);
      if( (trafficSpec.RetransmissionTrialsInMS) && (trafficSpec.RetransmissionTrials == NPMAF_RTX_DEFAULT) ) {
         trafficSpec.RetransmissionTrials = ~0U;
      }

      const NetPerfMeterOnOffEvent* event = (const NetPerfMeterOnOffEvent*)&addFlowMsg->OnOffEvent;
      for(size_t i = 0;i < startStopEvents;i++) {
         OnOffEvent newEvent;
         newEvent.RandNumGen   = event[i].RandNumGen;
         newEvent.RelativeTime = (event[i].Flags & NPOOEF_RELTIME);
         for(size_t j = 0; j < NETPERFMETER_RNG_INPUT_PARAMETERS; j++) {
            newEvent.ValueArray[j] = networkToDouble(event[i].ValueArray[j]);
         }
         trafficSpec.OnOffEvents.push_back(newEvent);
      }

      char congestionControl[sizeof(addFlowMsg->CongestionControl) + 1];
      memcpy((char*)&congestionControl, (const char*)&addFlowMsg->CongestionControl, sizeof(addFlowMsg->CongestionControl));
      congestionControl[sizeof(addFlowMsg->CongestionControl)] = 0x00;
      trafficSpec.CongestionControl = std::string(congestionControl);

      Flow* flow = new Flow(be64toh(addFlowMsg->MeasurementID), be32toh(addFlowMsg->FlowID),
                            be16toh(addFlowMsg->StreamID), trafficSpec,
                            controlSocket);
      return(sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, flowID, streamID,
                                         (flow != nullptr) ? NETPERFMETER_STATUS_OKAY :
                                                             NETPERFMETER_STATUS_ERROR));
   }
}


// ###### Handle NETPERFMETER_REMOVE_FLOW #####################################
static bool handleNetPerfMeterRemoveFlow(MessageReader*                       messageReader,
                                         const int                            controlSocket,
                                         const NetPerfMeterRemoveFlowMessage* removeFlowMsg,
                                         const size_t                         received)
{
   const char* ctrlProto = getProtocolName(messageReader->getSocketProtocol(controlSocket));
   if(received < sizeof(NetPerfMeterRemoveFlowMessage)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      stdlog << format("Received malformed NETPERFMETER_REMOVE_FLOW control message on %s socket %d from %s!",
                       ctrlProto, controlSocket, peerStr.c_str()) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   const uint64_t measurementID = be64toh(removeFlowMsg->MeasurementID);
   const uint32_t flowID        = be32toh(removeFlowMsg->FlowID);
   const uint16_t streamID      = be16toh(removeFlowMsg->StreamID);
   Flow* flow = FlowManager::getFlowManager()->findFlow(measurementID, flowID, streamID);
   if((flow == nullptr) || (flow->getControlSocketDescriptor() != controlSocket)) {
      LOG_WARNING
      stdlog << format("NETPERFMETER_REMOVE_FLOW tried to remove not-existing flow on %s control socket %d!",
                       ctrlProto, controlSocket) << "\n";
      LOG_END
      return(sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, flowID, streamID,
                                         NETPERFMETER_STATUS_ERROR));
   }
   if((flow->getMeasurement() != nullptr) ||
      (FlowManager::getFlowManager()->findMeasurement(controlSocket, measurementID) != nullptr)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      stdlog << format("NETPERFMETER_REMOVE_FLOW received while measurement is still running on %s control socket %d from %s!",
                       ctrlProto, controlSocket, peerStr.c_str()) << "\n";
      LOG_END
      return(sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, flowID, streamID,
                                         NETPERFMETER_STATUS_ERROR));
   }

   // ------ Remove Flow from Flow Manager ----------------------------
   FlowManager::getFlowManager()->removeFlow(flow);
   // ------ Upload statistics file -----------------------------------
   bool ok = flow->getVectorFile().finish(false);
   if(ok && flow->getVectorFile().exists()) {
      ok = uploadResults(messageReader, controlSocket, flow);
   }
   else {
      flow->getVectorFile().finish(true);
   }

   delete flow;
   return ok;
}


// ###### Handle NETPERFMETER_START #########################################
static bool handleNetPerfMeterStart(MessageReader*                  messageReader,
                                    const int                       controlSocket,
                                    const NetPerfMeterStartMessage* startMsg,
                                    const size_t                    received)
{
   const int   controlProto  = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProtoName = getProtocolName(controlProto);
   if(received < sizeof(NetPerfMeterStartMessage)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      stdlog << format("Received malformed NETPERFMETER_START control message on %s socket %d from %s!",
                       ctrlProtoName, controlSocket, peerStr.c_str()) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   const uint64_t measurementID = be64toh(startMsg->MeasurementID);
   LOG_INFO
   stdlog << format("Starting measurement $%llx on %s control socket %d ...",
                    (unsigned long long)measurementID, ctrlProtoName, controlSocket) << "\n";
   LOG_END

   OutputFileFormat scalarFileFormat = OFF_Plain;
   if(startMsg->Header.Flags & NPMSF_COMPRESS_SCALARS) {
      scalarFileFormat = OFF_BZip2;
   }
   if(startMsg->Header.Flags & NPMSF_NO_SCALARS) {
      scalarFileFormat = OFF_None;
   }
   OutputFileFormat vectorFileFormat = OFF_Plain;
   if(startMsg->Header.Flags & NPMSF_COMPRESS_VECTORS) {
      vectorFileFormat = OFF_BZip2;
   }
   if(startMsg->Header.Flags & NPMSF_NO_VECTORS) {
      vectorFileFormat = OFF_None;
   }

   const unsigned long long now = getMicroTime();
   bool success = FlowManager::getFlowManager()->beginMeasurement(
      controlSocket, controlProto, measurementID, now,
      nullptr, vectorFileFormat,
      nullptr, scalarFileFormat);

   return(sendNetPerfMeterAcknowledge(controlSocket,
                                      measurementID, 0, 0,
                                      (success == true) ? NETPERFMETER_STATUS_OKAY :
                                                          NETPERFMETER_STATUS_ERROR));
}


// ###### Handle NETPERFMETER_STOP #########################################
static bool handleNetPerfMeterStop(MessageReader*                 messageReader,
                                   const int                      controlSocket,
                                   const NetPerfMeterStopMessage* stopMsg,
                                   const size_t                   received)
{
   const int   controlProto  = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProtoName = getProtocolName(controlProto);
   if(received < sizeof(NetPerfMeterStopMessage)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      stdlog << format("Received malformed NETPERFMETER_STOP control message on %s socket %d from %s!",
                       ctrlProtoName, controlSocket, peerStr.c_str()) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   const uint64_t measurementID = be64toh(stopMsg->MeasurementID);
   LOG_INFO
   stdlog << format("Stopping measurement $%llx on %s control socket %d ...",
                    (unsigned long long)measurementID, ctrlProtoName, controlSocket) << "\n";
   LOG_END

   // ====== Stop flows =====================================================
   FlowManager::getFlowManager()->lock();

   bool         success     = false;
   Measurement* measurement =
      FlowManager::getFlowManager()->findMeasurement(controlSocket, measurementID);
   if(measurement != nullptr) {
      FlowManager::getFlowManager()->finishMeasurement(controlSocket, measurementID, controlProto);
      measurement->lock();
      measurement->writeScalarStatistics(getMicroTime());
      success = measurement->finish(false);
      measurement->unlock();

      // ====== Remove pointer to Measurement from its flows ================
      for(std::vector<Flow*>::iterator iterator = FlowManager::getFlowManager()->getFlowSet().begin();
         iterator != FlowManager::getFlowManager()->getFlowSet().end();
         iterator++) {
         Flow* flow = *iterator;
         if(flow->getMeasurement() == measurement) {
            flow->setMeasurement(nullptr);
            flow->deactivate(true);
         }
      }
   }
   FlowManager::getFlowManager()->unlock();

   // ====== Acknowledge result =============================================
   bool ok = sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, 0, 0,
                                         (success == true) ? NETPERFMETER_STATUS_OKAY :
                                                             NETPERFMETER_STATUS_ERROR);

   // ====== Upload results =================================================
   if(measurement) {
      if(success && ok) {
         if(measurement->getVectorFile().exists()) {
            ok = uploadOutputFile(messageReader, controlSocket, measurement->getVectorFile());
         }
         if(ok && measurement->getScalarFile().exists()) {
            ok = uploadOutputFile(messageReader, controlSocket, measurement->getScalarFile());
         }
      }
      delete measurement;
   }
   return ok;
}


// ###### Delete all flows owned by a given remote node #####################
void handleControlAssocShutdown(int controlSocket)
{
   FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
}


// ###### Handle incoming control message ###################################
bool handleNetPerfMeterControlMessage(MessageReader* messageReader,
                                      int            controlSocket)
{
   char            inputBuffer[65536];
   sockaddr_union  from;
   socklen_t       fromlen = sizeof(from);
#if defined(MSG_DONTWAIT)
   int             flags   = MSG_DONTWAIT;
#else
   int             flags   = 0;
#endif

   const char* ctrlProto = getProtocolName(messageReader->getSocketProtocol(controlSocket));

   // ====== Read message (or fragment) =====================================
   const ssize_t received =
      messageReader->receiveMessage(controlSocket, &inputBuffer, sizeof(inputBuffer),
                                    &from.sa, &fromlen, nullptr, &flags);
   if(received == MRRM_PARTIAL_READ) {
      return true;   // Partial read -> wait for next fragment.
   }
   else if(received < (ssize_t)sizeof(NetPerfMeterHeader)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket, &from.sa);
      if(received < 0) {
         LOG_WARNING
         stdlog << format("Control connection is broken on %s socket %d from %s!",
                          ctrlProto, controlSocket, peerStr.c_str()) << "\n";
         LOG_END
         ext_shutdown(controlSocket, SHUT_RDWR);
      }
      else if((received > 0) || messageReader->hasPartialMessage(controlSocket)) {
         LOG_WARNING
         stdlog << format("Truncated or unrecognized control message on %s socket %d from %s!",
                          ctrlProto, controlSocket, peerStr.c_str()) << "\n";
         LOG_END
         ext_shutdown(controlSocket, SHUT_RDWR);
      }
      else {
         LOG_DEBUG
         stdlog << format("End of input on %s control socket %d from %s.",
                          ctrlProto, controlSocket, peerStr.c_str()) << "\n";
         LOG_END
      }
      // Clean up all flows and measurements belonging to this disconnected client:
      handleControlAssocShutdown(controlSocket);
      return false;
   }

   // ====== Received a SCTP notification ===================================
#if defined(HAVE_SCTP)
   if(flags & MSG_NOTIFICATION) {
      const sctp_notification* notification = (const sctp_notification*)&inputBuffer;
      if( (notification->sn_header.sn_type == SCTP_ASSOC_CHANGE) &&
          ((notification->sn_assoc_change.sac_state == SCTP_COMM_LOST) ||
           (notification->sn_assoc_change.sac_state == SCTP_SHUTDOWN_COMP)) ) {
         const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket, &from.sa);
         if(notification->sn_assoc_change.sac_state == SCTP_COMM_LOST) {
            LOG_WARNING
            stdlog << format("Control connection is broken on %s socket %d from %s!",
                             ctrlProto, controlSocket, peerStr.c_str()) << "\n";
            LOG_END
         }
         else {
            LOG_DEBUG
            stdlog << format("End of input on %s control socket %d from %s.",
                             ctrlProto, controlSocket, peerStr.c_str()) << "\n";
            LOG_END
         }
         handleControlAssocShutdown(controlSocket);
         return false;
      }
   }

   // ====== Received a real control message ================================
   else {
#endif
      const NetPerfMeterHeader* header = (const NetPerfMeterHeader*)&inputBuffer;
      if(be16toh(header->Length) != received) {
         const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket, &from.sa);
         LOG_WARNING
         stdlog << format("Received malformed control message on %s socket %d from %s: expected length %u, but received length %u!",
                          ctrlProto, controlSocket, peerStr.c_str(),
                          (unsigned int)be16toh(header->Length),
                          (unsigned int)received) << "\n";
         LOG_END
         ext_shutdown(controlSocket, SHUT_RDWR);
         return false;
      }

      switch(header->Type) {
         case NETPERFMETER_ADD_FLOW:
            return handleNetPerfMeterAddFlow(
                      messageReader, controlSocket,
                      (const NetPerfMeterAddFlowMessage*)&inputBuffer, (size_t)received);
         case NETPERFMETER_REMOVE_FLOW:
            return handleNetPerfMeterRemoveFlow(
                      messageReader, controlSocket,
                      (const NetPerfMeterRemoveFlowMessage*)&inputBuffer, (size_t)received);
         case NETPERFMETER_START:
            return handleNetPerfMeterStart(
                      messageReader, controlSocket,
                      (const NetPerfMeterStartMessage*)&inputBuffer, (size_t)received);
         case NETPERFMETER_STOP:
            return handleNetPerfMeterStop(
                      messageReader, controlSocket,
                      (const NetPerfMeterStopMessage*)&inputBuffer, (size_t)received);
         default: {
            const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket, &from.sa);
            LOG_WARNING
            stdlog << format("Received invalid control message of type $%02x on %s socket %d from %s!",
                             (unsigned int)header->Type,
                             ctrlProto, controlSocket, peerStr.c_str()) << "\n";
            LOG_END
            ext_shutdown(controlSocket, SHUT_RDWR);
            return false;
         }
      }
#if defined(HAVE_SCTP)
   }
#endif
   return true;
}


// ###### Handle NETPERFMETER_IDENTIFY_FLOW message #########################
bool handleNetPerfMeterIdentify(const NetPerfMeterIdentifyMessage* identifyMsg,
                                const int                          sd,
                                const sockaddr_union*              from)
{
   bool  isAlreadyInitialised;
   Flow* flow = FlowManager::getFlowManager()->identifySocket(
                   be64toh(identifyMsg->MeasurementID),
                   be32toh(identifyMsg->FlowID), be16toh(identifyMsg->StreamID),
                   sd, from, isAlreadyInitialised);
   if(flow != nullptr) {
      if(!isAlreadyInitialised) {
         OutputFileFormat vectorFileFormat = OFF_Plain;
         if(identifyMsg->Header.Flags & NPMIF_COMPRESS_VECTORS) {
            vectorFileFormat = OFF_BZip2;
         }
         if(identifyMsg->Header.Flags & NPMIF_NO_VECTORS) {
            vectorFileFormat = OFF_None;
         }
         flow->lock();
         const int  controlSocketDescriptor = flow->getControlSocketDescriptor();
         const bool vectorFileOkay          = flow->initializeVectorFile(nullptr, vectorFileFormat);
         const bool socketConfigured        = flow->configureSocket(sd);
         const bool success                 = (vectorFileOkay && socketConfigured);
         flow->unlock();
         sendNetPerfMeterAcknowledge(controlSocketDescriptor,
                                     be64toh(identifyMsg->MeasurementID),
                                     be32toh(identifyMsg->FlowID),
                                     be16toh(identifyMsg->StreamID),
                                     (success == true) ? NETPERFMETER_STATUS_OKAY :
                                                         NETPERFMETER_STATUS_ERROR);
      }
      return true;
   }
   else {
      // No known flow -> no association to send response to!
      MessageReader*    mr      = FlowManager::getFlowManager()->getMessageReader();
      const int         proto   = mr->getSocketProtocol(sd);
      const std::string peerStr = mr->formatSocketEndpoint(sd, (from != nullptr) ? &from->sa : nullptr);
      LOG_WARNING
      stdlog << format("NETPERFMETER_IDENTIFY_FLOW message for unknown flow on %s socket %d from %s!",
                       getProtocolName(proto), sd, peerStr.c_str()) << "\n";
      LOG_END
      return false;
   }
}


// ###### Send NETPERFMETER_ACKNOWLEDGE to remote node ######################
bool sendNetPerfMeterAcknowledge(int            controlSocket,
                                 const uint64_t measurementID,
                                 const uint32_t flowID,
                                 const uint16_t streamID,
                                 const uint32_t status)
{
   NetPerfMeterAcknowledgeMessage ackMsg;
   ackMsg.Header.Type   = NETPERFMETER_ACKNOWLEDGE;
   ackMsg.Header.Flags  = 0x00;
   ackMsg.Header.Length = htobe16(sizeof(ackMsg));
   ackMsg.MeasurementID = htobe64(measurementID);
   ackMsg.FlowID        = htobe32(flowID);
   ackMsg.StreamID      = htobe16(streamID);
   ackMsg.Padding       = 0x0000;
   ackMsg.Status        = htobe32(status);

   return sendControlMessage(controlSocket, &ackMsg, sizeof(ackMsg)) > 0;
}
