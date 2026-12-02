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
#include "flow.h"
#include "control.h"
#include "loglevel.h"
#include "quic.h"
#include "transfer.h"

#include <cerrno>
#include <cstring>
#include <netinet/tcp.h>
#include <signal.h>
#include <sstream>
#include <sys/time.h>


// ###### Constructor #######################################################
Flow::Flow(const uint64_t         measurementID,
           const uint32_t         flowID,
           const uint16_t         streamID,
           const FlowTrafficSpec& trafficSpec,
           const int              controlSocketDescriptor)
{
   MeasurementID            = measurementID;
   FlowID                   = flowID;
   StreamID                 = streamID;

   SocketDescriptor         = -1;
   OriginalSocketDescriptor = false;
   DeleteWhenFinished       = true;
   PollFDEntry              = nullptr;
   ControlSocketDescriptor  = controlSocketDescriptor;
   RemoteAddressIsValid     = false;

   InputStatus              = WaitingForStartup;
   OutputStatus             = WaitingForStartup;
   TimeBase                 = getMicroTime();
   TimeOffset               = 0;

   TrafficSpec              = trafficSpec;

   MyMeasurement            = nullptr;
   FirstTransmission        = 0;
   LastTransmission         = 0;
   FirstReception           = 0;
   LastReception            = 0;
   resetStatistics();
   LastOutboundSeqNumber    = ~0ULL;
   LastOutboundFrameID      = ~0U;
   NextTransmissionEvent    = ~0ULL;
   NextStatusChangeEvent    = ~0ULL;
   OnOffEventPointer        = 0;

   FlowManager::getFlowManager()->addFlow(this);
}


// ###### Destructor ########################################################
Flow::~Flow()
{
   FlowManager::getFlowManager()->removeFlow(this);
   deactivate();
   VectorFile.finish(true);
   if(SocketDescriptor >= 0) {
      FlowManager::getFlowManager()->getMessageReader()->deregisterSocket(SocketDescriptor);
      if((OriginalSocketDescriptor) && (DeleteWhenFinished)) {
         ext_close(SocketDescriptor);
      }
      SocketDescriptor = -1;
   }
}


// ###### Reset statistics ##################################################
void Flow::resetStatistics()
{
   lock();
   CurrentBandwidthStats.reset();
   LastBandwidthStats.reset();
   Jitter = 0;
   Delay  = 0;
   unlock();
}


// ###### Set reference to measurement ######################################
bool Flow::setMeasurement(Measurement* measurement)
{
   bool success;
   lock();
   if( (MyMeasurement == nullptr) || (measurement == nullptr) ) {
      MyMeasurement = measurement;
      success = true;
   }
   else {
      success = false;
   }
   unlock();
   return success;
}


// ###### Print Flow ########################################################
void Flow::print(std::ostream& os, const bool printStatistics)
{
   std::stringstream ss;

   lock();
   const bool isMultiStream =
      (TrafficSpec.Protocol == IPPROTO_SCTP)
#if defined(HAVE_QUIC)
      || (TrafficSpec.Protocol == IPPROTO_QUIC)
#endif
      ;
   if(!isMultiStream) {
      ss << format("+ %s Flow (Flow #%u \"%s\" of Measurement $%llx):",
                   getProtocolName(TrafficSpec.Protocol),
                   FlowID, TrafficSpec.Description.c_str(),
                   MeasurementID) << "\n";
   }
   else {
      ss << format("+ %s Flow (of Measurement $%llx):",
                   getProtocolName(TrafficSpec.Protocol),
                   MeasurementID) << "\n";
      ss << format("   o Stream #%u (Flow ID #%u \"%s\" of Measurement $%llx):",
                   StreamID,
                   FlowID, TrafficSpec.Description.c_str(),
                   MeasurementID) << "\n";
   }
   TrafficSpec.print(ss);


   if(printStatistics) {
      CurrentBandwidthStats.print(ss,
                                  (LastTransmission - FirstTransmission) / 1000000.0,
                                  (LastReception    - FirstReception)    / 1000000.0);
   }
   unlock();

   os << ss.str();
}


// ###### Update socket descriptor ##########################################
void Flow::setSocketDescriptor(const int  socketDescriptor,
                               const bool originalSocketDescriptor,
                               const bool deleteWhenFinished)
{
   deactivate();
   lock();
   assure(SocketDescriptor == -1);
   SocketDescriptor         = socketDescriptor;
   OriginalSocketDescriptor = originalSocketDescriptor;
   DeleteWhenFinished       = deleteWhenFinished;

   if(SocketDescriptor >= 0) {
      FlowManager::getFlowManager()->getMessageReader()->registerSocket(
         TrafficSpec.Protocol, SocketDescriptor, false);
   }
   unlock();
}


// ###### Initialize flow's vector file #####################################
bool Flow::initializeVectorFile(const char* name, const OutputFileFormat format)
{
   bool success = false;

   lock();
   if(VectorFile.initialize(name, format)) {
      success = VectorFile.printf(
                   "AbsTime\tRelTime\tSeqNumber\t"
                   "AbsBytes\tAbsPackets\tAbsFrames\t"
                   "RelBytes\tRelPackets\tRelFrames\t"
                   "Delay\tPrevPacketDelayDiff\tJitter\n");
      VectorFile.nextLine();
   }
   unlock();

   return success;
}


// ###### Update transmission statistics ####################################
void Flow::updateTransmissionStatistics(const unsigned long long now,
                                        const size_t             addedFrames,
                                        const size_t             addedPackets,
                                        const size_t             addedBytes)
{
   lock();

   // ====== Update statistics ==============================================
   LastTransmission = now;
   if(FirstTransmission == 0) {
      FirstTransmission = now;
   }
   CurrentBandwidthStats.TransmittedFrames  += addedFrames;
   CurrentBandwidthStats.TransmittedPackets += addedPackets;
   CurrentBandwidthStats.TransmittedBytes   += addedBytes;

   unlock();
}


// ###### Update reception statistics #######################################
void Flow::updateReceptionStatistics(const unsigned long long now,
                                     const size_t             addedFrames,
                                     const size_t             addedBytes,
                                     const size_t             lostFrames,
                                     const size_t             lostPackets,
                                     const size_t             lostBytes,
                                     const unsigned long long seqNumber,
                                     const double             delay,
                                     const double             delayDiff,
                                     const double             jitter)
{
   lock();

   // ====== Update statistics ==============================================
   LastReception = now;
   if(FirstReception == 0) {
      FirstReception = now;
   }
   CurrentBandwidthStats.ReceivedFrames  += addedFrames;
   CurrentBandwidthStats.ReceivedPackets++;
   CurrentBandwidthStats.ReceivedBytes   += addedBytes;
   CurrentBandwidthStats.LostFrames      += lostFrames;
   CurrentBandwidthStats.LostPackets     += lostPackets;
   CurrentBandwidthStats.LostBytes       += lostBytes;
   Delay  = delay;
   Jitter = jitter;

   // ====== Write line to flow's vector file ===============================
   if( (MyMeasurement) && (MyMeasurement->getFirstStatisticsEvent() > 0) ) {
      VectorFile.printf(
         "%06llu\t%llu\t%1.6f\t%llu\t"
         "%llu\t%llu\t%llu\t"
         "%zu\t%u\t%zu\t"
         "%1.3f\t%1.3f\t%1.3f\n",
         VectorFile.nextLine(), now,
         (double)(now - MyMeasurement->getFirstStatisticsEvent()) / 1000000.0,
         seqNumber,
         CurrentBandwidthStats.ReceivedBytes, CurrentBandwidthStats.ReceivedPackets, CurrentBandwidthStats.ReceivedFrames,
         addedBytes, 1, addedFrames,
         delay, delayDiff, jitter);
   }

   unlock();
}


// ###### Start flow's transmission thread ##################################
bool Flow::activate()
{
   deactivate();
   assure(SocketDescriptor >= 0);
#if defined(HAVE_SCTP) && defined(SO_SNDTIMEO)
   if(TrafficSpec.Protocol == IPPROTO_SCTP) {
      struct timeval sndTimeo;
      memset(&sndTimeo, 0, sizeof(sndTimeo));
      sndTimeo.tv_sec  = 0;
      sndTimeo.tv_usec = 200000;   // 200 ms: wakes exclusive sctp_wait_for_sndbuf() waiters on ABORT
      if(ext_setsockopt(SocketDescriptor, SOL_SOCKET, SO_SNDTIMEO,
                        (const char*)&sndTimeo, sizeof(sndTimeo)) < 0) {
         if((errno != ENOPROTOOPT) && (errno != EOPNOTSUPP)) {
            LOG_WARNING
            stdlog << format("Unable to configure send timeout (SO_SNDTIMEO option) on SCTP socket %d: %s!",
                             SocketDescriptor, strerror(errno)) << "\n";
            LOG_END
         }
      }
   }
#endif
   return start();
}


// ###### Stop flow's transmission thread ###################################
void Flow::deactivate(const bool asyncStop)
{
   if(isRunning()) {
      lock();
      InputStatus  = Off;
      OutputStatus = Off;
      PollFDEntry  = nullptr;   // Poll FD entry is now invalid!
      unlock();
      stop();

      // Check whether another active flow is still sharing this socket descriptor:
      bool socketStillShared = false;
      switch(TrafficSpec.Protocol) {
         case IPPROTO_TCP:
#if defined(HAVE_MPTCP)
         case IPPROTO_MPTCP:
#endif
         case IPPROTO_UDP:
#if defined(HAVE_DCCP)
         case IPPROTO_DCCP:
#endif
            // Single connection only -> nothing to do!
          break;
         default:
            FlowManager* flowManager = FlowManager::getFlowManager();
            flowManager->lock();
            for(std::vector<Flow*>::iterator it = flowManager->getFlowSet().begin();
                it != flowManager->getFlowSet().end(); ++it) {
               Flow* otherFlow = *it;
               if((otherFlow != this) &&
                  (otherFlow->getSocketDescriptor() == SocketDescriptor) &&
                  (!otherFlow->isStopping()) &&
                  ((otherFlow->getInputStatus() != Off) || (otherFlow->getOutputStatus() != Off))) {
                  socketStillShared = true;
                  break;
               }
            }
            flowManager->unlock();
          break;
      }

      if((SocketDescriptor >= 0) && ((!socketStillShared) || (!asyncStop))) {
         if(TrafficSpec.Protocol == IPPROTO_UDP) {
            // NOTE: There is only one UDP socket. We cannot close it here!
         }
         else {
            const bool isTCPOrMPTCP =
                          (TrafficSpec.Protocol == IPPROTO_TCP)
#if defined(HAVE_MPTCP)
                          || (TrafficSpec.Protocol == IPPROTO_MPTCP)
#endif
                          ;
            ext_shutdown(SocketDescriptor, isTCPOrMPTCP ? SHUT_WR : SHUT_RDWR);
         }
      }
      if(!asyncStop) {
         waitForFinish();
      }
   }
}


// ###### Schedule next transmission event (non-saturated sender) ###########
unsigned long long Flow::scheduleNextTransmissionEvent()
{
   unsigned long long nextTransmissionEvent = ~0ULL;   // No transmission

   lock();
   if(OutputStatus == On) {
      // ====== Saturated sender ============================================
      if( (TrafficSpec.OutboundFrameSize[0] > 0.0) && (TrafficSpec.OutboundFrameRate[0] <= 0.0000001) ) {
         NextTransmissionEvent = 0;
         nextTransmissionEvent = 0;
      }
      // ====== Non-saturated sender ========================================
      else if( (TrafficSpec.OutboundFrameSize[0] > 0.0) && (TrafficSpec.OutboundFrameRate[0] > 0.0000001) ) {
         const double nextFrameRate = getRandomValue((const double*)&TrafficSpec.OutboundFrameRate,
                                                     TrafficSpec.OutboundFrameRateRng);
         NextTransmissionEvent += (unsigned long long)rint(1000000.0 / nextFrameRate);
         nextTransmissionEvent = NextTransmissionEvent;
      }
   }
   unlock();

   return nextTransmissionEvent;
}


// ###### Schedule next status change event #################################
unsigned long long Flow::scheduleNextStatusChangeEvent(const unsigned long long now)
{
   lock();

   if(OnOffEventPointer >= TrafficSpec.OnOffEvents.size()) {
      NextStatusChangeEvent = ~0ULL;
      if(TrafficSpec.RepeatOnOff == true) {
         OnOffEventPointer = 0;
      }
   }

   if(OnOffEventPointer < TrafficSpec.OnOffEvents.size()) {
      const OnOffEvent&        event        = TrafficSpec.OnOffEvents[OnOffEventPointer];
      const unsigned long long relNextEvent = (unsigned long long)rint(1000000.0 * getRandomValue((const double*)&event.ValueArray, event.RandNumGen));
      const unsigned long long absNextEvent = TimeBase + TimeOffset + relNextEvent;

      TimeOffset            = TimeOffset + relNextEvent;
      NextStatusChangeEvent = absNextEvent;

      if((long long)absNextEvent - (long long)now < -10000000) {
         LOG_WARNING
         stdlog << "Schedule is more than 10s behind clock time! Check on/off parameters!" << "\n";
         LOG_END
      }
   }

   unlock();
   return NextStatusChangeEvent;
}


// ###### Status change event ###############################################
void Flow::handleStatusChangeEvent(const unsigned long long now)
{
   lock();
   if(NextStatusChangeEvent <= now) {
      assure(OnOffEventPointer < TrafficSpec.OnOffEvents.size());

      if(OutputStatus == Off) {
         OutputStatus = On;
         if(TrafficSpec.outgoingFlowIsSaturated()) {
            NextTransmissionEvent = 0;
         }
         else if(TrafficSpec.outgoingFlowIsNotSaturated()) {
            NextTransmissionEvent = now;
         }
         else {
            NextTransmissionEvent = ~0ULL;
         }
      }
      else if(OutputStatus == On) {
         OutputStatus          = Off;
         NextTransmissionEvent = ~0ULL;
      }
      else {
         abort();
      }

      OnOffEventPointer++;
      scheduleNextStatusChangeEvent(now);
   }
   unlock();
}


// ###### Flow's transmission thread function ###############################
void Flow::run()
{
   signal(SIGPIPE, SIG_IGN);

   const unsigned long long startTime = getMicroTime();
   scheduleNextStatusChangeEvent(startTime);
   lock();
   if(OutputStatus == Flow::On) {
      if(TrafficSpec.outgoingFlowIsSaturated()) {
         NextTransmissionEvent = 0;
      }
      else if(TrafficSpec.outgoingFlowIsNotSaturated()) {
         NextTransmissionEvent = startTime;
      }
      else {
         NextTransmissionEvent = ~0ULL;
      }
   }
   unlock();

   bool result = true;
   do {
      // ====== Schedule next event =========================================
      unsigned long long now = getMicroTime();
      lock();
      unsigned long long nextTransmission = NextTransmissionEvent;
      unsigned long long nextEvent        = std::min(NextStatusChangeEvent, nextTransmission);
      unlock();

      // ====== Wait until there is something to do =========================
      if(nextEvent > now) {
         int timeout = pollTimeout(now, 2,
                                   now + 1000000,
                                   nextEvent);
         ext_poll(nullptr, 0, timeout);
         now = getMicroTime();
      }

      // ====== Send outgoing data ==========================================
      lock();
      const FlowStatus outputStatus = OutputStatus;
      unlock();
      if(outputStatus == Flow::On) {
         // ====== Outgoing data (saturated sender) =========================
         if(TrafficSpec.outgoingFlowIsSaturated()) {
            result = transmitFrame(this, now);
            if((!result) && (!isStopping()) && (SocketDescriptor >= 0) &&
               ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == EINTR))) {
               result = true;
            }
         }

         // ====== Outgoing data (non-saturated sender) =====================
         else if(TrafficSpec.outgoingFlowIsNotSaturated()) {
            if(nextTransmission <= now) {
               do {
                  result = transmitFrame(this, now);
                  if((!result) && (!isStopping()) && (SocketDescriptor >= 0) &&
                     ((errno == EAGAIN) || (errno == EWOULDBLOCK) || (errno == EINTR))) {
                     result = true;
                     break;
                  }
                  if(now - nextTransmission > 1000000) {
                     // Time gap of more than 1s -> do not try to correct.
                     // But the next transmission needs to be scheduled!
                     lock();
                     NextTransmissionEvent = now;
                     unlock();
                     scheduleNextTransmissionEvent();
                     break;
                  }
               } while( (result == true) &&
                        (!isStopping()) &&
                        ((nextTransmission = scheduleNextTransmissionEvent()) <= std::min(now, NextStatusChangeEvent)) );

               if(TrafficSpec.Protocol == IPPROTO_UDP) {
                  // Keep sending, even if there is a temporary failure.
                  result = true;
               }
            }
         }
      }

      // ====== Handle status changes =======================================
      if(NextStatusChangeEvent <= now) {
         handleStatusChangeEvent(now);
      }
   } while( (result == true) && (!isStopping()) );
}


// ###### Configure socket parameters #######################################
bool Flow::configureSocket(const int socketDescriptor)
{
   if(setBufferSizes(socketDescriptor,
                     TrafficSpec.Protocol,
                     (int)TrafficSpec.SndBufferSize,
                     (int)TrafficSpec.RcvBufferSize) == false) {
      return false;
   }
#if defined(HAVE_MPTCP)
   if( (TrafficSpec.Protocol == IPPROTO_TCP) || (TrafficSpec.Protocol == IPPROTO_MPTCP) ) {
#else
   if(TrafficSpec.Protocol == IPPROTO_TCP) {
#endif
      const char* protoName     = getProtocolName(TrafficSpec.Protocol);
      const int   noDelayOption = (TrafficSpec.NoDelay == true) ? 1 : 0;
      if (ext_setsockopt(socketDescriptor, IPPROTO_TCP, TCP_NODELAY, (const char*)&noDelayOption, sizeof(noDelayOption)) < 0) {
         LOG_ERROR
         stdlog << format("Unable to configure Nagle algorithm (TCP_NODELAY option) on %s socket %d: %s!",
                          protoName, socketDescriptor, strerror(errno)) << "\n";
         LOG_END
         return false;
      }

      const char* congestionControl = TrafficSpec.CongestionControl.c_str();
      if(strcmp(congestionControl, "default") != 0) {
#if defined(TCP_CONGESTION)
         if (ext_setsockopt(socketDescriptor, IPPROTO_TCP, TCP_CONGESTION, congestionControl, strlen(congestionControl)) < 0) {
            LOG_ERROR
            stdlog << format("Unable to configure congestion control %s (TCP_CONGESTION option) on %s socket %d: %s!",
                             congestionControl, protoName, socketDescriptor, strerror(errno)) << "\n";
            LOG_END
            return false;
         }
#else
         LOG_ERROR
         stdlog << format("Congestion control configuration to %s is not supported by %s socket %d!",
                          congestionControl, protoName, socketDescriptor) << "\n";
         LOG_END
         return false;
#endif
      }
   }
#if defined(HAVE_SCTP)
   else if(TrafficSpec.Protocol == IPPROTO_SCTP) {
      if (TrafficSpec.NoDelay) {
         const int noDelayOption = 1;
         if (ext_setsockopt(socketDescriptor, IPPROTO_SCTP, SCTP_NODELAY, (const char*)&noDelayOption, sizeof(noDelayOption)) < 0) {
            LOG_ERROR
            stdlog << format("Unable to configure Nagle algorithm (SCTP_NODELAY option) on SCTP socket %d: %s!",
                             socketDescriptor, strerror(errno)) << "\n";
            LOG_END
            return false;
         }
      }
#if defined(SCTP_CMT_ON_OFF)
      struct sctp_assoc_value cmtOnOff;
      cmtOnOff.assoc_id    = 0;
      cmtOnOff.assoc_value = TrafficSpec.CMT;
      if(ext_setsockopt(socketDescriptor, IPPROTO_SCTP, SCTP_CMT_ON_OFF, &cmtOnOff, sizeof(cmtOnOff)) < 0) {
         if(TrafficSpec.CMT != NPAF_PRIMARY_PATH) {
            LOG_ERROR
            stdlog << format("Unable to configure CMT usage (SCTP_CMT_ON_OFF option) on SCTP socket %d: %s!",
                             socketDescriptor, strerror(errno)) << "\n";
            LOG_END
            return false;
         }
      }
#else
      if(TrafficSpec.CMT != NPAF_PRIMARY_PATH) {
         LOG_ERROR
         stdlog << format("CMT usage on SCTP socket %d configured, but not supported by this system!",
                          socketDescriptor) << "\n";
         LOG_END
         return false;
      }
#endif
   }
#endif
#if defined(HAVE_DCCP)
   else if(TrafficSpec.Protocol == IPPROTO_DCCP) {
      const uint8_t value = TrafficSpec.CCID;
      if(value != 0) {
         if(ext_setsockopt(socketDescriptor, SOL_DCCP, DCCP_SOCKOPT_CCID, &value, sizeof(value)) < 0) {
            LOG_WARNING
            stdlog << format("Unable to configure CCID %u (DCCP_SOCKOPT_CCID option) on DCCP socket %d: %s!",
                             (unsigned int)value, socketDescriptor, strerror(errno)) << "\n";
            LOG_END
         }
      }
      const uint32_t service[1] = { htobe32(SC_NETPERFMETER_DATA) };
      if(ext_setsockopt(socketDescriptor, SOL_DCCP, DCCP_SOCKOPT_SERVICE, &service, sizeof(service)) < 0) {
         LOG_ERROR
         stdlog << format("Unable to configure DCCP service code %u (DCCP_SOCKOPT_SERVICE option) on DCCP socket %d: %s!",
                          (unsigned int)be32toh(service[0]), socketDescriptor, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      const int txQlen = 128;
      if(ext_setsockopt(socketDescriptor, SOL_DCCP, DCCP_SOCKOPT_QPOLICY_TXQLEN, &txQlen, sizeof(txQlen)) < 0) {
         LOG_WARNING
         stdlog << format("Unable to configure DCCP TX queue length %d (DCCP_SOCKOPT_QPOLICY_TXQLEN option) on DCCP socket %d: %s!",
                          txQlen, socketDescriptor, strerror(errno)) << "\n";
         LOG_END
      }
   }
#endif
#if defined(HAVE_QUIC)
   else if(TrafficSpec.Protocol == IPPROTO_QUIC) {
      const char* congestionControl = TrafficSpec.CongestionControl.c_str();
      uint8_t     congAlgo          = QUIC_CONG_ALG_RENO;
      if( (strcmp(congestionControl, "reno") == 0) || (strcmp(congestionControl, "default") == 0) ) {
         congAlgo = QUIC_CONG_ALG_RENO;
      }
      else if(strcmp(congestionControl, "cubic") == 0) {
         congAlgo = QUIC_CONG_ALG_CUBIC;
      }
      else {
         LOG_ERROR
         stdlog << format("Invalid congestion control %s for QUIC requested on QUIC socket %d!",
                          congestionControl, socketDescriptor) << "\n";
         LOG_END
         return false;
      }

      quic_config quicConfig;
      socklen_t   quicConfigLength = sizeof(quicConfig);
      memset(&quicConfig, 0, sizeof(quicConfig));
      if(ext_getsockopt(socketDescriptor, SOL_QUIC, QUIC_SOCKOPT_CONFIG, &quicConfig, &quicConfigLength) < 0) {
         if(errno != ENOTCONN) {
            LOG_ERROR
            stdlog << format("Unable to obtain configuration (QUIC_SOCKOPT_CONFIG option) on QUIC socket %d: %s!",
                             socketDescriptor, strerror(errno)) << "\n";
            LOG_END
            return false;
         }
      }
      else {
         quicConfig.congestion_control_algo  = congAlgo;
         quicConfig.keepalive_probe_interval = 15000000U;   // 15 s default QUIC PING keep-alive
         if(ext_setsockopt(socketDescriptor, SOL_QUIC, QUIC_SOCKOPT_CONFIG, &quicConfig, quicConfigLength) < 0) {
            if(errno != EINVAL) {
               LOG_WARNING
               stdlog << format("Unable to set configuration (QUIC_SOCKOPT_CONFIG option) on QUIC socket %d: %s!",
                                socketDescriptor, strerror(errno)) << "\n";
               LOG_END
            }
         }
      }
      if(!isAcceptedIncomingFlow()) {
         if(!configureQuicIdleTimeout(socketDescriptor, 15000ULL * 6ULL, true)) {
            LOG_WARNING
            stdlog << format("Unable to configure QUIC idle timeout on QUIC socket %d: %s!",
                             socketDescriptor, strerror(errno)) << "\n";
            LOG_END
         }
      }
   }
#endif

   return true;
}
