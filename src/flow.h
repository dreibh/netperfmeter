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
 *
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

#ifndef FLOW_H
#define FLOW_H

#include "cpustatus.h"
#include "defragmenter.h"
#include "flowbandwidthstats.h"
#include "flowmanager.h"
#include "flowtrafficspec.h"
#include "measurement.h"
#include "messagereader.h"
#include "outputfile.h"
#include "thread.h"
#include "tools.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>


class Flow : public Thread
{
   public:
   friend class FlowManager;
   enum FlowStatus {
      WaitingForStartup = 1,
      On                = 2,
      Off               = 3
   };

   // ====== Methods ========================================================
   public:
   Flow(const uint64_t         measurementID,
        const uint32_t         flowID,
        const uint16_t         streamID,
        const FlowTrafficSpec& trafficSpec,
        const int              controlSocket = -1);
   virtual ~Flow();


   inline uint64_t getMeasurementID() const {
      return MeasurementID;
   }
   inline uint32_t getFlowID() const {
      return FlowID;
   }
   inline uint16_t getStreamID() const {
      return StreamID;
   }
   inline int getSocketDescriptor() const {
      return SocketDescriptor;
   }
   void setSocketDescriptor(const int  socketDescriptor,
                            const bool originalSocketDescriptor = true,
                            const bool deleteWhenFinished       = true);

   inline Defragmenter* getDefragmenter() {
      return &MyDefragmenter;
   }
   inline int getControlSocketDescriptor() const {
      return ControlSocketDescriptor;
   }
   inline const FlowTrafficSpec& getTrafficSpec() const {
      return TrafficSpec;
   }
   inline FlowStatus getOutputStatus() const {
      return OutputStatus;
   }
   inline FlowStatus getInputStatus() const {
      return InputStatus;
   }
   inline bool isAcceptedIncomingFlow() const {
      return ControlSocketDescriptor != -1;
   }

   inline void endOfInput() {
      InputStatus = Off;
   }

   inline const FlowBandwidthStats& getCurrentBandwidthStats() const {
      return CurrentBandwidthStats;
   }
   inline FlowBandwidthStats& getCurrentBandwidthStats() {
      return CurrentBandwidthStats;
   }
   inline uint64_t getFirstTransmission() const {
      return FirstTransmission;
   }
   inline uint64_t getLastTransmission() const {
      return LastTransmission;
   }
   inline uint64_t getFirstReception() const {
      return FirstReception;
   }
   inline uint64_t getLastReception() const {
      return LastReception;
   }

   inline uint32_t nextOutboundFrameID() {
      return ++LastOutboundFrameID;
   }
   inline uint64_t nextOutboundSeqNumber() {
      return ++LastOutboundSeqNumber;
   }

   inline bool isRemoteAddressValid() const {
      return RemoteAddressIsValid;
   }
   inline const sockaddr* getRemoteAddress() const {
      return &RemoteAddress.sa;
   }

   inline OutputFile& getVectorFile() {
      return VectorFile;
   }
   inline const OutputFile& getVectorFile() const {
      return VectorFile;
   }
   inline double getJitter() const {
      return Jitter;
   }
   inline void setJitter(const double jitter) {
      Jitter = jitter;
   }
   inline double getDelay() const {
      return Delay;
   }
   inline void setDelay(const double transitTime) {
      Delay = transitTime;
   }

   inline Measurement* getMeasurement() const {
      return MyMeasurement;
   }
   bool setMeasurement(Measurement* measurement);

   inline static std::string getNodeOutputName(const std::string& pattern,
                                               const char*        type,
                                               const std::string  extension = "") {
      std::string prefix;
      std::string suffix;
      dissectName(pattern, prefix, suffix);
      return std::format("{}-{}{}{}", prefix, type, extension, suffix);
   }

   void initializeVectorFile(const char* name, const FileFormat format);
   void updateTransmissionStatistics(const MonotonicMicroTime nowMonotonic,
                                     const uint64_t           addedFrames,
                                     const uint64_t           addedPackets,
                                     const uint64_t           addedBytes);

   void updateReceptionStatistics(const MonotonicMicroTime nowMonotonic,
                                  const SystemMicroTime    nowSystem,
                                  const uint64_t           addedFrames,
                                  const uint64_t           addedBytes,
                                  const uint64_t           lostFrames,
                                  const uint64_t           lostPackets,
                                  const uint64_t           lostBytes,
                                  const uint64_t           seqNumber,
                                  const double             delay,
                                  const double             delayDiff,
                                  const double             jitter);

   void print(std::ostream& os, const bool printStatistics = false);
   void resetStatistics();

   bool configureSocket(const int             socketDescriptor,
                        const sockaddr_union* remoteAddress = nullptr);

   bool activate();
   void deactivate(const bool asyncStop = false);

   protected:
   virtual void run() override;


   // ====== Private Methods ================================================
   private:
   uint64_t scheduleNextTransmissionEvent();
   uint64_t scheduleNextStatusChangeEvent(const uint64_t now);
   void handleStatusChangeEvent(const uint64_t now);


   // ====== Flow Identification ============================================
   uint64_t           MeasurementID;
   uint32_t           FlowID;
   uint16_t           StreamID;

   // ====== Socket Management ==============================================
   int                SocketDescriptor;
   bool               OriginalSocketDescriptor;
   bool               DeleteWhenFinished;
   pollfd*            PollFDEntry;   // For internal usage by FlowManager

   int                ControlSocketDescriptor;
   sockaddr_union     RemoteAddress;
   bool               RemoteAddressIsValid;
   bool               HasFlowLabelLease;
   struct in6_addr    FlowLabelLeaseAddr;
   uint32_t           FlowLabelLeaseValue;


   // ====== Timing =========================================================
   uint64_t           TimeBase;     // when has flow been started?
   uint64_t           TimeOffset;   // time offset to TimeBase for next event
   uint64_t           FirstTransmission;
   uint64_t           FirstReception;
   uint64_t           LastTransmission;
   uint64_t           LastReception;

   // ====== Traffic Specification ==========================================
   FlowTrafficSpec    TrafficSpec;
   FlowStatus         InputStatus;
   FlowStatus         OutputStatus;
   uint32_t           LastOutboundFrameID;     // ID of last outbound frame
   uint64_t           LastOutboundSeqNumber;   // ID of last outbound packet
   uint64_t           NextTransmissionEvent;
   uint64_t           NextStatusChangeEvent;
   size_t             OnOffEventPointer;

   // ====== Statistics =====================================================
   Measurement*       MyMeasurement;
   OutputFile         VectorFile;
   FlowBandwidthStats CurrentBandwidthStats;
   FlowBandwidthStats LastBandwidthStats;
   double             Delay;    // Transit time of latest received packet
   double             Jitter;   // Current jitter value
   Defragmenter       MyDefragmenter;
};

bool setTrafficClass(int sd, int protocol, uint8_t trafficClass);
bool setFlowLabel(int                     sd,
                  int                     protocol,
                  const struct sockaddr*  peerAddress,
                  const FlowLabelSetting& flowLabel,
                  bool                    isAcceptedConnection,
                  bool&                   leaseAcquired,
                  struct in6_addr&        leaseAddr,
                  uint32_t&               leaseValue);
void releaseFlowLabel(int sd, const struct in6_addr& leaseAddr, const uint32_t leaseValue);
bool configureTCPKeepAlive(int                            sd,
                           int                            protocol,
                           const std::optional<uint32_t>& hbInterval,
                           const std::optional<uint32_t>& hbPathMaxRtx);
#if defined(HAVE_SCTP)
bool configureSCTPHeartbeats(int                            sd,
                             sctp_assoc_t                   assocID,
                             const sockaddr_union*          peerAddress,
                             const std::optional<uint32_t>& hbInterval,
                             const std::optional<uint32_t>& hbPathMaxRtx,
                             const std::optional<uint32_t>& hbAssocMaxRtx);
#endif

#endif // FLOW_H
