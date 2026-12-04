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
#include "transfer.h"

#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <cstring>
#include <sstream>


// #define DEBUG_POLL


// Flow Manager Singleton object
FlowManager FlowManager::FlowManagerSingleton;


// ###### Constructor #######################################################
FlowManager::FlowManager()
{
   DisplayEnabled    = false;
   DisplayInterval   = 1000000;
   FirstDisplayEvent = 0;
   LastDisplayEvent  = 0;
   NextDisplayEvent  = 0;

   // ====== Initialize Wakeup Pipe =========================================
   WakeupPipe[0] = -1;
   WakeupPipe[1] = -1;
   if(pipe(WakeupPipe) == 0) {
      for(int i = 0; i < 2; i++) {
         const int flags = fcntl(WakeupPipe[i], F_GETFL, 0);
         if(flags >= 0) {
            fcntl(WakeupPipe[i], F_SETFL, flags | O_NONBLOCK);
         }
         fcntl(WakeupPipe[i], F_SETFD, FD_CLOEXEC);
      }
   }
}


// ###### Destructor ########################################################
FlowManager::~FlowManager()
{
   if(isRunning()) {
      stop();
      waitForFinish();
   }

   // ====== Close Wakeup Pipe ==============================================
   if(WakeupPipe[0] >= 0) {
      ext_close(WakeupPipe[0]);
      WakeupPipe[0] = -1;
   }
   if(WakeupPipe[1] >= 0) {
      ext_close(WakeupPipe[1]);
      WakeupPipe[1] = -1;
   }

   // ====== Clean up flows =================================================
   for(std::vector<Flow*>::iterator it = FlowSet.begin(); it != FlowSet.end(); ++it) {
      Flow* flow = *it;
      flow->setMeasurement(nullptr);
      flow->deactivate(true);
   }
   while(!FlowSet.empty()) {
      delete FlowSet.back();
   }

   // ====== Clean up measurements ==========================================
   std::map<std::pair<int, uint64_t>, Measurement*>::iterator measurementIterator = MeasurementSet.begin();
   while(measurementIterator != MeasurementSet.end()) {
      Measurement* measurement = measurementIterator->second;
      measurementIterator = MeasurementSet.erase(measurementIterator);
      delete measurement;
   }

   // ====== Clean up unidentified sockets ==================================
   std::map<int, UnidentifiedSocket*>::iterator udSocketsIterator = UnidentifiedSockets.begin();
   while(udSocketsIterator != UnidentifiedSockets.end()) {
      UnidentifiedSocket* ud = udSocketsIterator->second;
      udSocketsIterator = UnidentifiedSockets.erase(udSocketsIterator);
      assure(Reader.deregisterSocket(ud->SocketDescriptor) == true);
      if(ud->Protocol != IPPROTO_UDP) {
         ext_shutdown(ud->SocketDescriptor, SHUT_RDWR);
      }
      ext_close(ud->SocketDescriptor);
      delete ud;
   }
}


// ###### Wake up polling thread ############################################
void FlowManager::wakeup()
{
   if(WakeupPipe[1] >= 0) {
      const char token = 'W';
      const ssize_t written = write(WakeupPipe[1], &token, 1);
      (void)written;
   }
}


// ###### Stop polling thread ###############################################
void FlowManager::stop()
{
   Thread::stop();
   wakeup();
}


// ###### Configure status display ##########################################
void FlowManager::configureDisplay(const bool on)
{
   lock();
   DisplayEnabled = on;
   wakeup();
   unlock();
}


// ###### Add flow ##########################################################
void FlowManager::addFlow(Flow* flow)
{
   if(!isRunning()) {
      start();
   }
   lock();
   flow->PollFDEntry = nullptr;
   FlowSet.push_back(flow);
   wakeup();
   unlock();
}


// ###### Remove flow #######################################################
void FlowManager::removeFlow(Flow* flow)
{
   lock();
   flow->deactivate();

   // ====== Remove flow from flow set ======================================
   flow->PollFDEntry = nullptr;
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); iterator++) {
       if(*iterator == flow) {
          FlowSet.erase(iterator);
          break;
      }
   }

   // ====== Check whether the socket descriptor is still referenced ========
   flow->OriginalSocketDescriptor = true;
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); iterator++) {
       if((*iterator)->SocketDescriptor == flow->SocketDescriptor) {
          flow->OriginalSocketDescriptor = false;
          break;
       }
   }

   wakeup();
   unlock();
}


// ###### Print all flows ###################################################
void FlowManager::printFlows(std::ostream& os,
                             const bool    printStatistics)
{
   lock();
   os << "FlowManager:\n";
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); iterator++) {
      Flow* flow = *iterator;
      flow->print(os, printStatistics);
   }
   unlock();
}


// ###### Find Flow by Measurement ID/Flow ID/Stream ID #####################
Flow* FlowManager::findFlow(const uint64_t measurementID,
                            const uint32_t flowID,
                            const uint16_t streamID)
{
   Flow* found = nullptr;

   lock();
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); iterator++) {
      Flow* flow = *iterator;
      if( (flow->MeasurementID == measurementID) &&
          (flow->FlowID == flowID) &&
          (flow->StreamID == streamID) ) {
         found = flow;
         break;
      }
   }
   unlock();

   return found;
}


// ###### Find Flow by socket descriptor and Stream ID ######################
Flow* FlowManager::findFlow(const int      socketDescriptor,
                            const uint16_t streamID)
{
   Flow* found = nullptr;

   lock();
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); iterator++) {
      Flow* flow = *iterator;
      if(flow->SocketDescriptor == socketDescriptor) {
         if(flow->StreamID == streamID) {
            found = flow;
            break;
         }
      }
   }
   unlock();

   return found;
}


// ###### Find UDP Flow by source address ###################################
Flow* FlowManager::findFlow(const struct sockaddr* from)
{
   Flow* found = nullptr;

   lock();
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); iterator++) {
      Flow* flow = *iterator;
      if( (flow->TrafficSpec.Protocol == IPPROTO_UDP) &&
          (flow->RemoteAddressIsValid) &&
          (addresscmp(from, &flow->RemoteAddress.sa, true) == 0) ) {
         found = flow;
         break;
      }
   }
   unlock();

   return found;
}


// ###### Mark end of input on all flows sharing a socket descriptor ########
bool FlowManager::endOfInputForSocket(const int socketDescriptor,
                                      bool&     isAcceptedIncoming,
                                      uint32_t& firstFlowID)
{
   bool found         = false;
   bool foundStream0  = false;
   isAcceptedIncoming = false;
   firstFlowID        = 0;

   lock();
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); ++iterator) {
      Flow* flow = *iterator;
      flow->lock();
      if(flow->SocketDescriptor == socketDescriptor) {
         if(!found || (!foundStream0 && (flow->StreamID == 0))) {
            isAcceptedIncoming = flow->isAcceptedIncomingFlow();
            firstFlowID        = flow->FlowID;
            found              = true;
            if(flow->StreamID == 0) {
               foundStream0 = true;
            }
         }
         flow->InputStatus = Flow::Off;
         flow->PollFDEntry = nullptr;
      }
      flow->unlock();
   }
   unlock();

   return found;
}


// ###### Begin measurement #################################################
bool FlowManager::beginMeasurement(const int                controlSocket,
                                   const int                controlProtocol,
                                   const uint64_t           measurementID,
                                   const unsigned long long now,
                                   const char*              vectorNamePattern,
                                   const OutputFileFormat   vectorFileFormat,
                                   const char*              scalarNamePattern,
                                   const OutputFileFormat   scalarFileFormat)
{
   std::stringstream ss;
   bool              success = false;
   const char*       ctrlProtoName = getProtocolName(controlProtocol);

   lock();
   Measurement* measurement = new Measurement;
   if(measurement != nullptr) {
      if(measurement->initialize(now, controlSocket, controlProtocol, measurementID,
                                 vectorNamePattern, vectorFileFormat,
                                 scalarNamePattern, scalarFileFormat)) {
         success = true;
         for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
            iterator != FlowSet.end(); iterator++) {
            Flow* flow = *iterator;
            if(flow->MeasurementID == measurementID) {
               if(flow->setMeasurement(measurement)) {
                  if(flow->SocketDescriptor >= 0) {
                     flow->TimeBase     = now;
                     flow->TimeOffset   = 0;
                     flow->InputStatus  = Flow::On;
                     flow->OutputStatus = (flow->TrafficSpec.OnOffEvents.size() > 0) ?
                                             Flow::Off : Flow::On;
                     flow->print(ss);
                     flow->activate();
                  }
               }
               else {
                  LOG_WARNING
                  stdlog << format("Flow associated with Measurement $%llx on %s control socket %d is already owned by another measurement!",
                                   measurementID, ctrlProtoName, controlSocket) << "\n";
                  LOG_END
               }
            }
         }
      }
      else {
         delete measurement;
      }
   }
   wakeup();
   unlock();
   CPULoadStats.update();

   if(success) {
      LOG_INFO
      stdlog << format("Prepared measurement $%llx on %s control socket %d:",
                       measurementID, ctrlProtoName, controlSocket)
             << "\n" << ss.str();
      LOG_END
   }
   return success;
}


// ###### Finish measurement ################################################
void FlowManager::finishMeasurement(const int      controlSocket,
                                    const uint64_t measurementID,
                                    const int      controlProtocol)
{
   CPULoadStats.update();

   int effectiveProtocol = controlProtocol;
   lock();
   Measurement* measurement = findMeasurement(controlSocket, measurementID);
   if(measurement != nullptr) {
      if(effectiveProtocol <= 0) {
         effectiveProtocol = measurement->ControlProtocol;
      }
      if(measurement->NextStatisticsEvent != ~0ULL) {
         const unsigned long long now = getMicroTime();
         // 1. Write the final vector statistics while flows are still in FlowSet:
         measurement->writeVectorStatistics(now, GlobalStats, RelGlobalStats);
         // 2. Stop the timer, so no subsequent events are generated:
         measurement->NextStatisticsEvent = ~0ULL;
      }
   }
   unlock();

   LOG_INFO
   stdlog << format("Stopped measurement $%llx on %s control socket %d\n",
                    measurementID, getProtocolName(effectiveProtocol), controlSocket);
   LOG_END
}


// ###### Add measurement ###################################################
bool FlowManager::addMeasurement(const int    controlSocket,
                                 Measurement* measurement)
{
   bool success = false;

   lock();
   if(!findMeasurement(controlSocket, measurement->MeasurementID)) {
      MeasurementSet.insert(std::pair<std::pair<int, uint64_t>, Measurement*>(
         std::pair<int, uint64_t>(controlSocket, measurement->MeasurementID),
         measurement));
      success = true;
   }
   unlock();

   return success;
}


// ###### Find measurement ##################################################
Measurement* FlowManager::findMeasurement(const int      controlSocket,
                                          const uint64_t measurementID)
{
   std::map<std::pair<int, uint64_t>, Measurement*>::iterator found = MeasurementSet.find(
      std::pair<int, uint64_t>(controlSocket, measurementID));
   if(found != MeasurementSet.end()) {
      return found->second;
   }
   return nullptr;
}


// ###### Remove measurement ################################################
void FlowManager::removeMeasurement(const int    controlSocket,
                                    Measurement* measurement)
{
   lock();
   MeasurementSet.erase(std::pair<int, uint64_t>(controlSocket, measurement->MeasurementID));
   unlock();
}


// ###### Remove all measurements belonging to control socket ###############
void FlowManager::removeAllMeasurements(const int controlSocket)
{
   lock();

   const unsigned long long now = getMicroTime();

   // 1. Flush final vector statistics and stop timers before removing flows:
   for(std::map<std::pair<int, uint64_t>, Measurement*>::iterator measurementIterator = MeasurementSet.begin();
       measurementIterator != MeasurementSet.end(); measurementIterator++) {
      Measurement* measurement = measurementIterator->second;
      if(measurement->ControlSocketDescriptor == controlSocket) {
         if(measurement->NextStatisticsEvent != ~0ULL) {
            measurement->writeVectorStatistics(now, GlobalStats, RelGlobalStats);
            measurement->NextStatisticsEvent = ~0ULL;
         }
      }
   }

   // 2. Deactivate all matching flows asynchronously first so shared multi-stream
   //    sockets call ext_shutdown() before any thread blocks in waitForFinish():
   for(std::vector<Flow*>::iterator it = FlowSet.begin(); it != FlowSet.end(); ++it) {
      Flow* flow = *it;
      if( (flow->getControlSocketDescriptor() == controlSocket) ||
          (findMeasurement(controlSocket, flow->getMeasurementID()) != nullptr) ) {
         flow->deactivate(true);
      }
   }

   // 3. Remove and delete all flows belonging to this control socket or its measurements:
   std::vector<Flow*>::iterator flowIterator = FlowSet.begin();
   while(flowIterator != FlowSet.end()) {
      Flow* flow = *flowIterator;
      if( (flow->getControlSocketDescriptor() == controlSocket) ||
          (findMeasurement(controlSocket, flow->getMeasurementID()) != nullptr) ) {
         delete flow;
         flowIterator = FlowSet.begin();
         continue;
      }
      flowIterator++;
   }

   // 3. Remove and delete the measurements:
   std::map<std::pair<int, uint64_t>, Measurement*>::iterator measurementIterator = MeasurementSet.begin();
   while(measurementIterator != MeasurementSet.end()) {
      Measurement* measurement = measurementIterator->second;
      if(measurement->ControlSocketDescriptor == controlSocket) {
         measurementIterator = MeasurementSet.erase(measurementIterator);
         delete measurement;
      }
      else {
         measurementIterator++;
      }
   }

   wakeup();
   unlock();
}


// ###### Print measurements ################################################
void FlowManager::printMeasurements(std::ostream& os)
{
   os << "Measurements:\n";
   for(std::map<std::pair<int, uint64_t>, Measurement*>::iterator iterator = MeasurementSet.begin();
       iterator != MeasurementSet.end(); iterator++) {
      char str[64];
      snprintf((char*)&str, sizeof(str), "%llx -> ptr=%p",
               (unsigned long long)iterator->first.second, (void*)iterator->second);
      os << "   - " << str << "\n";
   }
}


// ###### Add socket to flow manager ########################################
void FlowManager::addUnidentifiedSocket(const int             protocol,
                                        const int             socketDescriptor,
                                        const sockaddr_union* remoteAddress)
{
   if(!isRunning()) {
      start();
   }

   UnidentifiedSocket* us = new UnidentifiedSocket;
   us->SocketDescriptor     = socketDescriptor;
   us->Protocol             = protocol;
   us->PollFDEntry          = nullptr;
   us->ToBeRemoved          = false;
   us->ToBeClosed           = false;
   us->RemoteAddressIsValid = false;
   memset(&us->RemoteAddress, 0, sizeof(us->RemoteAddress));
   if((remoteAddress != nullptr) &&
      ((remoteAddress->sa.sa_family == AF_INET) || (remoteAddress->sa.sa_family == AF_INET6))) {
      us->RemoteAddress        = *remoteAddress;
      us->RemoteAddressIsValid = true;
   }

   lock();
   Reader.registerSocket(protocol, socketDescriptor, true, 65535, remoteAddress);
   if((!us->RemoteAddressIsValid) && (protocol != IPPROTO_UDP)) {
      us->RemoteAddressIsValid = Reader.getRemoteAddress(socketDescriptor, us->RemoteAddress);
   }
   UnidentifiedSockets.insert(std::pair<int, UnidentifiedSocket*>(socketDescriptor, us));
   wakeup();
   unlock();
}


// ###### Remove socket #####################################################
void FlowManager::removeUnidentifiedSocket(const int  socketDescriptor,
                                           const bool closeSocket)
{
   lock();
   std::map<int, UnidentifiedSocket*>::iterator found =
      UnidentifiedSockets.find(socketDescriptor);
   if(found != UnidentifiedSockets.end()) {
      UnidentifiedSocket* us = found->second;
      // Mark socket for removal idempotently (multiple IDENTIFY_FLOW streams
      // may arrive before run() purges UnidentifiedSockets). Once handed off
      // to a Flow (closeSocket == false), never mark ToBeClosed = true.
      if(!us->ToBeRemoved) {
         us->ToBeRemoved = true;
         us->ToBeClosed  = closeSocket;
      }
      else if(!closeSocket) {
         us->ToBeClosed = false;
      }
   }
   wakeup();
   unlock();
}


// ###### Map socket to flow ################################################
Flow* FlowManager::identifySocket(const uint64_t         measurementID,
                                  const uint32_t         flowID,
                                  const uint16_t         streamID,
                                  const int              socketDescriptor,
                                  const sockaddr_union*  from,
                                  bool&                  isAlreadyInitialised)
{
   lock();
   Flow* flow = findFlow(measurementID, flowID, streamID);
   if(flow != nullptr) {
      isAlreadyInitialised = (flow->getSocketDescriptor() >= 0);
      if(!isAlreadyInitialised) {
         flow->lock();
         flow->setSocketDescriptor(socketDescriptor, false,
                                   (flow->getTrafficSpec().Protocol != IPPROTO_UDP));
         const int protocol = flow->getTrafficSpec().Protocol;
         if((from != nullptr) && (from->sa.sa_family != AF_UNSPEC)) {
            flow->RemoteAddress        = *from;
            flow->RemoteAddressIsValid = true;
         }
         else if(protocol != IPPROTO_UDP) {
            flow->RemoteAddressIsValid = Reader.getRemoteAddress(socketDescriptor, flow->RemoteAddress);
         }
         else {
            memset(&flow->RemoteAddress, 0, sizeof(flow->RemoteAddress));
            flow->RemoteAddressIsValid = false;
         }
         flow->unlock();
         if(protocol != IPPROTO_UDP) {
            // Socket is now managed in a Flow!
            removeUnidentifiedSocket(socketDescriptor, false);
         }
      } else {
         // Already initialised -> nothing to do here!
      }
   }
   unlock();

   return flow;
}


// ###### Get next statistics or display events #############################
unsigned long long FlowManager::getNextEvent()
{
   lock();
   unsigned long long nextEvent = DisplayEnabled ? NextDisplayEvent : ~0ULL;

   for(std::map<std::pair<int, uint64_t>, Measurement*>::iterator iterator = MeasurementSet.begin();
       iterator != MeasurementSet.end(); iterator++) {
       const Measurement* measurement = iterator->second;
       nextEvent = std::min(nextEvent, measurement->NextStatisticsEvent);
   }
   unlock();

   return nextEvent;
}


// ###### Handle statistics and display events ##############################
void FlowManager::handleEvents(const unsigned long long now)
{
   lock();

   // ====== Handle statistics events =======================================
   for(std::map<std::pair<int, uint64_t>, Measurement*>::iterator iterator = MeasurementSet.begin();
       iterator != MeasurementSet.end(); iterator++) {
       Measurement* measurement = iterator->second;
       if(measurement->NextStatisticsEvent <= now) {
          measurement->writeVectorStatistics(now, GlobalStats, RelGlobalStats);
       }
   }

   // ====== Display status =================================================
   if(NextDisplayEvent <= now) {
      // ====== Timer management ============================================
      NextDisplayEvent += DisplayInterval;
      if(NextDisplayEvent <= now) {   // Initialization!
         NextDisplayEvent = now + DisplayInterval;
      }
      if(FirstDisplayEvent == 0) {
         FirstDisplayEvent = now;
         LastDisplayEvent  = now;
      }

      // ====== Print bandwidth/CPU information line ========================
      if(DisplayEnabled) {
         static const unsigned int cpuDisplayLimit = 4;
         static const char* colorOff         = "\x1b[0m";
         static const char* colorDuration    = "\x1b[34m";
         static const char* colorFlows       = "\x1b[32m";
         static const char* colorTransmitted = "\x1b[33m";
         static const char* colorReceived    = "\x1b[36m";
         static const char* colorCPU         = "\x1b[0m\x1b[31m";
         static const char* colorCPUHighLoad = "\x1b[31;47;21m";
         const double       duration         = (now - LastDisplayEvent) / 1000000.0;
         const unsigned int totalDuration    = (unsigned int)((now - FirstDisplayEvent) / 1000000ULL);

         char cpuUtilization[160];
         cpuUtilization[0] = 0x00;
         CPUDisplayStats.update();
         if(CPUDisplayStats.getNumberOfCPUs() <= cpuDisplayLimit) {
            for(unsigned int i = 1; i <= CPUDisplayStats.getNumberOfCPUs(); i++) {
               const unsigned int load = (unsigned int)rint(10 * CPUDisplayStats.getCpuUtilization(i));
               char str[48];
               snprintf((char*)&str, sizeof(str), "%s%s%3u.%u%%%s",
                        (i > 1) ? "/" : "",
                        (load < 900) ? colorCPU : colorCPUHighLoad,
                        load / 10, load % 10,
                        colorCPU);
               safestrcat((char*)&cpuUtilization, str, sizeof(cpuUtilization));
            }
         }
         const unsigned int load = (unsigned int)rint(10 * CPUDisplayStats.getCpuUtilization(0));
         char str[48];
         snprintf((char*)&str, sizeof(str), "%s%s%3u.%u%%%s%s",
                  (CPUDisplayStats.getNumberOfCPUs() > cpuDisplayLimit) ? "" : " [",
                  (load < 900) ? colorCPU : colorCPUHighLoad,
                  load / 10, load % 10,
                  colorCPU,
                  (CPUDisplayStats.getNumberOfCPUs() > cpuDisplayLimit) ? " total" : "]");
         safestrcat((char*)&cpuUtilization, str, sizeof(cpuUtilization));

         fprintf(stdout,
                 "\r<-- %s%u:%02u:%02u   "
                 "%sFlows: %u Measurements: %u   "
                 "%sTransmitted: %1.3f MiB at %6.1f Kbit/s   "
                 "%sReceived: %1.3f MiB at %6.1f Kbit/s   "
                 "%sCPU: %s "
                 "%s-->\x1b[0K",
                 colorDuration,
                 totalDuration / 3600,
                 (totalDuration / 60) % 60,
                 totalDuration % 60,
                 colorFlows,
                 (unsigned int)FlowSet.size(),
                 (unsigned int)MeasurementSet.size(),
                 colorTransmitted,
                 GlobalStats.TransmittedBytes / (1024.0 * 1024.0),
                 (duration > 0.0) ? (8 * RelGlobalStats.TransmittedBytes / (1000.0 * duration)) : 0.0,
                 colorReceived,
                 GlobalStats.ReceivedBytes / (1024.0 * 1024.0),
                 (duration > 0.0) ? (8 * RelGlobalStats.ReceivedBytes / (1000.0 * duration)) : 0.0,
                 colorCPU,
                 cpuUtilization,
                 colorOff);
         fflush(stdout);
      }

      LastDisplayEvent = now;
      RelGlobalStats.reset();
   }

   unlock();
}


// ###### Write scalars #####################################################
void FlowManager::writeScalarStatistics(const uint64_t           measurementID,
                                        const unsigned long long now,
                                        OutputFile&              scalarFile,
                                        const unsigned long long firstStatisticsEvent)
{
   std::string objectName =
      std::string("netPerfMeter.") +
         ((scalarFile.getName() == std::string()) ? "passive" : "active");

   lock();
   FlowBandwidthStats totalBandwidthStats;
   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
      iterator != FlowSet.end(); iterator++) {
      Flow* flow = *iterator;
      flow->lock();
      if(flow->MeasurementID == measurementID) {
         const double transmissionDuration = (flow->LastTransmission - flow->FirstTransmission) / 1000000.0;
         const double receptionDuration    = (flow->LastReception - flow->FirstReception) / 1000000.0;
         scalarFile.printf(
            "scalar \"%s.flow[%u]\" \"First Transmission\"      %llu\n"
            "scalar \"%s.flow[%u]\" \"Last Transmission\"       %llu\n"
            "scalar \"%s.flow[%u]\" \"First Reception\"         %llu\n"
            "scalar \"%s.flow[%u]\" \"Last Reception\"          %llu\n"
            "scalar \"%s.flow[%u]\" \"Transmitted Bytes\"       %llu\n"
            "scalar \"%s.flow[%u]\" \"Transmitted Packets\"     %llu\n"
            "scalar \"%s.flow[%u]\" \"Transmitted Frames\"      %llu\n"
            "scalar \"%s.flow[%u]\" \"Transmitted Bit Rate\"    %1.6f\n"
            "scalar \"%s.flow[%u]\" \"Transmitted Byte Rate\"   %1.6f\n"
            "scalar \"%s.flow[%u]\" \"Transmitted Packet Rate\" %1.6f\n"
            "scalar \"%s.flow[%u]\" \"Transmitted Frame Rate\"  %1.6f\n"
            "scalar \"%s.flow[%u]\" \"Received Bytes\"          %llu\n"
            "scalar \"%s.flow[%u]\" \"Received Packets\"        %llu\n"
            "scalar \"%s.flow[%u]\" \"Received Frames\"         %llu\n"
            "scalar \"%s.flow[%u]\" \"Received Bit Rate\"       %1.6f\n"
            "scalar \"%s.flow[%u]\" \"Received Byte Rate\"      %1.6f\n"
            "scalar \"%s.flow[%u]\" \"Received Packet Rate\"    %1.6f\n"
            "scalar \"%s.flow[%u]\" \"Received Frame Rate\"     %1.6f\n"
            ,
            objectName.c_str(), flow->FlowID, flow->FirstTransmission,
            objectName.c_str(), flow->FlowID, flow->LastTransmission,
            objectName.c_str(), flow->FlowID, flow->FirstReception,
            objectName.c_str(), flow->FlowID, flow->LastReception,

            objectName.c_str(), flow->FlowID, flow->CurrentBandwidthStats.TransmittedBytes,
            objectName.c_str(), flow->FlowID, flow->CurrentBandwidthStats.TransmittedPackets,
            objectName.c_str(), flow->FlowID, flow->CurrentBandwidthStats.TransmittedFrames,
            objectName.c_str(), flow->FlowID, (transmissionDuration > 0.0) ? 8ULL * flow->CurrentBandwidthStats.TransmittedBytes / transmissionDuration : 0.0,
            objectName.c_str(), flow->FlowID, (transmissionDuration > 0.0) ? flow->CurrentBandwidthStats.TransmittedBytes   / transmissionDuration : 0.0,
            objectName.c_str(), flow->FlowID, (transmissionDuration > 0.0) ? flow->CurrentBandwidthStats.TransmittedPackets / transmissionDuration : 0.0,
            objectName.c_str(), flow->FlowID, (transmissionDuration > 0.0) ? flow->CurrentBandwidthStats.TransmittedFrames  / transmissionDuration : 0.0,

            objectName.c_str(), flow->FlowID, flow->CurrentBandwidthStats.ReceivedBytes,
            objectName.c_str(), flow->FlowID, flow->CurrentBandwidthStats.ReceivedPackets,
            objectName.c_str(), flow->FlowID, flow->CurrentBandwidthStats.ReceivedFrames,
            objectName.c_str(), flow->FlowID, (receptionDuration > 0.0) ? 8ULL * flow->CurrentBandwidthStats.ReceivedBytes / receptionDuration : 0.0,
            objectName.c_str(), flow->FlowID, (receptionDuration > 0.0) ? flow->CurrentBandwidthStats.ReceivedBytes   / receptionDuration : 0.0,
            objectName.c_str(), flow->FlowID, (receptionDuration > 0.0) ? flow->CurrentBandwidthStats.ReceivedPackets / receptionDuration : 0.0,
            objectName.c_str(), flow->FlowID, (receptionDuration > 0.0) ? flow->CurrentBandwidthStats.ReceivedFrames  / receptionDuration : 0.0
            );
         totalBandwidthStats = totalBandwidthStats + flow->CurrentBandwidthStats;
      }
      flow->unlock();
   }

   // ====== Write total statistics =========================================
   const double totalDuration = (now - firstStatisticsEvent) / 1000000.0;
   scalarFile.printf(
      "scalar \"%s.total\" \"First Statistics Event\"  %llu\n"
      "scalar \"%s.total\" \"Last Statistics Event\"   %llu\n"
      "scalar \"%s.total\" \"Transmitted Bytes\"       %llu\n"
      "scalar \"%s.total\" \"Transmitted Packets\"     %llu\n"
      "scalar \"%s.total\" \"Transmitted Frames\"      %llu\n"
      "scalar \"%s.total\" \"Transmitted Byte Rate\"   %1.6f\n"
      "scalar \"%s.total\" \"Transmitted Packet Rate\" %1.6f\n"
      "scalar \"%s.total\" \"Transmitted Frame Rate\"  %1.6f\n"
      "scalar \"%s.total\" \"Received Bytes\"          %llu\n"
      "scalar \"%s.total\" \"Received Packets\"        %llu\n"
      "scalar \"%s.total\" \"Received Frames\"         %llu\n"
      "scalar \"%s.total\" \"Received Byte Rate\"      %1.6f\n"
      "scalar \"%s.total\" \"Received Packet Rate\"    %1.6f\n"
      "scalar \"%s.total\" \"Received Frame Rate\"     %1.6f\n"
      "scalar \"%s.total\" \"Lost Bytes\"              %llu\n"
      "scalar \"%s.total\" \"Lost Packets\"            %llu\n"
      "scalar \"%s.total\" \"Lost Frames\"             %llu\n"
      "scalar \"%s.total\" \"Lost Byte Rate\"          %1.6f\n"
      "scalar \"%s.total\" \"Lost Packet Rate\"        %1.6f\n"
      "scalar \"%s.total\" \"Lost Frame Rate\"         %1.6f\n"
      ,
      objectName.c_str(), firstStatisticsEvent,
      objectName.c_str(), now,

      objectName.c_str(), totalBandwidthStats.TransmittedBytes,
      objectName.c_str(), totalBandwidthStats.TransmittedPackets,
      objectName.c_str(), totalBandwidthStats.TransmittedFrames,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.TransmittedBytes   / totalDuration : 0.0,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.TransmittedPackets / totalDuration : 0.0,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.TransmittedFrames  / totalDuration : 0.0,

      objectName.c_str(), totalBandwidthStats.ReceivedBytes,
      objectName.c_str(), totalBandwidthStats.ReceivedPackets,
      objectName.c_str(), totalBandwidthStats.ReceivedFrames,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.ReceivedBytes   / totalDuration : 0.0,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.ReceivedPackets / totalDuration : 0.0,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.ReceivedFrames  / totalDuration : 0.0,

      objectName.c_str(), totalBandwidthStats.LostBytes,
      objectName.c_str(), totalBandwidthStats.LostPackets,
      objectName.c_str(), totalBandwidthStats.LostFrames,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.LostBytes   / totalDuration : 0.0,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.LostPackets / totalDuration : 0.0,
      objectName.c_str(), (totalDuration > 0.0) ? totalBandwidthStats.LostFrames  / totalDuration : 0.0
      );
   unlock();

   // ====== Write CPU statistics ===========================================
   for(unsigned int i = 1; i <= CPULoadStats.getNumberOfCPUs(); i++) {
      for(unsigned int j = 0; j < CPULoadStats.getCpuStates(); j++) {
         scalarFile.printf("scalar \"%s.CPU[%u]\" \"%s\" %1.3f\n",
                           objectName.c_str(), i,
                           CPULoadStats.getCpuStateName(j),
                           CPULoadStats.getCpuStatePercentage(i, j));
      }
   }
   for(unsigned int j = 0; j < CPULoadStats.getCpuStates(); j++) {
      scalarFile.printf("scalar \"%s.totalCPU\" \"%s\" %1.3f\n",
                        objectName.c_str(),
                        CPULoadStats.getCpuStateName(j),
                        CPULoadStats.getCpuStatePercentage(0, j));
   }
}


// ###### Write vectors #####################################################
void FlowManager::writeVectorStatistics(const uint64_t           measurementID,
                                        const unsigned long long now,
                                        OutputFile&              vectorFile,
                                        FlowBandwidthStats&      globalStats,
                                        FlowBandwidthStats&      relGlobalStats,
                                        const unsigned long long firstStatisticsEvent,
                                        const unsigned long long lastStatisticsEvent)
{
   // ====== Write vector statistics header =================================
   if(vectorFile.getLine() == 0) {
      vectorFile.printf("AbsTime\tRelTime\tInterval\t"
                        "FlowID\tDescription\tJitter\t"
                        "Action\t"
                           "AbsBytes\tAbsPackets\tAbsFrames\t"
                           "RelBytes\tRelPackets\tRelFrames\n");
   }

   lock();

   // ====== Write flow statistics ==========================================
   FlowBandwidthStats lastTotalStats;
   FlowBandwidthStats currentTotalStats;
   unsigned int       matchingFlows = 0;
   const double       duration      =
      (now - lastStatisticsEvent) / 1000000.0;

   for(std::vector<Flow*>::iterator iterator = FlowSet.begin();
       iterator != FlowSet.end(); iterator++) {
       Flow* flow = *iterator;
       if(flow->MeasurementID == measurementID) {
          matchingFlows++;
          flow->lock();

          const FlowBandwidthStats relStats = flow->CurrentBandwidthStats - flow->LastBandwidthStats;
          lastTotalStats     = lastTotalStats + flow->LastBandwidthStats;
          currentTotalStats  = currentTotalStats + flow->CurrentBandwidthStats;
          CurrentGlobalStats = CurrentGlobalStats + relStats;

          const unsigned long long line = vectorFile.getLine();
          vectorFile.printf(
            "%06llu\t%llu\t%1.6f\t%1.6f\t%u\t\"%s\"\t%1.3f\t"
               "\"Sent\"\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\n"
            "%06llu\t%llu\t%1.6f\t%1.6f\t%u\t\"%s\"\t%1.3f\t"
               "\"Received\"\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\n"
            "%06llu\t%llu\t%1.6f\t%1.6f\t%u\t\"%s\"\t%1.3f\t"
               "\"Lost\"\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\n",

            line + 1, now, (double)(now - firstStatisticsEvent) / 1000000.0, duration,
               flow->FlowID, flow->TrafficSpec.Description.c_str(), flow->Jitter,
               flow->CurrentBandwidthStats.TransmittedBytes, flow->CurrentBandwidthStats.TransmittedPackets, flow->CurrentBandwidthStats.TransmittedFrames,
               relStats.TransmittedBytes, relStats.TransmittedPackets, relStats.TransmittedFrames,

            line + 2, now, (double)(now - firstStatisticsEvent) / 1000000.0, duration,
               flow->FlowID, flow->TrafficSpec.Description.c_str(), flow->Jitter,
               flow->CurrentBandwidthStats.ReceivedBytes, flow->CurrentBandwidthStats.ReceivedPackets, flow->CurrentBandwidthStats.ReceivedFrames,
               relStats.ReceivedBytes, relStats.ReceivedPackets, relStats.ReceivedFrames,

            line + 3, now, (double)(now - firstStatisticsEvent) / 1000000.0, duration,
               flow->FlowID, flow->TrafficSpec.Description.c_str(), flow->Jitter,
               flow->CurrentBandwidthStats.LostBytes, flow->CurrentBandwidthStats.LostPackets, flow->CurrentBandwidthStats.LostFrames,
               relStats.LostBytes, relStats.LostPackets, relStats.LostFrames);

          vectorFile.nextLine(); vectorFile.nextLine(); vectorFile.nextLine();

          flow->LastBandwidthStats = flow->CurrentBandwidthStats;
          flow->unlock();
       }
   }

   // ====== Write total statistics =========================================
   if(matchingFlows > 0) {
      const unsigned long long line = vectorFile.getLine();
      const FlowBandwidthStats relTotalStats = currentTotalStats - lastTotalStats;
      vectorFile.printf(
         "%06llu\t%llu\t%1.6f\t%1.6f\t-1\t\"Total\"\t0\t"
            "\"Sent\"\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\n"
         "%06llu\t%llu\t%1.6f\t%1.6f\t-1\t\"Total\"\t0\t"
            "\"Received\"\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\n"
         "%06llu\t%llu\t%1.6f\t%1.6f\t-1\t\"Total\"\t0\t"
            "\"Lost\"\t%llu\t%llu\t%llu\t%llu\t%llu\t%llu\n",

         line + 1, now, (double)(now - firstStatisticsEvent) / 1000000.0, duration,
            currentTotalStats.TransmittedBytes, currentTotalStats.TransmittedPackets, currentTotalStats.TransmittedFrames,
            relTotalStats.TransmittedBytes, relTotalStats.TransmittedPackets, relTotalStats.TransmittedFrames,

         line + 2, now, (double)(now - firstStatisticsEvent) / 1000000.0, duration,
            currentTotalStats.ReceivedBytes, currentTotalStats.ReceivedPackets, currentTotalStats.ReceivedFrames,
            relTotalStats.ReceivedBytes, relTotalStats.ReceivedPackets, relTotalStats.ReceivedFrames,

         line + 3, now, (double)(now - firstStatisticsEvent) / 1000000.0, duration,
            currentTotalStats.LostBytes, currentTotalStats.LostPackets, currentTotalStats.LostFrames,
            relTotalStats.LostBytes, relTotalStats.LostPackets, relTotalStats.LostFrames);

      vectorFile.nextLine(); vectorFile.nextLine(); vectorFile.nextLine();

      // ====== Return global values (all measurements) for displaying =========
      globalStats     = CurrentGlobalStats;
      relGlobalStats  = CurrentGlobalStats - LastGlobalStats;

      LastGlobalStats = CurrentGlobalStats;
   }

   unlock();
}


// ###### Reception thread function #########################################
void FlowManager::run()
{
   signal(SIGPIPE, SIG_IGN);

   do {
      // ====== Collect PollFDs for poll() ==================================
      lock();

      // ------ Purge any unidentified sockets already marked for removal ---
      {
         std::map<int, UnidentifiedSocket*>::iterator udIt = UnidentifiedSockets.begin();
         while(udIt != UnidentifiedSockets.end()) {
            UnidentifiedSocket* ud = udIt->second;
            if(ud->ToBeRemoved) {
               udIt = UnidentifiedSockets.erase(udIt);
               const bool deregisteredFromReader =
                  Reader.deregisterSocket(ud->SocketDescriptor);
               if(ud->ToBeClosed && deregisteredFromReader) {
                  if(ud->Protocol != IPPROTO_UDP) {
                     ext_shutdown(ud->SocketDescriptor, SHUT_RDWR);
                  }
                  ext_close(ud->SocketDescriptor);
               }
               delete ud;
               continue;
            }
            udIt++;
         }
      }

      // Allocate space for flows + unidentified sockets + 1 wakeup pipe
      pollfd       pollFDs[FlowSet.size() + UnidentifiedSockets.size() + 1];
      unsigned int n                   = 0;
      bool         hasBufferedMessages = false;

      // ------ Register Wakeup Pipe ----------------------------------------
      pollfd* wakeupPollFD = nullptr;
      if(WakeupPipe[0] >= 0) {
         pollFDs[n].fd      = WakeupPipe[0];
         pollFDs[n].events  = POLLIN;
         pollFDs[n].revents = 0;
         wakeupPollFD       = &pollFDs[n];
         n++;
      }

      // ------ Get socket descriptors for flows ----------------------------
      for(unsigned int i = 0; i < FlowSet.size(); i++) {
         FlowSet[i]->lock();
         FlowSet[i]->PollFDEntry = nullptr;
         if( (FlowSet[i]->InputStatus != Flow::Off) &&
             (FlowSet[i]->SocketDescriptor >= 0) ) {
            if(!((FlowSet[i]->getTrafficSpec().Protocol == IPPROTO_UDP) &&
                 (FlowSet[i]->isAcceptedIncomingFlow())) ) {
               // Direct linear scan for duplicates (zero heap allocations)
               bool alreadyAdded = false;
               for(unsigned int j = 0; j < n; j++) {
                  if(pollFDs[j].fd == FlowSet[i]->SocketDescriptor) {
                     alreadyAdded = true;
                     break;
                  }
               }
               if(!alreadyAdded) {
                  pollFDs[n].fd      = FlowSet[i]->SocketDescriptor;
                  pollFDs[n].events  = POLLIN;
                  pollFDs[n].revents = 0;
                  FlowSet[i]->PollFDEntry = &pollFDs[n];
                  if(Reader.hasReadyMessage(FlowSet[i]->SocketDescriptor)) {
                     hasBufferedMessages = true;
                  }
                  n++;
               }
            }
         }
         FlowSet[i]->unlock();
      }

      // ------ Get socket descriptors for yet unidentified associations ----
      for(std::map<int, UnidentifiedSocket*>::iterator iterator = UnidentifiedSockets.begin();
          iterator != UnidentifiedSockets.end(); iterator++) {
         UnidentifiedSocket* ud = iterator->second;
         ud->PollFDEntry = nullptr;
         // See note above about UDP: UDP is handled by mainLoop()!
         if(ud->Protocol != IPPROTO_UDP) {
            pollFDs[n].fd      = ud->SocketDescriptor;
            pollFDs[n].events  = POLLIN;
            pollFDs[n].revents = 0;
            ud->PollFDEntry    = &pollFDs[n];
            if(Reader.hasReadyMessage(ud->SocketDescriptor)) {
               hasBufferedMessages = true;
            }
            n++;
         }
      }
      const unsigned long long nextEvent = getNextEvent();
      unlock();


      // ====== Wait for events =============================================
      unsigned long long now = getMicroTime();
      int timeout = -1;
      if(hasBufferedMessages) {
         timeout = 0;
      }
      else if(nextEvent != ~0ULL) {
         timeout = pollTimeout(now, 2, nextEvent, nextEvent);
      }

#if defined(DEBUG_POLL)
      std::cerr << "poll with timeout=" << timeout << " ms, n=" << n << "\n";
#endif
      const int result = ext_poll((pollfd*)&pollFDs, n, timeout);
#if defined(DEBUG_POLL)
      std::cerr << "poll result=" << result << "\n";
#endif


      // ====== Handle events ===============================================
      lock();

      now = getMicroTime();
      if((result > 0) || hasBufferedMessages) {
         // ------ Drain wakeup pipe ----------------------------------------
         if((result > 0) && wakeupPollFD && (wakeupPollFD->revents & (POLLIN|POLLERR))) {
            char buffer[64];
            while(read(WakeupPipe[0], buffer, sizeof(buffer)) > 0) {
               // Drained
            }
         }

         // ====== Handle read events of flows ==============================
         for(unsigned int i = 0; i < FlowSet.size(); i++) {
            FlowSet[i]->lock();
            const pollfd* entry = FlowSet[i]->PollFDEntry;
            if(entry) {
               const bool hasBuffered = Reader.hasReadyMessage(entry->fd);

               // ====== Handle data message ================================
               if((entry->revents & (POLLIN|POLLERR|POLLHUP|POLLNVAL)) || hasBuffered) {
                  const int  protocol     = FlowSet[i]->getTrafficSpec().Protocol;
                  const bool isActiveFlow = !FlowSet[i]->isAcceptedIncomingFlow();
                  const int  polledSD     = entry->fd;
#if defined(DEBUG_POLL)
                  std::cerr << "\tPOLLIN: flow " << FlowSet[i]->SocketDescriptor
                            << " protocol " << FlowSet[i]->getTrafficSpec().Protocol << "\n";
#endif
                  int soError = 0;
#if defined(__NetBSD__) && defined(HAVE_SCTP)
                  if(protocol == IPPROTO_SCTP) {
                     socklen_t soErrorLen = sizeof(soError);
                     if(ext_getsockopt(polledSD, SOL_SOCKET, SO_ERROR,
                                       &soError, &soErrorLen) < 0) {
                        soError = errno;
                     }
                  }
#endif
                  const bool socketBroken =
                     (!hasBuffered) &&
                     ((soError != 0) ||
                      (entry->revents & (POLLERR|POLLNVAL)) ||
                      ((entry->revents & POLLHUP) && !(entry->revents & POLLIN)));
                  // NOTE: FlowSet[i] may not be the actual Flow!
                  //       It may be another stream of the same SCTP/QUIC assoc!
                  bool dataOkay = !socketBroken;
                  if(dataOkay) {
                     unsigned int rxBurst    = 0;
                     bool         gotMessage = false;
                     do {
                        dataOkay = handleNetPerfMeterData(isActiveFlow, now, protocol, polledSD, &gotMessage);
                        rxBurst++;
                     } while(dataOkay &&
                             (FlowSet[i]->InputStatus != Flow::Off) &&
                             (rxBurst < 64) &&
                             (gotMessage || Reader.hasReadyMessage(polledSD)));
                  }

                  if(!dataOkay) {
                     // Close the broken connection and detach all flows sharing it!
                     const int brokenSD = FlowSet[i]->SocketDescriptor;
                     FlowSet[i]->unlock();
                     if(brokenSD >= 0) {
                        const std::string peerStr = Reader.formatSocketEndpoint(brokenSD);
                        LOG_WARNING
                        stdlog << format("Closing disconnected %s socket %d from %s!",
                                         getProtocolName(protocol),
                                         brokenSD,
                                         peerStr.c_str()) << "\n";
                        LOG_END
                        bool deregisteredFromReader = false;
                        std::map<int, UnidentifiedSocket*>::iterator udFound =
                           UnidentifiedSockets.find(brokenSD);
                        if(udFound != UnidentifiedSockets.end()) {
                           UnidentifiedSocket* ud = udFound->second;
                           UnidentifiedSockets.erase(udFound);
                           if(Reader.deregisterSocket(brokenSD)) {
                              deregisteredFromReader = true;
                           }
                           delete ud;
                        }
                        for(unsigned int j = 0; j < FlowSet.size(); j++) {
                           FlowSet[j]->lock();
                           if(FlowSet[j]->SocketDescriptor == brokenSD) {
                              if(Reader.deregisterSocket(brokenSD)) {
                                 deregisteredFromReader = true;
                              }
                              FlowSet[j]->SocketDescriptor = -1;
                              FlowSet[j]->InputStatus      = Flow::Off;
                              FlowSet[j]->OutputStatus     = Flow::Off;
                              FlowSet[j]->PollFDEntry      = nullptr;
                              FlowSet[j]->stop();
                              if((!FlowSet[j]->isAcceptedIncomingFlow()) &&
                                 (FlowSet[j]->getTrafficSpec().ErrorOnAbort)) {
                                 sendBreak(true);
                              }
                           }
                           FlowSet[j]->unlock();
                        }
                        assure(deregisteredFromReader);
                        if(deregisteredFromReader) {
                           if(protocol != IPPROTO_UDP) {
                              ext_shutdown(brokenSD, SHUT_RDWR);
                           }
                           ext_close(brokenSD);
                        }
                     }
                     continue;
                  }
               }
            }
            FlowSet[i]->unlock();
         }

         // ====== Handle read events of yet unidentified sockets ===========
         // Iterate in while loop, for removals and necessary iterator updates!
         std::map<int, UnidentifiedSocket*>::iterator iterator = UnidentifiedSockets.begin();
         while(iterator != UnidentifiedSockets.end()) {
            UnidentifiedSocket* ud = iterator->second;
            // See note above about UDP: UDP is handled by mainLoop()!
            if(ud->Protocol != IPPROTO_UDP) {
               const pollfd* entry = ud->PollFDEntry;
               if(entry) {
                  const bool hasBuffered = Reader.hasReadyMessage(ud->SocketDescriptor);

                  // ====== Handle data message =============================
                  if( (ud->ToBeRemoved == false) &&
                      ((entry->revents & (POLLIN|POLLERR|POLLHUP|POLLNVAL)) || hasBuffered) ) {
#if defined(DEBUG_POLL)
                     std::cerr << "\tPOLLIN: unidentified " << ud->SocketDescriptor
                                 << " protocol " << ud->Protocol << "\n";
#endif
                     int soError = 0;
#if defined(__NetBSD__) && defined(HAVE_SCTP)
                     if(ud->Protocol == IPPROTO_SCTP) {
                        socklen_t soErrorLen = sizeof(soError);
                        if(ext_getsockopt(ud->SocketDescriptor, SOL_SOCKET, SO_ERROR,
                                          &soError, &soErrorLen) < 0) {
                           soError = errno;
                        }
                     }
#endif
                     const bool socketBroken =
                        (!hasBuffered) &&
                        ((soError != 0) ||
                         (entry->revents & (POLLERR|POLLNVAL)) ||
                         ((entry->revents & POLLHUP) && !(entry->revents & POLLIN)));
                     bool dataOkay = !socketBroken;
                     if(dataOkay) {
                        do {
                           dataOkay = handleNetPerfMeterData(false, now, ud->Protocol, ud->SocketDescriptor);
                        } while(dataOkay &&
                                !ud->ToBeRemoved &&
                                Reader.hasReadyMessage(ud->SocketDescriptor));
                     }

                     if(!dataOkay) {
                        // Incoming connection has already been closed -> remove it!
                        const std::string peerStr =
                           Reader.formatSocketEndpoint(
                              ud->SocketDescriptor,
                              ud->RemoteAddressIsValid ? &ud->RemoteAddress.sa : nullptr);
                        LOG_WARNING
                        stdlog << format("Shutdown of still unidentified incoming connection on %s socket %d from %s!",
                                         getProtocolName(ud->Protocol),
                                         ud->SocketDescriptor,
                                         peerStr.c_str()) << "\n";
                        LOG_END
                        ud->ToBeRemoved = true;   // Mark for removal
                        ud->ToBeClosed  = true;
                     }
                  }

                  // ====== Check removal from UnidentifiedSockets ==========
                  if(ud->ToBeRemoved == true) {
                     // Remove the socket marked by removeUnidentifiedSocket(),
                     // or by ud->ToBeRemoved = true above:
                     // However, since we are in an iteration loop, we
                     // must ensure that the iterator remains valid!
                     iterator = UnidentifiedSockets.erase(iterator);
                     const bool deregisteredFromReader =
                        Reader.deregisterSocket(ud->SocketDescriptor);
                     if(ud->ToBeClosed && deregisteredFromReader) {
                        if(ud->Protocol != IPPROTO_UDP) {
                           ext_shutdown(ud->SocketDescriptor, SHUT_RDWR);
                        }
                        ext_close(ud->SocketDescriptor);
                     }
                     delete ud;
                     continue;   // Next iteration, the iterator is already correct!
                  }
               }
            }
            iterator++;
         }
      }

      // ====== Handle statistics timer =====================================
      if(getNextEvent() <= now) {
         handleEvents(now);
      }

      unlock();
   } while(!isStopping());
}


// ###### Configure send and receive buffer sizes ###########################
bool setBufferSizes(int sd, const int protocol, const int sndBufSize, const int rcvBufSize)
{
   const char* protoName = getProtocolName(protocol);

   if(sndBufSize > 0) {
      if(ext_setsockopt(sd, SOL_SOCKET, SO_SNDBUF, &sndBufSize, sizeof(sndBufSize)) < 0) {
         LOG_ERROR
         stdlog << format("Unable to configure send buffer size %d (SO_SNDBUF option) on %s socket %d: %s!",
                          sndBufSize, protoName, sd, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      int       newBufferSize       = 0;
      socklen_t newBufferSizeLength = sizeof(newBufferSize);
      if(ext_getsockopt(sd, SOL_SOCKET, SO_SNDBUF, &newBufferSize, &newBufferSizeLength) < 0) {
         LOG_ERROR
         stdlog << format("Unable to obtain send buffer size (SO_SNDBUF option) on %s socket %d: %s!",
                          protoName, sd, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      if(newBufferSize < sndBufSize) {
         LOG_ERROR
         stdlog << format("Actual send buffer size %d < configured send buffer size %d on %s socket %d!",
                          newBufferSize, sndBufSize, protoName, sd) << "\n";
         LOG_END
         return false;
      }
   }

   if(rcvBufSize > 0) {
      if(ext_setsockopt(sd, SOL_SOCKET, SO_RCVBUF, &rcvBufSize, sizeof(rcvBufSize)) < 0) {
         LOG_ERROR
         stdlog << format("Unable to configure receive buffer size %d (SO_RCVBUF option) on %s socket %d: %s!",
                          rcvBufSize, protoName, sd, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      int       newBufferSize       = 0;
      socklen_t newBufferSizeLength = sizeof(newBufferSize);
      if(ext_getsockopt(sd, SOL_SOCKET, SO_RCVBUF, &newBufferSize, &newBufferSizeLength) < 0) {
         LOG_ERROR
         stdlog << format("Unable to obtain receive buffer size (SO_RCVBUF option) on %s socket %d: %s!",
                          protoName, sd, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      if(newBufferSize < rcvBufSize) {
         LOG_ERROR
         stdlog << format("Actual receive buffer size %d < configured receive buffer size %d on %s socket %d!",
                          newBufferSize, rcvBufSize, protoName, sd) << "\n";
         LOG_END
         return false;
      }
   }

   return true;
}


// ###### Create server socket of appropriate family and bind it ############
int createAndBindSocket(const int             family,
                        const int             type,
                        const int             protocol,
                        const uint16_t        localPort,
                        const unsigned int    localAddresses,
                        const sockaddr_union* localAddressArray,
                        const bool            listenMode,
                        const bool            bindV6Only)
{
   int sd = createSocket(family, type, protocol,
                         localAddresses, localAddressArray);
   if(sd >= 0) {
      int reuse = 1;
      if(ext_setsockopt(sd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
         LOG_WARNING
         stdlog << format("Unable to configure socket reuse (SO_REUSEADDR option) on %s socket %d: %s!",
                          getProtocolName(protocol), sd, strerror(errno)) << "\n";
         LOG_END
      }

      const int success = bindSocket(sd, family, type, protocol,
                                     localPort, localAddresses, localAddressArray,
                                     listenMode, bindV6Only);
      if(success < 0) {
         ext_close(sd);
         return success;
      }
   }
   return sd;
}
