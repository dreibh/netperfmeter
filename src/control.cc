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

 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * Contact:  dreibh@simula.no
 * Homepage: https://www.nntb.no/~dreibh/netperfmeter/
 */

#include "assure.h"
#include "control.h"
#include "fileio.h"
#include "loglevel.h"
#include "quic.h"
#include "tools.h"
#include "outputfile.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <sys/time.h>


// ##########################################################################
// #### Active Side Control                                              ####
// ##########################################################################


#define UNRELIABLE_IDENTIFY_MAX_TRIALS     5   // UDP, DCCP
#define UNRELIABLE_IDENTIFY_TIMEOUT     2000   // UDP, DCCP
#define RELIABLE_IDENTIFY_MAX_TRIALS       1   // TCP+MPTCP, SCTP, QUIC
#define RELIABLE_IDENTIFY_TIMEOUT      10000   // TCP+MPTCP, SCTP, QUIC


static int gControlTimeoutMs = 30000;


// ###### Configure timeout for active control & download operations ########
void setControlOperationTimeout(const unsigned int hbIntervalMs,
                                const unsigned int hbAssocMaxRtx)
{
   if(hbIntervalMs == 0) {
      gControlTimeoutMs = 30000;
   }
   else {
      const uint64_t totalMs =
         std::max<uint64_t>(1500ULL,
                            static_cast<uint64_t>(hbIntervalMs) *
                            static_cast<uint64_t>(std::max(1U, hbAssocMaxRtx)));
      gControlTimeoutMs = static_cast<int>(
         std::min<uint64_t>(totalMs, 86400000ULL));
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
   const uint64_t deadlineUs =
      getMonotonicMicroTime().value + (effectiveTimeoutMs * UINT64_C(1000));

   while(true) {
      if(!messageReader->hasReadyMessage(controlSocket)) {
         const uint64_t nowUs = getMonotonicMicroTime().value;
         if(nowUs >= deadlineUs) {
            LOG_TRACE
            stdlog << "<timeout>\n";
            LOG_END
            errno = ETIMEDOUT;
            return MRRM_SOCKET_ERROR;
         }
         const uint64_t remainingUs = deadlineUs - nowUs;
         const int remainingMs = static_cast<int>(
            std::min<uint64_t>((remainingUs + UINT64_C(999)) / UINT64_C(1000),
                               static_cast<uint64_t>(INT_MAX)));

         struct pollfd pfd;
         pfd.fd      = controlSocket;
         pfd.events  = POLLIN;
         pfd.revents = 0;
         const int result = ext_poll(&pfd, 1, remainingMs);
         if(result == 0) {
            LOG_TRACE
            stdlog << "<timeout>\n";
            LOG_END
            errno = ETIMEDOUT;
            return MRRM_SOCKET_ERROR;
         }
         if(result < 0) {
            if(errno == EINTR) {
               continue;
            }
            return MRRM_SOCKET_ERROR;
         }
         if((pfd.revents & POLLNVAL) ||
            ((pfd.revents & (POLLERR|POLLHUP)) && !(pfd.revents & POLLIN))) {
            LOG_TRACE
            stdlog << "<no answer>\n";
            LOG_END
            errno = ECONNRESET;
            return MRRM_SOCKET_ERROR;
         }
      }

#if defined(MSG_DONTWAIT)
      int flags = MSG_DONTWAIT;
#else
      int flags = 0;
#endif
      const ssize_t received =
         messageReader->receiveMessage(controlSocket, buffer, bufferSize,
                                       nullptr, nullptr, nullptr, &flags);
      if(received == MRRM_PARTIAL_READ) {
         continue;
      }
#if defined(HAVE_SCTP)
      if((received > 0) && (flags & MSG_NOTIFICATION)) {
         const auto* notification = reinterpret_cast<const sctp_notification*>(buffer);
         if((notification->sn_header.sn_type == SCTP_ASSOC_CHANGE) &&
            ((notification->sn_assoc_change.sac_state == SCTP_COMM_LOST) ||
             (notification->sn_assoc_change.sac_state == SCTP_SHUTDOWN_COMP))) {
            errno = ECONNRESET;
            return 0;
         }
         continue;
      }
#endif
      if(received == 0) {
         errno = ECONNRESET;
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
      getMonotonicMicroTime().value + (effectiveTimeoutMs * UINT64_C(1000));

   const auto* ptr       = static_cast<const char*>(buffer);
   size_t      totalSent = 0;
   while(totalSent < length) {
      ssize_t sent;
#if defined(HAVE_QUIC)
      if(isQuicControl) {
         const uint64_t nowUs = getMonotonicMicroTime().value;
         if(nowUs >= deadlineUs) {
            errno = ETIMEDOUT;
            return -1;
         }
#if defined(SO_SNDTIMEO)
         const uint64_t remMs =
            std::max<uint64_t>(UINT64_C(1),
                               ((deadlineUs - nowUs) + UINT64_C(999)) / UINT64_C(1000));
         timeval tv{};
         tv.tv_sec  = static_cast<decltype(tv.tv_sec)>(remMs / UINT64_C(1000));
         tv.tv_usec = static_cast<decltype(tv.tv_usec)>((remMs % UINT64_C(1000)) * UINT64_C(1000));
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
         deadlineUs = getMonotonicMicroTime().value + (effectiveTimeoutMs * UINT64_C(1000));
         continue;
      }
      if(sent < 0) {
         if(errno == EINTR) {
            continue;
         }
         if((errno == EAGAIN) || (errno == EWOULDBLOCK) ||
            (isQuicControl && (errno == ENOSPC))) {
            const bool     streamFlowBlocked = isQuicControl && (errno == ENOSPC);
            const uint64_t nowUs             = getMonotonicMicroTime().value;
            if(nowUs >= deadlineUs) {
               errno = ETIMEDOUT;
               return -1;
            }
            const int remainingMs = static_cast<int>(
               std::min<uint64_t>(((deadlineUs - nowUs) + UINT64_C(999)) / UINT64_C(1000),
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


// ###### Download file #####################################################
static bool downloadOutputFile(MessageReader* messageReader,
                               const int      controlSocket,
                               const char*    fileName)
{
   const char*          ctrlProto  = getProtocolName(messageReader->getSocketProtocol(controlSocket));
   char                 messageBuffer[sizeof(NetPerfMeterResults) +
                                      NETPERFMETER_RESULTS_MAX_DATA_LENGTH];
   NetPerfMeterResults* resultsMsg = (NetPerfMeterResults*)&messageBuffer;

   FILE* fh = fopen(fileName, "w");
   if(fh == nullptr) {
      LOG_ERROR
      // TRANSLATORS: Error creating output file for downloading results. Placeholders: {} 1: file name, 2: strerror() message.
      stdlog << formatText(gettext("Unable to create file {}: {}!"),
                           fileName, strerror(errno)) << "\n";
      LOG_END
      return false;
   }
   bool success = false;
   ssize_t received =
      receiveControlMessageWithTimeout(messageReader, controlSocket,
                                       resultsMsg, sizeof(messageBuffer),
                                       gControlTimeoutMs);
   while( (received == MRRM_PARTIAL_READ) || (received >= static_cast<ssize_t>(sizeof(NetPerfMeterResults))) ) {
      if(received > 0) {
         const size_t bytes = be16toh(resultsMsg->Header.Length);
         if(resultsMsg->Header.Type != NETPERFMETER_RESULTS) {
            LOG_ERROR
            // TRANSLATORS: Error message when an unexpected message type is received. Placeholders: {:02x} 1: hex message type, {} 2: protocol name, 3: socket descriptor.
            stdlog << formatText(gettext("Received unexpected message type ${:02x} on {} socket {}!"),
                                 static_cast<unsigned int>(resultsMsg->Header.Type),
                                 ctrlProto, controlSocket) << "\n";
            LOG_END
            fclose(fh);
            return false;
         }
         if(bytes != static_cast<size_t>(received)) {
            LOG_ERROR
            // TRANSLATORS: Error message when NETPERFMETER_RESULTS message header length does not match bytes received.
            stdlog << gettext("Received malformed NETPERFMETER_RESULTS message!") << "\n";
            LOG_END
            fclose(fh);
            return false;
         }

         if(bytes > sizeof(NetPerfMeterResults)) {
            if(fwrite((char*)&resultsMsg->Data, bytes - sizeof(NetPerfMeterResults), 1, fh) != 1) {
               LOG_ERROR
               // TRANSLATORS: Error writing downloaded measurement results to file. Placeholders: {} 1: file name, 2: strerror() message.
               stdlog << formatText(gettext("Unable to write results to file {}: {}!"),
                                    fileName, strerror(errno)) << "\n";
               LOG_END
               fclose(fh);
               return false;
            }
         }
         else {
            LOG_WARNING
            // TRANSLATORS: Warning message when empty results are received for a file. Placeholders: {} 1: file name, 2: protocol name, 3: socket descriptor.
            stdlog << formatText(gettext("No results received for file {} from {} socket {}!"),
                                 fileName, ctrlProto, controlSocket) << "\n";
            LOG_END
         }

         if(resultsMsg->Header.Flags & NPMRF_EOF) {
            LOG_TRACE
            stdlog << "<done>\n";
            LOG_END
            success = true;
            break;
         }
      }
      received =
         receiveControlMessageWithTimeout(messageReader, controlSocket,
                                          resultsMsg, sizeof(messageBuffer),
                                          gControlTimeoutMs);
   }
   if(!success) {
      const int savedErrno = errno;
      if((received < 0) && (savedErrno == ETIMEDOUT)) {
         const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
         LOG_WARNING
         // TRANSLATORS: Warning when downloading measurement results times out on the control channel. Placeholders: {} 1: timeout in ms, 2: file path, 3: protocol name, 4: socket descriptor, 5: remote endpoint.
         stdlog << formatText(gettext("Timeout ({} ms) waiting for NETPERFMETER_RESULTS [{}] on {} socket {} from {}!"),
                              gControlTimeoutMs, fileName,
                              ctrlProto, controlSocket, peerStr) << "\n";
         LOG_END
      }
      LOG_ERROR
      // TRANSLATORS: Error message when downloading results from a socket fails. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: strerror() message.
      stdlog << formatText(gettext("Unable to download results from {} socket {} (errno={})!"),
                           ctrlProto, controlSocket, strerror(savedErrno)) << "\n";
      LOG_END
   }
   fclose(fh);

   // ====== Transform format if older instance returned BZip2 =============
   if(success) {
      const FileFormat actualFormat = detectFormatFromContent(fileName);
      const FileFormat targetFormat = detectFormat(fileName);

      if((actualFormat == FileFormat::BZip2) && (targetFormat != FileFormat::BZip2)) {
         try {
            transformFile(fileName, actualFormat, fileName, targetFormat);
         }
         catch(const std::exception& ex) {
            LOG_ERROR
            // TRANSLATORS: Error message when transforming a downloaded BZip2 file to the requested output format fails. Placeholders: {} 1: file name, 2: error message.
            stdlog << formatText(gettext("ERROR: Failed to transform downloaded BZip2 file <{}> to target format: {}!"),
                                 fileName, ex.what()) << "\n";
            LOG_END
            return false;
         }
      }
   }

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
         std::format("-{:08x}-{:04x}", flow->getFlowID(), flow->getStreamID()));

   LOG_INFO
   // TRANSLATORS: Log message when beginning download of flow results. Placeholders: {} 1: file path, 2: protocol name, 3: socket descriptor.
   stdlog << formatText(gettext("Downloading results [{}] from {} socket {}"),
                        outputName,
                        getProtocolName(messageReader->getSocketProtocol(controlSocket)),
                        controlSocket) << "\n";
   LOG_END
   bool success = awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                               flow->getMeasurementID(),
                                               flow->getFlowID(),
                                               flow->getStreamID());
   if(success) {
      LOG_TRACE
      stdlog << "<ack>\n";
      LOG_END
      success = downloadOutputFile(messageReader, controlSocket, outputName.c_str());
   }

   LOG_TRACE
   stdlog << ((success == true) ? "okay": "FAILED") << "\n";
   LOG_END
   return success;
}


// ###### Tell remote node to add new flow ##################################
bool performNetPerfMeterAddFlow(MessageReader*   messageReader,
                                int              controlSocket,
                                const Flow*      flow,
                                const FileFormat vectorFileFormat)
{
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

   const FlowTrafficSpec& spec = flow->getTrafficSpec();
   if(spec.TrafficClass.has_value()) {
      addFlowMsg->TrafficClassSpec =
         htobe16(static_cast<uint16_t>(NPMAF_TC_VALID_MASK | (*spec.TrafficClass & NPMAF_TC_VALUE_MASK)));
   }
   else {
      addFlowMsg->TrafficClassSpec = htobe16(NPMAF_TC_NOT_SET);
   }

   uint32_t flSpec = NPMAF_FL_NOT_SET;
   switch(spec.FlowLabel.Mode) {
      case FlowLabelMode::Explicit:
         flSpec = NPMAF_FL_VALID | (spec.FlowLabel.Label & NPMAF_FL_VALUE_MASK);
         break;
      case FlowLabelMode::Auto:
         flSpec = NPMAF_FL_VALID | NPMAF_FL_AUTO;
         break;
      case FlowLabelMode::Reflect:
         flSpec = NPMAF_FL_VALID | NPMAF_FL_REFLECT;
         break;
      case FlowLabelMode::Default:
      default:
         flSpec = NPMAF_FL_NOT_SET;
         break;
   }
   addFlowMsg->FlowLabelSpec = htobe32(flSpec);
   memset(addFlowMsg->Padding1, 0, sizeof(addFlowMsg->Padding1));

   uint8_t hbFlags = 0x00;
   if(spec.HBInterval.has_value())    { hbFlags |= NPMAF_HBF_INTERVAL; }
   if(spec.HBPathMaxRtx.has_value())  { hbFlags |= NPMAF_HBF_PATHMAXRTX; }
   if(spec.HBAssocMaxRtx.has_value()) { hbFlags |= NPMAF_HBF_ASSOCMAXRTX; }
   addFlowMsg->HBMagic       = (hbFlags != 0) ? NPMAF_HB_MAGIC : 0x00;
   addFlowMsg->HBFlags       = hbFlags;
   addFlowMsg->Padding2      = 0x0000;
   addFlowMsg->HBInterval    = htobe32(spec.HBInterval.value_or(0));
   addFlowMsg->HBPathMaxRtx  = htobe32(spec.HBPathMaxRtx.value_or(0));
   addFlowMsg->HBAssocMaxRtx = htobe32(spec.HBAssocMaxRtx.value_or(0));

   const char* ctrlProto = getProtocolName(messageReader->getSocketProtocol(controlSocket));
   LOG_TRACE
   stdlog << std::format("<R1 sd={}>\n", controlSocket);
   LOG_END
   if(sendControlMessage(controlSocket, addFlowMsg, addFlowMsgSize) <= 0) {
      LOG_ERROR
      // TRANSLATORS: Error message when transmitting a message on a socket fails. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: strerror() message.
      stdlog << formatText(gettext("Sending message failed on {} socket {}: {}!"),
                           ctrlProto, controlSocket, strerror(errno)) << "\n";
      LOG_END
      return false;
   }

   // ====== Wait for NETPERFMETER_ACKNOWLEDGE ==============================
   LOG_TRACE
   stdlog << std::format("<R2 sd={}>\n", controlSocket);
   LOG_END
   if(awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                   flow->getMeasurementID(),
                                   flow->getFlowID(), flow->getStreamID()) == false) {
      LOG_ERROR
      // TRANSLATORS: Error message when receiving a message on a socket fails. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: strerror() message.
      stdlog << formatText(gettext("Receiving message failed on {} socket {}: {}!"),
                           ctrlProto, controlSocket, strerror(errno)) << "\n";
      LOG_END
      return false;
   }

   // ======  Let passive side identify the new flow ========================
   return performNetPerfMeterIdentifyFlow(messageReader, controlSocket, flow,
                                          vectorFileFormat);
}


// ###### Let remote identify a new flow ####################################
bool performNetPerfMeterIdentifyFlow(MessageReader*   messageReader,
                                     int              controlSocket,
                                     const Flow*      flow,
                                     const FileFormat vectorFileFormat)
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
      timeout   = RELIABLE_IDENTIFY_TIMEOUT;
   }
   for(unsigned int trial = 1; trial <= maxTrials; trial++) {
      NetPerfMeterIdentifyMessage identifyMsg;
      identifyMsg.Header.Type   = NETPERFMETER_IDENTIFY_FLOW;
      identifyMsg.Header.Flags  = 0x00;
      identifyMsg.Header.Length = htobe16(sizeof(identifyMsg));
      identifyMsg.MagicNumber   = htobe64(NETPERFMETER_IDENTIFY_FLOW_MAGIC_NUMBER);
      identifyMsg.MeasurementID = htobe64(flow->getMeasurementID());
      identifyMsg.FlowID        = htobe32(flow->getFlowID());
      identifyMsg.StreamID      = htobe16(flow->getStreamID());

      // ====== Backwards compatibility flags for older passive instances ===
      if(vectorFileFormat == FileFormat::None) {
         identifyMsg.Header.Flags |= NPMIF_NO_VECTORS;
      }
      else if((vectorFileFormat == FileFormat::BZip2) || (vectorFileFormat != FileFormat::Plain)) {
         // Older passive peers only support BZip2 compression:
         identifyMsg.Header.Flags |= NPMIF_COMPRESS_VECTORS;
      }

      LOG_TRACE
      stdlog << std::format("<R3 sd={} trial={}/{}>\n", controlSocket, trial, maxTrials);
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
      stdlog << std::format("<R4 sd={} trial={}/{}>\n", controlSocket, trial, maxTrials);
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
bool performNetPerfMeterStart(MessageReader*                messageReader,
                              int                           controlSocket,
                              const uint64_t                measurementID,
                              const char*                   activeNodeName,
                              const char*                   passiveNodeName,
                              const char*                   configName,
                              const char*                   vectorNamePattern,
                              const FileFormat              vectorFileFormat,
                              const char*                   scalarNamePattern,
                              const FileFormat              scalarFileFormat,
                              const std::optional<uint8_t>& controlTrafficClass,
                              const FlowLabelSetting&       controlFlowLabel,
                              const unsigned int            controlHBInterval,
                              const unsigned int            controlHBPathMaxRtx,
                              const unsigned int            controlHBAssocMaxRtx)
{
   setControlOperationTimeout(controlHBInterval, controlHBAssocMaxRtx);

   // ====== Write config file ==============================================
   FILE* configFile = nullptr;
   if(configName[0] != 0x00) {
      configFile = fopen(configName, "w");
      if(configFile == nullptr) {
         LOG_ERROR
         // TRANSLATORS: Error message when config file cannot be created. Placeholders: {} 1: config file name, 2: strerror() message.
         stdlog << formatText(gettext("Unable to create config file {}: {}!"),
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
      fprintf(configFile, "VECTOR_PASSIVE_NODE=\"%s\"\n",
                           Flow::getNodeOutputName(vectorNamePattern, "passive").c_str());
      fprintf(configFile, "CONTROL_TRAFFIC_CLASS=\"%s\"\n",
                           formatTrafficClassConfig(controlTrafficClass).c_str());
      fprintf(configFile, "CONTROL_TRAFFIC_CLASS_NAME=\"%s\"\n",
                           formatTrafficClassNameConfig(controlTrafficClass).c_str());
      fprintf(configFile, "CONTROL_FLOW_LABEL=\"%s\"\n",
                           formatFlowLabelConfig(controlFlowLabel).c_str());
      fprintf(configFile, "CONTROL_HBINTERVAL=%u\n",     controlHBInterval);
      fprintf(configFile, "CONTROL_HBPATHMAXRTX=%u\n",   controlHBPathMaxRtx);
      fprintf(configFile, "CONTROL_HBASSOCMAXRTX=%u\n\n", controlHBAssocMaxRtx);

      for(std::vector<Flow*>::iterator iterator = FlowManager::getFlowManager()->getFlowSet().begin();
         iterator != FlowManager::getFlowManager()->getFlowSet().end();
         iterator++) {
         const Flow* flow = *iterator;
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
         fprintf(configFile, "FLOW%u_TRAFFIC_CLASS=\"%s\"\n",                flow->getFlowID(), formatTrafficClassConfig(flow->getTrafficSpec().TrafficClass).c_str());
         fprintf(configFile, "FLOW%u_TRAFFIC_CLASS_NAME=\"%s\"\n",           flow->getFlowID(), formatTrafficClassNameConfig(flow->getTrafficSpec().TrafficClass).c_str());
         fprintf(configFile, "FLOW%u_FLOW_LABEL=\"%s\"\n",                   flow->getFlowID(), formatFlowLabelConfig(flow->getTrafficSpec().FlowLabel).c_str());
         fprintf(configFile, "FLOW%u_HBINTERVAL=\"%s\"\n",                   flow->getFlowID(),
                              flow->getTrafficSpec().HBInterval.has_value() ? std::to_string(*flow->getTrafficSpec().HBInterval).c_str() : "default");
         fprintf(configFile, "FLOW%u_HBPATHMAXRTX=\"%s\"\n",                 flow->getFlowID(),
                              flow->getTrafficSpec().HBPathMaxRtx.has_value() ? std::to_string(*flow->getTrafficSpec().HBPathMaxRtx).c_str() : "default");
         fprintf(configFile, "FLOW%u_HBASSOCMAXRTX=\"%s\"\n",                flow->getFlowID(),
                              flow->getTrafficSpec().HBAssocMaxRtx.has_value() ? std::to_string(*flow->getTrafficSpec().HBAssocMaxRtx).c_str() : "default");
         fprintf(configFile, "FLOW%u_VECTOR_ACTIVE_NODE=\"%s\"\n",           flow->getFlowID(),
                              Flow::getNodeOutputName(vectorNamePattern, "active",
                                 std::format("-{:08x}-{:04x}", flow->getFlowID(), flow->getStreamID())).c_str());
         fprintf(configFile, "FLOW%u_VECTOR_PASSIVE_NODE=\"%s\"\n\n",        flow->getFlowID(),
                              Flow::getNodeOutputName(vectorNamePattern, "passive",
                                 std::format("-{:08x}-{:04x}", flow->getFlowID(), flow->getStreamID())).c_str());
      }

      FlowManager::getFlowManager()->unlock();

      fclose(configFile);
   }

   // ====== Start flows ====================================================
   const int   ctrlProtocol = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProto    = getProtocolName(ctrlProtocol);
   const bool  success      = FlowManager::getFlowManager()->beginMeasurement(
                                 controlSocket, ctrlProtocol,
                                 measurementID, getMonotonicMicroTime().value,
                                 vectorNamePattern, vectorFileFormat,
                                 scalarNamePattern, scalarFileFormat);
   if(success) {
      // ====== Tell passive node to start measurement ======================
      NetPerfMeterStartMessage startMsg;
      startMsg.Header.Type   = NETPERFMETER_START;
      startMsg.Header.Length = htobe16(sizeof(startMsg));
      startMsg.Header.Flags  = 0x00;
      startMsg.VectorFormat  = static_cast<uint8_t>(vectorFileFormat);
      startMsg.ScalarFormat  = static_cast<uint8_t>(scalarFileFormat);
      startMsg.Padding       = 0x0000;
      startMsg.MeasurementID = htobe64(measurementID);

      // Backwards compatibility flags for older passive instances:
      if(scalarFileFormat == FileFormat::None) {
         startMsg.Header.Flags |= NPMSF_NO_SCALARS;
      }
      else if(scalarFileFormat != FileFormat::Plain) {
         startMsg.Header.Flags |= NPMSF_COMPRESS_SCALARS;
      }
      if(vectorFileFormat == FileFormat::None) {
         startMsg.Header.Flags |= NPMSF_NO_VECTORS;
      }
      else if(vectorFileFormat != FileFormat::Plain) {
         startMsg.Header.Flags |= NPMSF_COMPRESS_VECTORS;
      }

      LOG_INFO
      // TRANSLATORS: Status message when starting a measurement. Placeholders: {:x} 1: measurement ID (hex), {} 2: protocol name, 3: socket descriptor.
      stdlog << formatText(gettext("Starting measurement ${:x} on {} socket {} ..."),
                           measurementID, ctrlProto, controlSocket) << "\n";
      LOG_END
      if(sendControlMessage(controlSocket, &startMsg, sizeof(startMsg)) < 0) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << std::format("<wait sd={}>\n", controlSocket);
      LOG_END
      if(awaitNetPerfMeterAcknowledge(messageReader, controlSocket,
                                      measurementID, 0, 0) == false) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << std::format("<okay sd={}>\n", controlSocket);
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
   try {
      flow->getVectorFile().finish(true);
   }
   catch(const OutputFileException& ex) {
      LOG_ERROR
      // TRANSLATORS: Error message when finishing/closing a flow's vector output file fails. Placeholders: {} 1: file name, 2: error message.
      stdlog << formatText(gettext("ERROR: Failed to finish vector file <{}>: {}!"),
                           flow->getVectorFile().getName(), ex.getReason()) << "\n";
      LOG_END
   }
   catch(...) {
   }

   NetPerfMeterRemoveFlowMessage removeFlowMsg;
   removeFlowMsg.Header.Type   = NETPERFMETER_REMOVE_FLOW;
   removeFlowMsg.Header.Flags  = 0x00;
   removeFlowMsg.Header.Length = htobe16(sizeof(removeFlowMsg));
   removeFlowMsg.MeasurementID = htobe64(flow->getMeasurementID());
   removeFlowMsg.FlowID        = htobe32(flow->getFlowID());
   removeFlowMsg.StreamID      = htobe16(flow->getStreamID());

   LOG_TRACE
   stdlog << std::format("<flow {}>\n", flow->getFlowID());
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
      measurement->writeScalarStatistics(getMonotonicMicroTime().value);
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

   const int   ctrlProtocol = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProto    = getProtocolName(ctrlProtocol);

   LOG_INFO
   // TRANSLATORS: Status message when stopping a measurement. Placeholders: {} 1: protocol name, 2: socket descriptor.
   stdlog << formatText(gettext("Stopping measurement on {} socket {} ..."),
                        ctrlProto, controlSocket) << "\n";
   LOG_END
   if(sendControlMessage(controlSocket, &stopMsg, sizeof(stopMsg)) < 0) {
      FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
      return false;
   }
   LOG_TRACE
   stdlog << std::format("<wait sd={}>\n", controlSocket);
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
      // TRANSLATORS: Status message when downloading vector results. Placeholders: {} 1: file path, 2: protocol name, 3: socket descriptor.
      stdlog << formatText(gettext("Downloading vector results [{}] from {} socket {}"),
                           vectorName, ctrlProto, controlSocket) << "\n";
      LOG_END
      if(downloadOutputFile(messageReader, controlSocket, vectorName.c_str()) == false) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << std::format("<okay sd={}>\n", controlSocket);
      LOG_END
   }

   // ====== Download passive node's scalar file ============================
   if(measurement->getScalarNamePattern() != "") {
      const std::string scalarName = Flow::getNodeOutputName(
         measurement->getScalarNamePattern(), "passive");
      LOG_INFO
      // TRANSLATORS: Status message when downloading scalar results. Placeholders: {} 1: file path, 2: protocol name, 3: socket descriptor.
      stdlog << formatText(gettext("Downloading scalar results [{}] from {} socket {}"),
                           scalarName, ctrlProto, controlSocket) << "\n";
      LOG_END
      if(downloadOutputFile(messageReader, controlSocket, scalarName.c_str()) == false) {
         FlowManager::getFlowManager()->removeAllMeasurements(controlSocket);
         return false;
      }
      LOG_TRACE
      stdlog << std::format("<okay sd={}>\n", controlSocket);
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

   FlowManager::getFlowManager()->finishMeasurement(controlSocket, measurementID, ctrlProtocol);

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
   // ====== Read NETPERFMETER_ACKNOWLEDGE message within timeout ===========
   const char*                    ctrlProto = getProtocolName(messageReader->getSocketProtocol(controlSocket));
   NetPerfMeterAcknowledgeMessage ackMsg;
   const ssize_t received =
      receiveControlMessageWithTimeout(messageReader, controlSocket,
                                       &ackMsg, sizeof(ackMsg), timeout);
   if((received < 0) && (errno == ETIMEDOUT)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      // TRANSLATORS: Warning when waiting for NETPERFMETER_ACKNOWLEDGE times out on the control channel. Placeholders: {} 1: timeout in ms, 2: protocol name, 3: socket descriptor, 4: remote endpoint.
      stdlog << formatText(gettext("Timeout ({} ms) waiting for NETPERFMETER_ACKNOWLEDGE on {} socket {} from {}!"),
                           (timeout >= 0) ? timeout : gControlTimeoutMs,
                           ctrlProto, controlSocket, peerStr) << "\n";
      LOG_END
   }
   if(received < static_cast<ssize_t>(sizeof(ackMsg))) {
      return false;
   }
   if(ackMsg.Header.Type != NETPERFMETER_ACKNOWLEDGE) {
      LOG_WARNING
      // TRANSLATORS: Warning message when unexpected message type is received instead of ACK. Placeholders: {:02x} 1: hex message type, {} 2: protocol name, 3: socket descriptor.
      stdlog << formatText(gettext("Received message type ${:02x} instead of NETPERFMETER_ACKNOWLEDGE on {} socket {}!"),
                           static_cast<unsigned int>(ackMsg.Header.Type),
                           ctrlProto, controlSocket) << "\n";
      LOG_END
      return false;
   }

   // ====== Check whether NETPERFMETER_ACKNOWLEDGE is okay =================
   if( (be64toh(ackMsg.MeasurementID) != measurementID) ||
       (be32toh(ackMsg.FlowID) != flowID) ||
       (be16toh(ackMsg.StreamID) != streamID) ) {
      LOG_WARNING
      // TRANSLATORS: Warning message when ACK parameters do not match the expected flow/stream. Placeholders: {} 1: protocol name, 2: socket descriptor.
      stdlog << formatText(gettext("Received NETPERFMETER_ACKNOWLEDGE for wrong measurement/flow/stream on {} socket {}!"),
                           ctrlProto, controlSocket) << "\n";
      LOG_END
      return false;
   }

   const uint32_t status = be32toh(ackMsg.Status);
   LOG_TRACE
   stdlog << std::format("<status={} sd={}>\n", status, controlSocket);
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
   const char*          ctrlProto  = getProtocolName(messageReader->getSocketProtocol(controlSocket));
   char                 messageBuffer[sizeof(NetPerfMeterResults) +
                                      NETPERFMETER_RESULTS_MAX_DATA_LENGTH];
   NetPerfMeterResults* resultsMsg = (NetPerfMeterResults*)&messageBuffer;

   // ====== Initialize header ==============================================
   resultsMsg->Header.Type = NETPERFMETER_RESULTS;

   // ====== Transmission loop ==============================================
   LOG_DEBUG
   // TRANSLATORS: Log message when uploading measurement results. Placeholders: {} 1: protocol name, 2: socket descriptor.
   stdlog << formatText(gettext("Uploading results on {} socket {} ..."),
                        ctrlProto, controlSocket) << "\n";
   LOG_END

   bool success = true;
   do {
      // ====== Read chunk from file ========================================
      const size_t bytes = fread(&resultsMsg->Data, 1,
                                 NETPERFMETER_RESULTS_MAX_DATA_LENGTH,
                                 outputFile.getFile());
      resultsMsg->Header.Flags  = feof(outputFile.getFile()) ? NPMRF_EOF : 0x00;
      resultsMsg->Header.Length = htobe16(sizeof(NetPerfMeterResults) + bytes);
      if(ferror(outputFile.getFile())) {
         LOG_ERROR
         // TRANSLATORS: Error message when reading measurement output file fails. Placeholders: {} 1: file path, 2: strerror() message.
         stdlog << formatText(gettext("Unable to read results from {}: {}!"),
                              outputFile.getName(), strerror(errno)) << "\n";
         LOG_END
         success = false;
         break;
      }

      // ====== Transmit chunk ==============================================
      if(sendControlMessage(controlSocket, resultsMsg, sizeof(NetPerfMeterResults) + bytes) < 0) {
         const int savedErrno = errno;
         if(savedErrno == ETIMEDOUT) {
            const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
            LOG_WARNING
            // TRANSLATORS: Warning when uploading measurement results times out on a stalled control socket. Placeholders: {} 1: timeout in ms, 2: protocol name, 3: socket descriptor, 4: remote endpoint.
            stdlog << formatText(gettext("Timeout ({} ms) uploading results on {} socket {} to {}!"),
                                 gControlTimeoutMs, ctrlProto, controlSocket, peerStr) << "\n";
            LOG_END
         }
         LOG_ERROR
         // TRANSLATORS: Error message when uploading measurement results fails. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: strerror() message.
         stdlog << formatText(gettext("Unable to upload results on {} socket {}: {}!"),
                              ctrlProto, controlSocket, strerror(savedErrno)) << "\n";
         LOG_END
         errno   = savedErrno;
         success = false;
         break;
      }
   } while(!(resultsMsg->Header.Flags & NPMRF_EOF));

   // ====== Check results ==================================================
   if(!success) {
      const int savedErrno = errno;
      LOG_WARNING
      // TRANSLATORS: Warning message when uploading results fails. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: strerror() message.
      stdlog << formatText(gettext("Unable to upload results on {} socket {} (errno={})!"),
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
   bool success = false;
   try {
      flow->getVectorFile().finish(false);
      success = true;
   }
   catch(const OutputFileException& ex) {
      LOG_ERROR
      // TRANSLATORS: Error message when finishing/closing a flow's vector output file fails. Placeholders: {} 1: file name, 2: error message.
      stdlog << formatText(gettext("ERROR: Failed to finish vector file <{}>: {}!"),
                           flow->getVectorFile().getName(), ex.getReason()) << "\n";
      LOG_END
      success = false;
   }
   catch(...) {
      success = false;
   }

   if(success) {
      success = sendNetPerfMeterAcknowledge(
                   controlSocket,
                   flow->getMeasurementID(), flow->getFlowID(), flow->getStreamID(),
                   NETPERFMETER_STATUS_OKAY);
      if(success) {
         if(flow->getVectorFile().exists()) {
            success = uploadOutputFile(messageReader, controlSocket, flow->getVectorFile());
         }
      }
   }
   else {
      sendNetPerfMeterAcknowledge(
         controlSocket,
         flow->getMeasurementID(), flow->getFlowID(), flow->getStreamID(),
         NETPERFMETER_STATUS_ERROR);
   }

   try {
      flow->getVectorFile().finish(true);
   }
   catch(...) {
   }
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
      // TRANSLATORS: Warning message when incoming ADD_FLOW control message is too short. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
      stdlog << formatText(gettext("Received malformed NETPERFMETER_ADD_FLOW control message on {} socket {} from {}!"),
                           ctrlProto, controlSocket, peerStr) << "\n";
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
      // TRANSLATORS: Warning message when ADD_FLOW control message has fewer on/off entries than specified. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
      stdlog << formatText(gettext("Too few start/stop entries in NETPERFMETER_ADD_FLOW control message on {} socket {} from {}!"),
                           ctrlProto, controlSocket, peerStr) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   char description[sizeof(addFlowMsg->Description) + 1];
   memcpy((char*)&description, (const char*)&addFlowMsg->Description, sizeof(addFlowMsg->Description));
   description[sizeof(addFlowMsg->Description)] = 0x00;
   if(FlowManager::getFlowManager()->findFlow(measurementID, flowID, streamID)) {
      LOG_WARNING
      // TRANSLATORS: Warning message when ADD_FLOW tries to add a flow that already exists. Placeholders: {} 1: protocol name, 2: socket descriptor.
      stdlog << formatText(gettext("NETPERFMETER_ADD_FLOW tried to add already-existing flow on {} socket {}!"),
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

      const uint16_t tcSpec = be16toh(addFlowMsg->TrafficClassSpec);
      if((tcSpec & NPMAF_TC_VALID_MASK) == NPMAF_TC_VALID_MASK) {
         trafficSpec.TrafficClass = static_cast<uint8_t>(tcSpec & NPMAF_TC_VALUE_MASK);
      }

      const uint32_t flSpec = be32toh(addFlowMsg->FlowLabelSpec);
      if((flSpec & NPMAF_FL_VALID) != 0) {
         if((flSpec & NPMAF_FL_AUTO) != 0) {
            trafficSpec.FlowLabel.Mode  = FlowLabelMode::Auto;
            trafficSpec.FlowLabel.Label = 0;
         }
         else if((flSpec & NPMAF_FL_REFLECT) != 0) {
            trafficSpec.FlowLabel.Mode  = FlowLabelMode::Reflect;
            trafficSpec.FlowLabel.Label = 0;
         }
         else {
            trafficSpec.FlowLabel.Mode  = FlowLabelMode::Explicit;
            trafficSpec.FlowLabel.Label = flSpec & NPMAF_FL_VALUE_MASK;
         }
      }

      if(addFlowMsg->HBMagic == NPMAF_HB_MAGIC) {
         if((addFlowMsg->HBFlags & NPMAF_HBF_INTERVAL) != 0) {
            trafficSpec.HBInterval = std::min<uint32_t>(be32toh(addFlowMsg->HBInterval), 86400000U);
         }
         if((addFlowMsg->HBFlags & NPMAF_HBF_PATHMAXRTX) != 0) {
            trafficSpec.HBPathMaxRtx = std::max<uint32_t>(1U, std::min<uint32_t>(be32toh(addFlowMsg->HBPathMaxRtx), 1000000U));
         }
         if((addFlowMsg->HBFlags & NPMAF_HBF_ASSOCMAXRTX) != 0) {
            trafficSpec.HBAssocMaxRtx = std::max<uint32_t>(1U, std::min<uint32_t>(be32toh(addFlowMsg->HBAssocMaxRtx), 1000000U));
         }
      }

      Flow* flow = new Flow(be64toh(addFlowMsg->MeasurementID), be32toh(addFlowMsg->FlowID),
                            be16toh(addFlowMsg->StreamID), trafficSpec,
                            controlSocket);
      return(sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, flowID, streamID,
                                         (flow != nullptr) ? NETPERFMETER_STATUS_OKAY :
                                                             NETPERFMETER_STATUS_ERROR));
   }
}


// ###### Handle NETPERFMETER_REMOVE_FLOW ###################################
static bool handleNetPerfMeterRemoveFlow(MessageReader*                       messageReader,
                                         const int                            controlSocket,
                                         const NetPerfMeterRemoveFlowMessage* removeFlowMsg,
                                         const size_t                         received)
{
   const char* ctrlProto = getProtocolName(messageReader->getSocketProtocol(controlSocket));
   if(received < sizeof(NetPerfMeterRemoveFlowMessage)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      // TRANSLATORS: Warning message when incoming REMOVE_FLOW control message is too short. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
      stdlog << formatText(gettext("Received malformed NETPERFMETER_REMOVE_FLOW control message on {} socket {} from {}!"),
                           ctrlProto, controlSocket, peerStr) << "\n";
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
      // TRANSLATORS: Warning message when REMOVE_FLOW references a non-existent flow. Placeholders: {} 1: protocol name, 2: socket descriptor.
      stdlog << formatText(gettext("NETPERFMETER_REMOVE_FLOW tried to remove not-existing flow on {} socket {}!"),
                           ctrlProto, controlSocket) << "\n";
      LOG_END
      return(sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, flowID, streamID,
                                         NETPERFMETER_STATUS_ERROR));
   }
   else if(flow->getMeasurement() != nullptr) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      // TRANSLATORS: Warning when REMOVE_FLOW arrives before STOP while measurement is still active. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
      stdlog << formatText(gettext("NETPERFMETER_REMOVE_FLOW received while measurement is still running on {} socket {} from {}!"),
                           ctrlProto, controlSocket, peerStr) << "\n";
      LOG_END
      return(sendNetPerfMeterAcknowledge(controlSocket,
                                         measurementID, flowID, streamID,
                                         NETPERFMETER_STATUS_ERROR));
   }
   else {
      // ------ Remove Flow from Flow Manager -------------------------
      FlowManager::getFlowManager()->removeFlow(flow);
      // ------ Upload statistics file --------------------------------
      try {
         flow->getVectorFile().finish(false);
      }
      catch(const OutputFileException& ex) {
         LOG_ERROR
         // TRANSLATORS: Error message when finishing/closing a flow's vector output file fails. Placeholders: {} 1: file name, 2: error message.
         stdlog << formatText(gettext("ERROR: Failed to finish vector file <{}>: {}!"),
                              flow->getVectorFile().getName(), ex.getReason()) << "\n";
         LOG_END
      }
      catch(...) {
      }
      bool uploadOkay = true;
      if(flow->getVectorFile().exists()) {
         uploadOkay = uploadResults(messageReader, controlSocket, flow);
      }

      delete flow;
      return uploadOkay;
   }
}


// ###### Handle NETPERFMETER_START #########################################
static bool handleNetPerfMeterStart(MessageReader*                  messageReader,
                                    const int                       controlSocket,
                                    const NetPerfMeterStartMessage* startMsg,
                                    const size_t                    received)
{
   const int   ctrlProtocol = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProto    = getProtocolName(ctrlProtocol);
   if(received < sizeof(NetPerfMeterStartMessage)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      // TRANSLATORS: Warning message when incoming START control message is too short. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
      stdlog << formatText(gettext("Received malformed NETPERFMETER_START control message on {} socket {} from {}!"),
                           ctrlProto, controlSocket, peerStr) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   const uint64_t measurementID = be64toh(startMsg->MeasurementID);
   LOG_INFO
   // TRANSLATORS: Status message when remote peer requests measurement start. Placeholders: {:x} 1: measurement ID (hex), {} 2: protocol name, 3: socket descriptor.
   stdlog << formatText(gettext("Starting measurement ${:x} on {} socket {} ..."),
                        measurementID, ctrlProto, controlSocket) << "\n";
   LOG_END

   // ====== Determine scalar format ======
   FileFormat scalarFileFormat = static_cast<FileFormat>(startMsg->ScalarFormat);
   if(scalarFileFormat == FileFormat::None) {
      if(startMsg->Header.Flags & NPMSF_NO_SCALARS) {
         scalarFileFormat = FileFormat::None;
      }
      else if(startMsg->Header.Flags & NPMSF_COMPRESS_SCALARS) {
         scalarFileFormat = FileFormat::BZip2;
      }
      else {
         scalarFileFormat = FileFormat::Plain;
      }
   }

   // ====== Determine vector format ======
   FileFormat vectorFileFormat = static_cast<FileFormat>(startMsg->VectorFormat);
   if(vectorFileFormat == FileFormat::None) {
      if(startMsg->Header.Flags & NPMSF_NO_VECTORS) {
         vectorFileFormat = FileFormat::None;
      }
      else if(startMsg->Header.Flags & NPMSF_COMPRESS_VECTORS) {
         vectorFileFormat = FileFormat::BZip2;
      }
      else {
         vectorFileFormat = FileFormat::Plain;
      }
   }

   const uint64_t nowMonotonic = getMonotonicMicroTime().value;
   bool success = FlowManager::getFlowManager()->beginMeasurement(
      controlSocket, ctrlProtocol,
      measurementID, nowMonotonic,
      nullptr, vectorFileFormat,
      nullptr, scalarFileFormat);

   return(sendNetPerfMeterAcknowledge(controlSocket,
                                      measurementID, 0, 0,
                                      (success == true) ? NETPERFMETER_STATUS_OKAY :
                                                          NETPERFMETER_STATUS_ERROR));
}


// ###### Handle NETPERFMETER_STOP ##########################################
static bool handleNetPerfMeterStop(MessageReader*                 messageReader,
                                   const int                      controlSocket,
                                   const NetPerfMeterStopMessage* stopMsg,
                                   const size_t                   received)
{
   const int   ctrlProtocol = messageReader->getSocketProtocol(controlSocket);
   const char* ctrlProto    = getProtocolName(ctrlProtocol);
   if(received < sizeof(NetPerfMeterStopMessage)) {
      const std::string peerStr = messageReader->formatSocketEndpoint(controlSocket);
      LOG_WARNING
      // TRANSLATORS: Warning message when incoming STOP control message is too short. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
      stdlog << formatText(gettext("Received malformed NETPERFMETER_STOP control message on {} socket {} from {}!"),
                           ctrlProto, controlSocket, peerStr) << "\n";
      LOG_END
      ext_shutdown(controlSocket, SHUT_RDWR);
      return false;
   }
   const uint64_t measurementID = be64toh(stopMsg->MeasurementID);
   LOG_INFO
   // TRANSLATORS: Status message when remote peer requests measurement stop. Placeholders: {:x} 1: measurement ID (hex), {} 2: protocol name, 3: socket descriptor.
   stdlog << formatText(gettext("Stopping measurement ${:x} on {} socket {} ..."),
                        measurementID, ctrlProto, controlSocket) << "\n";
   LOG_END

   // ====== Stop flows =====================================================
   FlowManager::getFlowManager()->lock();

   bool         success     = false;
   Measurement* measurement =
      FlowManager::getFlowManager()->findMeasurement(controlSocket, measurementID);
   if(measurement != nullptr) {
      FlowManager::getFlowManager()->finishMeasurement(controlSocket, measurementID, ctrlProtocol);
      measurement->lock();
      measurement->writeScalarStatistics(getMonotonicMicroTime().value);
      try {
         measurement->finish(false);
         success = true;
      }
      catch(const OutputFileException& ex) {
         LOG_ERROR
         // TRANSLATORS: Error message when finishing/closing a measurement's output files fails. Placeholder: {} is error message.
         stdlog << formatText(gettext("ERROR: Failed to finish measurement output files: {}!"),
                              ex.getReason()) << "\n";
         LOG_END
         success = false;
      }
      catch(...) {
         success = false;
      }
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
   sendNetPerfMeterAcknowledge(controlSocket,
                               measurementID, 0, 0,
                               (success == true) ? NETPERFMETER_STATUS_OKAY :
                                                   NETPERFMETER_STATUS_ERROR);

   // ====== Upload results =================================================
   bool uploadOkay = true;
   if(measurement) {
      if(success) {
         if(measurement->getVectorFile().exists()) {
            uploadOkay = uploadOutputFile(messageReader, controlSocket, measurement->getVectorFile());
         }
         if(uploadOkay && measurement->getScalarFile().exists()) {
            uploadOkay = uploadOutputFile(messageReader, controlSocket, measurement->getScalarFile());
         }
      }
      delete measurement;
   }
   return uploadOkay;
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
         // TRANSLATORS: Warning message when control connection socket encounters read error. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
         stdlog << formatText(gettext("Control connection is broken on {} socket {} from {}!"),
                              ctrlProto, controlSocket, peerStr) << "\n";
         LOG_END
         ext_shutdown(controlSocket, SHUT_RDWR);
      }
      else if((received > 0) || messageReader->hasPartialMessage(controlSocket)) {
         LOG_WARNING
         // TRANSLATORS: Warning when a remote peer sends an incomplete or non-TLV payload on a control socket and disconnects. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
         stdlog << formatText(gettext("Truncated or unrecognized control message on {} socket {} from {}!"),
                              ctrlProto, controlSocket, peerStr) << "\n";
         LOG_END
         ext_shutdown(controlSocket, SHUT_RDWR);
      }
      else {
         LOG_DEBUG
         // TRANSLATORS: Debug message when a remote control connection closes cleanly at EOF. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
         stdlog << formatText(gettext("End of input on {} control socket {} from {}."),
                              ctrlProto, controlSocket, peerStr) << "\n";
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
            // TRANSLATORS: Warning message when control connection socket encounters read error. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
            stdlog << formatText(gettext("Control connection is broken on {} socket {} from {}!"),
                                 ctrlProto, controlSocket, peerStr) << "\n";
            LOG_END
         }
         else {
            LOG_DEBUG
            // TRANSLATORS: Debug message when a remote control connection closes cleanly at EOF. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
            stdlog << formatText(gettext("End of input on {} control socket {} from {}."),
                                 ctrlProto, controlSocket, peerStr) << "\n";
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
         // TRANSLATORS: Warning message when control message length does not match payload length received. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint, 4: expected length, 5: received length.
         stdlog << formatText(gettext("Received malformed control message on {} socket {} from {}: expected length {}, but received length {}!"),
                              ctrlProto, controlSocket, peerStr,
                              static_cast<unsigned int>(be16toh(header->Length)),
                              static_cast<unsigned int>(received)) << "\n";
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
            // TRANSLATORS: Warning message when unrecognized control message type is received. Placeholders: {:02x} 1: hex message type, {} 2: protocol name, 3: socket descriptor, 4: remote endpoint.
            stdlog << formatText(gettext("Received invalid control message of type ${:02x} on {} socket {} from {}!"),
                                 static_cast<unsigned int>(header->Type),
                                 ctrlProto, controlSocket, peerStr) << "\n";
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
         flow->lock();
         const int  controlSocketDescriptor = flow->getControlSocketDescriptor();
         const bool socketConfigured        = flow->configureSocket(sd, from);
         flow->unlock();
         sendNetPerfMeterAcknowledge(controlSocketDescriptor,
                                     be64toh(identifyMsg->MeasurementID),
                                     be32toh(identifyMsg->FlowID),
                                     be16toh(identifyMsg->StreamID),
                                     (socketConfigured == true) ? NETPERFMETER_STATUS_OKAY :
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
      // TRANSLATORS: Warning message when IDENTIFY_FLOW message references an unknown flow. Placeholders: {} 1: protocol name, 2: socket descriptor, 3: remote endpoint.
      stdlog << formatText(gettext("NETPERFMETER_IDENTIFY_FLOW message for unknown flow on {} socket {} from {}!"),
                           getProtocolName(proto), sd, peerStr) << "\n";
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
