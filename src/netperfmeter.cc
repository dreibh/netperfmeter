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
#include "package-version.h"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <getopt.h>
#include <iostream>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <set>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#if !defined(HAVE_SCTP)
#warning SCTP is not supported by the API of this system!
#endif
#if !defined(HAVE_MPTCP)
#warning MPTCP is not supported by the API of this system!
#endif
#if !defined(HAVE_DCCP)
#warning DCCP is not supported by the API of this system!
#endif
#if !defined(HAVE_QUIC)
#warning QUIC is not supported by the API of this system!
#endif

#if defined(HAVE_LIBIBERTY)
#include <libiberty.h>
extern "C" {
int getopt_long_only(int argc, char* const* argv, const char* optstring,
                     const struct option* longopts, int* longindex);
}
#endif


#define MAX_LOCAL_ADDRESSES 16
static unsigned int     gLocalDataAddresses = 0;
static sockaddr_union   gLocalDataAddressArray[MAX_LOCAL_ADDRESSES];
static unsigned int     gLocalControlAddresses = 0;
static sockaddr_union   gLocalControlAddressArray[MAX_LOCAL_ADDRESSES];

static const char*      gActiveNodeName        = "Client";
static const char*      gPassiveNodeName       = "Server";
static bool             gBindV6Only            = false;
static int              gSndBufSize            = -1;
static int              gRcvBufSize            = -1;
static int              gFlowCount             = 1;
#if defined(HAVE_SCTP)
static int              gActiveControlProtocol = IPPROTO_SCTP;
static int              gPassiveControlSCTP    = true;
#else
static int              gActiveControlProtocol = IPPROTO_TCP;
#endif
static int              gPassiveControlTCP     = true;
#if defined(HAVE_MPTCP)
static int              gPassiveControlMPTCP   = false;
#endif
#if defined(HAVE_QUIC)
static bool             gPassiveControlQUIC    = true;
static int              gControlSocketQUIC     = -1;
#endif
static int              gControlSocket         = -1;
static int              gControlSocketTCP      = -1;
#if defined(__OpenBSD__)
static int              gControlSocketTCP6     = -1;
#endif
#if defined(HAVE_SCTP)
static int              gSCTPSocket            = -1;
#endif
static int              gTCPSocket             = -1;
#if defined(__OpenBSD__)
static int              gTCP6Socket            = -1;
#endif
#if defined(HAVE_MPTCP)
static int              gMPTCPSocket           = -1;
#endif
static int              gUDPSocket             = -1;
#if defined(__OpenBSD__)
static int              gUDP6Socket            = -1;
#endif
#if defined(HAVE_DCCP)
static int              gDCCPSocket            = -1;
#endif
#if defined(HAVE_QUIC)
static int              gQUICSocket            = -1;
static const char*      gQUICCA                = nullptr;
static const char*      gQUICCertificate       = nullptr;
static const char*      gQUICKey               = nullptr;
static const char*      gQUICHostname          = nullptr;
#endif
static double           gRuntime               = -1.0;
static bool             gDisplayEnabled        = true;
static bool             gStopTimeReached       = false;
static const char*      gVectorNamePattern     = "";
static OutputFileFormat gVectorFileFormat      = OFF_None;
static const char*      gScalarNamePattern     = "";
static OutputFileFormat gScalarFileFormat      = OFF_None;
static const char*      gConfigName            = "";
static unsigned int     gControlHBInterval     = 15000;   // ms
static unsigned int     gControlHBPathMaxRtx   = 3;       // trials
static unsigned int     gControlHBAssocMaxRtx  = 6;       // trials

struct AssocSpec
{
   int                      Protocol;
   std::vector<const char*> Flows;
};
static std::vector<AssocSpec> gAssocSpecs;

struct ParsedFlowSpec
{
   uint32_t        FlowID;
   uint16_t        StreamID;
   FlowTrafficSpec TrafficSpec;
};
static std::vector<std::vector<ParsedFlowSpec> > gParsedAssocSpecs;

// This is the MessageReader for the Control messages only!
// (The Data messages are handled by the Flow Manager)
static MessageReader gMessageReader;


// ###### Version ###########################################################
[[ noreturn ]] static void version()
{
   std::cout << "NetPerfMeter " << NETPERFMETER_VERSION << "\n";
   exit(0);
}


// ------ BEGIN-OF-USAGE-BLOCK ------
// ###### Usage #############################################################
#define HEADER(s)    "\x1b[4m" << (s) << "\x1b[0m"
#define CMD(s)       "\x1b[1m" << (s) << "\x1b[0m"
#define OPT(s)       "\x1b[1m" s "\x1b[0m"
#define ARG(s)       "\x1b[4m" s "\x1b[0m"
#define SYN(s)       "\x1b[1m" s "\x1b[0m"
#define PIPE         SYN(" | ")
#define ENTRY(s)     "\t" SYN("[") s SYN("]\n")

[[ noreturn ]]
static void usage(const char* program, const int exitCode)
{
   std::cerr << HEADER("Usage:") << "\n"
             << CMD(program) << " "
                ARG("local_port") "\n"
                   ENTRY(OPT("-x") PIPE OPT("--control-over-sctp") PIPE OPT("-X") PIPE OPT("--no-control-over-sctp"))
                   ENTRY(OPT("-y") PIPE OPT("--control-over-tcp") PIPE OPT("-Y") PIPE OPT("--no-control-over-tcp") PIPE OPT("-w") PIPE OPT("--control-over-mptcp") PIPE OPT("-W") PIPE OPT("--no-control-over-mptcp"))
                   ENTRY(OPT("-z") PIPE OPT("--control-over-quic") PIPE OPT("-Z") PIPE OPT("--no-control-over-quic"))
                   ENTRY(OPT("-L") " " ARG("address[,address,...]") PIPE OPT("--local") " " ARG("address[,address,...]"))
                   ENTRY(OPT("-l") " " ARG("address[,address,...]") PIPE OPT("--control-local") " " ARG("address[,address,...]"))
                   ENTRY(OPT("-K") " " ARG("key_file") PIPE OPT("--tls-key") " " ARG("key_file"))
                   ENTRY(OPT("-J") " " ARG("certificate_file") PIPE OPT("--tls-cert") " " ARG("certificate_file"))
                   ENTRY(OPT("-I") " " ARG("ca_certificate_file") PIPE OPT("--tls-ca") " " ARG("ca_certificate_file"))
                   ENTRY(OPT("--control-hbinterval") " " ARG("milliseconds"))
                   ENTRY(OPT("--control-hbpathmaxrtx") " " ARG("count"))
                   ENTRY(OPT("--control-hbassocmaxrtx") " " ARG("count"))
                   ENTRY(OPT("-6") PIPE OPT("--v6only"))
                   ENTRY(OPT("--display") PIPE OPT("--nodisplay"))
                   ENTRY(OPT("--loglevel") " " ARG("level"))
                   ENTRY(OPT("--logcolor") " " ARG("on|off"))
                   ENTRY(OPT("--logfile") " " ARG("file"))
                   ENTRY(OPT("--logappend") " " ARG("file"))
                   ENTRY(OPT("-q") PIPE OPT("--quiet"))
                   ENTRY(OPT("-!") PIPE OPT("--verbose"))
             << CMD(program) << " "
                ARG("remote_endpoint:remote_port") "\n"
                   ENTRY(OPT("-x") PIPE OPT("--control-over-sctp") PIPE OPT("--control-over-tcp") PIPE OPT("-w") PIPE OPT("--control-over-mptcp") PIPE OPT("-z") PIPE OPT("--control-over-quic"))
                   ENTRY(OPT("-L") " " ARG("address[,address,...]") PIPE OPT("--local") " " ARG("address[,address,...]"))
                   ENTRY(OPT("-l") " " ARG("address[,address,...]") PIPE OPT("--control-local") " " ARG("address[,address,...]"))
                   ENTRY(OPT("-K") " " ARG("key_file") PIPE OPT("--tls-key") " " ARG("key_file"))
                   ENTRY(OPT("-J") " " ARG("certificate_file") PIPE OPT("--tls-cert") " " ARG("certificate_file"))
                   ENTRY(OPT("-I") " " ARG("ca_certificate_file") PIPE OPT("--tls-ca") " " ARG("ca_certificate_file"))
                   ENTRY(OPT("-H") " " ARG("hostname") PIPE OPT("--tls-hostname") " " ARG("hostname"))
                   ENTRY(OPT("--control-hbinterval") " " ARG("milliseconds"))
                   ENTRY(OPT("--control-hbpathmaxrtx") " " ARG("count"))
                   ENTRY(OPT("--control-hbassocmaxrtx") " " ARG("count"))
                   ENTRY(OPT("-6") PIPE OPT("--v6only"))
                   ENTRY(OPT("--display") PIPE OPT("--nodisplay"))
                   ENTRY(OPT("-o") " " ARG("bytes") PIPE OPT("--sndbuf") " " ARG("bytes"))
                   ENTRY(OPT("-i") " " ARG("bytes") PIPE OPT("--rcvbuf") " " ARG("bytes"))
                   ENTRY(OPT("-N") " " ARG("count") PIPE OPT("--count") " " ARG("count"))
                   ENTRY(OPT("-T") " " ARG("seconds") PIPE OPT("--runtime") " " ARG("seconds"))
                   ENTRY(OPT("-C") " " ARG("configuration_file") PIPE OPT("--config") " " ARG("configuration_file"))
                   ENTRY(OPT("-S") " " ARG("scalar_file_pattern") PIPE OPT("--scalar") " " ARG("scalar_file_pattern"))
                   ENTRY(OPT("-V") " " ARG("vector_file_pattern") PIPE OPT("--vector") " " ARG("vector_file_pattern"))
                   ENTRY(OPT("-A") " " ARG("description") PIPE OPT("--activenodename") " " ARG("description"))
                   ENTRY(OPT("-P") " " ARG("description") PIPE OPT("--passivenodename") " " ARG("description"))
                   ENTRY(OPT("--loglevel") " " ARG("level"))
                   ENTRY(OPT("--logcolor") " " ARG("on|off"))
                   ENTRY(OPT("--logfile") " " ARG("file"))
                   ENTRY(OPT("--logappend") " " ARG("file"))
                   ENTRY(OPT("-t") " " ARG("FLOWSPEC") PIPE OPT("--tcp") " " ARG("FLOWSPEC"))
                   ENTRY(OPT("-m") " " ARG("FLOWSPEC") PIPE OPT("--mptcp") " " ARG("FLOWSPEC"))
                   ENTRY(OPT("-u") " " ARG("FLOWSPEC") PIPE OPT("--udp") " " ARG("FLOWSPEC"))
                   ENTRY(OPT("-d") " " ARG("FLOWSPEC") PIPE OPT("--dccp") " " ARG("FLOWSPEC"))
                   ENTRY(OPT("-s") " " ARG("FLOWSPEC") PIPE OPT("--sctp") " " ARG("FLOWSPEC") " " ARG("[FLOWSPEC") " " ARG("...]"))
                   ENTRY(OPT("-k") " " ARG("FLOWSPEC") PIPE OPT("--quic") " " ARG("FLOWSPEC") " " ARG("[FLOWSPEC") " " ARG("...]"))
                   ENTRY(OPT("-q") PIPE OPT("--quiet"))
                   ENTRY(OPT("-!") PIPE OPT("--verbose"))
             << CMD(program) << "\n"
                   ENTRY(OPT("-h") PIPE OPT("--help"))
             << CMD(program) << "\n"
                   ENTRY(OPT("-v") PIPE OPT("--version"))
             << CMD("FLOWSPEC:") << " "
                ARG("outgoing_frame_rate:outgoing_frame_size:incoming_frame_rate:incoming_frame_size:option:...") "\n";
   exit(exitCode);
}
// ------ END-OF-USAGE-BLOCK ------


#if defined(HAVE_QUIC)
// ###### Check whether a TLS file exists and is readable ###################
static void checkReadableTLSFile(const char* optionName, const char* fileName)
{
   if(fileName != nullptr) {
      FILE* fh = fopen(fileName, "rb");
      if(fh == nullptr) {
         std::cerr << format("ERROR: Unable to read %s file \"%s\": %s!",
                             optionName, fileName, strerror(errno)) << "\n";
         exit(1);
      }
      struct stat st;
      if(fstat(fileno(fh), &st) < 0) {
         const int savedErrno = errno;
         fclose(fh);
         std::cerr << format("ERROR: Unable to stat %s file \"%s\": %s!",
                             optionName, fileName, strerror(savedErrno)) << "\n";
         exit(1);
      }
      fclose(fh);
      if(S_ISDIR(st.st_mode)) {
         std::cerr << format("ERROR: Invalid %s file \"%s\": %s!",
                             optionName, fileName, strerror(EISDIR)) << "\n";
         exit(1);
      }
   }
}
#endif


// ###### Handle global command-line parameter ##############################
static bool handleGlobalParameters(int argc, char** argv)
{
   int effectiveArgc = argc;
   if((argc > 1) && (argv[1][0] != '-')) {
      char* firstArg = argv[1];
      for(int i = 1; i < argc - 1; i++) {
         argv[i] = argv[i + 1];
      }
      argv[argc - 1] = firstArg;
      effectiveArgc = argc - 1;
   }

   const static struct option long_options[] = {
      { "control-over-sctp",             no_argument,       0, 'x'    },
      { "no-control-over-sctp",          no_argument,       0, 'X'    },
      { "control-over-tcp",              no_argument,       0, 'y'    },
      { "no-control-over-tcp",           no_argument,       0, 'Y'    },
      { "control-over-mptcp",            no_argument,       0, 'w'    },
      { "no-control-over-mptcp",         no_argument,       0, 'W'    },
      { "control-over-quic",             no_argument,       0, 'z'    },
      { "no-control-over-quic",          no_argument,       0, 'Z'    },
      { "local",                         required_argument, 0, 'L'    },
      { "controllocal",                  required_argument, 0, 'l'    },   // deprecated
      { "control-local",                 required_argument, 0, 'l'    },
      { "display",                       no_argument,       0, 0x2001 },
      { "nodisplay",                     no_argument,       0, 0x2002 },
      { "v6only",                        no_argument,       0, '6'    },

      { "runtime",                       required_argument, 0, 'T'    },
      { "sndbuf",                        required_argument, 0, 'o'    },
      { "rcvbuf",                        required_argument, 0, 'i'    },
      { "count",                         required_argument, 0, 'N'    },
      { "config",                        required_argument, 0, 'C'    },
      { "scalar",                        required_argument, 0, 'S'    },
      { "vector",                        required_argument, 0, 'V'    },
      { "activenodename",                required_argument, 0, 'A'    },
      { "passivenodename",               required_argument, 0, 'P'    },
      { "tls-key",                       required_argument, 0, 'K'    },
      { "tls-cert",                      required_argument, 0, 'J'    },
      { "tls-ca",                        required_argument, 0, 'I'    },
      { "tls-hostname",                  required_argument, 0, 'H'    },

      { "tcp",                           required_argument, 0, 't'    },
      { "mptcp",                         required_argument, 0, 'm'    },
      { "udp",                           required_argument, 0, 'u'    },
      { "dccp",                          required_argument, 0, 'd'    },
      { "sctp",                          required_argument, 0, 's'    },
      { "quic",                          required_argument, 0, 'k'    },

      { "control-hbinterval",            required_argument, 0, 0x4000 },
      { "control-hbpathmaxrtx",          required_argument, 0, 0x4001 },
      { "control-hbassocmaxrtx",         required_argument, 0, 0x4002 },

      { "loglevel",                      required_argument, 0, 0x3000 },
      { "logcolor",                      required_argument, 0, 0x3001 },
      { "logappend",                     required_argument, 0, 0x3010 },
      { "logfile",                       required_argument, 0, 0x3011 },
      { "quiet",                         no_argument,       0, 'q'    },
      { "verbose",                       no_argument,       0, '!'    },

      { "help",                          no_argument,       0, 'h'    },
      { "version",                       no_argument,       0, 'v'    },
      {  nullptr,                        0,                 0, 0      }
   };

   int      option;
   int      longIndex;
   while( (option = getopt_long_only(effectiveArgc, argv, "xXyYwWzZL:l:6T:o:i:N:C:S:V:A:P:K:J:I:H:t:m:u:d:s:k:B:b:q!hv", long_options, &longIndex)) != -1 ) {
      switch(option) {
         case 'x':
#if defined(HAVE_SCTP)
            gActiveControlProtocol = IPPROTO_SCTP;
            gPassiveControlSCTP    = true;
#else
            std::cerr << "ERROR: SCTP support is not compiled in!" << "\n";
            exit(1);
#endif
          break;
         case 'X':
#if defined(HAVE_SCTP)
            gPassiveControlSCTP    = false;
#endif
          break;
         case 'y':
            gActiveControlProtocol = IPPROTO_TCP;
            gPassiveControlTCP     = true;
          break;
         case 'Y':
            gPassiveControlTCP     = false;
#if defined(HAVE_MPTCP)
            gPassiveControlMPTCP   = false;
#endif
          break;
         case 'w':
#if defined(HAVE_MPTCP)
            gActiveControlProtocol = IPPROTO_MPTCP;
            gPassiveControlTCP     = true;
            gPassiveControlMPTCP   = true;
#else
            std::cerr << "ERROR: MPTCP support is not compiled in!" << "\n";
            exit(1);
#endif
          break;
         case 'W':
#if defined(HAVE_MPTCP)
            gPassiveControlMPTCP   = false;
#endif
          break;
         case 'z':
#if defined(HAVE_QUIC)
            gActiveControlProtocol = IPPROTO_QUIC;
            gPassiveControlQUIC    = true;
#else
            std::cerr << "ERROR: QUIC support is not compiled in!" << "\n";
            exit(1);
#endif
          break;
         case 'Z':
#if defined(HAVE_QUIC)
            gPassiveControlQUIC    = false;
#endif
          break;
         case 'L':
            {
               gLocalDataAddresses = 0;
               char* address = optarg;
               while(gLocalDataAddresses < MAX_LOCAL_ADDRESSES) {
                  char* idx = strchr(address, ',');
                  if(idx) {
                     *idx = 0x00;
                  }
                  if(!string2address(address, &gLocalDataAddressArray[gLocalDataAddresses])) {
                     std::cerr << "ERROR: Bad address " << address
                               << " for local data endpoint! Use format <address:port>.\n";
                     exit(1);
                  }
                  gLocalDataAddresses++;
                  if(!idx) {
                     break;
                  }
                  address = idx;
                  address++;
               }
            }
          break;
         case 'l':
            {
               gLocalControlAddresses = 0;
               char* address = optarg;
               while(gLocalControlAddresses < MAX_LOCAL_ADDRESSES) {
                  char* idx = strchr(address, ',');
                  if(idx) {
                     *idx = 0x00;
                  }
                  if(!string2address(address, &gLocalControlAddressArray[gLocalControlAddresses])) {
                     std::cerr << "ERROR: Bad address " << address
                               << " for local control endpoint! Use format <address:port>.\n";
                     exit(1);
                  }
                  gLocalControlAddresses++;
                  if(!idx) {
                     break;
                  }
                  address = idx;
                  address++;
               }
            }
          break;
         case '6':
            gBindV6Only = true;
          break;
         case 0x2001:
            gDisplayEnabled = true;
          break;
         case 0x2002:
            gDisplayEnabled = false;
          break;
         case 'o':
            gSndBufSize = atol(optarg);
          break;
         case 'i':
            gRcvBufSize = atol(optarg);
          break;
         case 'N':
            gFlowCount = atol(optarg);
            if( (gFlowCount < 1) || (gFlowCount > 256) ) {
               std::cerr << "ERROR: Invalid flow count " << gFlowCount << "!\n";
               exit(1);
            }
          break;
         case 'T':
            gRuntime = atof(optarg);
          break;
         case 'C':
            gConfigName = optarg;
          break;
         case 'S':
            gScalarNamePattern = optarg;
            if(gScalarNamePattern[0] == 0x00)
               gScalarFileFormat = OFF_None;
            else if(hasSuffix(gScalarNamePattern, ".bz2")) {
               gScalarFileFormat = OFF_BZip2;
            }
            else {
               gScalarFileFormat = OFF_Plain;
            }
          break;
         case 'V':
            gVectorNamePattern = optarg;
            if(gVectorNamePattern[0] == 0x00)
               gVectorFileFormat = OFF_None;
            else if(hasSuffix(gVectorNamePattern, ".bz2")) {
               gVectorFileFormat = OFF_BZip2;
            }
            else {
               gVectorFileFormat = OFF_Plain;
            }
          break;
         case 'A':
            gActiveNodeName = optarg;
          break;
         case 'P':
            gPassiveNodeName = optarg;
          break;
         case 't':
         case 'm':
         case 'u':
         case 'd':
         case 's':
         case 'k':
            {
               AssocSpec flow;
               flow.Flows.push_back(optarg);
               switch(option) {
                  case 's':
                     flow.Protocol = IPPROTO_SCTP;
                     while( (optind < effectiveArgc) && (argv[optind][0] != '-')) {
                        flow.Flows.push_back(argv[optind]);
                        optind++;
                     }
                   break;
                  case 't':
                     flow.Protocol = IPPROTO_TCP;
                   break;
                  case 'u':
                     flow.Protocol = IPPROTO_UDP;
                   break;
                  case 'm':
#if defined(HAVE_MPTCP)
                     flow.Protocol = IPPROTO_MPTCP;
#else
                     std::cerr << "ERROR: MPTCP support is not compiled in!" << "\n";
                     exit(1);
#endif
                   break;
                  case 'd':
#if defined(HAVE_DCCP)
                     flow.Protocol = IPPROTO_DCCP;
#else
                     std::cerr << "ERROR: DCCP support is not compiled in!" << "\n";
                     exit(1);
#endif
                   break;
                  case 'k':
#if defined(HAVE_QUIC)
                     flow.Protocol = IPPROTO_QUIC;
                     while( (optind < effectiveArgc) && (argv[optind][0] != '-')) {
                        flow.Flows.push_back(argv[optind]);
                        optind++;
                     }
#else
                     std::cerr << "ERROR: QUIC support is not compiled in!" << "\n";
                     exit(1);
#endif
                   break;
                  default:
                     abort();
                   // break;
               }
               gAssocSpecs.push_back(flow);
            }
          break;
         case 'K':
#if defined(HAVE_QUIC)
            gQUICKey = optarg;
#endif
          break;
         case 'J':
#if defined(HAVE_QUIC)
            gQUICCertificate = optarg;
#endif
          break;
         case 'I':
#if defined(HAVE_QUIC)
            gQUICCA = optarg;
#endif
          break;
         case 'H':
#if defined(HAVE_QUIC)
            gQUICHostname = optarg;
#endif
          break;
         case 0x3000:
            gLogLevel = std::min((unsigned int)atoi(optarg),MAX_LOGLEVEL);
          break;
         case 0x3001:
            if(!(strcmp(optarg,"off"))) {
               gColorMode = false;
            }
            else {
               gColorMode = true;
            }
          break;
         case 0x3010:
            if(!initLogFile(gLogLevel, optarg, true)) {
               std::cerr << format("ERROR: Unable to initialise log file %s!", optarg) << "\n";
               exit(1);
            }
          break;
         case 0x3011:
            if(!initLogFile(gLogLevel, optarg, false)) {
               std::cerr << format("ERROR: Unable to initialise log file %s!", optarg) << "\n";
               exit(1);
            }
          break;
         case 'q':
            gLogLevel = LOGLEVEL_ERROR;
          break;
         case '!':
            gLogLevel = LOGLEVEL_TRACE;
          break;
         case 0x4000:
            gControlHBInterval = std::min((unsigned int)atoi(optarg), 86400000U);
          break;
         case 0x4001:
            gControlHBPathMaxRtx = std::max(1U, std::min((unsigned int)atoi(optarg), 1000000U));
          break;
         case 0x4002:
            gControlHBAssocMaxRtx = std::max(1U, std::min((unsigned int)atoi(optarg), 1000000U));
          break;
         case 'v':
            version();
          break;
         case 'h':
         case '?':
            // Exit with 0 on h/help, exit with 1 on '?' (unknown option):
            usage(argv[0], (option == 'h') ? 0 : 1);
          break;
         case '-':
          break;
         default:
            // This should not happen: wrong getopt parameters, or missing case?
            fprintf(stderr, "INTERNAL ERROR: Unhandled option c=%c code=%x!\n",
                    (isprint(option) ? (char)option : ' '), option);
            return 1;
          break;
      }
   }

#if defined(HAVE_QUIC)
   if( ((gQUICCertificate != nullptr) && (gQUICKey == nullptr)) ||
       ((gQUICCertificate == nullptr) && (gQUICKey != nullptr)) ) {
      std::cerr << "ERROR: Both --tls-cert and --tls-key must be specified together!" << "\n";
      exit(1);
   }
   checkReadableTLSFile("--tls-ca",   gQUICCA);
   checkReadableTLSFile("--tls-cert", gQUICCertificate);
   checkReadableTLSFile("--tls-key",  gQUICKey);
   const bool hasPassiveQUIC = gPassiveControlQUIC && (gQUICCertificate != nullptr) && (gQUICKey != nullptr);
#else
   const bool hasPassiveQUIC = false;
#endif

   if(
#if defined(HAVE_SCTP)
       (!gPassiveControlSCTP) &&
#endif
       (!gPassiveControlTCP) &&
       (!hasPassiveQUIC)
     ) {
      std::cerr << "ERROR: At least one control channel protocol must be enabled!" << "\n";
      exit(1);
   }

   return true;
}


// ###### Print global parameter settings ###################################
static void printGlobalParameters()
{
   LOG_INFO
   stdlog << "Global Parameters:\n"
          << " - Runtime                   = ";
   if(gRuntime >= 0.0) {
      stdlog << gRuntime << " s\n";
   }
   else {
      stdlog << "until manual stop\n";
   }
   stdlog << " - Minimum Logging Level     = " << gLogLevel << "\n"
          << " - Active Node Name          = " << gActiveNodeName  << "\n"
          << " - Passive Node Name         = " << gPassiveNodeName << "\n"
          << " - Local Data Address(es)    = ";
   if(gLocalDataAddresses > 0) {
      for(unsigned int i = 0; i < gLocalDataAddresses; i++) {
         if(i > 0) {
            stdlog << ", ";
         }
         printAddress(stdlog, &gLocalDataAddressArray[i].sa, false);
      }
   }
   else {
      stdlog << "(any)";
   }
   stdlog << "\n - Local Control Address(es) = ";
   if(gLocalControlAddresses > 0) {
      for(unsigned int i = 0; i < gLocalControlAddresses; i++) {
         if(i > 0) {
            stdlog << ", ";
         }
         printAddress(stdlog, &gLocalControlAddressArray[i].sa, false);
      }
   }
   else {
      stdlog << "(any)";
   }
   stdlog << "\n - Control Heartbeats        = "
          << gControlHBPathMaxRtx << " per path / "
          << gControlHBAssocMaxRtx << " per association / "
          << gControlHBInterval << " ms\n";
   LOG_END
}


// ###### Read random number parameter ######################################
static const char* parseNextEntry(const char* parameters,
                                  double*     valueArray,
                                  uint8_t*    rng)
{
   int n = 0;
   for(size_t i = 0;i < NETPERFMETER_RNG_INPUT_PARAMETERS;i++) {
      valueArray[i] = 0.0;
   }
   if(sscanf(parameters, "const%lf%n", &valueArray[0], &n) == 1) {
      *rng = RANDOM_CONSTANT;
   }
   else if(sscanf(parameters, "uniform%lf,%lf%n", &valueArray[0], &valueArray[1], &n) == 2) {
      *rng = RANDOM_UNIFORM;
   }
   else if(sscanf(parameters, "exp%lf%n", &valueArray[0], &n) == 1) {
      *rng = RANDOM_EXPONENTIAL;
   }
   else if(sscanf(parameters, "normal%lf,%lf%n", &valueArray[0], &valueArray[1], &n) == 2) {
      *rng = RANDOM_NORMAL;
   }
   else if(sscanf(parameters, "truncnormal%lf,%lf%n", &valueArray[0], &valueArray[1], &n) == 2) {
      *rng = RANDOM_TRUNCATED_NORMAL;
   }
   else if(sscanf(parameters, "pareto%lf,%lf%n", &valueArray[0], &valueArray[1], &n) == 2) {
      *rng = RANDOM_PARETO;
   }
   else if(sscanf(parameters, "%lf%n", &valueArray[0], &n) == 1) {
      // shortcut: number interpreted as constant
      *rng = RANDOM_CONSTANT;
   }
   else {
      std::cerr << "ERROR: Invalid parameters " << parameters << "!\n";
      exit(1);
   }
   if(parameters[n] == 0x00) {
      return nullptr;
   }
   return (const char*)&parameters[n + 1];
}


// ###### Read flow option ##################################################
static const char* parseTrafficSpecOption(const char*      parameters,
                                          FlowTrafficSpec& trafficSpec,
                                          uint32_t&        flowID)
{
   char         description[256];
   int          n        = 0;
   double       dblValue = 0.0;
   unsigned int intValue = 0;

   if(sscanf(parameters, "id=%u%n", &intValue, &n) == 1) {
      flowID = (uint32_t)intValue;
   }
   else if(sscanf(parameters, "maxmsgsize=%u%n", &intValue, &n) == 1) {
      if(intValue > 65535) {
         intValue = 65535;
      }
      else if(intValue < 128) {
         intValue = 128;
      }
      trafficSpec.MaxMsgSize = intValue;
   }
   else if(sscanf(parameters, "defragtimeout=%u%n", &intValue, &n) == 1) {
      trafficSpec.DefragmentTimeout = 1000ULL * (uint32_t)intValue;
   }
   else if(sscanf(parameters, "ordered=%lf%n", &dblValue, &n) == 1) {
      if((dblValue < 0.0) || (dblValue > 1.0)) {
         std::cerr << "ERROR: Bad probability for \"ordered\" option in " << parameters << "!\n";
         exit(1);
      }
      trafficSpec.OrderedMode = dblValue;
   }
   else if(sscanf(parameters, "unordered=%lf%n", &dblValue, &n) == 1) {
      if((dblValue < 0.0) || (dblValue > 1.0)) {
         std::cerr << "ERROR: Bad probability for \"unordered\" option in " << parameters << "!\n";
         exit(1);
      }
      trafficSpec.OrderedMode = 1.0 - dblValue;
   }
   else if(sscanf(parameters, "reliable=%lf%n", &dblValue, &n) == 1) {
      if((dblValue < 0.0) || (dblValue > 1.0)) {
         std::cerr << "ERROR: Bad probability for \"reliable\" option in " << parameters << "!\n";
         exit(1);
      }
      trafficSpec.ReliableMode = dblValue;
   }
   else if(sscanf(parameters, "unreliable=%lf%n", &dblValue, &n) == 1) {
      if((dblValue < 0.0) || (dblValue > 1.0)) {
         std::cerr << "ERROR: Bad probability for \"unreliable\" option in " << parameters << "!\n";
         exit(1);
      }
      trafficSpec.ReliableMode = 1.0 - dblValue;
   }
   else if(sscanf(parameters, "rtx_timeout=%u%n", &intValue, &n) == 1) {
      trafficSpec.RetransmissionTrials     = (uint32_t)intValue;
      trafficSpec.RetransmissionTrialsInMS = true;
   }
   else if(sscanf(parameters, "rtx_trials=%u%n", &intValue, &n) == 1) {
      trafficSpec.RetransmissionTrials     = (uint32_t)intValue;
      trafficSpec.RetransmissionTrialsInMS = false;
   }
   else if(sscanf(parameters, "rcvbuf=%u%n", &intValue, &n) == 1) {
      trafficSpec.RcvBufferSize = (uint32_t)intValue;
   }
   else if(sscanf(parameters, "sndbuf=%u%n", &intValue, &n) == 1) {
      trafficSpec.SndBufferSize = (uint32_t)intValue;
   }
   else if(strncmp(parameters, "cmt=", 4) == 0) {
      unsigned int cmt;
      int          pos;
      if(strncmp((const char*)&parameters[4], "off", 3) == 0) {
         trafficSpec.CMT = NPAF_PRIMARY_PATH;
         n = 4 + 3;
      }
      else if(strncmp((const char*)&parameters[4], "cmtrpv1", 7) == 0) {
         trafficSpec.CMT = NPAF_CMTRPv1;
         n = 4 + 7;
      }
      else if(strncmp((const char*)&parameters[4], "cmtrpv2", 7) == 0) {
         trafficSpec.CMT = NPAF_CMTRPv2;
         n = 4 + 7;
      }
      else if(strncmp(parameters + 4, "cmt", 3) == 0) {
         trafficSpec.CMT = NPAF_CMT;
         n = 4 + 3;
      }
      else if( (strncmp((const char*)&parameters[4], "like-mptcp", 10) == 0) ||
               (strncmp((const char*)&parameters[4], "mptcp-like", 10) == 0) ) {
         trafficSpec.CMT = NPAF_LikeMPTCP;
         n = 4 + 10;
      }
      else if(strncmp((const char*)&parameters[4], "mptcp", 5) == 0) {
         trafficSpec.CMT = NPAF_LikeMPTCP;
         n = 4 + 5;
      }
      else if(strncmp((const char*)&parameters[4], "normal", 6) == 0) {   // Legacy: use "cmt"!
         trafficSpec.CMT = NPAF_CMT;
         n = 4 + 6;
      }
      else if(strncmp((const char*)&parameters[4], "rp", 2) == 0) {   // Legacy: use "cmtrpv1"!
         trafficSpec.CMT = NPAF_CMTRPv1;
         n = 4 + 2;
      }
      else if(sscanf((const char*)&parameters[4], "%u%n", &cmt, &pos) == 1) {
         trafficSpec.CMT = cmt;
         n = 4 + pos;
      }
      else {
         std::cerr << "ERROR: Invalid \"cmt\" setting: " << (const char*)&parameters[4] << "!\n";
         exit(1);
      }
   }
   else if(strncmp(parameters, "ccid=", 5) == 0) {
      unsigned int ccid;
      int          pos;
      if(sscanf((const char*)&parameters[5], "%u%n", &ccid, &pos) == 1) {
         trafficSpec.CCID = ccid;
         n = 5 + pos;
      }
      else {
         std::cerr << "ERROR: Invalid \"ccid\" setting: " << (const char*)&parameters[5] << "!\n";
         exit(1);
      }
   }
   else if(strncmp(parameters, "error_on_abort=", 15) == 0) {
      if(strncmp((const char*)&parameters[15], "on", 2) == 0) {
         trafficSpec.ErrorOnAbort = true;
         n = 15 + 2;
      }
      else if(strncmp((const char*)&parameters[15], "off", 3) == 0) {
         trafficSpec.ErrorOnAbort = false;
         n = 15 + 3;
      }
      else {
         std::cerr << "ERROR: Invalid \"error_on_abort\" setting: " << (const char*)&parameters[15] << "!\n";
         exit(1);
      }
   }
   else if(strncmp(parameters, "v6only", 6) == 0) {
      trafficSpec.BindV6Only = true;
      n = 6;
   }
   else if(sscanf(parameters, "description=%255[^:]s%n", (char*)&description, &n) == 1) {
      trafficSpec.Description = std::string(description);
      n = 12 + strlen(description);
   }
   else if(strncmp(parameters,"onoff=", 6) == 0) {
      unsigned long m = 5;
      trafficSpec.RepeatOnOff = false;
      while( (parameters[m] != 0x00) && (parameters[m] != ':') ) {
         m++;

         OnOffEvent event;
         event.RandNumGen    = 0x00;
         event.RelativeTime  = false;
         for(size_t i = 0; i < sizeof(event.ValueArray) / sizeof(event.ValueArray[0]); i++) {
            event.ValueArray[i] = 0.0;
         }
         if(parameters[m] == '+') {
            event.RelativeTime = true;
            m++;
         }
         else if(strncmp((const char*)&parameters[m], "repeat", 6) == 0) {
            m += 6;
            trafficSpec.RepeatOnOff = true;
            break;
         }
         const char* p = parseNextEntry((const char*)&parameters[m], (double*)&event.ValueArray, (uint8_t*)&event.RandNumGen);
         if(p != nullptr) {
            m += (unsigned long)p - (unsigned long)&parameters[m + 1];
         }
         else {
            m += strlen((const char*)&parameters[m]);
         }

         trafficSpec.OnOffEvents.push_back(event);
      }
      if(trafficSpec.RepeatOnOff == true) {
         if((trafficSpec.OnOffEvents.size() % 2) != 0) {
            std::cerr << "ERROR: Repeated on/off traffic needs even number of events!\n";
            exit(1);
         }
         for(std::vector<OnOffEvent>::const_iterator iterator = trafficSpec.OnOffEvents.begin();
            iterator != trafficSpec.OnOffEvents.end();iterator++) {
            if((*iterator).RelativeTime == false) {
               std::cerr << "ERROR: Repeated on/off traffic needs relative times!\n";
               exit(1);
            }
         }
      }
      n = m;
   }
   else if(strncmp(parameters, "nodelay=", 8) == 0) {
      if(strncmp((const char*)&parameters[8], "on", 2) == 0) {
         trafficSpec.NoDelay = true;
         n = 8 + 2;
      }
      else if(strncmp((const char*)&parameters[8], "off", 3) == 0) {
         trafficSpec.NoDelay = false;
         n = 8 + 3;
      }
      else {
         std::cerr << "ERROR: Invalid \"nodelay\" setting: " << (const char*)&parameters[8] << "!\n";
         exit(1);
      }
   }
   else if(strncmp(parameters, "debug=", 6) == 0) {
      if(strncmp((const char*)&parameters[6], "on", 2) == 0) {
         trafficSpec.Debug = true;
         n = 6 + 2;
      }
      else if(strncmp((const char*)&parameters[6], "off", 3) == 0) {
         trafficSpec.Debug = false;
         n = 6 + 3;
      }
      else {
         std::cerr << "ERROR: Invalid \"debug\" setting: " << (const char*)&parameters[6] << "!\n";
         exit(1);
      }
   }
   else if(strncmp(parameters, "cc=", 3) == 0) {
      char   congestionControl[NETPERFMETER_CC_LENGTH + 1];
      size_t i = 0;
      while(i < NETPERFMETER_CC_LENGTH) {
         if( (parameters[3 + i] == ':') ||
             (parameters[3 + i] == 0x00) ) {
            break;
         }
         congestionControl[i] = parameters[3 + i];
         i++;
      }
      congestionControl[i] = 0x00;
      if( (parameters[3 + i] != ':') && (parameters[3 + i] != 0x00) ) {
         std::cerr << "ERROR: Invalid \"cc\" setting: " << (const char*)&parameters[3]
                   << " - name too long!\n";
         exit(1);
      }
      trafficSpec.CongestionControl = std::string((const char*)&congestionControl);
      n = 3 + strlen((const char*)&congestionControl);
   }
   else {
      std::cerr << "ERROR: Invalid option \"" << parameters << "\"!\n";
      exit(1);
   }

   if(parameters[n] == 0x00) {
      return nullptr;
   }
   return (const char*)&parameters[n + 1];
}


// ###### Parse and validate all active-mode flow specifications ############
static void parseAndValidateFlowSpecs()
{
   gParsedAssocSpecs.clear();
   gParsedAssocSpecs.reserve((size_t)gFlowCount * gAssocSpecs.size());

   uint32_t                                 nextFlowID = 0;
   std::set<std::pair<uint32_t, uint16_t> > usedFlowStreamIDs;

   for(int f = 0; f < gFlowCount; f++) {
      for(std::vector<AssocSpec>::const_iterator assocIt = gAssocSpecs.begin();
          assocIt != gAssocSpecs.end(); ++assocIt) {
         const AssocSpec&            assocSpec = *assocIt;
         std::vector<ParsedFlowSpec> parsedStreams;
         parsedStreams.reserve(assocSpec.Flows.size());
         uint16_t streamID = 0;

         for(std::vector<const char*>::const_iterator flowIt = assocSpec.Flows.begin();
             flowIt != assocSpec.Flows.end(); ++flowIt) {
            uint32_t        flowID        = nextFlowID;
            const char*     rawParameters = *flowIt;
            const char*     parameters    = rawParameters;
            FlowTrafficSpec trafficSpec;
            trafficSpec.Protocol = assocSpec.Protocol;
#if defined(HAVE_MPTCP)
            if(trafficSpec.Protocol == IPPROTO_MPTCP) {
               trafficSpec.CMT = NPAF_LikeMPTCP;
            }
#endif

            if(strncmp(parameters, "default", 7) == 0) {
               trafficSpec.OutboundFrameRateRng = RANDOM_CONSTANT;
               trafficSpec.OutboundFrameRate[0] = 0.0;
               switch(trafficSpec.Protocol) {
                  case IPPROTO_TCP:
#if defined(HAVE_MPTCP)
                  case IPPROTO_MPTCP:
#endif
                     trafficSpec.OutboundFrameSize[0] = 1500 - 40 - 20;
                   break;
                  case IPPROTO_UDP:
                     trafficSpec.OutboundFrameSize[0] = 1500 - 40 - 8;
                     trafficSpec.OutboundFrameRate[0] = 25;
                   break;
#if defined(HAVE_DCCP)
                  case IPPROTO_DCCP:
                     trafficSpec.OutboundFrameSize[0] = 1500 - 40 - 40;   // 1420B for IPv6 via 1500B MTU!
                     trafficSpec.OutboundFrameRate[0] = 25;
                   break;
#endif
#if defined(HAVE_QUIC)
                  case IPPROTO_QUIC:
                     trafficSpec.OutboundFrameSize[0] = 1400;   // Some reasonable default
                   break;
#endif
                  default:
                     trafficSpec.OutboundFrameSize[0] = 1500 - 40 - 12 - 16;
                   break;
               }
               parameters = &parameters[7];
               if(parameters[0] == ':') {
                  parameters++;
                  while( (parameters = parseTrafficSpecOption(parameters, trafficSpec, flowID)) ) { }
               }
               else if(parameters[0] != 0x00) {
                  std::cerr << "ERROR: Invalid parameters " << rawParameters << "!\n";
                  exit(1);
               }
            }
            else {
               parameters = parseNextEntry(parameters, (double*)&trafficSpec.OutboundFrameRate, &trafficSpec.OutboundFrameRateRng);
               if(parameters) {
                  parameters = parseNextEntry(parameters, (double*)&trafficSpec.OutboundFrameSize, &trafficSpec.OutboundFrameSizeRng);
                  if(parameters) {
                     parameters = parseNextEntry(parameters, (double*)&trafficSpec.InboundFrameRate, &trafficSpec.InboundFrameRateRng);
                     if(parameters) {
                        parameters = parseNextEntry(parameters, (double*)&trafficSpec.InboundFrameSize, &trafficSpec.InboundFrameSizeRng);
                        if(parameters) {
                           while( (parameters = parseTrafficSpecOption(parameters, trafficSpec, flowID)) ) { }
                        }
                     }
                  }
               }
            }
            if(trafficSpec.Description == "") {
               trafficSpec.Description = format("Flow %u", flowID);
            }

            // ------ Use TCP or MPTCP? -------------------------------------
#if defined(HAVE_MPTCP)
            if( (trafficSpec.Protocol == IPPROTO_TCP) && (trafficSpec.CMT == NPAF_LikeMPTCP) ) {
               trafficSpec.Protocol = IPPROTO_MPTCP;
            }
            if( (trafficSpec.Protocol == IPPROTO_MPTCP) && (trafficSpec.CMT != NPAF_LikeMPTCP) ) {
               std::cerr << "ERROR: Invalid \"cmt\" setting (" << (unsigned int)trafficSpec.CMT
                         << ") for MPTCP!\n";
               exit(1);
            }
#endif
#if defined(HAVE_QUIC)
            if(trafficSpec.Protocol == IPPROTO_QUIC) {
               const char* cc = trafficSpec.CongestionControl.c_str();
               if((strcmp(cc, "default") != 0) &&
                  (strcmp(cc, "reno") != 0) &&
                  (strcmp(cc, "cubic") != 0)) {
                  std::cerr << "ERROR: Invalid \"cc\" setting (" << cc << ") for QUIC!\n";
                  exit(1);
               }
            }
#endif

            if(!usedFlowStreamIDs.insert(std::pair<uint32_t, uint16_t>(flowID, streamID)).second) {
               std::cerr << "ERROR: Flow ID " << flowID << " is used twice. Ensure correct id=<ID> parameters!\n";
               exit(1);
            }

            ParsedFlowSpec parsed;
            parsed.FlowID      = flowID;
            parsed.StreamID    = streamID;
            parsed.TrafficSpec = std::move(trafficSpec);
            parsedStreams.push_back(std::move(parsed));
            nextFlowID = flowID + 1;
            streamID++;
         }

         gParsedAssocSpecs.push_back(std::move(parsedStreams));
      }
   }
}


// ###### Create Flow for new flow ##########################################
static Flow* createFlow(Flow*                 previousFlow,
                        const ParsedFlowSpec& parsedFlow,
                        const uint64_t        measurementID,
                        const sockaddr_union& remoteAddress)
{
   const uint32_t         flowID      = parsedFlow.FlowID;
   const uint16_t         streamID    = parsedFlow.StreamID;
   const FlowTrafficSpec& trafficSpec = parsedFlow.TrafficSpec;

   // ====== Create new flow ================================================
   if(FlowManager::getFlowManager()->findFlow(measurementID, flowID, streamID) != nullptr) {
      std::cerr << "ERROR: Flow ID " << flowID << " is used twice. Ensure correct id=<ID> parameters!\n";
      exit(1);
   }
   Flow* flow = new Flow(measurementID, flowID, streamID, trafficSpec);
   assure(flow != nullptr);

   // ====== Initialize vector file =========================================
   const std::string vectorName = flow->getNodeOutputName(gVectorNamePattern,
                                                          "active",
                                                          format("-%08x-%04x", flowID, streamID));
   if(!flow->initializeVectorFile(vectorName.c_str(), gVectorFileFormat)) {
      std::cerr << "ERROR: Unable to create vector file <" << vectorName << ">!\n";
      exit(1);
   }

   // ====== Initialise destination address =================================
   sockaddr_union destinationAddress = remoteAddress;
#if defined(HAVE_MPTCP)
   if(trafficSpec.Protocol == IPPROTO_MPTCP) {
      // An MPTCP subflow is just a TCP connection on the wire. To allow for
      // MPTCP and TCP simultaneously, MPTCP needs a different port number:
      setPort(&destinationAddress.sa, getPort(&destinationAddress.sa) - 1);
   }
#endif
#if defined(HAVE_QUIC)
   if(trafficSpec.Protocol == IPPROTO_QUIC) {
      // A QUIC connection is just a UDP "connection" on the wire. To allow for
      // QUIC and UDP simultaneously, QUIC needs a different port number:
      setPort(&destinationAddress.sa, getPort(&destinationAddress.sa) - 1);
   }
#endif

   // ====== Print information ==============================================
   LOG_INFO
   stdlog << format("Flow #%u: connecting %s socket to",
                     flow->getFlowID(), getProtocolName(trafficSpec.Protocol)) << " ";
   printAddress(stdlog, &destinationAddress.sa, true);
   stdlog << " from ";
   if(gLocalDataAddresses > 0) {
      for(unsigned int i = 0;i < gLocalDataAddresses;i++) {
         if(i > 0) {
            stdlog << ", ";
         }
         printAddress(stdlog, &gLocalDataAddressArray[i].sa, false);
      }
   }
   else {
      stdlog << "(any)";
   }
   stdlog << " ...\n";
   LOG_END

   // ====== Set up socket ==================================================
   int  socketDescriptor;
   bool originalSocketDescriptor;

   if(previousFlow) {
      originalSocketDescriptor = false;
      socketDescriptor         = previousFlow->getSocketDescriptor();
      LOG_INFO
      stdlog << format("Flow #%u: connected %s socket %d",
                       flow->getFlowID(), getProtocolName(trafficSpec.Protocol),
                       socketDescriptor) << "\n";
      LOG_END
   }
   else {
      originalSocketDescriptor = true;
      switch(trafficSpec.Protocol) {
         case IPPROTO_SCTP:
            socketDescriptor = createAndBindSocket(remoteAddress.sa.sa_family, SOCK_STREAM, IPPROTO_SCTP, 0,
                                                   gLocalDataAddresses, (const sockaddr_union*)&gLocalDataAddressArray, false,
                                                   trafficSpec.BindV6Only);
           break;
         case IPPROTO_TCP:
            socketDescriptor = createAndBindSocket(remoteAddress.sa.sa_family, SOCK_STREAM, IPPROTO_TCP, 0,
                                                   gLocalDataAddresses, (const sockaddr_union*)&gLocalDataAddressArray, false,
                                                   trafficSpec.BindV6Only);
           break;
         case IPPROTO_UDP:
            socketDescriptor = createAndBindSocket(remoteAddress.sa.sa_family, SOCK_DGRAM, IPPROTO_UDP, 0,
                                                   gLocalDataAddresses, (const sockaddr_union*)&gLocalDataAddressArray, false,
                                                   trafficSpec.BindV6Only);
           break;
#if defined(HAVE_MPTCP)
         case IPPROTO_MPTCP:
            socketDescriptor = createAndBindSocket(remoteAddress.sa.sa_family, SOCK_STREAM, IPPROTO_MPTCP, 0,
                                                   gLocalDataAddresses, (const sockaddr_union*)&gLocalDataAddressArray, false,
                                                   trafficSpec.BindV6Only);
           break;
#endif
#if defined(HAVE_DCCP)
         case IPPROTO_DCCP:
            socketDescriptor = createAndBindSocket(remoteAddress.sa.sa_family, SOCK_DCCP, IPPROTO_DCCP, 0,
                                                   gLocalDataAddresses, (const sockaddr_union*)&gLocalDataAddressArray, false,
                                                   trafficSpec.BindV6Only);
           break;
#endif
#if defined(HAVE_QUIC)
         case IPPROTO_QUIC:
            socketDescriptor = createAndBindSocket(remoteAddress.sa.sa_family, SOCK_DGRAM, IPPROTO_QUIC, 0,
                                                   gLocalDataAddresses, (const sockaddr_union*)&gLocalDataAddressArray, false,
                                                   trafficSpec.BindV6Only);
           break;
#endif
         default:
            abort();

      }
      if(socketDescriptor < 0) {
         std::cerr << format("ERROR: Unable to create %s socket: %s!",
                             getProtocolName(trafficSpec.Protocol), strerror(errno)) << "\n";
         exit(1);
      }

      // ====== Establish connection ========================================
#if defined(HAVE_SCTP)
      if(trafficSpec.Protocol == IPPROTO_SCTP) {
#if defined(SCTP_PRSCTP)
         const int prSctpOption = 1;
         if(ext_setsockopt(socketDescriptor, IPPROTO_SCTP, SCTP_PRSCTP,
                           &prSctpOption, sizeof(prSctpOption)) < 0) {
            LOG_WARNING
            stdlog << format("Unable to enable PR-SCTP (SCTP_PRSCTP option) on SCTP socket %d: %s!",
                             socketDescriptor, strerror(errno)) << "\n";
            LOG_END
         }
#endif
         // ------ Set SCTP stream parameters--------------------------------
         sctp_initmsg initmsg;
         memset((char*)&initmsg, 0 ,sizeof(initmsg));
         initmsg.sinit_num_ostreams  = 65535;
         initmsg.sinit_max_instreams = 65535;
         if(ext_setsockopt(socketDescriptor, IPPROTO_SCTP, SCTP_INITMSG,
                           &initmsg, sizeof(initmsg)) < 0) {
            std::cerr << format("ERROR: Unable to configure INIT parameters (SCTP_INITMSG option) on SCTP socket %d: %s!",
                                socketDescriptor, strerror(errno)) << "\n";
            exit(1);
         }

         // ------ Enable SCTP events ---------------------------------------
         sctp_event_subscribe events;
         memset((char*)&events, 0 ,sizeof(events));
         events.sctp_data_io_event = 1;
         if(ext_setsockopt(socketDescriptor, IPPROTO_SCTP, SCTP_EVENTS,
                           &events, sizeof(events)) < 0) {
            std::cerr << format("ERROR: Unable to configure events (SCTP_EVENTS option) on SCTP socket %d: %s!",
                                socketDescriptor, strerror(errno)) << "\n";
            exit(1);
         }
      }
#endif

      if(flow->configureSocket(socketDescriptor) == false) {
         exit(1);
      }
      if(ext_connect(socketDescriptor, &destinationAddress.sa, getSocklen(&destinationAddress.sa)) < 0) {
         std::cerr << format("ERROR: Unable to connect %s socket %d: %s!",
                             getProtocolName(trafficSpec.Protocol), socketDescriptor, strerror(errno)) << "\n";
         exit(1);
      }

      LOG_TRACE
      stdlog << "okay <sd=" << socketDescriptor << ">\n";
      LOG_END

      // ====== QUIC handshake ==============================================
#if defined(HAVE_QUIC)
      if(trafficSpec.Protocol == IPPROTO_QUIC) {
         LOG_TRACE
         stdlog << "client handshake <sd=" << socketDescriptor
                << ", K="  << ((gQUICKey != nullptr) ? gQUICKey : "(none)")
                << ", C="  << ((gQUICCertificate != nullptr) ? gQUICCertificate : "(none)")
                << ", CA=" << ((gQUICCA != nullptr) ? gQUICCA : "(none)")
                << ", H="  << ((gQUICHostname != nullptr) ? gQUICHostname : "(none)")
                << ">\n";
         LOG_END

         if(quicClientHandshake(socketDescriptor,
                                ALPN_NETPERFMETER_DATA, gQUICHostname, gQUICCA,
                                gQUICCertificate, gQUICKey,
                                nullptr, 0, nullptr, nullptr) != 0) {
            exit(1);
         }
      }
#endif
   }

   // ====== Update flow with socket descriptor =============================
   flow->setSocketDescriptor(socketDescriptor, originalSocketDescriptor);

   return flow;
}


// ###### Configure TCP control socket keepalive options ####################
static bool configureTCPControlSocket(const int sd, const bool isMPTCP = false)
{
   const char* ctrlProto     = isMPTCP ? "MPTCP" : "TCP";
   const int   noDelayOption = 1;
   if(ext_setsockopt(sd, IPPROTO_TCP, TCP_NODELAY,
                     (const char*)&noDelayOption, sizeof(noDelayOption)) < 0) {
      LOG_ERROR
      stdlog << format("Unable to set TCP_NODELAY on %s control socket %d: %s!",
                       ctrlProto, sd, strerror(errno)) << "\n";
      LOG_END
      return false;
   }
   const int keepAliveOption = (gControlHBInterval > 0) ? 1 : 0;
   if(ext_setsockopt(sd, SOL_SOCKET, SO_KEEPALIVE,
                     (const char*)&keepAliveOption, sizeof(keepAliveOption)) < 0) {
      LOG_ERROR
      stdlog << format("Unable to set SO_KEEPALIVE on %s control socket %d: %s!",
                       ctrlProto, sd, strerror(errno)) << "\n";
      LOG_END
      return false;
   }
   if(gControlHBInterval == 0) {
      return true;
   }
#if defined(TCP_KEEPIDLE) && !defined(__GNU__)
   const int keepIdleOption = std::max(1, (int)gControlHBInterval / 1000);   // in s
   if(ext_setsockopt(sd, IPPROTO_TCP, TCP_KEEPIDLE,
                     (const char*)&keepIdleOption, sizeof(keepIdleOption)) < 0) {
      if((!isMPTCP) ||
         ((errno != ENOENT) && (errno != ENOPROTOOPT) && (errno != EOPNOTSUPP))) {
         LOG_ERROR
         stdlog << format("Unable to set TCP_KEEPIDLE on TCP control socket %d: %s!",
                          sd, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      LOG_WARNING
      stdlog << format("Unable to set TCP_KEEPIDLE on MPTCP control socket %d: %s!",
                       sd, strerror(errno)) << "\n";
      LOG_END
   }
#elif defined(__APPLE__) && defined(TCP_KEEPALIVE)
   const int keepIdleOption = std::max(1, (int)gControlHBInterval / 1000);   // in s
   if(ext_setsockopt(sd, IPPROTO_TCP, TCP_KEEPALIVE,
                     (const char*)&keepIdleOption, sizeof(keepIdleOption)) < 0) {
      LOG_ERROR
      stdlog << format("Unable to set TCP_KEEPALIVE on %s control socket %d: %s!",
                       ctrlProto, sd, strerror(errno)) << "\n";
      LOG_END
      return false;
   }
#else
   LOG_DEBUG
   stdlog << format("TCP_KEEPIDLE option is not supported on this platform (%s control socket %d); using system default.",
                    ctrlProto, sd) << "\n";
   LOG_END
#endif
#if defined(TCP_KEEPINTVL) && !defined(__GNU__)
   const int keepIntervalOption = std::max(1, (int)gControlHBInterval / 1000);   // in s
   if(ext_setsockopt(sd, IPPROTO_TCP, TCP_KEEPINTVL,
                     (const char*)&keepIntervalOption, sizeof(keepIntervalOption)) < 0) {
      if((!isMPTCP) ||
         ((errno != ENOENT) && (errno != ENOPROTOOPT) && (errno != EOPNOTSUPP))) {
         LOG_ERROR
         stdlog << format("Unable to set TCP_KEEPINTVL on TCP control socket %d: %s!",
                          sd, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      LOG_WARNING
      stdlog << format("Unable to set TCP_KEEPINTVL on MPTCP control socket %d: %s!",
                       sd, strerror(errno)) << "\n";
      LOG_END
   }
#else
   LOG_DEBUG
   stdlog << format("TCP_KEEPINTVL option is not supported on this platform (%s control socket %d); using system default.",
                    ctrlProto, sd) << "\n";
   LOG_END
#endif
#if defined(TCP_KEEPCNT) && !defined(__GNU__)
   const int keepCountOption = (int)gControlHBPathMaxRtx;
   if(ext_setsockopt(sd, IPPROTO_TCP, TCP_KEEPCNT,
                     (const char*)&keepCountOption, sizeof(keepCountOption)) < 0) {
      if((!isMPTCP) ||
         ((errno != ENOENT) && (errno != ENOPROTOOPT) && (errno != EOPNOTSUPP))) {
         LOG_ERROR
         stdlog << format("Unable to set TCP_KEEPCNT on TCP control socket %d: %s!",
                          sd, strerror(errno)) << "\n";
         LOG_END
         return false;
      }
      LOG_WARNING
      stdlog << format("Unable to set TCP_KEEPCNT on MPTCP control socket %d: %s!",
                       sd, strerror(errno)) << "\n";
      LOG_END
   }
#else
   LOG_DEBUG
   stdlog << format("TCP_KEEPCNT option is not supported on this platform (%s control socket %d); using system default.",
                    ctrlProto, sd) << "\n";
   LOG_END
#endif
   return true;
}


// ###### Initialize pollFD entry in main loop ##############################
static void addToPollFDs(pollfd* pollFDs, const int fd, nfds_t& n, int* index = nullptr)
{
   if(fd >= 0) {
      pollFDs[n].fd      = fd;
      pollFDs[n].events  = POLLIN;
      pollFDs[n].revents = 0;
      if(index) {
         *index = (int)n;
      }
      n++;
   }
}


// ###### Set blocking or non-blocking mode on a socket #####################
static void setSocketBlockingMode(const int sd, const bool blocking)
{
   if(sd >= 0) {
      const int flags = fcntl(sd, F_GETFL, 0);
      if(flags >= 0) {
         const int newFlags = blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK);
         if(newFlags != flags) {
            const int rc = fcntl(sd, F_SETFL, newFlags);
            (void)rc;
         }
      }
   }
}


// ###### Main loop #########################################################
static bool mainLoop(const bool               isActiveMode,
                     const unsigned long long stopAt)
{
   pollfd             fds[16 + gMessageReader.size()];
   nfds_t             n       = 0;
   int                tcpID   = -1;
#if defined(__OpenBSD__)
   int                tcp6ID  = -1;
#endif
#if defined(HAVE_MPTCP)
   int                mptcpID = -1;
#endif
   int                udpID   = -1;
#if defined(__OpenBSD__)
   int                udp6ID  = -1;
#endif
#if defined(HAVE_SCTP)
   int                sctpID  = -1;
#endif
#if defined(HAVE_DCCP)
   int                dccpID  = -1;
#endif
#if defined(HAVE_QUIC)
   int                quicID  = -1;
#endif
   unsigned long long now     = getMicroTime();
   std::map<int, pollfd*> pollFDIndex;


   // ====== Get parameters for poll() ======================================
   addToPollFDs((pollfd*)&fds, gTCPSocket,     n, &tcpID);
#if defined(__OpenBSD__)
   addToPollFDs((pollfd*)&fds, gTCP6Socket,    n, &tcp6ID);
#endif
#if defined(HAVE_MPTCP)
   addToPollFDs((pollfd*)&fds, gMPTCPSocket,   n, &mptcpID);
#endif
   addToPollFDs((pollfd*)&fds, gUDPSocket,     n, &udpID);
#if defined(__OpenBSD__)
   addToPollFDs((pollfd*)&fds, gUDP6Socket,    n, &udp6ID);
#endif
#if defined(HAVE_SCTP)
   addToPollFDs((pollfd*)&fds, gSCTPSocket,    n, &sctpID);
#endif
#if defined(HAVE_DCCP)
   addToPollFDs((pollfd*)&fds, gDCCPSocket,    n, &dccpID);
#endif
#if defined(HAVE_QUIC)
   addToPollFDs((pollfd*)&fds, gQUICSocket,    n, &quicID);
#endif
   int    controlFDSet[gMessageReader.size()];
   size_t controlFDs         = gMessageReader.getAllSDs((int*)&controlFDSet, sizeof(controlFDSet) / sizeof(int));
   bool   hasBufferedControl = false;
   const int controlIDMin    = (int)n;
   for(size_t i = 0; i < controlFDs; i++) {
      addToPollFDs((pollfd*)&fds, controlFDSet[i], n, nullptr);
      if(gMessageReader.hasReadyMessage(controlFDSet[i])) {
         hasBufferedControl = true;
      }
   }
   const int controlIDMax = (int)n - 1;


   // ====== Use poll() to wait for events ==================================
   const int timeout = hasBufferedControl ? 0 :
                       pollTimeout(now, 2,
                                   stopAt,
                                   now + 1000000);

   // printf("timeout=%d\n",timeout);
   const int result = ext_poll((pollfd*)&fds, n, timeout);
   // printf("result=%d\n",result);


   // ====== Handle socket events ===========================================
   now = getMicroTime();   // Get current time.
   if((result > 0) || hasBufferedControl) {

      // ====== Incoming control message ====================================
      int controlID;
      for(controlID = controlIDMin; controlID <= controlIDMax; controlID++) {
         const bool hasBuffered = gMessageReader.hasReadyMessage(fds[controlID].fd);
         if((fds[controlID].revents & (POLLIN|POLLERR|POLLHUP|POLLNVAL)) || hasBuffered) {
            if( (isActiveMode == false) &&
                (fds[controlID].fd == gControlSocket) ) {
               sockaddr_union peerAddr;
               socklen_t      peerAddrLen = sizeof(peerAddr);
               memset(&peerAddr, 0, sizeof(peerAddr));
               const int newSD = ext_accept(gControlSocket, &peerAddr.sa, &peerAddrLen);
               if(newSD >= 0) {
                  setSocketBlockingMode(newSD, true);
                  const std::string peerStr =
                     resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
                  LOG_TRACE
                  stdlog << format("Accept on SCTP control socket %d -> new control connection %d from %s",
                                   gControlSocket, newSD, peerStr.c_str()) << "\n";
                  LOG_END
#if defined(HAVE_SCTP)
                  sctp_sndrcvinfo sinfo;
                  memset(&sinfo, 0, sizeof(sinfo));
                  sinfo.sinfo_ppid = htobe32(PPID_NETPERFMETER_CONTROL);
                  if(ext_setsockopt(newSD, IPPROTO_SCTP, SCTP_DEFAULT_SEND_PARAM,
                                    &sinfo, sizeof(sinfo)) < 0) {
                     LOG_WARNING
                     stdlog << format("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket %d: %s!",
                                      newSD, strerror(errno)) << "\n";
                     LOG_END
                  }
#endif
                  gMessageReader.registerSocket(IPPROTO_SCTP, newSD, true, 65535,
                                                (peerAddrLen > 0) ? &peerAddr : nullptr);
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  stdlog << format("Accept on SCTP control socket %d failed: %s!",
                                   gControlSocket, strerror(errno)) << "\n";
                  LOG_END
               }
            }
            else if( (isActiveMode == false) &&
                     (fds[controlID].fd == gControlSocketTCP) ) {
               sockaddr_union peerAddr;
               socklen_t      peerAddrLen = sizeof(peerAddr);
               memset(&peerAddr, 0, sizeof(peerAddr));
               const int ctrlProto =
#if defined(HAVE_MPTCP)
                  gPassiveControlMPTCP ? IPPROTO_MPTCP :
#endif
                  IPPROTO_TCP;
               const char* ctrlProtoName = getProtocolName(ctrlProto);
               const int   newSD         = ext_accept(gControlSocketTCP, &peerAddr.sa, &peerAddrLen);
               if(newSD >= 0) {
                  setSocketBlockingMode(newSD, true);
                  const std::string peerStr =
                     resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
                  LOG_TRACE
                  stdlog << format("Accept on %s control socket %d -> new control connection %d from %s",
                                   ctrlProtoName, gControlSocketTCP, newSD, peerStr.c_str()) << "\n";
                  LOG_END
                  if(configureTCPControlSocket(newSD
#if defined(HAVE_MPTCP)
                                               , gPassiveControlMPTCP
#endif
                                              )) {
                     gMessageReader.registerSocket(ctrlProto, newSD, true, 65535,
                                                   (peerAddrLen > 0) ? &peerAddr : nullptr);
                  }
                  else {
                     ext_close(newSD);
                  }
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  stdlog << format("Accept on %s control socket %d failed: %s!",
                                   ctrlProtoName, gControlSocketTCP, strerror(errno)) << "\n";
                  LOG_END
               }
            }
#if defined(__OpenBSD__)
            else if( (isActiveMode == false) &&
                     (fds[controlID].fd == gControlSocketTCP6) ) {
               sockaddr_union peerAddr;
               socklen_t      peerAddrLen = sizeof(peerAddr);
               memset(&peerAddr, 0, sizeof(peerAddr));
               const int newSD = ext_accept(gControlSocketTCP6, &peerAddr.sa, &peerAddrLen);
               if(newSD >= 0) {
                  setSocketBlockingMode(newSD, true);
                  const std::string peerStr =
                     resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
                  LOG_TRACE
                  stdlog << format("Accept on TCP6 control socket %d -> new control connection %d from %s",
                                   gControlSocketTCP6, newSD, peerStr.c_str()) << "\n";
                  LOG_END
                  const int ctrlProto =
#if defined(HAVE_MPTCP)
                     gPassiveControlMPTCP ? IPPROTO_MPTCP :
#endif
                     IPPROTO_TCP;
                  if(configureTCPControlSocket(newSD
#if defined(HAVE_MPTCP)
                                               , gPassiveControlMPTCP
#endif
                                              )) {
                     gMessageReader.registerSocket(ctrlProto, newSD, true, 65535,
                                                   (peerAddrLen > 0) ? &peerAddr : nullptr);
                  }
                  else {
                     ext_close(newSD);
                  }
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  stdlog << format("Accept on TCP6 control socket %d failed: %s!",
                                   gControlSocketTCP6, strerror(errno)) << "\n";
                  LOG_END
               }
            }
#endif
#if defined(HAVE_QUIC)
            else if( (isActiveMode == false) &&
                     (fds[controlID].fd == gControlSocketQUIC) ) {
               sockaddr_union peerAddr;
               socklen_t      peerAddrLen = sizeof(peerAddr);
               memset(&peerAddr, 0, sizeof(peerAddr));
               const int newSD = ext_accept(gControlSocketQUIC, &peerAddr.sa, &peerAddrLen);
               if(newSD >= 0) {
                  setSocketBlockingMode(newSD, true);
                  const std::string peerStr =
                     resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
                  LOG_TRACE
                  stdlog << format("Accept on QUIC control socket %d -> new control connection %d from %s",
                                   gControlSocketQUIC, newSD, peerStr.c_str()) << "\n";
                  LOG_END

                  uint8_t      sessionKey[64];
                  unsigned int sessionKeyLength = sizeof(sessionKey);
                  if(ext_getsockopt(newSD,
                                    SOL_QUIC, QUIC_SOCKOPT_SESSION_TICKET,
                                    &sessionKey, &sessionKeyLength) == 0) {
                     configureQuicControlSocket(newSD, gControlHBInterval, gControlHBAssocMaxRtx);
                     if(quicServerHandshake(newSD, ALPN_NETPERFMETER_CONTROL,
                                            gQUICCA, gQUICCertificate, gQUICKey,
                                            sessionKey, sessionKeyLength) == 0) {
                        quicRegisterControlSocket(newSD, false);
                        gMessageReader.registerSocket(IPPROTO_QUIC, newSD, true, 65535,
                                                      (peerAddrLen > 0) ? &peerAddr : nullptr);
                     }
                     else {
                        LOG_WARNING
                        stdlog << format("QUIC handshake failed on incoming QUIC control socket %d from %s!",
                                         newSD, peerStr.c_str()) << "\n";
                        LOG_END
                        ext_close(newSD);
                     }
                  }
                  else {
                     LOG_WARNING
                     stdlog << format("getsockopt(QUIC_SOCKOPT_SESSION_TICKET): %s\n", strerror(errno));
                     LOG_END
                     ext_close(newSD);
                  }
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  stdlog << format("Accept on QUIC control socket %d failed: %s!",
                                   gControlSocketQUIC, strerror(errno)) << "\n";
                  LOG_END
               }
            }
#endif
            else {
               int soError = 0;
#if defined(__NetBSD__) && defined(HAVE_SCTP)
               if(gMessageReader.getSocketProtocol(fds[controlID].fd) == IPPROTO_SCTP) {
                  socklen_t soErrorLen = sizeof(soError);
                  if(ext_getsockopt(fds[controlID].fd, SOL_SOCKET, SO_ERROR,
                                    &soError, &soErrorLen) < 0) {
                     soError = errno;
                  }
               }
#endif
               const bool socketBroken =
                  (!hasBuffered) &&
                  ((soError != 0) ||
                   (fds[controlID].revents & (POLLERR|POLLNVAL)) ||
                   ((fds[controlID].revents & POLLHUP) && !(fds[controlID].revents & POLLIN)));
               bool controlOkay = !socketBroken;
               if(controlOkay) {
                  do {
                     controlOkay = handleNetPerfMeterControlMessage(&gMessageReader, fds[controlID].fd);
                  } while(controlOkay && gMessageReader.hasReadyMessage(fds[controlID].fd));
               }

               if(!controlOkay) {
                  if(isActiveMode) {
                     handleControlAssocShutdown(fds[controlID].fd);
#if defined(HAVE_QUIC)
                     quicDeregisterControlSocket(fds[controlID].fd);
#endif
                     return false;
                  }
                  // Make sure to deregister all flows belonging to this
                  // control connection!
                  handleControlAssocShutdown(fds[controlID].fd);
#if defined(HAVE_QUIC)
                  quicDeregisterControlSocket(fds[controlID].fd);
#endif
                  gMessageReader.deregisterSocket(fds[controlID].fd);
                  ext_close(fds[controlID].fd);
               }
            }
         }
      }

      // ====== Incoming data message =======================================
      if( (tcpID >= 0) && (fds[tcpID].revents & (POLLIN|POLLERR)) ) {
         sockaddr_union peerAddr;
         socklen_t      peerAddrLen = sizeof(peerAddr);
         memset(&peerAddr, 0, sizeof(peerAddr));
         const int newSD = ext_accept(gTCPSocket, &peerAddr.sa, &peerAddrLen);
         if(newSD >= 0) {
            setSocketBlockingMode(newSD, true);
            const std::string peerStr =
               resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
            LOG_TRACE
            stdlog << format("Accept on TCP data socket %d -> new TCP data connection %d from %s",
                             gTCPSocket, newSD, peerStr.c_str()) << "\n";
            LOG_END
            FlowManager::getFlowManager()->addUnidentifiedSocket(
               IPPROTO_TCP, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
         }
      }
#if defined(__OpenBSD__)
      if( (tcp6ID >= 0) && (fds[tcp6ID].revents & (POLLIN|POLLERR)) ) {
         sockaddr_union peerAddr;
         socklen_t      peerAddrLen = sizeof(peerAddr);
         memset(&peerAddr, 0, sizeof(peerAddr));
         const int newSD = ext_accept(gTCP6Socket, &peerAddr.sa, &peerAddrLen);
         if(newSD >= 0) {
            setSocketBlockingMode(newSD, true);
            const std::string peerStr =
               resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
            LOG_TRACE
            stdlog << format("Accept on TCP6 data socket %d -> new TCP6 data connection %d from %s",
                             gTCP6Socket, newSD, peerStr.c_str()) << "\n";
            LOG_END
            FlowManager::getFlowManager()->addUnidentifiedSocket(
               IPPROTO_TCP, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
         }
      }
#endif
#if defined(HAVE_MPTCP)
      if( (mptcpID >= 0) && (fds[mptcpID].revents & (POLLIN|POLLERR)) ) {
         sockaddr_union peerAddr;
         socklen_t      peerAddrLen = sizeof(peerAddr);
         memset(&peerAddr, 0, sizeof(peerAddr));
         const int newSD = ext_accept(gMPTCPSocket, &peerAddr.sa, &peerAddrLen);
         if(newSD >= 0) {
            setSocketBlockingMode(newSD, true);
            const std::string peerStr =
               resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
            LOG_TRACE
            stdlog << format("Accept on MPTCP data socket %d -> new MPTCP data connection %d from %s",
                             gMPTCPSocket, newSD, peerStr.c_str()) << "\n";
            LOG_END
            FlowManager::getFlowManager()->addUnidentifiedSocket(
               IPPROTO_MPTCP, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
         }
      }
#endif
      if( (udpID >= 0) && (fds[udpID].revents & (POLLIN|POLLERR)) ) {
         FlowManager::getFlowManager()->lock();
         handleNetPerfMeterData(isActiveMode, now, IPPROTO_UDP, gUDPSocket);
         FlowManager::getFlowManager()->unlock();
      }
#if defined(__OpenBSD__)
      if( (udp6ID >= 0) && (fds[udp6ID].revents & (POLLIN|POLLERR)) ) {
         FlowManager::getFlowManager()->lock();
         handleNetPerfMeterData(isActiveMode, now, IPPROTO_UDP, gUDP6Socket);
         FlowManager::getFlowManager()->unlock();
      }
#endif
#if defined(HAVE_SCTP)
      if( (sctpID >= 0) && (fds[sctpID].revents & (POLLIN|POLLERR)) ) {
         sockaddr_union peerAddr;
         socklen_t      peerAddrLen = sizeof(peerAddr);
         memset(&peerAddr, 0, sizeof(peerAddr));
         const int newSD = ext_accept(gSCTPSocket, &peerAddr.sa, &peerAddrLen);
         if(newSD >= 0) {
            setSocketBlockingMode(newSD, true);
            const std::string peerStr =
               resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
            LOG_TRACE
            stdlog << format("Accept on SCTP data socket %d -> new SCTP data connection %d from %s",
                             gSCTPSocket, newSD, peerStr.c_str()) << "\n";
            LOG_END
            FlowManager::getFlowManager()->addUnidentifiedSocket(
               IPPROTO_SCTP, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
         }
      }
#endif
#if defined(HAVE_DCCP)
      if( (dccpID >= 0) && (fds[dccpID].revents & (POLLIN|POLLERR)) ) {
         sockaddr_union peerAddr;
         socklen_t      peerAddrLen = sizeof(peerAddr);
         memset(&peerAddr, 0, sizeof(peerAddr));
         const int newSD = ext_accept(gDCCPSocket, &peerAddr.sa, &peerAddrLen);
         if(newSD >= 0) {
            setSocketBlockingMode(newSD, true);
            const std::string peerStr =
               resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
            LOG_TRACE
            stdlog << format("Accept on DCCP data socket %d -> new DCCP data connection %d from %s",
                             gDCCPSocket, newSD, peerStr.c_str()) << "\n";
            LOG_END
            FlowManager::getFlowManager()->addUnidentifiedSocket(
               IPPROTO_DCCP, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
         }
      }
#endif
#if defined(HAVE_QUIC)
      if( (quicID >= 0) && (fds[quicID].revents & (POLLIN|POLLERR)) ) {
         sockaddr_union peerAddr;
         socklen_t      peerAddrLen = sizeof(peerAddr);
         memset(&peerAddr, 0, sizeof(peerAddr));
         const int newSD = ext_accept(gQUICSocket, &peerAddr.sa, &peerAddrLen);
         if(newSD >= 0) {
            setSocketBlockingMode(newSD, true);
            const std::string peerStr =
               resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
            LOG_TRACE
            stdlog << format("Accept on QUIC data socket %d -> new QUIC data connection %d from %s",
                             gQUICSocket, newSD, peerStr.c_str()) << "\n";
            LOG_END
            LOG_TRACE
            stdlog << "server handshake <sd=" << newSD
                   << ", K="  << ((gQUICKey != nullptr) ? gQUICKey : "(none)")
                   << ", C="  << ((gQUICCertificate != nullptr) ? gQUICCertificate : "(none)")
                   << ", CA=" << ((gQUICCA != nullptr) ? gQUICCA : "(none)")
                   << ">\n";
            LOG_END

            uint8_t      sessionKey[64];
            unsigned int sessionKeyLength = sizeof(sessionKey);
            if(ext_getsockopt(newSD,
                              SOL_QUIC, QUIC_SOCKOPT_SESSION_TICKET,
                              &sessionKey, &sessionKeyLength) == 0) {
               configureQuicKeepAlive(newSD, 15000ULL, 0ULL, true);
               if(quicServerHandshake(newSD, ALPN_NETPERFMETER_DATA,
                                      gQUICCA, gQUICCertificate, gQUICKey,
                                      sessionKey, sessionKeyLength) == 0) {
                  FlowManager::getFlowManager()->addUnidentifiedSocket(
                     IPPROTO_QUIC, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
               }
               else {
                  LOG_WARNING
                  stdlog << format("QUIC handshake failed on incoming QUIC data socket %d from %s!",
                                   newSD, peerStr.c_str()) << "\n";
                  LOG_END
                  ext_close(newSD);
               }
            }
            else {
               LOG_WARNING
               stdlog << format("getsockopt(QUIC_SOCKOPT_SESSION_TICKET): %s\n", strerror(errno));
               LOG_END
               ext_close(newSD);
            }
         }
      }
#endif

   }

   // ====== Stop-time reached ==============================================
   if(now >= stopAt) {
      gStopTimeReached = true;
   }
   return true;
}



// ###### Passive Mode ######################################################
static void passiveMode(const uint16_t localPort)
{
   // ====== Print global parameters ========================================
   printGlobalParameters();
   setControlOperationTimeout(gControlHBInterval, gControlHBAssocMaxRtx);

   // ====== Test for problems ==============================================
   sockaddr_union testAddress;
   assure(string2address("172.17.0.1:0", &testAddress));
   int testSD = createAndBindSocket(AF_INET, SOCK_STREAM, IPPROTO_SCTP, 0, 1,
                                    &testAddress, true, false);
   if(testSD >= 0) {
      LOG_WARNING
      stdlog << "WARNING: This machine seems to have an interface with address 172.17.0.1! This is typically used by Docker setups. If you connect from another machine having the same configuration, in an environment with only private addresses SCTP may try to use this address -> OOTB ABORT." << "\n";
      LOG_END
      ext_close(testSD);
   }

   // ====== Initialize QUIC control socket =================================
#if defined(HAVE_QUIC)
   if(gPassiveControlQUIC && (gQUICCertificate != nullptr) && (gQUICKey != nullptr)) {
      gControlSocketQUIC = createAndBindSocket(AF_UNSPEC, SOCK_DGRAM, IPPROTO_QUIC,
                                               localPort + 1,
                                               gLocalControlAddresses,
                                               (const sockaddr_union*)&gLocalControlAddressArray,
                                               false, gBindV6Only);
      if(gControlSocketQUIC < 0) {
         LOG_INFO
         stdlog << format("QUIC is unavailable (%s); disabling QUIC control socket on port %d!",
                          strerror(errno), localPort + 1) << "\n";
         LOG_END
      }
      else {
         if(ext_setsockopt(gControlSocketQUIC, SOL_QUIC, QUIC_SOCKOPT_ALPN,
                           ALPN_NETPERFMETER_CONTROL, strlen(ALPN_NETPERFMETER_CONTROL)) < 0) {
            LOG_FATAL
            stdlog << format("Unable to configure QUIC ALPN (QUIC_SOCKOPT_ALPN option) on QUIC control socket %d: %s!",
                             gControlSocketQUIC, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         if(!configureQuicControlSocket(gControlSocketQUIC, gControlHBInterval, gControlHBAssocMaxRtx)) {
            LOG_WARNING
            stdlog << format("Unable to configure idle timeout on QUIC control socket %d: %s!",
                             gControlSocketQUIC, strerror(errno)) << "\n";
            LOG_END
         }
         if(ext_listen(gControlSocketQUIC, 100) < 0) {
            LOG_FATAL
            stdlog << format("Unable to enable listening on QUIC control socket %d: %s!",
                             gControlSocketQUIC, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         gMessageReader.registerSocket(IPPROTO_QUIC, gControlSocketQUIC);
      }
   }
#endif

   // ====== Initialize SCTP control socket =================================
#if defined(HAVE_SCTP)
   if(gPassiveControlSCTP) {
      gControlSocket = createAndBindSocket(AF_UNSPEC, SOCK_STREAM, IPPROTO_SCTP,
                                           localPort + 1,
                                           gLocalControlAddresses,
                                           (const sockaddr_union*)&gLocalControlAddressArray,
                                           true, gBindV6Only);
      if(gControlSocket >= 0) {
         // ------ Set default send parameters ---------------------------------
         sctp_sndrcvinfo sinfo;
         memset(&sinfo, 0, sizeof(sinfo));
         sinfo.sinfo_ppid = htobe32(PPID_NETPERFMETER_CONTROL);
         if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_DEFAULT_SEND_PARAM,
                           &sinfo, sizeof(sinfo)) < 0) {
            if(errno != ENOENT) {
               LOG_FATAL
               stdlog << format("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket %d: %s!",
                                gControlSocket, strerror(errno)) << "\n";
               LOG_END_FATAL
            }
         }

         // ------ Set default peer parameters ---------------------------------
         struct sctp_paddrparams params;
         memset(&params, 0, sizeof(params));
         params.spp_assoc_id          = SCTP_FUTURE_ASSOC;
         params.spp_address.ss_family = checkIPv6() ? AF_INET6 : AF_INET;
         if(gControlHBInterval == 0) {
#if defined(SPP_HB_DISABLE)
            params.spp_flags          = SPP_HB_DISABLE;
#endif
         }
         else {
#if defined(SPP_HB_ENABLE)
            params.spp_flags          = SPP_HB_ENABLE;
#endif
            params.spp_hbinterval     = gControlHBInterval;
         }
         params.spp_pathmaxrxt        = gControlHBPathMaxRtx;
         if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_PEER_ADDR_PARAMS,
                           &params, sizeof(params)) < 0) {
            LOG_WARNING
            stdlog << format("Unable to enable heartbeats (SCTP_PEER_ADDR_PARAMS option) on SCTP control socket %d: %s!",
                             gControlSocket, strerror(errno)) << "\n";
            LOG_END
         }

         sctp_assocparams assocparams;
         memset(&assocparams, 0, sizeof(assocparams));
         assocparams.sasoc_assoc_id   = SCTP_FUTURE_ASSOC;
         assocparams.sasoc_asocmaxrxt = gControlHBAssocMaxRtx;
         if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_ASSOCINFO, &assocparams, sizeof(assocparams)) < 0) {
            LOG_WARNING
            stdlog << format("Unable to configure retransmissions (SCTP_ASSOCINFO option) on SCTP control socket %d: %s!",
                             gControlSocket, strerror(errno)) << "\n";
            LOG_END
         }

         const int noDelayOption = 1;
         if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_NODELAY,
                           (const char*)&noDelayOption, sizeof(noDelayOption)) < 0) {
            LOG_ERROR
            stdlog << format("Unable to set SCTP_NODELAY on SCTP control socket %d: %s!",
                             gControlSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }

         // ------ Enable SCTP events ------------------------------------------
         sctp_event_subscribe events;
         memset((char*)&events, 0 ,sizeof(events));
         events.sctp_data_io_event     = 1;
         events.sctp_association_event = 1;
         if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_EVENTS, &events, sizeof(events)) < 0) {
            LOG_FATAL
            stdlog << format("Unable to configure events (SCTP_EVENTS option) on SCTP socket %d: %s!",
                             gControlSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }

         gMessageReader.registerSocket(IPPROTO_SCTP, gControlSocket);
      }
      else {
         if( ((errno != EPROTONOSUPPORT) && (errno != EAFNOSUPPORT)) ||
             ((gPassiveControlTCP == false)
#if defined(HAVE_QUIC)
              && (gControlSocketQUIC < 0)
#endif
             ) ) {
            LOG_FATAL
            stdlog << format("Unable to create and bind SCTP control socket on port %d: %s!",
                             localPort + 1, strerror(errno)) << "\n";
            if(errno == EPROTONOSUPPORT) {
               stdlog << "SCTP is not available => Try -y|--control-over-tcp for control over TCP!\n";
            }
            LOG_END_FATAL
         }
         LOG_WARNING
         stdlog << "WARNING: SCTP is not available => no control connections via SCTP possible!\n"
                   "SCTP can be disabled by -X|--no-control-over-sctp.\n";
         LOG_END
      }
   }
#endif

   // ====== Initialize TCP/MPTCP control socket ============================
   if(gPassiveControlTCP) {
      const int tcpControlProto =
#if defined(HAVE_MPTCP)
         (gPassiveControlMPTCP) ? IPPROTO_MPTCP :
#endif
         IPPROTO_TCP;
      gControlSocketTCP = createAndBindSocket(
#if defined(__OpenBSD__)
                                              (gLocalControlAddresses > 0) ? gLocalControlAddressArray[0].sa.sa_family : AF_INET,
#else
                                              AF_UNSPEC,
#endif
                                              SOCK_STREAM,
                                              tcpControlProto,
                                              localPort + 1,
                                              gLocalControlAddresses,
                                              (const sockaddr_union*)&gLocalControlAddressArray,
                                              true, gBindV6Only);
      if(gControlSocketTCP < 0) {
         LOG_FATAL
         stdlog << format("Unable to create and bind %s control socket on port %d: %s!",
                          getProtocolName(tcpControlProto),
                          localPort + 1, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

      gMessageReader.registerSocket(tcpControlProto, gControlSocketTCP);

#if defined(__OpenBSD__)
      if(gLocalControlAddresses == 0) {
         gControlSocketTCP6 = createAndBindSocket(AF_INET6,
                                                  SOCK_STREAM,
                                                  tcpControlProto,
                                                  localPort + 1,
                                                  gLocalControlAddresses,
                                                  (const sockaddr_union*)&gLocalControlAddressArray,
                                                  true, gBindV6Only);
         if(gControlSocketTCP6 < 0) {
            LOG_FATAL
            stdlog << format("Unable to create and bind TCP6 control socket on port %d: %s!",
                             localPort + 1, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         gMessageReader.registerSocket(tcpControlProto, gControlSocketTCP6);
      }
#endif
   }

   if( (gControlSocket < 0) &&
       (gControlSocketTCP < 0)
#if defined(__OpenBSD__)
       && (gControlSocketTCP6 < 0)
#endif
#if defined(HAVE_QUIC)
       && (gControlSocketQUIC < 0)
#endif
     ) {
      LOG_FATAL
      stdlog << format("Unable to create any control socket on port %d!",
                       localPort + 1) << "\n";
      LOG_END_FATAL
   }

   // ====== Initialize data socket for each protocol =======================

   // ------ TCP ------------------------------------------------------------
   gTCPSocket = createAndBindSocket(
#if defined(__OpenBSD__)
                                    (gLocalDataAddresses > 0) ? gLocalDataAddressArray[0].sa.sa_family : AF_INET,
#else
                                    AF_UNSPEC,
#endif
                                    SOCK_STREAM, IPPROTO_TCP, localPort,
                                    gLocalDataAddresses,
                                    (const sockaddr_union*)&gLocalDataAddressArray,
                                    true, gBindV6Only);
   if(gTCPSocket < 0) {
      LOG_FATAL
      stdlog << format("Unable to create and bind TCP socket on port %d: %s!",
                       localPort, strerror(errno)) << "\n";
      LOG_END_FATAL
   }
   if(setBufferSizes(gTCPSocket, IPPROTO_TCP, gSndBufSize, gRcvBufSize) == false) {
      LOG_FATAL
      stdlog << format("Unable to configure buffer sizes on TCP socket %d: %s!",
                       gTCPSocket, strerror(errno)) << "\n";
      LOG_END_FATAL
   }
#if defined(__OpenBSD__)
   if(gLocalDataAddresses == 0) {
      gTCP6Socket = createAndBindSocket(AF_INET6, SOCK_STREAM, IPPROTO_TCP, localPort,
                                        gLocalDataAddresses,
                                        (const sockaddr_union*)&gLocalDataAddressArray,
                                        true, gBindV6Only);
      if(gTCP6Socket < 0) {
         LOG_FATAL
         stdlog << format("Unable to create and bind TCP6 socket on port %d: %s!",
                          localPort, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
      if(setBufferSizes(gTCP6Socket, IPPROTO_TCP, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         stdlog << format("Unable to configure buffer sizes on TCP6 socket %d: %s!",
                          gTCP6Socket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif

   // ------ MPTCP ----------------------------------------------------------
#if defined(HAVE_MPTCP)
   gMPTCPSocket = createAndBindSocket(AF_UNSPEC, SOCK_STREAM, IPPROTO_MPTCP, localPort - 1,
                                      gLocalDataAddresses,
                                      (const sockaddr_union*)&gLocalDataAddressArray,
                                      true, gBindV6Only);
   if(gMPTCPSocket < 0) {
      LOG_DEBUG
      stdlog << format("MPTCP is unavailable (%s); disabling MPTCP socket on port %d!",
                       strerror(errno), localPort - 1) << "\n";
      LOG_END
   }
   else {
      if(setBufferSizes(gMPTCPSocket, IPPROTO_MPTCP, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         stdlog << format("Unable to configure buffer sizes on MPTCP socket %d: %s!",
                          gMPTCPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif

   // ------ UDP ------------------------------------------------------------
   gUDPSocket = createAndBindSocket(
#if defined(__OpenBSD__)
                                    (gLocalDataAddresses > 0) ? gLocalDataAddressArray[0].sa.sa_family : AF_INET,
#else
                                    AF_UNSPEC,
#endif
                                    SOCK_DGRAM, IPPROTO_UDP, localPort,
                                    gLocalDataAddresses,
                                    (const sockaddr_union*)&gLocalDataAddressArray,
                                    true, gBindV6Only);
   if(gUDPSocket < 0) {
      LOG_FATAL
      stdlog << format("ERROR: Unable to create and bind UDP socket on port %d - %s!\n",
                       localPort, strerror(errno));
      LOG_END_FATAL
   }
   // NOTE: For connection-less UDP, the FlowManager takes care of the socket!
   FlowManager::getFlowManager()->addUnidentifiedSocket(IPPROTO_UDP, gUDPSocket);
#if defined(__OpenBSD__)
   if(gLocalDataAddresses == 0) {
      gUDP6Socket = createAndBindSocket(AF_INET6,
                                        SOCK_DGRAM, IPPROTO_UDP, localPort,
                                        gLocalDataAddresses,
                                        (const sockaddr_union*)&gLocalDataAddressArray,
                                        true, gBindV6Only);
      if(gUDP6Socket < 0) {
         LOG_FATAL
         stdlog << format("ERROR: Unable to create and bind UDP6 socket on port %d - %s!\n",
                          localPort, strerror(errno));
         LOG_END_FATAL
      }
      // NOTE: For connection-less UDP, the FlowManager takes care of the socket!
      FlowManager::getFlowManager()->addUnidentifiedSocket(IPPROTO_UDP, gUDP6Socket);
   }
#endif

   // ------ DCCP -----------------------------------------------------------
#if defined(HAVE_DCCP)
   gDCCPSocket = createAndBindSocket(AF_UNSPEC, SOCK_DCCP, IPPROTO_DCCP, localPort,
                                     gLocalDataAddresses,
                                     (const sockaddr_union*)&gLocalDataAddressArray,
                                     true, gBindV6Only);
   if(gDCCPSocket < 0) {
      LOG_INFO
      stdlog << format("DCCP is unavailable (%s); disabling DCCP socket on port %d!",
                       strerror(errno), localPort) << "\n";
      LOG_END
   }
   else {
      const uint32_t service[1] = { htobe32(SC_NETPERFMETER_DATA) };
      if(ext_setsockopt(gDCCPSocket, SOL_DCCP, DCCP_SOCKOPT_SERVICE, &service, sizeof(service)) < 0) {
         LOG_FATAL
         stdlog << format("Unable to configure DCCP service code %u (DCCP_SOCKOPT_SERVICE option) on DCCP socket %d: %s!",
                          (unsigned int)be32toh(service[0]), gDCCPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
      if(setBufferSizes(gDCCPSocket, IPPROTO_DCCP, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         stdlog << format("Unable to configure buffer sizes on DCCP socket %d: %s!",
                          gDCCPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
      const int txQlen = 128;
      if(ext_setsockopt(gDCCPSocket, SOL_DCCP, DCCP_SOCKOPT_QPOLICY_TXQLEN, &txQlen, sizeof(txQlen)) < 0) {
         LOG_WARNING
         stdlog << format("Unable to configure DCCP TX queue length %d (DCCP_SOCKOPT_QPOLICY_TXQLEN option) on DCCP socket %d: %s!",
                          txQlen, gDCCPSocket, strerror(errno)) << "\n";
         LOG_END
      }
   }
#endif

   // ------ QUIC -----------------------------------------------------------
#if defined(HAVE_QUIC)
   if((gQUICCertificate != nullptr) && (gQUICKey != nullptr)) {
      gQUICSocket = createAndBindSocket(AF_UNSPEC, SOCK_DGRAM, IPPROTO_QUIC, localPort - 1,
                                        gLocalDataAddresses, (const sockaddr_union*)&gLocalDataAddressArray, false, gBindV6Only);
      // NOTE: It is necessary to set the ALPN before enabling the listening mode!
      if(gQUICSocket < 0) {
         LOG_INFO
         stdlog << format("QUIC is unavailable (%s); disabling QUIC socket on port %d!",
                          strerror(errno), localPort - 1) << "\n";
         LOG_END
      }
      else {
         if(ext_setsockopt(gQUICSocket, SOL_QUIC, QUIC_SOCKOPT_ALPN,
                           ALPN_NETPERFMETER_DATA, strlen(ALPN_NETPERFMETER_DATA)) < 0) {
            LOG_FATAL
            stdlog << format("Unable to configure QUIC ALPN (QUIC_SOCKOPT_ALPN option) on QUIC socket %d: %s!",
                             gQUICSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         if(setBufferSizes(gQUICSocket, IPPROTO_QUIC, gSndBufSize, gRcvBufSize) == false) {
            LOG_FATAL
            stdlog << format("Unable to configure buffer sizes on QUIC socket %d: %s!",
                             gQUICSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         configureQuicKeepAlive(gQUICSocket, 15000ULL, 0ULL, true);
         if(ext_listen(gQUICSocket, 100) < 0) {
            LOG_FATAL
            stdlog << format("Unable to enable listening on QUIC socket %d: %s!",
                             gQUICSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
      }
   }
#endif

   // ------ SCTP -----------------------------------------------------------
#if defined(HAVE_SCTP)
   gSCTPSocket = createAndBindSocket(AF_UNSPEC, SOCK_STREAM, IPPROTO_SCTP, localPort,
                                     gLocalDataAddresses,
                                     (const sockaddr_union*)&gLocalDataAddressArray,
                                     false, gBindV6Only);
   if(gSCTPSocket >= 0) {
#if defined(SCTP_PRSCTP)
      const int prSctpOption = 1;
      if(ext_setsockopt(gSCTPSocket, IPPROTO_SCTP, SCTP_PRSCTP,
                        &prSctpOption, sizeof(prSctpOption)) < 0) {
         LOG_WARNING
         stdlog << format("Unable to enable PR-SCTP (SCTP_PRSCTP option) on SCTP socket %d: %s!",
                          gSCTPSocket, strerror(errno)) << "\n";
         LOG_END
      }
#endif

      // ------ Set SCTP stream parameters-----------------------------------
      sctp_initmsg initmsg;
      memset((char*)&initmsg, 0 ,sizeof(initmsg));
      initmsg.sinit_num_ostreams  = 65535;
      initmsg.sinit_max_instreams = 65535;
      if(ext_setsockopt(gSCTPSocket, IPPROTO_SCTP, SCTP_INITMSG,
                        &initmsg, sizeof(initmsg)) < 0) {
         LOG_FATAL
         stdlog << format("Unable to configure INIT parameters (SCTP_INITMSG option) on SCTP socket %d: %s!",
                          gSCTPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

      // ------ Enable SCTP events ------------------------------------------
      sctp_event_subscribe events;
      memset((char*)&events, 0 ,sizeof(events));
      events.sctp_data_io_event     = 1;
      events.sctp_association_event = 1;
      if(ext_setsockopt(gSCTPSocket, IPPROTO_SCTP, SCTP_EVENTS, &events, sizeof(events)) < 0) {
         LOG_FATAL
         stdlog << format("Unable to configure events (SCTP_EVENTS option) on SCTP socket %d: %s!",
                          gSCTPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

      // ------ Set SCTP buffer sizes ---------------------------------------
      if(setBufferSizes(gSCTPSocket, IPPROTO_SCTP, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         stdlog << format("Unable to configure buffer sizes on SCTP socket %d: %s!",
                          gSCTPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

      if(ext_listen(gSCTPSocket, 10) < 0) {
         LOG_FATAL
         stdlog << format("Unable to enable listening on SCTP socket %d: %s!",
                          gSCTPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

   }
   else {
      if( ((errno != EPROTONOSUPPORT) && (errno != EAFNOSUPPORT)) ||
          ((gPassiveControlTCP == false)
#if defined(HAVE_QUIC)
           && (gControlSocketQUIC < 0)
#endif
          ) ) {
         LOG_FATAL
         stdlog << format("Unable to create and bind SCTP socket on port %d: %s!",
                          localPort, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif

   // ====== Print status ===================================================
   LOG_INFO
   std::string controlProtocols;
#if defined(HAVE_SCTP)
   if(gControlSocket >= 0) {
      controlProtocols += "SCTP";
   }
#endif
   if(gControlSocketTCP >= 0) {
      if(controlProtocols.size() > 0) {
         controlProtocols += "/";
      }
      controlProtocols += "TCP";
#if defined(HAVE_MPTCP)
      if(gPassiveControlMPTCP) {
         controlProtocols += "/MPTCP";
      }
#endif
   }
#if defined(HAVE_QUIC)
   if(gControlSocketQUIC >= 0) {
      if(controlProtocols.size() > 0) {
         controlProtocols += "/";
      }
      controlProtocols += "QUIC";
   }
#endif
#if defined(HAVE_SCTP)
   std::string dataProtocols1("SCTP/TCP/UDP");
#else
   std::string dataProtocols1("TCP/UDP");
#endif
   std::string dataProtocols2;
#if defined(HAVE_DCCP)
   if(gDCCPSocket >= 0) {
      dataProtocols1 += "/DCCP";
   }
#endif
#if defined(HAVE_MPTCP)
   if(gMPTCPSocket >= 0) {
      dataProtocols2 += "MPTCP";
   }
#endif
#if defined(HAVE_QUIC)
   if(gQUICSocket >= 0) {
      if(dataProtocols2.size() > 0) {
         dataProtocols2 += "/";
      }
      dataProtocols2 += "QUIC";
   }
#endif
   if(dataProtocols2.size() > 0) {
      dataProtocols2 = format(", and %s on port %u",
                              dataProtocols2.c_str(), localPort - 1);
   }
   stdlog << format("Passive Mode: Waiting for incoming connections:\n"
                    " - Control Channel = %s on port %u\n"
                    " - Data Channel    = %s on port %u%s\n",
                    controlProtocols.c_str(), localPort + 1,
                    dataProtocols1.c_str(), localPort,
                    dataProtocols2.c_str());
   LOG_END
   LOG_TRACE
   stdlog << "Sockets:\n"
          << "- SCTP Control = " << gControlSocket     << "\n"
          << "- TCP Control  = " << gControlSocketTCP  << "\n"
#if defined(__OpenBSD__)
          << "- TCP6 Control = " << gControlSocketTCP6 << "\n"
#endif
#if defined(HAVE_QUIC)
          << "- QUIC Control = " << gControlSocketQUIC << "\n"
#endif
          << "- TCP Data     = " << gTCPSocket         << "\n"
#if defined(__OpenBSD__)
          << "- TCP6 Data    = " << gTCP6Socket        << "\n"
#endif
#if defined(HAVE_MPTCP)
          << "- MPTCP Data   = " << gMPTCPSocket       << "\n"
#endif
          << "- UDP Data     = " << gUDPSocket         << "\n"
#if defined(__OpenBSD__)
          << "- UDP6 Data    = " << gUDP6Socket        << "\n"
#endif
#if defined(HAVE_SCTP)
          << "- SCTP Data    = " << gSCTPSocket        << "\n"
#endif
#if defined(HAVE_DCCP)
          << "- DCCP Data    = " << gDCCPSocket        << "\n"
#endif
#if defined(HAVE_QUIC)
          << "- QUIC Data    = " << gQUICSocket        << "\n"
#endif
          ;
   LOG_END


   // ====== Ensure passive listening sockets are non-blocking ==============
   setSocketBlockingMode(gControlSocket, false);
   setSocketBlockingMode(gControlSocketTCP, false);
#if defined(__OpenBSD__)
   setSocketBlockingMode(gControlSocketTCP6, false);
#endif
#if defined(HAVE_QUIC)
   setSocketBlockingMode(gControlSocketQUIC, false);
#endif
   setSocketBlockingMode(gTCPSocket, false);
#if defined(__OpenBSD__)
   setSocketBlockingMode(gTCP6Socket, false);
#endif
#if defined(HAVE_MPTCP)
   setSocketBlockingMode(gMPTCPSocket, false);
#endif
#if defined(HAVE_SCTP)
   setSocketBlockingMode(gSCTPSocket, false);
#endif
#if defined(HAVE_DCCP)
   setSocketBlockingMode(gDCCPSocket, false);
#endif
#if defined(HAVE_QUIC)
   setSocketBlockingMode(gQUICSocket, false);
#endif

   // ====== Main loop ======================================================
   signal(SIGPIPE, SIG_IGN);
   installBreakDetector();

   FlowManager::getFlowManager()->configureDisplay(gDisplayEnabled);

   const unsigned long long stopAt = (gRuntime > 0) ?
      (getMicroTime() + (unsigned long long)rint(gRuntime * 1000000.0)) : ~0ULL;
   while( (!breakDetected()) && (!gStopTimeReached) ) {
      mainLoop(false, stopAt);
   }

   FlowManager::getFlowManager()->configureDisplay(false);


   // ====== Clean up =======================================================
#if defined(HAVE_QUIC)
   if(gControlSocketQUIC >= 0) {
      gMessageReader.deregisterSocket(gControlSocketQUIC);
      ext_close(gControlSocketQUIC);
   }
#endif
#if defined(__OpenBSD__)
   if(gControlSocketTCP6 >= 0) {
      gMessageReader.deregisterSocket(gControlSocketTCP6);
      ext_close(gControlSocketTCP6);
   }
#endif
   if(gControlSocketTCP >= 0) {
      gMessageReader.deregisterSocket(gControlSocketTCP);
      ext_close(gControlSocketTCP);
   }
   if(gControlSocket >= 0) {
      gMessageReader.deregisterSocket(gControlSocket);
      ext_close(gControlSocket);
   }
#if defined(__OpenBSD__)
   if(gTCP6Socket >= 0) {
      ext_close(gTCP6Socket);
   }
#endif
   ext_close(gTCPSocket);
#if defined(HAVE_MPTCP)
   if(gMPTCPSocket >= 0) {
      ext_close(gMPTCPSocket);
   }
#endif
#if defined(__OpenBSD__)
   if(gUDP6Socket >= 0) {
      FlowManager::getFlowManager()->removeUnidentifiedSocket(gUDP6Socket, false);
      ext_close(gUDP6Socket);
   }
#endif
   FlowManager::getFlowManager()->removeUnidentifiedSocket(gUDPSocket, false);
   ext_close(gUDPSocket);
#if defined(HAVE_SCTP)
   if(gSCTPSocket >= 0) {
      ext_close(gSCTPSocket);
   }
#endif
#if defined(HAVE_DCCP)
   if(gDCCPSocket >= 0) {
      ext_close(gDCCPSocket);
   }
#endif
#if defined(HAVE_QUIC)
   if(gQUICSocket >= 0) {
      ext_close(gQUICSocket);
   }
#endif
}



// ###### Active Mode #######################################################
static void activeMode(const char* remoteEndpoint)
{
   // ====== Initialize remote and control addresses ========================
   sockaddr_union remoteAddress;
   if(string2address(remoteEndpoint, &remoteAddress) == false) {
      LOG_FATAL
      std::cerr << format("ERROR: Invalid remote address %s!", remoteEndpoint) << "\n";
      LOG_END_FATAL
   }
   if(getPort(&remoteAddress.sa) < 2) {
      setPort(&remoteAddress.sa, 9000);
   }
   else if(getPort(&remoteAddress.sa) > 65534) {
      setPort(&remoteAddress.sa, 65534);
   }
   sockaddr_union controlAddress = remoteAddress;
   setPort(&controlAddress.sa, getPort(&remoteAddress.sa) + 1);


   // ====== Initialize IDs and print status ================================
   uint64_t measurementID = random64();

   std::string controlProtocol;
   switch(gActiveControlProtocol) {
      case IPPROTO_SCTP:
         controlProtocol = "SCTP";
       break;
      case IPPROTO_TCP:
         controlProtocol = "TCP";
       break;
#if defined(HAVE_MPTCP)
      case IPPROTO_MPTCP:
         controlProtocol = "MPTCP";
       break;
#endif
#if defined(HAVE_QUIC)
      case IPPROTO_QUIC:
         controlProtocol = "QUIC";
       break;
#endif
   }

   LOG_INFO
   stdlog << "Active Mode:\n"
          << "- Measurement ID  = " << format("$%llx", measurementID) << "\n"
          << "- Remote Address  = ";
   printAddress(stdlog, &remoteAddress.sa, true);
   stdlog << "\n"
          << "- Control Address = ";
   printAddress(stdlog, &controlAddress.sa, true);
   stdlog << " - connecting via " << controlProtocol << " ...\n";
   LOG_END

   // ====== Initialize control socket ======================================
   const int controlSocketType =
#if defined(HAVE_QUIC)
      (gActiveControlProtocol == IPPROTO_QUIC) ? SOCK_DGRAM :
#endif
      SOCK_STREAM;
   gControlSocket = createAndBindSocket(controlAddress.sa.sa_family, controlSocketType, gActiveControlProtocol,
                                        0, gLocalControlAddresses, (const sockaddr_union*)&gLocalControlAddressArray,
                                        false, gBindV6Only);
   if(gControlSocket < 0) {
      LOG_FATAL
      stdlog << format("Unable to create and bind control socket: %s!",
                       strerror(errno)) << "\n";
      if( (gActiveControlProtocol == IPPROTO_SCTP) && (errno == EPROTONOSUPPORT) ) {
         stdlog << "SCTP is not available => Try -y|--control-over-tcp for control over TCP!\n";
      }
      LOG_END_FATAL
   }
#if defined(HAVE_SCTP)
   bool setSctpDefaultSendParam = false;
   if(gActiveControlProtocol == IPPROTO_SCTP) {
      sctp_sndrcvinfo sinfo;
      memset(&sinfo, 0, sizeof(sinfo));
      sinfo.sinfo_ppid = htobe32(PPID_NETPERFMETER_CONTROL);
      if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_DEFAULT_SEND_PARAM, &sinfo, sizeof(sinfo)) == 0) {
         setSctpDefaultSendParam = true;
      }
      else if(errno != ENOENT) {
         LOG_FATAL
         stdlog << format("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket %d: %s!",
                          gControlSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif
#if defined(HAVE_QUIC)
   if(gActiveControlProtocol == IPPROTO_QUIC) {
      if(!configureQuicControlSocket(gControlSocket, gControlHBInterval, gControlHBAssocMaxRtx)) {
         LOG_WARNING
         stdlog << format("Unable to configure idle timeout on QUIC control socket %d: %s!",
                          gControlSocket, strerror(errno)) << "\n";
         LOG_END
      }
   }
#endif
   if(ext_connect(gControlSocket, &controlAddress.sa, getSocklen(&controlAddress.sa)) < 0) {
      LOG_FATAL
      stdlog << format("Unable to establish control association: %s!",
                       strerror(errno)) << "\n";
      if(gActiveControlProtocol == IPPROTO_SCTP) {
         stdlog << "Note: Try -y|--control-over-tcp for control over TCP in case of NAT traversal or restrictive firewalls!\n";
      }
      LOG_END_FATAL
   }
#if defined(HAVE_SCTP)
   if((gActiveControlProtocol == IPPROTO_SCTP) && (!setSctpDefaultSendParam)) {
      sctp_sndrcvinfo sinfo;
      memset(&sinfo, 0, sizeof(sinfo));
      sinfo.sinfo_ppid = htobe32(PPID_NETPERFMETER_CONTROL);
      if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_DEFAULT_SEND_PARAM, &sinfo, sizeof(sinfo)) < 0) {
         LOG_FATAL
         stdlog << format("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket %d: %s!",
                          gControlSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif
#if defined(HAVE_QUIC)
   if(gActiveControlProtocol == IPPROTO_QUIC) {
      if(quicClientHandshake(gControlSocket,
                             ALPN_NETPERFMETER_CONTROL, gQUICHostname, gQUICCA,
                             gQUICCertificate, gQUICKey,
                             nullptr, 0, nullptr, nullptr) != 0) {
         LOG_FATAL
         stdlog << "Unable to establish QUIC control session!" << "\n";
         LOG_END_FATAL
      }
      quicRegisterControlSocket(gControlSocket, true);
   }
   else
#endif
#if defined(HAVE_SCTP)
   if(gActiveControlProtocol == IPPROTO_SCTP) {
      sctp_paddrparams paddrparams;
      memset(&paddrparams, 0, sizeof(paddrparams));
      paddrparams.spp_assoc_id          = SCTP_FUTURE_ASSOC;
      paddrparams.spp_address.ss_family = controlAddress.sa.sa_family;
      if(gControlHBInterval == 0) {
#if defined(SPP_HB_DISABLE)
         paddrparams.spp_flags          = SPP_HB_DISABLE;
#endif
      }
      else {
#if defined(SPP_HB_ENABLE)
         paddrparams.spp_flags          = SPP_HB_ENABLE;
#endif
         paddrparams.spp_hbinterval     = gControlHBInterval;
      }
      paddrparams.spp_pathmaxrxt        = gControlHBPathMaxRtx;
      if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_PEER_ADDR_PARAMS, &paddrparams, sizeof(paddrparams)) < 0) {
         LOG_WARNING
         stdlog << format("Unable to enable heartbeats (SCTP_PEER_ADDR_PARAMS option) on SCTP control socket %d: %s!",
                          gControlSocket, strerror(errno)) << "\n";
         LOG_END
      }

      sctp_assocparams assocparams;
      memset(&assocparams, 0, sizeof(assocparams));
      assocparams.sasoc_assoc_id   = SCTP_FUTURE_ASSOC;
      assocparams.sasoc_asocmaxrxt = gControlHBAssocMaxRtx;
      if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_ASSOCINFO, &assocparams, sizeof(assocparams)) < 0) {
         LOG_WARNING
         stdlog << format("Unable to configure retransmissions (SCTP_ASSOCINFO option) on SCTP control socket %d: %s!",
                          gControlSocket, strerror(errno)) << "\n";
         LOG_END
      }
   }
   else
#endif
   if(
#if !defined(HAVE_MPTCP)
       gActiveControlProtocol == IPPROTO_TCP
#else
       (gActiveControlProtocol == IPPROTO_TCP) ||
       (gActiveControlProtocol == IPPROTO_MPTCP)
#endif
     ) {
      if(!configureTCPControlSocket(gControlSocket
#if defined(HAVE_MPTCP)
                                    , (gActiveControlProtocol == IPPROTO_MPTCP)
#endif
                                   )) {
         ext_close(gControlSocket);
         finishLogging();
         exit(1);
      }
   }

   LOG_TRACE
   stdlog << "<okay; sd=" << gControlSocket << ">\n";
   LOG_END
   setControlOperationTimeout(gControlHBInterval, gControlHBAssocMaxRtx);
   gMessageReader.registerSocket(gActiveControlProtocol, gControlSocket, true, 65535, &controlAddress);


   // ====== Handle command-line parameters =================================

   // ------ Create and register pre-validated flows ------------------------
   for(std::vector<std::vector<ParsedFlowSpec> >::const_iterator assocIt = gParsedAssocSpecs.begin();
       assocIt != gParsedAssocSpecs.end(); ++assocIt) {
      const std::vector<ParsedFlowSpec>& parsedStreams = *assocIt;
      Flow* lastFlow = nullptr;
      for(std::vector<ParsedFlowSpec>::const_iterator flowIt = parsedStreams.begin();
          flowIt != parsedStreams.end(); ++flowIt) {
         lastFlow = createFlow(lastFlow, *flowIt, measurementID, remoteAddress);
         if(!performNetPerfMeterAddFlow(&gMessageReader, gControlSocket, lastFlow)) {
            FlowManager::getFlowManager()->removeAllMeasurements(gControlSocket);
            LOG_FATAL
            stdlog << "ERROR: Unable to add flow to remote node!\n";
            LOG_END_FATAL
         }
         LOG_TRACE
         stdlog << "<okay; sd=" << gControlSocket << ">\n";
         LOG_END
      }
   }

   // ====== Print global parameters ========================================
   printGlobalParameters();

   // ====== Start measurement ==============================================
   if(!performNetPerfMeterStart(&gMessageReader, gControlSocket, measurementID,
                                gActiveNodeName, gPassiveNodeName,
                                gConfigName,
                                gVectorNamePattern, gVectorFileFormat,
                                gScalarNamePattern, gScalarFileFormat)) {
      LOG_FATAL
      stdlog << "ERROR: Unable to start measurement!\n";
      LOG_END_FATAL
   }


   // ====== Main loop ======================================================
   const unsigned long long stopAt = (gRuntime > 0) ?
      (getMicroTime() + (unsigned long long)rint(gRuntime * 1000000.0)) : ~0ULL;
   signal(SIGPIPE, SIG_IGN);
   installBreakDetector();

   bool controlChannelBroken = false;
   FlowManager::getFlowManager()->configureDisplay(gDisplayEnabled);
   while( (!breakDetected()) && (!gStopTimeReached) ) {
      if(!mainLoop(true, stopAt)) {
         std::cout << "\n" << "*** Aborted ***\n";
         controlChannelBroken = true;
         break;
      }
   }
   FlowManager::getFlowManager()->configureDisplay(false);

   if(gStopTimeReached) {
      std::cout << "\n";
   }


   // ====== Stop measurement ===============================================
   LOG_INFO
   stdlog << "Shutdown" << "\n";
   LOG_END
   if(controlChannelBroken ||
      !performNetPerfMeterStop(&gMessageReader, gControlSocket, measurementID)) {
#if defined(HAVE_QUIC)
      if(gActiveControlProtocol == IPPROTO_QUIC) {
         quicDeregisterControlSocket(gControlSocket);
      }
#endif
      if(gControlSocket >= 0) {
         gMessageReader.deregisterSocket(gControlSocket);
         ext_close(gControlSocket);
         gControlSocket = -1;
      }
      LOG_FATAL
      stdlog << "Unable to stop measurement and download the results!\n";
      LOG_END_FATAL
   }
#if defined(HAVE_QUIC)
   if(gActiveControlProtocol == IPPROTO_QUIC) {
      quicDeregisterControlSocket(gControlSocket);
   }
#endif
   if(gControlSocket >= 0) {
      gMessageReader.deregisterSocket(gControlSocket);
      ext_close(gControlSocket);
      gControlSocket = -1;
   }
}



// ###### Main program ######################################################
int main(int argc, char** argv)
{
   // ====== Handle parameters ==============================================
   handleGlobalParameters(argc, argv);
   if(argc - optind != 1) {
      usage(argv[0], 1);
   }
   const unsigned int localPort     = (strchr(argv[optind], ':') == nullptr) ?
                                         atol(argv[optind]) : 0;
   const bool         inPassiveMode = (localPort >= 1) && (localPort < 65535);
   if(!inPassiveMode) {
      if(gAssocSpecs.size() < 1) {
         std::cerr << "ERROR: No flows specified!\n";
         return 1;
      }
      parseAndValidateFlowSpecs();
   }

   // ====== Start logging ==================================================
   beginLogging();
   LOG_INFO
   stdlog << "Network Performance Meter " << NETPERFMETER_VERSION
          << " in "
          << ((inPassiveMode == true) ? "Passive Mode" : "Active Mode")
          << "\n";
   LOG_END

   // ====== Run active or passive instance =================================
   if(inPassiveMode) {
      passiveMode(localPort);
   }
   else {
      activeMode(argv[optind]);
   }

   // ====== Finish logging =================================================
   finishLogging();

   return 0;
}
