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

#include "assure.h"
#include "flow.h"
#include "control.h"

void setControlOperationTimeout(unsigned int hbIntervalMs,
                                unsigned int hbAssocMaxRtx);
#include "fileio.h"
#include "loglevel.h"
#include "package-version.h"
#include "outputfile.h"
#include "tools.h"
#include "transfer.h"
#include "propertyformatter.h"
#include "quic.h"

#include <cctype>
#include <cerrno>
#include <fcntl.h>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <getopt.h>
#include <iostream>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <set>
#include <utility>
#include <signal.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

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
static FileFormat       gVectorFileFormat      = FileFormat::None;
static const char*      gScalarNamePattern     = "";
static FileFormat       gScalarFileFormat      = FileFormat::None;
static const char*      gConfigName            = "";
static unsigned int     gControlHBInterval     = 15000;   // ms
static unsigned int     gControlHBPathMaxRtx   = 3;       // trials
static unsigned int     gControlHBAssocMaxRtx  = 6;       // trials
static std::optional<uint8_t> gControlTrafficClass   = std::nullopt;
static FlowLabelSetting       gControlFlowLabel      = {};
static bool                   gControlHasFlowLabel   = false;
static struct in6_addr        gControlFlowLabelAddr  = {};
static uint32_t               gControlFlowLabelValue = 0;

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
static std::vector<std::vector<ParsedFlowSpec>> gParsedAssocSpecs;

// This is the MessageReader for the Control messages only!
// (The Data messages are handled by the Flow Manager)
static MessageReader gMessageReader;


// ###### Version ###########################################################
[[ noreturn ]] static void version()
{
   std::cout << "NetPerfMeter " << PROJECT_VERSION << "\n";
   std::exit(0);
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
   // TRANSLATORS: Text direction: LTR (Left-to-Right) or RTL (Right-to-Left)
   const bool rtl = (std::string(gettext("LTR")) == "RTL");
   const std::string manpage(std::string("\x1b[1m") +
                             std::filesystem::path(program).stem().string() +
                             std::string("\x1b[0m"));
   const std::string homepage((rtl ? std::string("\xe2\x80\x8e") : std::string("")) +
                              std::string("[\x1b[1m\x1b]8;;") +
                              std::string(PROJECT_HOMEPAGE_URL) +
                              "\a" + std::string(PROJECT_HOMEPAGE_URL) + "\a" +
                              std::string("\x1b]8;;\a\x1b[0m]") +
                              (rtl ? std::string("\xe2\x80\x8f") : std::string("")) );
   const std::string repository((rtl ? std::string("\xe2\x80\x8e") : std::string("")) +
                                std::string("[\x1b[1m\x1b]8;;") +
                                std::string(PROJECT_SOURCE_URL) +
                                "\a" + std::string(PROJECT_SOURCE_URL) + "\a" +
                                std::string("\x1b]8;;\a\x1b[0m]") +
                                (rtl ? std::string("\xe2\x80\x8f") : std::string("")) );

   // TRANSLATORS: Command-line syntax message prefix:
   // "Usage: <program> [options]".
   std::cerr << HEADER(gettext("Usage:")) << "\n"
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
                   ENTRY(OPT("-Q") " " ARG("traffic_class") PIPE OPT("--control-tc") " " ARG("traffic_class"))
                   ENTRY(OPT("-F") " " ARG("flow_label") PIPE OPT("--control-fl") " " ARG("flow_label"))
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
                   ENTRY(OPT("-x") PIPE OPT("--control-over-sctp") PIPE OPT("-y") PIPE OPT("--control-over-tcp") PIPE OPT("-w") PIPE OPT("--control-over-mptcp") PIPE OPT("-z") PIPE OPT("--control-over-quic"))
                   ENTRY(OPT("-L") " " ARG("address[,address,...]") PIPE OPT("--local") " " ARG("address[,address,...]"))
                   ENTRY(OPT("-l") " " ARG("address[,address,...]") PIPE OPT("--control-local") " " ARG("address[,address,...]"))
                   ENTRY(OPT("-K") " " ARG("key_file") PIPE OPT("--tls-key") " " ARG("key_file"))
                   ENTRY(OPT("-J") " " ARG("certificate_file") PIPE OPT("--tls-cert") " " ARG("certificate_file"))
                   ENTRY(OPT("-I") " " ARG("ca_certificate_file") PIPE OPT("--tls-ca") " " ARG("ca_certificate_file"))
                   ENTRY(OPT("-H") " " ARG("hostname") PIPE OPT("--tls-hostname") " " ARG("hostname"))
                   ENTRY(OPT("-Q") " " ARG("traffic_class") PIPE OPT("--control-tc") " " ARG("traffic_class"))
                   ENTRY(OPT("-F") " " ARG("flow_label") PIPE OPT("--control-fl") " " ARG("flow_label"))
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
                ARG("outgoing_frame_rate:outgoing_frame_size:incoming_frame_rate:incoming_frame_size:option:...") "\n"
             << "\n"
             // TRANSLATORS: Informational message at the end of usage:
             // {0} = manpage name, {1} = documentation URL, {2} = repository URL
             << formatText(gettext("For further information, see the man page for {0}, read the documentation at {1}, examine the source code at {2}, or consult your favourite LLM."),
                           manpage, homepage, repository) << "\n";
   std::exit(exitCode);
}
// ------ END-OF-USAGE-BLOCK ------


#if defined(HAVE_QUIC)
// ###### Check whether a TLS file exists and is readable ###################
static void checkReadableTLSFile(const char* optionName, const char* fileName)
{
   if(fileName != nullptr) {
      FILE* fh = fopen(fileName, "rb");
      if(fh == nullptr) {
         // TRANSLATORS: Error message when a TLS file (--tls-ca, --tls-cert, --tls-key) cannot be opened for reading. Placeholders: {} 1: option name, 2: file path, 3: strerror() message.
         std::cerr << formatText(gettext("ERROR: Unable to read {} file \"{}\": {}!"),
                                 optionName, fileName, strerror(errno)) << "\n";
         std::exit(1);
      }
      struct stat st;
      if(fstat(fileno(fh), &st) < 0) {
         const int savedErrno = errno;
         fclose(fh);
         // TRANSLATORS: Error message when stat() fails on a TLS file. Placeholders: {} 1: option name, 2: file path, 3: strerror() message.
         std::cerr << formatText(gettext("ERROR: Unable to stat {} file \"{}\": {}!"),
                                 optionName, fileName, strerror(savedErrno)) << "\n";
         std::exit(1);
      }
      fclose(fh);
      if(S_ISDIR(st.st_mode)) {
         // TRANSLATORS: Error message when a directory is passed instead of a TLS file. Placeholders: {} 1: option name, 2: path, 3: strerror(EISDIR).
         std::cerr << formatText(gettext("ERROR: Invalid {} file \"{}\": {}!"),
                                 optionName, fileName, strerror(EISDIR)) << "\n";
         std::exit(1);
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

      { "control-tc",                    required_argument, 0, 'Q'    },
      { "control-fl",                    required_argument, 0, 'F'    },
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
   while( (option = getopt_long_only(effectiveArgc, argv, "xXyYwWzZL:l:6T:o:i:N:C:S:V:A:P:K:J:I:H:Q:F:t:m:u:d:s:k:B:b:q!hv", long_options, &longIndex)) != -1 ) {
      switch(option) {
         case 'x':
#if defined(HAVE_SCTP)
            gActiveControlProtocol = IPPROTO_SCTP;
            gPassiveControlSCTP    = true;
#else
            // TRANSLATORS: Error message when SCTP protocol support was disabled at compile time.
            std::cerr << gettext("ERROR: SCTP support is not compiled in!") << "\n";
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
            // TRANSLATORS: Error message when MPTCP protocol support was disabled at compile time.
            std::cerr << gettext("ERROR: MPTCP support is not compiled in!") << "\n";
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
            // TRANSLATORS: Error message when QUIC protocol support was disabled at compile time.
            std::cerr << gettext("ERROR: QUIC support is not compiled in!") << "\n";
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
                     // TRANSLATORS: Error message for invalid IP address or hostname. {} is the user input.
                     std::cerr << formatText(gettext("ERROR: Bad address {} for local data endpoint! Use format <address:port>."), address) << "\n";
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
                     // TRANSLATORS: Error message for invalid IP address or hostname. {} is the user input.
                     std::cerr << formatText(gettext("ERROR: Bad address {} for local control endpoint! Use format <address:port>."), address) << "\n";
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
               // TRANSLATORS: Error message when flow count is outside the valid range [1, 256]. {} is the input count.
               std::cerr << formatText(gettext("ERROR: Invalid flow count {}!"), gFlowCount) << "\n";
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
            if(gScalarNamePattern[0] == 0x00) {
               gScalarFileFormat = FileFormat::None;
            }
            else {
               gScalarFileFormat = detectFormat(gScalarNamePattern);
            }
          break;
         case 'V':
            gVectorNamePattern = optarg;
            if(gVectorNamePattern[0] == 0x00) {
               gVectorFileFormat = FileFormat::None;
            }
            else {
               gVectorFileFormat = detectFormat(gVectorNamePattern);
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
                     // TRANSLATORS: Error message when MPTCP protocol support was disabled at compile time.
                     std::cerr << gettext("ERROR: MPTCP support is not compiled in!") << "\n";
                     exit(1);
#endif
                   break;
                  case 'd':
#if defined(HAVE_DCCP)
                     flow.Protocol = IPPROTO_DCCP;
#else
                     // TRANSLATORS: Error message when DCCP protocol support was disabled at compile time.
                     std::cerr << gettext("ERROR: DCCP support is not compiled in!") << "\n";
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
                     // TRANSLATORS: Error message when QUIC protocol support was disabled at compile time.
                     std::cerr << gettext("ERROR: QUIC support is not compiled in!") << "\n";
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
            if(!initLogFile(gLogLevel,optarg,"a")) {
               // TRANSLATORS: Error message when log file cannot be opened. {} is the file path.
               std::cerr << formatText(gettext("ERROR: Unable to initialise log file {}!"), optarg) << "\n";
               exit(1);
            }
          break;
         case 0x3011:
            if(!initLogFile(gLogLevel,optarg,"w")) {
               // TRANSLATORS: Error message when log file cannot be opened. {} is the file path.
               std::cerr << formatText(gettext("ERROR: Unable to initialise log file {}!"), optarg) << "\n";
               exit(1);
            }
          break;
         case 'q':
            gLogLevel = LOGLEVEL_ERROR;
          break;
         case '!':
            gLogLevel = LOGLEVEL_TRACE;
          break;
         case 'Q':
            {
               uint8_t tc             = 0;
               bool    ecnBitsCleared = false;
               if(!parseTrafficClass(optarg, tc, ecnBitsCleared)) {
                  // TRANSLATORS: Error message for invalid Traffic Class / DSCP value in --control-tc. {} is the user input.
                  std::cerr << formatText(gettext("ERROR: Invalid Traffic Class \"{}\" for --control-tc!"), optarg) << "\n";
                  exit(1);
               }
               if(ecnBitsCleared) {
                  // TRANSLATORS: Warning when non-zero ECN bits are cleared in --control-tc. Placeholders: {} 1: user input, {:02x} 2: masked hex TC value.
                  std::cerr << formatText(gettext("WARNING: Lower 2 ECN bits cleared in --control-tc \"{}\" (using 0x{:02x})!"),
                                          optarg, static_cast<unsigned int>(tc)) << "\n";
               }
               gControlTrafficClass = tc;
            }
          break;
         case 'F':
            if(!parseFlowLabel(optarg, gControlFlowLabel)) {
               // TRANSLATORS: Error message for invalid IPv6 Flow Label in --control-fl. {} is the user input.
               std::cerr << formatText(gettext("ERROR: Invalid IPv6 Flow Label \"{}\" for --control-fl!"), optarg) << "\n";
               exit(1);
            }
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

   if(
#if defined(HAVE_SCTP)
       (!gPassiveControlSCTP) &&
#endif
       (!gPassiveControlTCP)
#if defined(HAVE_QUIC)
       && (!gPassiveControlQUIC)
#endif
     ) {
      // TRANSLATORS: Error message when all control protocols (SCTP, TCP, MPTCP, QUIC) are disabled.
      std::cerr << gettext("ERROR: At least one control channel protocol must be enabled!") << "\n";
      exit(1);
   }

#if defined(HAVE_QUIC)
   if( ((gQUICCertificate != nullptr) && (gQUICKey == nullptr)) ||
       ((gQUICCertificate == nullptr) && (gQUICKey != nullptr)) ) {
      // TRANSLATORS: Error message when only one of --tls-cert or --tls-key is specified.
      std::cerr << gettext("ERROR: Both --tls-cert and --tls-key must be specified together!") << "\n";
      exit(1);
   }
   checkReadableTLSFile("--tls-ca",   gQUICCA);
   checkReadableTLSFile("--tls-cert", gQUICCertificate);
   checkReadableTLSFile("--tls-key",  gQUICKey);
#endif

   return true;
}


// ###### Create RTL-aware PropertyFormatter ################################
static PropertyFormatter makePropertyFormatter(
   std::string              indent    = "   ",
   std::vector<std::string> prefixes  = { "", "- ", "+ " },
   std::string              separator = "=")
{
   // TRANSLATORS: Text direction: LTR (Left-to-Right) or RTL (Right-to-Left)
   const bool rtl = (std::string_view(gettext("LTR")) == "RTL");
   return PropertyFormatter(std::move(indent), std::move(prefixes), std::move(separator), rtl);
}


// ###### Format socket address list ########################################
static std::string formatAddressList(const sockaddr_union* addresses, const unsigned int count)
{
   if(count == 0) {
      // TRANSLATORS: Indicates listening or binding on all available interfaces (INADDR_ANY / in6addr_any).
      return gettext("(any)");
   }
   std::ostringstream oss;
   for(unsigned int i = 0; i < count; i++) {
      if(i > 0) {
         oss << ", ";
      }
      printAddress(oss, &addresses[i].sa, false);
   }
   return oss.str();
}


// ###### Print global parameter settings ###################################
static void printGlobalParameters()
{
   LOG_INFO
   {
      PropertyFormatter formatter = makePropertyFormatter();

      // TRANSLATORS: Header for printing active global configuration parameters.
      formatter.addLine(0, gettext("Global Parameters:"));

      std::string runtimeValue;
      if(gRuntime >= 0.0) {
         // TRANSLATORS: Runtime duration in seconds. {} is the number of seconds.
         runtimeValue = formatText(gettext("{} s"), gRuntime);
      }
      else {
         // TRANSLATORS: Indication that the test runs until interrupted by the user.
         runtimeValue = gettext("until manual stop");
      }
      // TRANSLATORS: Parameter label for test duration.
      formatter.add(1, gettext("Runtime"), std::move(runtimeValue));

      // TRANSLATORS: Parameter label for log level.
      formatter.add(1, gettext("Minimum Logging Level"), std::to_string(gLogLevel));
      // TRANSLATORS: Parameter label for client/active node name.
      formatter.add(1, gettext("Active Node Name"), gActiveNodeName);
      // TRANSLATORS: Parameter label for server/passive node name.
      formatter.add(1, gettext("Passive Node Name"), gPassiveNodeName);
      // TRANSLATORS: Parameter label for local IP addresses bound for data flows.
      formatter.add(1, gettext("Local Data Address(es)"),
                    formatAddressList(gLocalDataAddressArray, gLocalDataAddresses));
      // TRANSLATORS: Parameter label for local IP addresses bound for control connections.
      formatter.add(1, gettext("Local Control Address(es)"),
                    formatAddressList(gLocalControlAddressArray, gLocalControlAddresses));
      // TRANSLATORS: Parameter label for control channel Traffic Class (DSCP).
      formatter.add(1, gettext("Control Traffic Class"), formatTrafficClass(gControlTrafficClass));
      // TRANSLATORS: Parameter label for control channel IPv6 Flow Label.
      formatter.add(1, gettext("Control Flow Label"), formatFlowLabel(gControlFlowLabel));
      const std::string controlHBIntervalStr = (gControlHBInterval == 0) ?
         std::string(gettext("disabled")) :
         formatText(gettext("{} ms"), gControlHBInterval);
      formatter.add(1,
                    /* TRANSLATORS: Parameter label for control channel heartbeat parameters. */
                    gettext("Control Heartbeats"),
                    /* TRANSLATORS: Control heartbeat parameters value. Placeholders: {} 1: path max retransmissions, 2: association max retransmissions, 3: interval. */
                    formatText(gettext("{} per path / {} per association / {}"),
                               gControlHBPathMaxRtx, gControlHBAssocMaxRtx, controlHBIntervalStr));
      stdlog << formatter;
   }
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
      // TRANSLATORS: Error message when parsing a numerical or random distribution specification fails. {} is the input string.
      std::cerr << formatText(gettext("ERROR: Invalid parameters {}!"), parameters) << "\n";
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
         // TRANSLATORS: Error message when probability is outside [0.0, 1.0]. {} is the input string.
         std::cerr << formatText(gettext("ERROR: Bad probability for \"ordered\" option in {}!"), parameters) << "\n";
         exit(1);
      }
      trafficSpec.OrderedMode = dblValue;
   }
   else if(sscanf(parameters, "unordered=%lf%n", &dblValue, &n) == 1) {
      if((dblValue < 0.0) || (dblValue > 1.0)) {
         // TRANSLATORS: Error message when probability is outside [0.0, 1.0]. {} is the input string.
         std::cerr << formatText(gettext("ERROR: Bad probability for \"unordered\" option in {}!"), parameters) << "\n";
         exit(1);
      }
      trafficSpec.OrderedMode = 1.0 - dblValue;
   }
   else if(sscanf(parameters, "reliable=%lf%n", &dblValue, &n) == 1) {
      if((dblValue < 0.0) || (dblValue > 1.0)) {
         // TRANSLATORS: Error message when probability is outside [0.0, 1.0]. {} is the input string.
         std::cerr << formatText(gettext("ERROR: Bad probability for \"reliable\" option in {}!"), parameters) << "\n";
         exit(1);
      }
      trafficSpec.ReliableMode = dblValue;
   }
   else if(sscanf(parameters, "unreliable=%lf%n", &dblValue, &n) == 1) {
      if((dblValue < 0.0) || (dblValue > 1.0)) {
         // TRANSLATORS: Error message when probability is outside [0.0, 1.0]. {} is the input string.
         std::cerr << formatText(gettext("ERROR: Bad probability for \"unreliable\" option in {}!"), parameters) << "\n";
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
         // TRANSLATORS: Error message when Concurrent Multipath Transfer setting is unknown. {} is the input setting.
         std::cerr << formatText(gettext("ERROR: Invalid \"cmt\" setting: {}!"), (const char*)&parameters[4]) << "\n";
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
         // TRANSLATORS: Error message when DCCP Congestion Control ID is invalid. {} is the input setting.
         std::cerr << formatText(gettext("ERROR: Invalid \"ccid\" setting: {}!"), (const char*)&parameters[5]) << "\n";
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
         // TRANSLATORS: Error message when error_on_abort is not on/off. {} is the input setting.
         std::cerr << formatText(gettext("ERROR: Invalid \"error_on_abort\" setting: {}!"), (const char*)&parameters[15]) << "\n";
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
            // TRANSLATORS: Error message for on/off traffic pattern validation.
            std::cerr << gettext("ERROR: Repeated on/off traffic needs even number of events!") << "\n";
            exit(1);
         }
         for(std::vector<OnOffEvent>::const_iterator iterator = trafficSpec.OnOffEvents.begin();
            iterator != trafficSpec.OnOffEvents.end();iterator++) {
            if((*iterator).RelativeTime == false) {
               // TRANSLATORS: Error message for on/off traffic pattern validation.
               std::cerr << gettext("ERROR: Repeated on/off traffic needs relative times!") << "\n";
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
         // TRANSLATORS: Error message when nodelay setting is not on/off. {} is the input setting.
         std::cerr << formatText(gettext("ERROR: Invalid \"nodelay\" setting: {}!"), (const char*)&parameters[8]) << "\n";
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
         // TRANSLATORS: Error message when debug setting is not on/off. {} is the input setting.
         std::cerr << formatText(gettext("ERROR: Invalid \"debug\" setting: {}!"), (const char*)&parameters[6]) << "\n";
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
         // TRANSLATORS: Error message when TCP congestion control algorithm name exceeds buffer size. {} is the name.
         std::cerr << formatText(gettext("ERROR: Invalid \"cc\" setting: {} - name too long!"), (const char*)&parameters[3]) << "\n";
         exit(1);
      }
      trafficSpec.CongestionControl = std::string((const char*)&congestionControl);
      n = 3 + strlen((const char*)&congestionControl);
   }
   else if(strncmp(parameters, "tc=", 3) == 0) {
      char   tcStr[64];
      size_t i = 0;
      while((i < sizeof(tcStr) - 1) && (parameters[3 + i] != ':') && (parameters[3 + i] != 0x00)) {
         tcStr[i] = parameters[3 + i];
         i++;
      }
      tcStr[i] = 0x00;
      uint8_t tc             = 0;
      bool    ecnBitsCleared = false;
      if(((parameters[3 + i] != ':') && (parameters[3 + i] != 0x00)) ||
         (!parseTrafficClass(tcStr, tc, ecnBitsCleared))) {
         // TRANSLATORS: Error message when flow Traffic Class (tc=) setting is invalid. {} is the input value.
         std::cerr << formatText(gettext("ERROR: Invalid \"tc\" setting: {}!"), tcStr) << "\n";
         exit(1);
      }
      if(ecnBitsCleared) {
         // TRANSLATORS: Warning when non-zero ECN bits are cleared in tc= option. Placeholders: {} 1: input value, {:02x} 2: masked hex TC value.
         std::cerr << formatText(gettext("WARNING: Lower 2 ECN bits cleared in \"tc={}\" (using 0x{:02x})!"),
                                 tcStr, static_cast<unsigned int>(tc)) << "\n";
      }
      trafficSpec.TrafficClass = tc;
      n = 3 + static_cast<int>(i);
   }
   else if(strncmp(parameters, "fl=", 3) == 0) {
      char   flStr[64];
      size_t i = 0;
      while((i < sizeof(flStr) - 1) && (parameters[3 + i] != ':') && (parameters[3 + i] != 0x00)) {
         flStr[i] = parameters[3 + i];
         i++;
      }
      flStr[i] = 0x00;
      if(((parameters[3 + i] != ':') && (parameters[3 + i] != 0x00)) ||
         (!parseFlowLabel(flStr, trafficSpec.FlowLabel))) {
         // TRANSLATORS: Error message when flow IPv6 Flow Label (fl=) setting is invalid. {} is the input value.
         std::cerr << formatText(gettext("ERROR: Invalid \"fl\" setting: {}!"), flStr) << "\n";
         exit(1);
      }
      n = 3 + static_cast<int>(i);
   }
   else if(sscanf(parameters, "hbinterval=%u%n", &intValue, &n) == 1) {
      trafficSpec.HBInterval = std::min<uint32_t>(intValue, 86400000U);
   }
   else if(sscanf(parameters, "hbpathmaxrtx=%u%n", &intValue, &n) == 1) {
      trafficSpec.HBPathMaxRtx = std::max<uint32_t>(1U, std::min<uint32_t>(intValue, 1000000U));
   }
   else if(sscanf(parameters, "hbassocmaxrtx=%u%n", &intValue, &n) == 1) {
      trafficSpec.HBAssocMaxRtx = std::max<uint32_t>(1U, std::min<uint32_t>(intValue, 1000000U));
   }
   else {
      // TRANSLATORS: Error message when an unrecognized flow option is encountered. {} is the option string.
      std::cerr << formatText(gettext("ERROR: Invalid option \"{}\"!"), parameters) << "\n";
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
   gParsedAssocSpecs.reserve(static_cast<size_t>(gFlowCount) * gAssocSpecs.size());

   uint32_t                                nextFlowID = 0;
   std::set<std::pair<uint32_t, uint16_t>> usedFlowStreamIDs;

   for(int f = 0; f < gFlowCount; f++) {
      for(const AssocSpec& assocSpec : gAssocSpecs) {
         std::vector<ParsedFlowSpec> parsedStreams;
         parsedStreams.reserve(assocSpec.Flows.size());
         uint16_t streamID = 0;

         for(const char* rawParameters : assocSpec.Flows) {
            uint32_t        flowID     = nextFlowID;
            const char*     parameters = rawParameters;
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
                  // TRANSLATORS: Error message when parsing a numerical or random distribution specification fails. {} is the input string.
                  std::cerr << formatText(gettext("ERROR: Invalid parameters {}!"), rawParameters) << "\n";
                  finishLogging();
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
               // TRANSLATORS: Default flow description label. {} is the flow index.
               trafficSpec.Description = formatText(gettext("Flow {}"), flowID);
            }

            // ------ Use TCP or MPTCP? -------------------------------------
#if defined(HAVE_MPTCP)
            if( (trafficSpec.Protocol == IPPROTO_TCP) && (trafficSpec.CMT == NPAF_LikeMPTCP) ) {
               trafficSpec.Protocol = IPPROTO_MPTCP;
            }
            if( (trafficSpec.Protocol == IPPROTO_MPTCP) && (trafficSpec.CMT != NPAF_LikeMPTCP) ) {
               // TRANSLATORS: Error message when CMT option is incompatible with MPTCP. {} is the numeric CMT value.
               std::cerr << formatText(gettext("ERROR: Invalid \"cmt\" setting ({}) for MPTCP!"),
                                       static_cast<unsigned int>(trafficSpec.CMT)) << "\n";
               finishLogging();
               exit(1);
            }
#endif
            // --------------------------------------------------------------

            // ====== Check consistency on multi-stream sockets (SCTP, QUIC)
            if(!parsedStreams.empty()) {
               const FlowTrafficSpec& prevSpec = parsedStreams.back().TrafficSpec;
               if(trafficSpec.TrafficClass != prevSpec.TrafficClass) {
                  // TRANSLATORS: Error when flows sharing the same SCTP/QUIC socket specify different Traffic Class settings. Placeholders: {} 1: new TC, 2: previous TC, 3: protocol name.
                  std::cerr << formatText(gettext("ERROR: Different Traffic Class settings ({} vs. {}) on flows sharing the same {} socket!"),
                                          formatTrafficClass(trafficSpec.TrafficClass),
                                          formatTrafficClass(prevSpec.TrafficClass),
                                          getProtocolName(trafficSpec.Protocol)) << "\n";
                  finishLogging();
                  exit(1);
               }
               if(trafficSpec.FlowLabel != prevSpec.FlowLabel) {
                  // TRANSLATORS: Error when flows sharing the same SCTP/QUIC socket specify different IPv6 Flow Label settings. Placeholders: {} 1: new label, 2: previous label, 3: protocol name.
                  std::cerr << formatText(gettext("ERROR: Different Flow Label settings ({} vs. {}) on flows sharing the same {} socket!"),
                                          formatFlowLabel(trafficSpec.FlowLabel),
                                          formatFlowLabel(prevSpec.FlowLabel),
                                          getProtocolName(trafficSpec.Protocol)) << "\n";
                  finishLogging();
                  exit(1);
               }
               if((trafficSpec.HBInterval != prevSpec.HBInterval) ||
                  (trafficSpec.HBPathMaxRtx != prevSpec.HBPathMaxRtx) ||
                  (trafficSpec.HBAssocMaxRtx != prevSpec.HBAssocMaxRtx)) {
                  // TRANSLATORS: Error when flows sharing the same SCTP/QUIC socket specify different heartbeat settings. Placeholder: {} is protocol name.
                  std::cerr << formatText(gettext("ERROR: Different heartbeat/keep-alive settings on flows sharing the same {} socket!"),
                                          getProtocolName(trafficSpec.Protocol)) << "\n";
                  finishLogging();
                  exit(1);
               }
            }

            if(!usedFlowStreamIDs.emplace(flowID, streamID).second) {
               // TRANSLATORS: Error message when a flow ID is duplicated. {} is the duplicate flow ID.
               std::cerr << formatText(gettext("ERROR: Flow ID {} is used twice. Ensure correct id=<ID> parameters!"), flowID) << "\n";
               finishLogging();
               exit(1);
            }

            parsedStreams.push_back(ParsedFlowSpec{flowID, streamID, std::move(trafficSpec)});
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
      // TRANSLATORS: Error message when a flow ID is duplicated. {} is the duplicate flow ID.
      std::cerr << formatText(gettext("ERROR: Flow ID {} is used twice. Ensure correct id=<ID> parameters!"), flowID) << "\n";
      exit(1);
   }
   Flow* flow = new Flow(measurementID, flowID, streamID, trafficSpec);
   assure(flow != nullptr);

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
   // TRANSLATORS: Log message before connecting socket. Placeholders: {} 1: flow ID, 2: protocol name (TCP, SCTP, etc.).
   stdlog << formatText(gettext("Flow #{}: connecting {} socket to "), flow->getFlowID(), getProtocolName(trafficSpec.Protocol));
   printAddress(stdlog, &destinationAddress.sa, true);
   // TRANSLATORS: Separator in log line between destination and source addresses (e.g. "connecting to <dest> from <source>").
   stdlog << gettext(" from ");
   if(gLocalDataAddresses > 0) {
      for(unsigned int i = 0;i < gLocalDataAddresses;i++) {
         if(i > 0) {
            stdlog << ", ";
         }
         printAddress(stdlog, &gLocalDataAddressArray[i].sa, false);
      }
   }
   else {
      // TRANSLATORS: Indicates listening or binding on all available interfaces (INADDR_ANY / in6addr_any).
      stdlog << gettext("(any)");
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
      // TRANSLATORS: Log message after socket connection. Placeholders: {} 1: flow ID, 2: socket descriptor number.
      stdlog << formatText(gettext("Flow #{}: connected socket {}"), flow->getFlowID(), socketDescriptor) << "\n";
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
         // TRANSLATORS: Error message on socket() failure. Placeholders: {} 1: protocol name, 2: strerror() message.
         std::cerr << formatText(gettext("ERROR: Unable to create {} socket - {}!"), getProtocolName(trafficSpec.Protocol), strerror(errno)) << "\n";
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
            // TRANSLATORS: Warning when enabling PR-SCTP fails. Placeholders: {} 1: socket fd, 2: strerror() message.
            stdlog << formatText(gettext("Unable to enable PR-SCTP (SCTP_PRSCTP option) on SCTP socket {}: {}!"),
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
            // TRANSLATORS: Error message when SCTP setsockopt(SCTP_INITMSG) fails. Placeholders: {} 1: socket fd, 2: strerror() message.
            std::cerr << formatText(gettext("ERROR: Unable to configure INIT parameters (SCTP_INITMSG option) on SCTP socket {}: {}!"),
                                    socketDescriptor, strerror(errno)) << "\n";
            exit(1);
         }

         // ------ Enable SCTP events ---------------------------------------
         sctp_event_subscribe events;
         memset((char*)&events, 0 ,sizeof(events));
         events.sctp_data_io_event = 1;
         if(ext_setsockopt(socketDescriptor, IPPROTO_SCTP, SCTP_EVENTS,
                           &events, sizeof(events)) < 0) {
            // TRANSLATORS: Error message when SCTP setsockopt(SCTP_EVENTS) fails. Placeholders: {} 1: socket fd, 2: strerror() message.
            std::cerr << formatText(gettext("ERROR: Unable to configure events (SCTP_EVENTS option) on SCTP socket {}: {}!"),
                                    socketDescriptor, strerror(errno)) << "\n";
            exit(1);
         }
      }
#endif

      if(flow->configureSocket(socketDescriptor, &destinationAddress) == false) {
         exit(1);
      }
      if((trafficSpec.FlowLabel.Mode == FlowLabelMode::Explicit) &&
         (destinationAddress.sa.sa_family == AF_INET6) &&
         (!IN6_IS_ADDR_V4MAPPED(&destinationAddress.in6.sin6_addr))) {
         destinationAddress.in6.sin6_flowinfo = htobe32(trafficSpec.FlowLabel.Label & 0x000fffffU);
      }
      if(ext_connect(socketDescriptor, &destinationAddress.sa, getSocklen(&destinationAddress.sa)) < 0) {
         // TRANSLATORS: Error message on connect() failure. Placeholders: {} 1: protocol name, 2: socket fd, 3: strerror() message.
         std::cerr << formatText(gettext("ERROR: Unable to connect {} socket {}: {}!"),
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

         QuicTlsConfig tlsConfig;
         tlsConfig.alpn     = ALPN_NETPERFMETER_DATA;
         tlsConfig.hostname = gQUICHostname;
         tlsConfig.caFile   = gQUICCA;
         tlsConfig.certFile = gQUICCertificate;
         tlsConfig.keyFile  = gQUICKey;

         if(quicClientHandshake(socketDescriptor, tlsConfig) != 0) {
            exit(1);
         }
      }
#endif
   }

   // ====== Update flow with socket descriptor =============================
   flow->setSocketDescriptor(socketDescriptor, originalSocketDescriptor);

   return flow;
}


// ###### Configure TCP/MPTCP control socket options ########################
static bool configureTCPControlSocket(const int sd, const bool isMPTCP = false)
{
   (void)isMPTCP;

   const int noDelayOption = 1;
   if(ext_setsockopt(sd, IPPROTO_TCP, TCP_NODELAY,
                     reinterpret_cast<const char*>(&noDelayOption), sizeof(noDelayOption)) < 0) {
      LOG_ERROR
      // TRANSLATORS: Error disabling Nagle algorithm on TCP control socket. Placeholders: {} 1: socket fd, 2: strerror() message.
      stdlog << formatText(gettext("Unable to set TCP_NODELAY on TCP control socket {}: {}!"),
                           sd, strerror(errno)) << "\n";
      LOG_END
      return false;
   }

   return configureTCPKeepAlive(sd, isMPTCP,
                                std::optional<uint32_t>(gControlHBInterval),
                                std::optional<uint32_t>(gControlHBPathMaxRtx));
}


// ###### Apply control Traffic Class / Flow Label to socket ################
static bool applyControlQoS(const int             sd,
                            const sockaddr_union* peerAddress,
                            const bool            isAcceptedConnection,
                            bool&                 leaseAcquired,
                            struct in6_addr&      leaseAddr,
                            uint32_t&             leaseValue,
                            const bool            isMPTCP = false)
{
   leaseAcquired = false;
   if(gControlTrafficClass.has_value()) {
      if(!setTrafficClass(sd, *gControlTrafficClass, isMPTCP)) {
         return false;
      }
   }
   if(gControlFlowLabel.isSet()) {
      setFlowLabel(sd,
                   (peerAddress != nullptr) ? &peerAddress->sa : nullptr,
                   gControlFlowLabel,
                   isAcceptedConnection,
                   leaseAcquired, leaseAddr, leaseValue);
   }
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
#if !defined(_WIN32)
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
#else
   (void)sd;
   (void)blocking;
#endif
}


// ###### Main loop #########################################################
static bool mainLoop(const bool     isActiveMode,
                     const uint64_t stopAt)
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
   MonotonicMicroTime nowMonotonic = getMonotonicMicroTime();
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
   size_t controlFDs          = gMessageReader.getAllSDs((int*)&controlFDSet, sizeof(controlFDSet) / sizeof(int));
   bool   hasBufferedControl  = false;
   const int controlIDMin     = (int)n;
   for(size_t i = 0; i < controlFDs; i++) {
      addToPollFDs((pollfd*)&fds, controlFDSet[i], n, nullptr);
      if(gMessageReader.hasReadyMessage(controlFDSet[i])) {
         hasBufferedControl = true;
      }
   }
   const int controlIDMax = (int)n - 1;


   // ====== Use poll() to wait for events ==================================
   const int timeout = hasBufferedControl ? 0 :
                       pollTimeout(nowMonotonic.value, 2,
                                   stopAt,
                                   nowMonotonic.value + 1000000);

   // printf("timeout=%d\n",timeout);
   const int result = ext_poll((pollfd*)&fds, n, timeout);
   // printf("result=%d\n",result);


   // ====== Handle socket events ===========================================
   nowMonotonic                    = getMonotonicMicroTime();   // Get current time.
   const SystemMicroTime nowSystem = getSystemMicroTime();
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
                  // TRANSLATORS: Log message on incoming SCTP control connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
                  stdlog << formatText(gettext("Accept on SCTP control socket {} -> new control connection {} from {}"),
                                       gControlSocket, newSD, peerStr) << "\n";
                  LOG_END
#if defined(HAVE_SCTP)
                  sctp_sndrcvinfo sinfo;
                  memset(&sinfo, 0, sizeof(sinfo));
                  sinfo.sinfo_ppid = htobe32(PPID_NETPERFMETER_CONTROL);
                  if(ext_setsockopt(newSD, IPPROTO_SCTP, SCTP_DEFAULT_SEND_PARAM,
                                    &sinfo, sizeof(sinfo)) < 0) {
                     LOG_WARNING
                     // TRANSLATORS: Error configuring SCTP control socket default send params. Placeholders: {} 1: socket fd, 2: strerror() message.
                     stdlog << formatText(gettext("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket {}: {}!"),
                                          newSD, strerror(errno)) << "\n";
                     LOG_END
                  }
#endif
                  bool            dummyLease = false;
                  struct in6_addr dummyAddr  = {};
                  uint32_t        dummyVal   = 0;
                  applyControlQoS(newSD, (peerAddrLen > 0) ? &peerAddr : nullptr, true, dummyLease, dummyAddr, dummyVal);
                  gMessageReader.registerSocket(IPPROTO_SCTP, newSD, true, 65535,
                                                (peerAddrLen > 0) ? &peerAddr : nullptr);
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  // TRANSLATORS: Error message when accept() fails on SCTP control socket. Placeholders: {} 1: listening socket fd, 2: strerror() message.
                  stdlog << formatText(gettext("Accept on SCTP control socket {} failed: {}!"), gControlSocket, strerror(errno)) << "\n";
                  LOG_END
               }
            }
            else if( (isActiveMode == false) &&
                     (fds[controlID].fd == gControlSocketTCP) ) {
               sockaddr_union peerAddr;
               socklen_t      peerAddrLen = sizeof(peerAddr);
               memset(&peerAddr, 0, sizeof(peerAddr));
               const int newSD = ext_accept(gControlSocketTCP, &peerAddr.sa, &peerAddrLen);
               if(newSD >= 0) {
                  setSocketBlockingMode(newSD, true);
                  const std::string peerStr =
                     resolvePeerAddress(newSD, (peerAddrLen > 0) ? &peerAddr.sa : nullptr);
                  LOG_TRACE
                  // TRANSLATORS: Log message on incoming TCP control connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
                  stdlog << formatText(gettext("Accept on TCP control socket {} -> new control connection {} from {}"),
                                       gControlSocketTCP, newSD, peerStr) << "\n";
                  LOG_END
                  bool            dummyLease = false;
                  struct in6_addr dummyAddr  = {};
                  uint32_t        dummyVal   = 0;
                  const bool isMPTCPControl =
#if defined(HAVE_MPTCP)
                     static_cast<bool>(gPassiveControlMPTCP);
#else
                     false;
#endif
                  const int ctrlProto =
#if defined(HAVE_MPTCP)
                     isMPTCPControl ? IPPROTO_MPTCP :
#endif
                     IPPROTO_TCP;
                  if(applyControlQoS(newSD, (peerAddrLen > 0) ? &peerAddr : nullptr, true, dummyLease, dummyAddr, dummyVal, isMPTCPControl) &&
                     configureTCPControlSocket(newSD, isMPTCPControl)) {
                     gMessageReader.registerSocket(ctrlProto, newSD, true, 65535,
                                                   (peerAddrLen > 0) ? &peerAddr : nullptr);
                  }
                  else {
                     ext_close(newSD);
                  }
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  // TRANSLATORS: Error message when accept() fails on TCP control socket. Placeholders: {} 1: listening socket fd, 2: strerror() message.
                  stdlog << formatText(gettext("Accept on TCP control socket {} failed: {}!"), gControlSocketTCP, strerror(errno)) << "\n";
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
                  // TRANSLATORS: Log message on incoming TCP6 control connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
                  stdlog << formatText(gettext("Accept on TCP6 control socket {} -> new control connection {} from {}"),
                                       gControlSocketTCP6, newSD, peerStr) << "\n";
                  LOG_END
                  bool            dummyLease = false;
                  struct in6_addr dummyAddr  = {};
                  uint32_t        dummyVal   = 0;
                  const bool isMPTCPControl =
#if defined(HAVE_MPTCP)
                     static_cast<bool>(gPassiveControlMPTCP);
#else
                     false;
#endif
                  const int ctrlProto =
#if defined(HAVE_MPTCP)
                     isMPTCPControl ? IPPROTO_MPTCP :
#endif
                     IPPROTO_TCP;
                  if(applyControlQoS(newSD, (peerAddrLen > 0) ? &peerAddr : nullptr, true, dummyLease, dummyAddr, dummyVal, isMPTCPControl) &&
                     configureTCPControlSocket(newSD, isMPTCPControl)) {
                     gMessageReader.registerSocket(ctrlProto, newSD, true, 65535,
                                                   (peerAddrLen > 0) ? &peerAddr : nullptr);
                  }
                  else {
                     ext_close(newSD);
                  }
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  // TRANSLATORS: Error message when accept() fails on TCP6 control socket. Placeholders: {} 1: listening socket fd, 2: strerror() message.
                  stdlog << formatText(gettext("Accept on TCP6 control socket {} failed: {}!"), gControlSocketTCP6, strerror(errno)) << "\n";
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
                  // TRANSLATORS: Log message on incoming QUIC control connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
                  stdlog << formatText(gettext("Accept on QUIC control socket {} -> new control connection {} from {}"),
                                       gControlSocketQUIC, newSD, peerStr) << "\n";
                  LOG_END

                  uint8_t      sessionKey[64];
                  unsigned int sessionKeyLength = sizeof(sessionKey);
                  if(ext_getsockopt(newSD,
                                    SOL_QUIC, QUIC_SOCKOPT_SESSION_TICKET,
                                    &sessionKey, &sessionKeyLength) == 0) {
                     QuicTlsConfig tlsConfig;
                     tlsConfig.alpn             = ALPN_NETPERFMETER_CONTROL;
                     tlsConfig.caFile           = gQUICCA;
                     tlsConfig.certFile         = gQUICCertificate;
                     tlsConfig.keyFile          = gQUICKey;
                     tlsConfig.sessionKey       = sessionKey;
                     tlsConfig.sessionKeyLength = sessionKeyLength;

                     bool            dummyLease = false;
                     struct in6_addr dummyAddr  = {};
                     uint32_t        dummyVal   = 0;
                     applyControlQoS(newSD, (peerAddrLen > 0) ? &peerAddr : nullptr, true, dummyLease, dummyAddr, dummyVal);
                     configureQuicControlSocket(newSD, gControlHBInterval, gControlHBAssocMaxRtx);
                     if(quicServerHandshake(newSD, tlsConfig) == 0) {
                        quicRegisterControlSocket(newSD, false);
                        gMessageReader.registerSocket(IPPROTO_QUIC, newSD, true, 65535,
                                                      (peerAddrLen > 0) ? &peerAddr : nullptr);
                     }
                     else {
                        LOG_WARNING
                        // TRANSLATORS: Warning when incoming QUIC control handshake fails. Placeholders: {} 1: socket descriptor, 2: remote endpoint.
                        stdlog << formatText(gettext("QUIC handshake failed on incoming QUIC control socket {} from {}!"),
                                             newSD, peerStr) << "\n";
                        LOG_END
                        ext_close(newSD);
                     }
                  }
                  else {
                     LOG_WARNING
                     // TRANSLATORS: Warning when retrieving QUIC session ticket fails. {} is strerror() message.
                     stdlog << formatText(gettext("getsockopt(QUIC_SOCKOPT_SESSION_TICKET): {}"), strerror(errno)) << "\n";
                     LOG_END
                     ext_close(newSD);
                  }
               }
               else if((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR) && (errno != ECONNABORTED)) {
                  LOG_ERROR
                  // TRANSLATORS: Error message when accept() fails on QUIC control socket. Placeholders: {} 1: listening socket fd, 2: strerror() message.
                  stdlog << formatText(gettext("Accept on QUIC control socket {} failed: {}!"), gControlSocketQUIC, strerror(errno)) << "\n";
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
            // TRANSLATORS: Log message on incoming TCP data connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
            stdlog << formatText(gettext("Accept on TCP data socket {} -> new TCP data connection {} from {}"),
                                 gTCPSocket, newSD, peerStr) << "\n";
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
            // TRANSLATORS: Log message on incoming TCP6 data connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
            stdlog << formatText(gettext("Accept on TCP6 data socket {} -> new TCP6 data connection {} from {}"),
                                 gTCP6Socket, newSD, peerStr) << "\n";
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
            // TRANSLATORS: Log message on incoming MPTCP data connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
            stdlog << formatText(gettext("Accept on MPTCP data socket {} -> new MPTCP data connection {} from {}"),
                                 gMPTCPSocket, newSD, peerStr) << "\n";
            LOG_END
            FlowManager::getFlowManager()->addUnidentifiedSocket(
               IPPROTO_MPTCP, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
         }
      }
#endif
      if( (udpID >= 0) && (fds[udpID].revents & (POLLIN|POLLERR)) ) {
         FlowManager::getFlowManager()->lock();
         handleNetPerfMeterData(isActiveMode, nowMonotonic, nowSystem, IPPROTO_UDP, gUDPSocket);
         FlowManager::getFlowManager()->unlock();
      }
#if defined(__OpenBSD__)
      if( (udp6ID >= 0) && (fds[udp6ID].revents & (POLLIN|POLLERR)) ) {
         FlowManager::getFlowManager()->lock();
         handleNetPerfMeterData(isActiveMode, nowMonotonic, nowSystem, IPPROTO_UDP, gUDP6Socket);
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
            // TRANSLATORS: Log message on incoming SCTP data connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
            stdlog << formatText(gettext("Accept on SCTP data socket {} -> new SCTP data connection {} from {}"),
                                 gSCTPSocket, newSD, peerStr) << "\n";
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
            // TRANSLATORS: Log message on incoming DCCP data connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
            stdlog << formatText(gettext("Accept on DCCP data socket {} -> new DCCP data connection {} from {}"),
                                 gDCCPSocket, newSD, peerStr) << "\n";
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
            // TRANSLATORS: Log message on incoming QUIC data connection. Placeholders: {} 1: listening socket fd, 2: accepted socket fd, 3: remote endpoint.
            stdlog << formatText(gettext("Accept on QUIC data socket {} -> new QUIC data connection {} from {}"),
                                 gQUICSocket, newSD, peerStr) << "\n";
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
               QuicTlsConfig tlsConfig;
               tlsConfig.alpn             = ALPN_NETPERFMETER_DATA;
               tlsConfig.caFile           = gQUICCA;
               tlsConfig.certFile         = gQUICCertificate;
               tlsConfig.keyFile          = gQUICKey;
               tlsConfig.sessionKey       = sessionKey;
               tlsConfig.sessionKeyLength = sessionKeyLength;

               configureQuicKeepAlive(newSD, 15000U, 0U, true);
               if(quicServerHandshake(newSD, tlsConfig) == 0) {
                  FlowManager::getFlowManager()->addUnidentifiedSocket(
                     IPPROTO_QUIC, newSD, (peerAddrLen > 0) ? &peerAddr : nullptr);
               }
               else {
                  LOG_WARNING
                  // TRANSLATORS: Warning when incoming QUIC data handshake fails. Placeholders: {} 1: socket descriptor, 2: remote endpoint.
                  stdlog << formatText(gettext("QUIC handshake failed on incoming QUIC data socket {} from {}!"),
                                       newSD, peerStr) << "\n";
                  LOG_END
                  ext_close(newSD);
               }
            }
            else {
               LOG_WARNING
               // TRANSLATORS: Warning when retrieving QUIC session ticket fails. {} is strerror() message.
               stdlog << formatText(gettext("getsockopt(QUIC_SOCKOPT_SESSION_TICKET): {}"), strerror(errno)) << "\n";
               LOG_END
               ext_close(newSD);
            }
         }
      }
#endif
   }

   // ====== Stop-time reached ==============================================
   if(nowMonotonic.value >= stopAt) {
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
      // TRANSLATORS: Warning about local Docker interface address 172.17.0.1 which can cause SCTP routing aborts.
      stdlog << gettext("WARNING: This machine seems to have an interface with address 172.17.0.1! This is typically used by Docker setups. If you connect from another machine having the same configuration, in an environment with only private addresses SCTP may try to use this address -> OOTB ABORT.") << "\n";
      LOG_END
      ext_close(testSD);
   }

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
               // TRANSLATORS: Error configuring SCTP control socket default send params. Placeholders: {} 1: socket fd, 2: strerror() message.
               stdlog << formatText(gettext("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket {}: {}!"), gControlSocket, strerror(errno)) << "\n";
               LOG_END_FATAL
            }
         }

         if(gControlTrafficClass.has_value()) {
            setTrafficClass(gControlSocket, *gControlTrafficClass);
         }

         // ------ Set default peer parameters ---------------------------------
         configureSCTPHeartbeats(gControlSocket, SCTP_FUTURE_ASSOC, nullptr,
                                 std::optional<uint32_t>(gControlHBInterval),
                                 std::optional<uint32_t>(gControlHBPathMaxRtx),
                                 std::optional<uint32_t>(gControlHBAssocMaxRtx));

         const int noDelayOption = 1;
         if(ext_setsockopt(gControlSocket, IPPROTO_SCTP, SCTP_NODELAY,
                           (const char*)&noDelayOption, sizeof(noDelayOption)) < 0) {
            LOG_ERROR
            // TRANSLATORS: Error disabling Nagle algorithm on SCTP control socket. Placeholders: {} 1: socket fd, 2: strerror() message.
            stdlog << formatText(gettext("Unable to set SCTP_NODELAY on SCTP control socket {}: {}!"),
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
            // TRANSLATORS: Error subscribing to SCTP notification events. Placeholders: {} 1: socket fd, 2: strerror() message.
            stdlog << formatText(gettext("Unable to configure events (SCTP_EVENTS option) on SCTP socket {}: {}!"),
                                 gControlSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }

         gMessageReader.registerSocket(IPPROTO_SCTP, gControlSocket);
      }
      else {
         if( ((errno != EPROTONOSUPPORT) && (errno != EAFNOSUPPORT)) ||
             ((gPassiveControlTCP == false)
#if defined(HAVE_QUIC)
              && (!gPassiveControlQUIC || (gQUICCertificate == nullptr) || (gQUICKey == nullptr))
#endif
             ) ) {
            LOG_FATAL
            // TRANSLATORS: Fatal error when binding SCTP control socket. Placeholders: {} 1: port number, 2: strerror() message.
            stdlog << formatText(gettext("Unable to create and bind SCTP control socket on port {}: {}!"),
                                 localPort + 1, strerror(errno)) << "\n";
            if(errno == EPROTONOSUPPORT) {
               // TRANSLATORS: Hint suggesting TCP control channel when SCTP kernel support is unavailable.
               stdlog << gettext("SCTP is not available => Try -y|--control-over-tcp for control over TCP!") << "\n";
            }
            LOG_END_FATAL
         }
         LOG_WARNING
         // TRANSLATORS: Warning when SCTP is unavailable on the host system.
         stdlog << gettext("WARNING: SCTP is not available => no control connections via SCTP possible!") << "\n"
                // TRANSLATORS: Hint explaining how to disable SCTP control connections via command-line option.
                << gettext("SCTP can be disabled by -X|--no-control-over-sctp.") << "\n";
         LOG_END
      }
   }
#endif

   // ====== Initialize TCP/MPTCP control socket ============================
   if(gPassiveControlTCP) {
      gControlSocketTCP = createAndBindSocket(
#if defined(__OpenBSD__)
                                              (gLocalControlAddresses > 0) ? gLocalControlAddressArray[0].sa.sa_family : AF_INET,
#else
                                              AF_UNSPEC,
#endif
                                              SOCK_STREAM,
#if defined(HAVE_MPTCP)
                                              (gPassiveControlMPTCP) ? IPPROTO_MPTCP : IPPROTO_TCP,
#else
                                              IPPROTO_TCP,
#endif
                                              localPort + 1,
                                              gLocalControlAddresses,
                                              (const sockaddr_union*)&gLocalControlAddressArray,
                                              true, gBindV6Only);
      if(gControlSocketTCP < 0) {
         LOG_FATAL
         // TRANSLATORS: Fatal error when binding TCP control socket. Placeholders: {} 1: port number, 2: strerror() message.
         stdlog << formatText(gettext("Unable to create and bind TCP control socket on port {}: {}!"),
                              localPort + 1, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

      if(gControlTrafficClass.has_value()) {
         setTrafficClass(gControlSocketTCP, *gControlTrafficClass
#if defined(HAVE_MPTCP)
                         , static_cast<bool>(gPassiveControlMPTCP)
#endif
                        );
      }
      gMessageReader.registerSocket(IPPROTO_TCP, gControlSocketTCP);

#if defined(__OpenBSD__)
      if(gLocalControlAddresses == 0) {
         gControlSocketTCP6 = createAndBindSocket(AF_INET6,
                                                  SOCK_STREAM,
#if defined(HAVE_MPTCP)
                                                  (gPassiveControlMPTCP) ? IPPROTO_MPTCP : IPPROTO_TCP,
#else
                                                  IPPROTO_TCP,
#endif
                                                  localPort + 1,
                                                  gLocalControlAddresses,
                                                  (const sockaddr_union*)&gLocalControlAddressArray,
                                                  true, gBindV6Only);
         if(gControlSocketTCP6 < 0) {
            LOG_FATAL
            // TRANSLATORS: Fatal error when binding IPv6 TCP control socket. Placeholders: {} 1: port number, 2: strerror() message.
            stdlog << formatText(gettext("Unable to create and bind TCP6 control socket on port {}: {}!"),
                                 localPort + 1, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         if(gControlTrafficClass.has_value()) {
            setTrafficClass(gControlSocketTCP6, *gControlTrafficClass
#if defined(HAVE_MPTCP)
                            , static_cast<bool>(gPassiveControlMPTCP)
#endif
                           );
         }
         gMessageReader.registerSocket(IPPROTO_TCP, gControlSocketTCP6);
      }
#endif
   }

   // ====== Initialize QUIC control socket =================================
#if defined(HAVE_QUIC)
   if(gPassiveControlQUIC) {
      if((gQUICCertificate != nullptr) && (gQUICKey != nullptr)) {
         gControlSocketQUIC = createAndBindSocket(AF_UNSPEC, SOCK_DGRAM, IPPROTO_QUIC,
                                                  localPort + 1,
                                                  gLocalControlAddresses,
                                                  (const sockaddr_union*)&gLocalControlAddressArray,
                                                  false, gBindV6Only);
         if(gControlSocketQUIC >= 0) {
            if(ext_setsockopt(gControlSocketQUIC, SOL_QUIC, QUIC_SOCKOPT_ALPN,
                              ALPN_NETPERFMETER_CONTROL, strlen(ALPN_NETPERFMETER_CONTROL)) < 0) {
               LOG_FATAL
               // TRANSLATORS: Error setting QUIC Application-Layer Protocol Negotiation string. Placeholders: {} 1: socket fd, 2: strerror() message.
               stdlog << formatText(gettext("Unable to configure QUIC ALPN (QUIC_SOCKOPT_ALPN option) on QUIC control socket {}: {}!"),
                                    gControlSocketQUIC, strerror(errno)) << "\n";
               LOG_END_FATAL
            }
            if(gControlTrafficClass.has_value()) {
               setTrafficClass(gControlSocketQUIC, *gControlTrafficClass);
            }
            configureQuicControlSocket(gControlSocketQUIC, gControlHBInterval, gControlHBAssocMaxRtx);
            if(ext_listen(gControlSocketQUIC, 100) < 0) {
               LOG_FATAL
               // TRANSLATORS: Error putting QUIC control socket into listening mode. Placeholders: {} 1: socket descriptor, 2: strerror() message.
               stdlog << formatText(gettext("Unable to enable listening on QUIC control socket {}: {}!"),
                                    gControlSocketQUIC, strerror(errno)) << "\n";
               LOG_END_FATAL
            }
            gMessageReader.registerSocket(IPPROTO_QUIC, gControlSocketQUIC);
         }
         else {
            if( ((errno != EPROTONOSUPPORT) && (errno != EAFNOSUPPORT)) ||
                ((gPassiveControlTCP == false) && (gControlSocket < 0)) ) {
               LOG_FATAL
               // TRANSLATORS: Fatal error when binding QUIC control socket. Placeholders: {} 1: port number, 2: strerror() message.
               stdlog << formatText(gettext("Unable to create and bind QUIC control socket on port {}: {}!"),
                                    localPort + 1, strerror(errno)) << "\n";
               LOG_END_FATAL
            }
            LOG_WARNING
            // TRANSLATORS: Warning when QUIC control channel is unavailable on the host system. Placeholders: {} 1: strerror() message, 2: port number.
            stdlog << formatText(gettext("QUIC is unavailable ({}); disabling QUIC control socket on port {}!"),
                                 strerror(errno), localPort + 1) << "\n";
            LOG_END
         }
      }
      else {
         LOG_INFO
         // TRANSLATORS: Informational note when QUIC control listener is skipped because --tls-cert and --tls-key were not given. {} is port number.
         stdlog << formatText(gettext("QUIC requires --tls-cert and --tls-key; disabling QUIC control socket on port {}!"),
                              localPort + 1) << "\n";
         LOG_END
      }
   }
#endif

   if((gControlSocket < 0) && (gControlSocketTCP < 0)
#if defined(__OpenBSD__)
      && (gControlSocketTCP6 < 0)
#endif
#if defined(HAVE_QUIC)
      && (gControlSocketQUIC < 0)
#endif
     ) {
      LOG_FATAL
      // TRANSLATORS: Fatal error when no control channel socket could be initialized in passive mode.
      stdlog << gettext("No control channel socket is available!") << "\n";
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
      // TRANSLATORS: Fatal error when binding TCP data socket. Placeholders: {} 1: port number, 2: strerror() message.
      stdlog << formatText(gettext("Unable to create and bind TCP socket on port {}: {}!"),
                           localPort, strerror(errno)) << "\n";
      LOG_END_FATAL
   }
   if(setBufferSizes(gTCPSocket, gSndBufSize, gRcvBufSize) == false) {
      LOG_FATAL
      // TRANSLATORS: Error setting socket buffer sizes (SO_SNDBUF/SO_RCVBUF). Placeholders: {} 1: socket descriptor, 2: strerror() message.
      stdlog << formatText(gettext("Unable to configure buffer sizes on TCP socket {}: {}!"),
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
         // TRANSLATORS: Fatal error when binding IPv6 TCP data socket. Placeholders: {} 1: port number, 2: strerror() message.
         stdlog << formatText(gettext("Unable to create and bind TCP6 socket on port {}: {}!"),
                              localPort, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
      if(setBufferSizes(gTCP6Socket, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         // TRANSLATORS: Error setting IPv6 TCP socket buffer sizes. Placeholders: {} 1: socket descriptor, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure buffer sizes on TCP6 socket {}: {}!"),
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
      // TRANSLATORS: Informational note when MPTCP is unavailable. Placeholders: {} 1: strerror() message, 2: port number.
      stdlog << formatText(gettext("MPTCP is unavailable ({}); disabling MPTCP socket on port {}!"),
                           strerror(errno), localPort - 1) << "\n";
      LOG_END
   }
   else {
      if(setBufferSizes(gMPTCPSocket, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         // TRANSLATORS: Error setting MPTCP socket buffer sizes. Placeholders: {} 1: socket descriptor, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure buffer sizes on MPTCP socket {}: {}!"),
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
      // TRANSLATORS: Fatal error when binding UDP socket. Placeholders: {} 1: port number, 2: strerror() message.
      stdlog << formatText(gettext("ERROR: Unable to create and bind UDP socket on port {} - {}!"),
                           localPort, strerror(errno)) << "\n";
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
         // TRANSLATORS: Fatal error when binding IPv6 UDP socket. Placeholders: {} 1: port number, 2: strerror() message.
         stdlog << formatText(gettext("ERROR: Unable to create and bind UDP6 socket on port {} - {}!"),
                              localPort, strerror(errno)) << "\n";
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
      // TRANSLATORS: Informational note when DCCP is unavailable. Placeholders: {} 1: strerror() message, 2: port number.
      stdlog << formatText(gettext("DCCP is unavailable ({}); disabling DCCP socket on port {}!"),
                           strerror(errno), localPort) << "\n";
      LOG_END
   }
   else {
      const uint32_t service[1] = { htobe32(SC_NETPERFMETER_DATA) };
      if(ext_setsockopt(gDCCPSocket, SOL_DCCP, DCCP_SOCKOPT_SERVICE, &service, sizeof(service)) < 0) {
         LOG_FATAL
         // TRANSLATORS: Error setting DCCP service code. Placeholders: {} 1: service code number, 2: socket fd, 3: strerror() message.
         stdlog << formatText(gettext("Unable to configure DCCP service code {} (DCCP_SOCKOPT_SERVICE option) on DCCP socket {}: {}!"),
                              static_cast<unsigned int>(be32toh(service[0])), gDCCPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
      if(setBufferSizes(gDCCPSocket, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         // TRANSLATORS: Error setting DCCP socket buffer sizes. Placeholders: {} 1: socket descriptor, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure buffer sizes on DCCP socket {}: {}!"),
                              gDCCPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
      const int txQlen = 128;
      if(ext_setsockopt(gDCCPSocket, SOL_DCCP, DCCP_SOCKOPT_QPOLICY_TXQLEN, &txQlen, sizeof(txQlen)) < 0) {
         LOG_WARNING
         // TRANSLATORS: Warning message when setsockopt(DCCP_SOCKOPT_QPOLICY_TXQLEN) fails. Placeholders: {} 1: queue length in packets, 2: socket fd, 3: strerror() message.
         stdlog << formatText(gettext("Unable to configure DCCP TX queue length {} (DCCP_SOCKOPT_QPOLICY_TXQLEN option) on DCCP socket {}: {}!"),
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
         // TRANSLATORS: Informational note when QUIC is unavailable. Placeholders: {} 1: strerror() message, 2: port number.
         stdlog << formatText(gettext("QUIC is unavailable ({}); disabling QUIC socket on port {}!"),
                              strerror(errno), localPort - 1) << "\n";
         LOG_END
      }
      else {
         if(ext_setsockopt(gQUICSocket, SOL_QUIC, QUIC_SOCKOPT_ALPN,
                           ALPN_NETPERFMETER_DATA, strlen(ALPN_NETPERFMETER_DATA)) < 0) {
            LOG_FATAL
            // TRANSLATORS: Error setting QUIC Application-Layer Protocol Negotiation string. Placeholders: {} 1: socket fd, 2: strerror() message.
            stdlog << formatText(gettext("Unable to configure QUIC ALPN (QUIC_SOCKOPT_ALPN option) on QUIC socket {}: {}!"),
                                 gQUICSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         if(setBufferSizes(gQUICSocket, gSndBufSize, gRcvBufSize) == false) {
            LOG_FATAL
            // TRANSLATORS: Error setting QUIC socket buffer sizes. Placeholders: {} 1: socket descriptor, 2: strerror() message.
            stdlog << formatText(gettext("Unable to configure buffer sizes on QUIC socket {}: {}!"),
                                 gQUICSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
         configureQuicKeepAlive(gQUICSocket, 15000U, 0U, true);
         if(ext_listen(gQUICSocket, 100) < 0) {
            LOG_FATAL
            // TRANSLATORS: Error putting QUIC socket into listening mode. Placeholders: {} 1: socket descriptor, 2: strerror() message.
            stdlog << formatText(gettext("Unable to enable listening on QUIC socket {}: {}!"),
                                 gQUICSocket, strerror(errno)) << "\n";
            LOG_END_FATAL
         }
      }
   }
   else {
      LOG_INFO
      // TRANSLATORS: Informational note when QUIC listener is skipped because --tls-cert and --tls-key were not given. {} is port number.
      stdlog << formatText(gettext("QUIC requires --tls-cert and --tls-key; disabling QUIC socket on port {}!"),
                           localPort - 1) << "\n";
      LOG_END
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
         // TRANSLATORS: Warning when enabling PR-SCTP fails. Placeholders: {} 1: socket fd, 2: strerror() message.
         stdlog << formatText(gettext("Unable to enable PR-SCTP (SCTP_PRSCTP option) on SCTP socket {}: {}!"),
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
         // TRANSLATORS: Error setting SCTP stream parameters. Placeholders: {} 1: socket fd, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure INIT parameters (SCTP_INITMSG option) on SCTP socket {}: {}!"),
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
         // TRANSLATORS: Error subscribing to SCTP notification events. Placeholders: {} 1: socket fd, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure events (SCTP_EVENTS option) on SCTP socket {}: {}!"),
                              gSCTPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

      // ------ Set SCTP buffer sizes ---------------------------------------
      if(setBufferSizes(gSCTPSocket, gSndBufSize, gRcvBufSize) == false) {
         LOG_FATAL
         // TRANSLATORS: Error setting SCTP socket buffer sizes. Placeholders: {} 1: socket descriptor, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure buffer sizes on SCTP socket {}: {}!"),
                              gSCTPSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }

      if(ext_listen(gSCTPSocket, 10) < 0) {
         LOG_FATAL
         // TRANSLATORS: Error putting SCTP socket into listening mode. Placeholders: {} 1: socket descriptor, 2: strerror() message.
         stdlog << formatText(gettext("Unable to enable listening on SCTP socket {}: {}!"),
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
         // TRANSLATORS: Fatal error when binding SCTP data socket. Placeholders: {} 1: port number, 2: strerror() message.
         stdlog << formatText(gettext("Unable to create and bind SCTP socket on port {}: {}!"),
                              localPort, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif

   // ====== Print status ===================================================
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
      // TRANSLATORS: Append clause for additional listening ports (e.g. ", and MPTCP on port 8999"). Placeholders: {} 1: protocol list, 2: port number.
      dataProtocols2 = formatText(gettext(", and {} on port {}"), dataProtocols2.c_str(), localPort - 1);
   }
   LOG_INFO
   {
      PropertyFormatter formatter = makePropertyFormatter();
      // TRANSLATORS: Passive mode startup summary banner.
      formatter.addLine(0, gettext("Passive Mode: Waiting for incoming connections:"));
      // TRANSLATORS: Passive mode control channel label.
      formatter.add(1, gettext("Control Channel"),
                    // TRANSLATORS: Passive mode control channel status value. Placeholders: {} 1: protocol name(s), 2: port number.
                    formatText(gettext("{} on port {}"), controlProtocols, localPort + 1));
      // TRANSLATORS: Passive mode data channel label.
      formatter.add(1, gettext("Data Channel"),
                    // TRANSLATORS: Passive mode data channel status value. Placeholders: {} 1: primary protocols, 2: base port, 3: secondary protocol append clause.
                    formatText(gettext("{} on port {}{}"), dataProtocols1, localPort, dataProtocols2));
      stdlog << formatter;
   }
   LOG_END
   LOG_TRACE
   {
      PropertyFormatter formatter = makePropertyFormatter();
      formatter.addLine(0, "Sockets:");
      formatter.add(1, "SCTP Control", std::to_string(gControlSocket));
      formatter.add(1, "TCP Control",  std::to_string(gControlSocketTCP));
#if defined(__OpenBSD__)
      formatter.add(1, "TCP6 Control", std::to_string(gControlSocketTCP6));
#endif
#if defined(HAVE_QUIC)
      formatter.add(1, "QUIC Control", std::to_string(gControlSocketQUIC));
#endif
      formatter.add(1, "TCP Data",     std::to_string(gTCPSocket));
#if defined(__OpenBSD__)
      formatter.add(1, "TCP6 Data",    std::to_string(gTCP6Socket));
#endif
#if defined(HAVE_MPTCP)
      formatter.add(1, "MPTCP Data",   std::to_string(gMPTCPSocket));
#endif
      formatter.add(1, "UDP Data",     std::to_string(gUDPSocket));
#if defined(__OpenBSD__)
      formatter.add(1, "UDP6 Data",    std::to_string(gUDP6Socket));
#endif
#if defined(HAVE_SCTP)
      formatter.add(1, "SCTP Data",    std::to_string(gSCTPSocket));
#endif
#if defined(HAVE_DCCP)
      formatter.add(1, "DCCP Data",    std::to_string(gDCCPSocket));
#endif
#if defined(HAVE_QUIC)
      formatter.add(1, "QUIC Data",    std::to_string(gQUICSocket));
#endif
      stdlog << formatter;
   }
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

   const uint64_t stopAt = (gRuntime > 0) ?
      (getMonotonicMicroTime().value + static_cast<uint64_t>(rint(gRuntime * 1000000.0))) : ~0ULL;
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
      // TRANSLATORS: Error message when target remote endpoint string cannot be parsed. {} is the endpoint string.
      std::cerr << formatText(gettext("ERROR: Invalid remote address {}!"), remoteEndpoint) << "\n";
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
   {
      PropertyFormatter formatter = makePropertyFormatter();
      // TRANSLATORS: Header for active mode test execution.
      formatter.addLine(0, gettext("Active Mode:"));
      // TRANSLATORS: Active mode display label for hexadecimal measurement ID.
      formatter.add(1, gettext("Measurement ID"),
                    // TRANSLATORS: Hexadecimal measurement ID format (e.g. "$1a2b3c4d"). Placeholder: {:x} is hex measurement ID.
                    formatText(gettext("${:x}"), measurementID));

      std::ostringstream remoteAddrStream;
      printAddress(remoteAddrStream, &remoteAddress.sa, true);
      // TRANSLATORS: Active mode display label for remote target address.
      formatter.add(1, gettext("Remote Address"), remoteAddrStream.str());

      std::ostringstream controlAddrStream;
      printAddress(controlAddrStream, &controlAddress.sa, true);
      // TRANSLATORS: Status indication while establishing control channel. {} is protocol name (SCTP, TCP, MPTCP, QUIC).
      controlAddrStream << formatText(gettext(" - connecting via {} ..."), controlProtocol);
      // TRANSLATORS: Active mode display label for remote control address.
      formatter.add(1, gettext("Control Address"), controlAddrStream.str());

      stdlog << formatter;
   }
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
      // TRANSLATORS: Fatal error when creating active control socket. {} is strerror() message.
      stdlog << formatText(gettext("Unable to create and bind control socket: {}!"),
                       strerror(errno)) << "\n";
      if( (gActiveControlProtocol == IPPROTO_SCTP) && (errno == EPROTONOSUPPORT) ) {
         // TRANSLATORS: Hint suggesting TCP control channel when SCTP kernel support is unavailable.
         stdlog << gettext("SCTP is not available => Try -y|--control-over-tcp for control over TCP!") << "\n";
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
         // TRANSLATORS: Error configuring SCTP default send parameters. Placeholders: {} 1: socket fd, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket {}: {}!"),
                              gControlSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif
#if defined(HAVE_QUIC)
   if(gActiveControlProtocol == IPPROTO_QUIC) {
      configureQuicControlSocket(gControlSocket, gControlHBInterval, gControlHBAssocMaxRtx);
   }
#endif
   if(!applyControlQoS(gControlSocket, &controlAddress, false,
                       gControlHasFlowLabel, gControlFlowLabelAddr, gControlFlowLabelValue
#if defined(HAVE_MPTCP)
                       , (gActiveControlProtocol == IPPROTO_MPTCP)
#endif
                      )) {
      ext_close(gControlSocket);
      finishLogging();
      std::exit(1);
   }
   if((gControlFlowLabel.Mode == FlowLabelMode::Explicit) &&
      (controlAddress.sa.sa_family == AF_INET6) &&
      (!IN6_IS_ADDR_V4MAPPED(&controlAddress.in6.sin6_addr))) {
      controlAddress.in6.sin6_flowinfo = htobe32(gControlFlowLabel.Label & 0x000fffffU);
   }
   if(ext_connect(gControlSocket, &controlAddress.sa, getSocklen(&controlAddress.sa)) < 0) {
      LOG_FATAL
      // TRANSLATORS: Fatal error when connecting to remote control endpoint. {} is strerror() message.
      stdlog << formatText(gettext("Unable to establish control association: {}!"),
                       strerror(errno)) << "\n";
      if(gActiveControlProtocol == IPPROTO_SCTP) {
         // TRANSLATORS: Troubleshooting suggestion for SCTP connection failures behind NAT/firewalls.
         stdlog << gettext("Note: Try -y|--control-over-tcp for control over TCP in case of NAT traversal or restrictive firewalls!") << "\n";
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
         // TRANSLATORS: Error configuring SCTP default send parameters. Placeholders: {} 1: socket fd, 2: strerror() message.
         stdlog << formatText(gettext("Unable to configure default send parameters (SCTP_DEFAULT_SEND_PARAM option) on SCTP control socket {}: {}!"),
                              gControlSocket, strerror(errno)) << "\n";
         LOG_END_FATAL
      }
   }
#endif
#if defined(HAVE_QUIC)
   if(gActiveControlProtocol == IPPROTO_QUIC) {
      QuicTlsConfig tlsConfig;
      tlsConfig.alpn     = ALPN_NETPERFMETER_CONTROL;
      tlsConfig.hostname = gQUICHostname;
      tlsConfig.caFile   = gQUICCA;
      tlsConfig.certFile = gQUICCertificate;
      tlsConfig.keyFile  = gQUICKey;

      if(quicClientHandshake(gControlSocket, tlsConfig) != 0) {
         LOG_FATAL
         // TRANSLATORS: Fatal error when QUIC TLS handshake fails on active control connection.
         stdlog << gettext("Unable to complete QUIC handshake on control connection!") << "\n";
         LOG_END_FATAL
      }
      quicRegisterControlSocket(gControlSocket, true);
   }
   else
#endif
#if defined(HAVE_SCTP)
   if(gActiveControlProtocol == IPPROTO_SCTP) {
      configureSCTPHeartbeats(gControlSocket, SCTP_CURRENT_ASSOC, &controlAddress,
                              std::optional<uint32_t>(gControlHBInterval),
                              std::optional<uint32_t>(gControlHBPathMaxRtx),
                              std::optional<uint32_t>(gControlHBAssocMaxRtx));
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
         std::exit(1);
      }
   }

   LOG_TRACE
   stdlog << "<okay; sd=" << gControlSocket << ">\n";
   LOG_END
   setControlOperationTimeout(gControlHBInterval, gControlHBAssocMaxRtx);
   gMessageReader.registerSocket(gActiveControlProtocol, gControlSocket, true, 65535, &controlAddress);


   // ====== Handle command-line parameters =================================

   // ------ Create and register pre-validated flows ------------------------
   for(const std::vector<ParsedFlowSpec>& parsedStreams : gParsedAssocSpecs) {
      Flow* lastFlow = nullptr;
      for(const ParsedFlowSpec& parsedFlow : parsedStreams) {
         lastFlow = createFlow(lastFlow, parsedFlow, measurementID, remoteAddress);
         if(!performNetPerfMeterAddFlow(&gMessageReader, gControlSocket, lastFlow, gVectorFileFormat)) {
            FlowManager::getFlowManager()->removeAllMeasurements(gControlSocket);
            LOG_FATAL
            // TRANSLATORS: Fatal error when sending ADD_FLOW command to passive peer over control channel.
            stdlog << gettext("ERROR: Unable to add flow to remote node!") << "\n";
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
                                gScalarNamePattern, gScalarFileFormat,
                                gControlTrafficClass, gControlFlowLabel,
                                gControlHBInterval, gControlHBPathMaxRtx,
                                gControlHBAssocMaxRtx)) {
      LOG_FATAL
      // TRANSLATORS: Fatal error when sending START command to passive peer over control channel.
      stdlog << gettext("ERROR: Unable to start measurement!") << "\n";
      LOG_END_FATAL
   }


   // ====== Main loop ======================================================
   const uint64_t stopAt = (gRuntime > 0) ?
      (getMonotonicMicroTime().value + static_cast<uint64_t>(rint(gRuntime * 1000000.0))) : ~0ULL;
   signal(SIGPIPE, SIG_IGN);
   installBreakDetector();

   bool controlChannelBroken = false;
   FlowManager::getFlowManager()->configureDisplay(gDisplayEnabled);
   while( (!breakDetected()) && (!gStopTimeReached) ) {
      if(!mainLoop(true, stopAt)) {
         // TRANSLATORS: Notification when measurement is aborted due to error or break.
         std::cout << "\n" << gettext("*** Aborted ***") << "\n";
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
   // TRANSLATORS: Log notification indicating measurement shutdown sequence.
   stdlog << gettext("Shutdown") << "\n";
   LOG_END
   if(controlChannelBroken ||
      !performNetPerfMeterStop(&gMessageReader, gControlSocket, measurementID)) {
#if defined(HAVE_QUIC)
      if(gActiveControlProtocol == IPPROTO_QUIC) {
         quicDeregisterControlSocket(gControlSocket);
      }
#endif
      if(gControlSocket >= 0) {
         if(gControlHasFlowLabel) {
            releaseFlowLabel(gControlSocket, gControlFlowLabelAddr, gControlFlowLabelValue);
            gControlHasFlowLabel = false;
         }
         gMessageReader.deregisterSocket(gControlSocket);
         ext_close(gControlSocket);
         gControlSocket = -1;
      }
      LOG_FATAL
      // TRANSLATORS: Fatal error when STOP command or result retrieval fails.
      stdlog << gettext("Unable to stop measurement and download the results!") << "\n";
      LOG_END_FATAL
   }

#if defined(HAVE_QUIC)
   if(gActiveControlProtocol == IPPROTO_QUIC) {
      quicDeregisterControlSocket(gControlSocket);
   }
#endif
   if(gControlSocket >= 0) {
      if(gControlHasFlowLabel) {
         releaseFlowLabel(gControlSocket, gControlFlowLabelAddr, gControlFlowLabelValue);
         gControlHasFlowLabel = false;
      }
      gMessageReader.deregisterSocket(gControlSocket);
      ext_close(gControlSocket);
      gControlSocket = -1;
   }
}



// ###### Main program ######################################################
int main(int argc, char** argv)
{
   // ====== Initialise locale support ======================================
   if(std::setlocale(LC_ALL, "") == nullptr) {
      std::setlocale(LC_ALL, "C.UTF-8");
   }
   std::setlocale(LC_NUMERIC, "C");   // Use "." for fractional numbers!

   // ====== Initialise i18n support ========================================
#if defined(ENABLE_NLS)
#if !defined(_WIN32)
   const char* textdomaindir     = std::getenv("TEXTDOMAINDIR");
#else
   char*       textdomaindir     = nullptr;
   size_t      textdomaindirsize = 0;
   _dupenv_s(&textdomaindir, &textdomaindirsize, "TEXTDOMAINDIR");
#endif
   bindtextdomain("netperfmeter",
                  ( ((textdomaindir) && (textdomaindir[0] != 0x00)) ?
                       textdomaindir : PROJECT_LOCALEDIR ));
#if defined(_WIN32)
   if(textdomaindir) {
       free(textdomaindir);
   }
#endif
   bind_textdomain_codeset("netperfmeter", "UTF-8");
   textdomain("netperfmeter");
#endif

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
         // TRANSLATORS: Error message when running in active mode without specifying any flows.
         std::cerr << gettext("ERROR: No flows specified!") << "\n";
         return 1;
      }
      parseAndValidateFlowSpecs();
   }

   // ====== Start logging ==================================================
   beginLogging();
   LOG_INFO
   // TRANSLATORS: Main startup banner. Placeholders: {} 1: package version, 2: operational mode ("Active Mode" or "Passive Mode").
   stdlog << formatText(gettext("Network Performance Meter {} in {}"),
                        PROJECT_VERSION,
                        inPassiveMode ? /* TRANSLATORS: Operational mode label for receiver/server instance. */ gettext("Passive Mode")
                                      : /* TRANSLATORS: Operational mode label for sender/client instance. */   gettext("Active Mode")) << "\n";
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
