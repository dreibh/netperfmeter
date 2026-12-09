/*
 * ==========================================================================
 *         _   _      _   ____            __ __  __      _
 *        | \ | | ___| |_|  _ \ ___ _ __ / _|  \/  | ___| |_ ___ _ __
 *        |  \| |/ _ \ __| |_) / _ \ '__| |_| |\/| |/ _ \ __/ _ \ '__|
 *        | |\  |  __/ |_|  __/  __/ |  |  _| |  | |  __/ ||  __/ |
 *        |_| \_|\___|\__|_|   \___|_|  |_| |_|  |_|\___|\__\___|_|
 *
 *                  NetPerfMeter -- Network Performance Meter
 *                 Copyright (C) 2009-2027 by Thomas Dreibholz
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

#include "measurement.h"
#include "flow.h"

#include <exception>
#include <stdexcept>


// ###### Constructor #######################################################
Measurement::Measurement()
{
   MeasurementID           = 0;
   ControlSocketDescriptor = -1;
   ControlProtocol         = 0;
   FirstTransmission       = 0;
   LastTransmission        = 0;
   FirstReception          = 0;
   LastReception           = 0;

   StatisticsInterval      = 1000000ULL;
   FirstStatisticsEvent    = 0;
   LastStatisticsEvent     = 0;
   NextStatisticsEvent     = 0;
}


// ###### Destructor ########################################################
Measurement::~Measurement()
{
   try {
      finish(true);
   }
   catch(...) {
      // Destructors must remain noexcept
   }
}


// ###### Initialize measurement ############################################
void Measurement::initialize([[maybe_unused]] const uint64_t now,
                             const int                       controlSocketDescriptor,
                             const int                       controlProtocol,
                             const uint64_t                  measurementID,
                             const char*                     vectorNamePattern,
                             const FileFormat                vectorFileFormat,
                             const char*                     scalarNamePattern,
                             const FileFormat                scalarFileFormat)
{
   ControlSocketDescriptor = controlSocketDescriptor;
   ControlProtocol         = controlProtocol;
   MeasurementID           = measurementID;
   FirstStatisticsEvent    = 0;
   LastStatisticsEvent     = 0;
   NextStatisticsEvent     = 0;

   if(!FlowManager::getFlowManager()->addMeasurement(ControlSocketDescriptor, this)) {
      throw std::runtime_error("Unable to add measurement to FlowManager");
   }

   try {
      VectorNamePattern = (vectorNamePattern != nullptr) ?
                             std::string(vectorNamePattern) : std::string();
      if(vectorFileFormat != FileFormat::None) {
         if(!VectorNamePattern.empty()) {
            VectorFile.initialize(
               Flow::getNodeOutputName(VectorNamePattern, "active"),
               vectorFileFormat);
         }
         else {
            // Passive instance: buffer output in a temporary file for subsequent upload
            VectorFile.initialize(std::filesystem::path{}, vectorFileFormat);
         }
      }
      else {
         VectorFile.initialize(std::filesystem::path{}, FileFormat::None);
      }

      ScalarNamePattern = (scalarNamePattern != nullptr) ?
                             std::string(scalarNamePattern) : std::string();
      if(scalarFileFormat != FileFormat::None) {
         if(!ScalarNamePattern.empty()) {
            ScalarFile.initialize(
               Flow::getNodeOutputName(ScalarNamePattern, "active"),
               scalarFileFormat);
         }
         else {
            // Passive instance: buffer output in a temporary file for subsequent upload
            ScalarFile.initialize(std::filesystem::path{}, scalarFileFormat);
         }
      }
      else {
         ScalarFile.initialize(std::filesystem::path{}, FileFormat::None);
      }
   }
   catch(...) {
      FlowManager::getFlowManager()->removeMeasurement(ControlSocketDescriptor, this);
      throw;
   }
}


// ###### Finish measurement ################################################
void Measurement::finish(const bool closeFiles)
{
   FlowManager::getFlowManager()->removeMeasurement(ControlSocketDescriptor, this);

   std::exception_ptr errorToThrow = nullptr;
   try {
      VectorFile.finish(closeFiles);
   }
   catch(...) {
      errorToThrow = std::current_exception();
   }

   try {
      ScalarFile.finish(closeFiles);
   }
   catch(...) {
      if(!errorToThrow) {
         errorToThrow = std::current_exception();
      }
   }

   if(errorToThrow) {
      std::rethrow_exception(errorToThrow);
   }
}


// ###### Write scalars #####################################################
void Measurement::writeScalarStatistics(const uint64_t now)
{
   FlowManager* flowManager = FlowManager::getFlowManager();
   flowManager->lock();
   lock();
   FlowManager::getFlowManager()->writeScalarStatistics(
      MeasurementID, now, ScalarFile,
      FirstStatisticsEvent);
   unlock();
   flowManager->unlock();
}


// ###### Write vectors #####################################################
void Measurement::writeVectorStatistics(const uint64_t      now,
                                        FlowBandwidthStats& globalStats,
                                        FlowBandwidthStats& relGlobalStats)
{
   lock();

   // ====== Timer management ===============================================
   NextStatisticsEvent += StatisticsInterval;
   if(NextStatisticsEvent <= now) {   // Initialization!
      NextStatisticsEvent = now + StatisticsInterval;
   }
   if(FirstStatisticsEvent == 0) {
      FirstStatisticsEvent = now;
      LastStatisticsEvent  = now;
   }

   // ====== Write statistics ===============================================
   FlowManager::getFlowManager()->writeVectorStatistics(
      MeasurementID, now, VectorFile,
      globalStats, relGlobalStats,
      FirstStatisticsEvent, LastStatisticsEvent);

   // ====== Update timing ==================================================
   LastStatisticsEvent = now;

   unlock();
}
