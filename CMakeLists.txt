# ==========================================================================
#         _   _      _   ____            __ __  __      _
#        | \ | | ___| |_|  _ \ ___ _ __ / _|  \/  | ___| |_ ___ _ __
#        |  \| |/ _ \ __| |_) / _ \ '__| |_| |\/| |/ _ \ __/ _ \ '__|
#        | |\  |  __/ |_|  __/  __/ |  |  _| |  | |  __/ ||  __/ |
#        |_| \_|\___|\__|_|   \___|_|  |_| |_|  |_|\___|\__\___|_|
#
#                  NetPerfMeter -- Network Performance Meter
#                 Copyright (C) 2009-2027 by Thomas Dreibholz
# ==========================================================================
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <http://www.gnu.org/licenses/>.
#
# Contact:  dreibh@simula.no
# Homepage: https://www.nntb.no/~dreibh/netperfmeter/

CMAKE_MINIMUM_REQUIRED(VERSION 3.12)
SET(BUILD_MAJOR "3")
SET(BUILD_MINOR "0")
SET(BUILD_PATCH "0~rc1")
STRING(REGEX MATCH "^[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?(\\.[0-9]+)?" CMAKE_COMPAT_VERSION "${BUILD_MAJOR}.${BUILD_MINOR}.${BUILD_PATCH}")
PROJECT(netperfmeter
        VERSION      "${CMAKE_COMPAT_VERSION}"
        LANGUAGES    C CXX
        HOMEPAGE_URL "https://www.nntb.no/~dreibh/netperfmeter")
SET(PROJECT_SOURCE_URL     "https://github.com/dreibh/netperfmeter")
SET(PROJECT_BUGTRACKER_URL "https://github.com/dreibh/netperfmeter/issues")
SET(PROJECT_COPYRIGHT      "Copyright (C) 2013-2027 by Thomas Dreibholz")

SET(CMAKE_CXX_STANDARD          20)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS        OFF)


#############################################################################
#### CMAKE INCLUDES                                                      ####
#############################################################################

INCLUDE(CheckCCompilerFlag)
INCLUDE(CheckCSourceCompiles)
INCLUDE(CheckSymbolExists)
INCLUDE(CheckCSourceRuns)
INCLUDE(CheckIncludeFile)
INCLUDE(CheckStructHasMember)
INCLUDE(CheckSymbolExists)
INCLUDE(GNUInstallDirs)


#############################################################################
#### TESTING                                                             ####
#############################################################################

INCLUDE(CTest)


#############################################################################
#### PACKAGING                                                           ####
#############################################################################

SET(CPACK_SOURCE_GENERATOR "TXZ")
SET(CPACK_SOURCE_PACKAGE_FILE_NAME
    "${CMAKE_PROJECT_NAME}-${BUILD_MAJOR}.${BUILD_MINOR}.${BUILD_PATCH}")
SET(CPACK_SOURCE_IGNORE_FILES "\\\\.git;\\\\.swp$;~$;\\\\.\\\\#;/\\\\#")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "^${PROJECT_SOURCE_DIR}/${CMAKE_PROJECT_NAME}[_-]")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "\\\\.make$|\\\\.log$|\\\\.pc$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "/CMakeCache\\\\.txt$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "/(CMakeFiles|CMakeScripts|_CPack_Packages)/")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "/LC_MESSAGES/|\\\\.pot$|\\\\.merged\\\\.po$|\\\\.g?mo$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "/package-version\\\\.h$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "/packaging\\\\.conf$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "^${PROJECT_SOURCE_DIR}/(po.*/|src.*/|)Makefile$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "/(cmake_install|CTestTestfile)\\\\.cmake$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "^${PROJECT_SOURCE_DIR}/[^/]*\\\\.cmake$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "^${PROJECT_SOURCE_DIR}/DartConfiguration\\\\.tcl$")
LIST(APPEND CPACK_SOURCE_IGNORE_FILES "^${PROJECT_SOURCE_DIR}/Testing/")
INCLUDE(CPack)

ADD_CUSTOM_TARGET(dist COMMAND ${CMAKE_MAKE_PROGRAM} clean package_source)


#############################################################################
#### UNINSTALL                                                           ####
#############################################################################

IF(NOT TARGET uninstall)
   CONFIGURE_FILE(
      "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cmake-uninstall.cmake.in"
      "${CMAKE_CURRENT_BINARY_DIR}/cmake-uninstall.cmake"
      @ONLY)

   ADD_CUSTOM_TARGET(uninstall
      COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_BINARY_DIR}/cmake-uninstall.cmake)
ENDIF()


#############################################################################
#### OS-DEPENDENT                                                        ####
#############################################################################

IF (CMAKE_SYSTEM_NAME MATCHES "Linux")
   MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
ELSEIF (CMAKE_SYSTEM_NAME MATCHES "FreeBSD")
   MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
ELSEIF (CMAKE_SYSTEM_NAME MATCHES "NetBSD")
   MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
   IF(NOT DEFINED CMAKE_INSTALL_RPATH_USE_LINK_PATH)
      SET(CMAKE_INSTALL_RPATH_USE_LINK_PATH ON)
   ENDIF()
   IF(NOT DEFINED CMAKE_INSTALL_RPATH)
      SET(CMAKE_INSTALL_RPATH "${CMAKE_INSTALL_FULL_LIBDIR}")
   ENDIF()
ELSEIF (CMAKE_SYSTEM_NAME MATCHES "OpenBSD")
   MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
ELSEIF (CMAKE_SYSTEM_NAME MATCHES "SunOS")
   MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
ELSEIF (CMAKE_SYSTEM_NAME MATCHES "GNU")
   MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
ELSEIF (CMAKE_SYSTEM_NAME MATCHES "Darwin")
   MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
ELSE()
   MESSAGE(FATAL_ERROR "${CMAKE_SYSTEM_NAME} not supported (yet?)")
ENDIF()


#############################################################################
#### OPTIONS                                                             ####
#############################################################################

OPTION(WITH_STATIC_LIBRARIES  "Build static libraries"                         ON)
OPTION(WITH_SHARED_LIBRARIES  "Build shared libraries"                         ON)
OPTION(STATIC_BUILD           "Build statically-linked executables"            OFF)

OPTION(WITH_I18N              "Build with Internationalization (i18n) support" ON)

OPTION(WITH_LIBFILEIO         "Build File I/O library (libfileio)"             ON)
OPTION(WITH_NETPERFMETER      "Build NetPerfMeter"                             ON)
OPTION(WITH_CREATESUMMARY     "Build CreateSummary tool"                       ON)
OPTION(WITH_COMBINESUMMARIES  "Build CombineSummaries tool"                    ON)
OPTION(WITH_EXTRACTVECTORS    "Build ExtractVectors tool"                      ON)
OPTION(WITH_RUNTIMEESTIMATOR  "Build RuntimeEstimator tool"                    ON)
OPTION(WITH_GETABSTIME        "Build GetAbsTime tool"                          ON)
OPTION(WITH_GETRELATIVEPATH   "Build GetRelativePath tool"                     ON)
OPTION(WITH_PLOT_PROGRAMS     "Include plot programs"                          ON)
OPTION(WITH_PDFEMBEDFONTS     "Include PDFEmbedFonts tool"                     ON)
OPTION(WITH_SETPDFMETADATA    "Include SetPDFMetadata tool"                    ON)

OPTION(WITH_KERNEL_SCTP       "Use Kernel SCTP"                                ON)
OPTION(WITH_ICONS             "Build NetPerfMeter icons and logo files"        ON)
OPTION(WITH_EXAMPLE_SCRIPTS   "Include example scripts"                        ON)
OPTION(WITH_EXAMPLE_RESULTS   "Include example results"                        ON)

IF (WITH_NETPERFMETER OR WITH_CREATESUMMARY OR WITH_COMBINESUMMARIES OR WITH_EXTRACTVECTORS)
   IF (NOT WITH_LIBFILEIO)
      MESSAGE(FATAL_ERROR "WITH_LIBFILEIO must be enabled when building NetPerfMeter, CreateSummary, CombineSummaries, or ExtractVectors!")
   ENDIF()
ENDIF()

IF (WITH_LIBFILEIO)
   IF ((NOT WITH_STATIC_LIBRARIES) AND (NOT WITH_SHARED_LIBRARIES))
      MESSAGE(FATAL_ERROR "Static (WITH_STATIC_LIBRARIES) or shared (WITH_SHARED_LIBRARIES) libraries must be enabled!")
   ENDIF()
   IF (STATIC_BUILD AND (NOT WITH_STATIC_LIBRARIES))
      MESSAGE(FATAL_ERROR "Statically-linked executables (STATIC_BUILD) require static libraries (WITH_STATIC_LIBRARIES)!")
   ENDIF()
ENDIF()


#############################################################################
#### CHECKS                                                              ####
#############################################################################

CHECK_SYMBOL_EXISTS(strlcat "string.h" HAVE_STRLCAT)
IF (HAVE_STRLCAT)
   ADD_DEFINITIONS(-DHAVE_STRLCAT)
ENDIF()

CHECK_SYMBOL_EXISTS(strlcpy "string.h" HAVE_STRLCPY)
IF (HAVE_STRLCPY)
   ADD_DEFINITIONS(-DHAVE_STRLCPY)
ENDIF()


#############################################################################
#### COMPILER FLAGS                                                      ####
#############################################################################

# ------ Check for "address-of-packed-member" -------------------------------
CHECK_C_COMPILER_FLAG("-Waddress-of-packed-member -Werror" HAS_ADDRESS_OF_PACKED_MEMBER)
IF (HAS_ADDRESS_OF_PACKED_MEMBER)
   # Disable "address-of-packed-member" warning:
   SET(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS}   -Wno-address-of-packed-member")
   SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-address-of-packed-member")
ENDIF()

ADD_COMPILE_OPTIONS(-Wall -Wextra -Wsign-conversion -Wno-vla -Wno-unused-parameter)
ADD_COMPILE_DEFINITIONS(_FILE_OFFSET_BITS=64 _TIME_BITS=64)


#############################################################################
#### COMPILE CHECKS                                                      ####
#############################################################################

IF (WITH_NETPERFMETER)
   # ====== Structure members ===============================================
   CHECK_STRUCT_HAS_MEMBER("struct sockaddr" "sa_len" "sys/types.h;sys/socket.h" HAVE_SA_LEN)
   IF (HAVE_SA_LEN)
       MESSAGE(STATUS "HAVE_SA_LEN")
       ADD_DEFINITIONS(-DHAVE_SA_LEN)
   ENDIF()

   CHECK_STRUCT_HAS_MEMBER("struct sockaddr_in" "sin_len" "sys/types.h;netinet/in.h" HAVE_SIN_LEN)
   IF (HAVE_SIN_LEN)
       MESSAGE(STATUS "HAVE_SIN_LEN")
       ADD_DEFINITIONS(-DHAVE_SIN_LEN)
   ENDIF()

   CHECK_STRUCT_HAS_MEMBER("struct sockaddr_in6" "sin6_len" "sys/types.h;netinet/in.h" HAVE_SIN6_LEN)
   IF (HAVE_SIN6_LEN)
       MESSAGE(STATUS "HAVE_SIN6_LEN")
       ADD_DEFINITIONS(-DHAVE_SIN6_LEN)
   ENDIF()

   CHECK_STRUCT_HAS_MEMBER("struct sockaddr_storage" "ss_len" "sys/types.h;sys/socket.h" HAVE_SS_LEN)
   IF (HAVE_SS_LEN)
       MESSAGE(STATUS "HAVE_SS_LEN")
       ADD_DEFINITIONS(-DHAVE_SS_LEN)
   ENDIF()

   IF (NOT CMAKE_SYSTEM_NAME STREQUAL "GNU")
      CHECK_SYMBOL_EXISTS(TCP_CONGESTION "netinet/tcp.h" HAVE_TCP_CONGESTION)
   ENDIF()

   # ====== IEEE floating-point numbers =====================================
   CHECK_C_SOURCE_RUNS("
   #include <stdio.h>

   union DoubleIntUnion
   {
      double             Double;
      unsigned long long Integer;
   };

   int main (int argc, char** argv)
   {
      union DoubleIntUnion value;

      value.Double = 0.0;
      if(value.Integer != 0ULL) {
         return(1);
      }
      value.Double = 1000.5;
      if(value.Integer != 0x408f440000000000ULL) {
         return(1);
      }
      value.Double = -1000.5;
      if(value.Integer != 0xc08f440000000000ULL) {
         return(1);
      }

      return 0;
   }"
   USES_IEEEFP_FP)

   IF (USES_IEEEFP_FP)
      ADD_DEFINITIONS(-DHAVE_IEEE_FP)
   ENDIF()
ENDIF()


#############################################################################
#### REQUIREMENTS                                                        ####
#############################################################################

IF (WITH_NETPERFMETER)
   # ====== Threads =========================================================
   FIND_PACKAGE(Threads REQUIRED)

   # ====== Solaris: libsocket, libnsl, and libkstat ========================
   IF (CMAKE_SYSTEM_NAME MATCHES "SunOS")
      FIND_LIBRARY(SOCKET_LIBRARY socket REQUIRED)
      FIND_LIBRARY(NSL_LIBRARY    nsl    REQUIRED)
      FIND_LIBRARY(KSTAT_LIBRARY  kstat  REQUIRED)
   ENDIF()
ENDIF()

# ====== NetBSD: libiberty ==================================================
IF (WITH_NETPERFMETER OR WITH_CREATESUMMARY OR WITH_COMBINESUMMARIES OR
    WITH_EXTRACTVECTORS OR WITH_RUNTIMEESTIMATOR OR WITH_GETABSTIME OR
    WITH_GETRELATIVEPATH)
   IF (CMAKE_SYSTEM_NAME MATCHES "NetBSD")
      FIND_LIBRARY(LIBIBERTY_LIBRARY NAMES iberty PATHS /usr/pkg/lib)
      FIND_PATH(LIBIBERTY_INCLUDE_DIR NAMES libiberty.h PATHS /usr/pkg/include)
      IF ((LIBIBERTY_LIBRARY) AND (LIBIBERTY_INCLUDE_DIR))
         ADD_DEFINITIONS(-DHAVE_LIBIBERTY)
         MESSAGE(STATUS "Libiberty library found:")
         MESSAGE(STATUS " LIBIBERTY_LIBRARY:     ${LIBIBERTY_LIBRARY}")
         MESSAGE(STATUS " LIBIBERTY_INCLUDE_DIR: ${LIBIBERTY_INCLUDE_DIR}")
      ELSE()
         MESSAGE(FATAL_ERROR
                 "Cannot find Libiberty library! Try:\n"
                 " * NetBSD: sudo pkgin -y install libiberty")
      ENDIF()
   ENDIF()
ENDIF()

IF (WITH_LIBFILEIO)
   # ====== libz ============================================================
   FIND_LIBRARY(Z_LIBRARY NAMES z)
   FIND_PATH(Z_INCLUDE_DIR NAMES zlib.h)
   IF (Z_LIBRARY AND Z_INCLUDE_DIR)
      MESSAGE(STATUS "GZip library found:")
      MESSAGE(STATUS " Z_LIBRARY:     ${Z_LIBRARY}")
      MESSAGE(STATUS " Z_INCLUDE_DIR: ${Z_INCLUDE_DIR}")
   ELSE()
      MESSAGE(FATAL_ERROR
              "Cannot find Z library! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y zlib1g-dev\n"
              " * Fedora:        sudo dnf install -y zlib-ng-compat-devel\n"
              " * OpenSUSE:      sudo zypper install -y zlib-devel\n"
              " * Alpine:        sudo apk add zlib-ng-dev\n"
              " * FreeBSD:       (should be installed by default)\n"
              " * NetBSD:        (should be installed by default)\n"
              " * OpenBSD:       (should be installed by default)\n"
              " * Solaris:       sudo pkg install zlib\n"
              " * Apple:         brew install zlib")
   ENDIF()

   # ====== libbz2 ==========================================================
   FIND_LIBRARY(BZ2_LIBRARY NAMES bz2)
   FIND_PATH(BZ2_INCLUDE_DIR NAMES bzlib.h)
   IF (BZ2_LIBRARY AND BZ2_INCLUDE_DIR)
      MESSAGE(STATUS "BZip2 library found:")
      MESSAGE(STATUS " BZ2_LIBRARY:     ${BZ2_LIBRARY}")
      MESSAGE(STATUS " BZ2_INCLUDE_DIR: ${BZ2_INCLUDE_DIR}")
   ELSE()
      MESSAGE(FATAL_ERROR
              "Cannot find BZip2 library! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y libbz2-dev\n"
              " * Fedora:        sudo dnf install -y bzip2-devel\n"
              " * OpenSUSE:      sudo zypper install -y libbz2-devel\n"
              " * Alpine:        sudo apk add bzip2-dev\n"
              " * FreeBSD:       sudo pkg install -y bzip2\n"
              " * NetBSD:        (should be installed by default)\n"
              " * OpenBSD:       (should be installed by default)\n"
              " * Solaris:       sudo pkg install bzip2\n"
              " * Apple:         brew install bzip2")
   ENDIF()

   # ====== liblzma =========================================================
   IF (CMAKE_SYSTEM_NAME MATCHES "NetBSD")
      FIND_LIBRARY(LZMA_LIBRARY NAMES lzma PATHS /usr/lib NO_DEFAULT_PATH)
      FIND_PATH(LZMA_INCLUDE_DIR NAMES lzma.h PATHS /usr/include NO_DEFAULT_PATH)
   ENDIF()
   FIND_LIBRARY(LZMA_LIBRARY NAMES lzma)
   FIND_PATH(LZMA_INCLUDE_DIR NAMES lzma.h)
   IF (LZMA_LIBRARY AND LZMA_INCLUDE_DIR)
      MESSAGE(STATUS "LZMA library found:")
      MESSAGE(STATUS " LZMA_LIBRARY:     ${LZMA_LIBRARY}")
      MESSAGE(STATUS " LZMA_INCLUDE_DIR: ${LZMA_INCLUDE_DIR}")
   ELSE()
      MESSAGE(FATAL_ERROR
              "Cannot find LZMA library! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y liblzma-dev\n"
              " * Fedora:        sudo dnf install -y xz-devel\n"
              " * OpenSUSE:      sudo zypper install -y xz-devel\n"
              " * Alpine:        sudo apk add xz-dev\n"
              " * FreeBSD:       sudo pkg install -y lzmalib\n"
              " * NetBSD:        sudo pkgin -y install lzmalib\n"
              " * OpenBSD:       sudo pkg_add xz\n"
              " * Solaris:       sudo pkg install compress/xz\n"
              " * Apple:         brew install xz")
   ENDIF()

   # ====== libzstd =========================================================
   FIND_LIBRARY(ZSTD_LIBRARY NAMES zstd)
   FIND_PATH(ZSTD_INCLUDE_DIR NAMES zstd.h)
   IF (ZSTD_LIBRARY AND ZSTD_INCLUDE_DIR)
      MESSAGE(STATUS "ZSTD library found:")
      MESSAGE(STATUS " ZSTD_LIBRARY:     ${ZSTD_LIBRARY}")
      MESSAGE(STATUS " ZSTD_INCLUDE_DIR: ${ZSTD_INCLUDE_DIR}")
   ELSE()
      MESSAGE(FATAL_ERROR
              "Cannot find ZSTD library! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y libzstd-dev\n"
              " * Fedora:        sudo dnf install -y libzstd-devel\n"
              " * OpenSUSE:      sudo zypper install -y libzstd-devel\n"
              " * Alpine:        sudo apk add libzstd-devel\n"
              " * FreeBSD:       sudo pkg install -y zstd\n"
              " * NetBSD:        sudo pkgin -y install zstd\n"
              " * OpenBSD:       sudo pkg_add zstd\n"
              " * Solaris:       sudo pkg install compress/zstd\n"
              " * Apple:         brew install zstd")
   ENDIF()
ENDIF()

IF (WITH_NETPERFMETER)
   # ====== SCTP support ====================================================
   IF (WITH_KERNEL_SCTP)
      ADD_DEFINITIONS(-DHAVE_KERNEL_SCTP)

      # ------ Kernel SCTP --------------------------------------------------
      CHECK_C_SOURCE_COMPILES("
   #include <sys/types.h>
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <netinet/sctp.h>

   int main (int argc, char** argv)
   {
      volatile int domain = IPPROTO_SCTP;
      return 0;
   }"
      HAVE_NETINET_SCTP_H)

      IF (HAVE_NETINET_SCTP_H)
         SET(SCTP_INCLUDE "netinet/sctp.h")
         ADD_DEFINITIONS(-DHAVE_SCTP -DHAVE_NETINET_SCTP_H)
      ENDIF()

      # ------ Linux LK-SCTP / Solaris libsctp library ----------------------
      IF (CMAKE_SYSTEM_NAME MATCHES "Linux")
         MESSAGE(STATUS "${CMAKE_SYSTEM_NAME} supported")
         FIND_LIBRARY(SCTP_LIBRARY sctp)
         FIND_PATH(SCTP_INCLUDE_DIR NAMES netinet/sctp.h)
         IF (SCTP_LIBRARY AND SCTP_INCLUDE_DIR)
            MESSAGE(STATUS "LK-SCTP library found:")
            MESSAGE(STATUS " SCTP_LIBRARY:     ${SCTP_LIBRARY}")
            MESSAGE(STATUS " SCTP_INCLUDE_DIR: ${SCTP_INCLUDE_DIR}")
         ELSE()
            MESSAGE(FATAL_ERROR
                  "Cannot find Linux Kernel SCTP library! Try:\n"
                  " * Ubuntu/Debian: sudo apt install -y libsctp-dev\n"
                  " * Fedora:        sudo dnf install -y lksctp-tools-devel\n"
                  " * OpenSUSE:      sudo zypper install -y lksctp-tools-devel\n"
                  " * Alpine:        sudo apk add lksctp-tools-dev\n")
         ENDIF()
      ELSEIF (CMAKE_SYSTEM_NAME MATCHES "SunOS")
         FIND_LIBRARY(SCTP_LIBRARY sctp)
         IF (SCTP_LIBRARY)
            MESSAGE(STATUS "Solaris SCTP library found: ${SCTP_LIBRARY}")
         ELSE()
            MESSAGE(FATAL_ERROR
                  "Cannot find Solaris SCTP library! Try:\n"
                  " * Solaris:       (always included as part of base system)\n")
         ENDIF()
      ENDIF()

      # ------ Test whether an SCTP socket can be created -------------------
      IF (HAVE_NETINET_SCTP_H)
         SET(CMAKE_REQUIRED_LIBRARIES_BACKUP ${CMAKE_REQUIRED_LIBRARIES})
         IF (SCTP_LIBRARY)
            LIST(APPEND CMAKE_REQUIRED_LIBRARIES ${SCTP_LIBRARY})
         ENDIF()
         IF (SOCKET_LIBRARY)
            LIST(APPEND CMAKE_REQUIRED_LIBRARIES ${SOCKET_LIBRARY})
         ENDIF()
         IF (NSL_LIBRARY)
            LIST(APPEND CMAKE_REQUIRED_LIBRARIES ${NSL_LIBRARY})
         ENDIF()

         CHECK_C_SOURCE_RUNS("
   #include <sys/types.h>
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <unistd.h>
   #include <netinet/sctp.h>

   int main (int argc, char** argv)
   {
      int sd = socket(AF_INET, SOCK_SEQPACKET, IPPROTO_SCTP);
      if(sd < 0) {
         sd = socket(AF_INET, SOCK_STREAM, IPPROTO_SCTP);
      }
      if(sd < 0) {
         return 1;
      }
      close(sd);
      return 0;
   }"
         HAVE_SCTP_SOCKET)

         SET(CMAKE_REQUIRED_LIBRARIES ${CMAKE_REQUIRED_LIBRARIES_BACKUP})

         IF (HAVE_SCTP_SOCKET)
            MESSAGE(STATUS "Kernel SCTP socket creation successful: SCTP is available for tests")
            SET(HAVE_SCTP_FOR_TESTS TRUE CACHE INTERNAL "SCTP socket creation supported for tests")
            ADD_DEFINITIONS(-DHAVE_SCTP_SOCKET)
         ELSE()
            MESSAGE(STATUS "Kernel SCTP socket creation failed: SCTP is NOT available for tests")
            SET(HAVE_SCTP_FOR_TESTS FALSE CACHE INTERNAL "SCTP socket creation supported for tests")
         ENDIF()
      ENDIF()

   ELSE()
      # ====== SCTPLIB User-Space SCTP ======================================
      CHECK_INCLUDE_FILE(sctp.h HAVE_SCTPLIB_SCTP_H)
      FIND_LIBRARY(SCTPLIB_LIB sctplib)
      MESSAGE(STATUS "sctplib found: ${SCTPLIB_LIB}")
      IF (NOT HAVE_SCTPLIB_SCTP_H OR NOT SCTPLIB_LIB)
         MESSAGE(FATAL_ERROR
                 "Cannot find libsctplib user-space SCTP library! Try -DWITH_KERNEL_SCTP=1?")
      ENDIF()

      CHECK_INCLUDE_FILE(sctp.h HAVE_SCTPSOCKET_SCTP_H)
      FIND_LIBRARY(SCTPSOCKET_LIB sctpsocket)
      MESSAGE(STATUS "sctpsocket found: ${SCTPSOCKET_LIB}")
      IF (NOT HAVE_SCTPSOCKET_SCTP_H OR NOT SCTPSOCKET_LIB)
         MESSAGE(FATAL_ERROR
                 "Cannot find libsctpsocket sockets API for user-space SCTP library! Try -DWITH_KERNEL_SCTP=1?")
      ENDIF()

      FIND_PACKAGE(PkgConfig)
      PKG_CHECK_MODULES(GLIB glib-2.0)
      IF (NOT ${GLIB_LIBS})
         MESSAGE(FATAL_ERROR
                 "Cannot find libglib-2.0!")
      ENDIF()

      SET(SCTP_LIBRARY ${SCTPSOCKET_LIB} ${SCTPLIB_LIB} ${GLIB_LIBRARIES})
   ENDIF()

   # ====== DCCP support ====================================================
   CHECK_C_SOURCE_COMPILES("
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <linux/dccp.h>

   int main (int argc, char** argv)
   {
      volatile int domain = IPPROTO_DCCP;
      volatile int type   = SOCK_DCCP;
      volatile int opt    = DCCP_SOCKOPT_SERVICE;
      return 0;
   }"
   HAVE_DCCP)

   IF (HAVE_DCCP)
      ADD_DEFINITIONS(-DHAVE_DCCP)

      # ------ Test whether a DCCP socket can be created --------------------
      CHECK_C_SOURCE_RUNS("
   #include <sys/types.h>
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <unistd.h>
   #include <linux/dccp.h>

   int main (int argc, char** argv)
   {
      int sd = socket(AF_INET, SOCK_DCCP, IPPROTO_DCCP);
      if(sd < 0) {
         return 1;
      }
      close(sd);
      return 0;
   }"
      HAVE_DCCP_SOCKET)

      IF (HAVE_DCCP_SOCKET)
         MESSAGE(STATUS "Kernel DCCP socket creation successful: DCCP is available for tests")
         SET(HAVE_DCCP_FOR_TESTS TRUE CACHE INTERNAL "DCCP socket creation supported for tests")
         ADD_DEFINITIONS(-DHAVE_DCCP_SOCKET)
      ELSE()
         MESSAGE(STATUS "Kernel DCCP socket creation failed: DCCP is NOT available for tests")
         SET(HAVE_DCCP_FOR_TESTS FALSE CACHE INTERNAL "DCCP socket creation supported for tests")
      ENDIF()
   ELSE()
      SET(HAVE_DCCP_FOR_TESTS FALSE CACHE INTERNAL "DCCP socket creation supported for tests")
   ENDIF()

   # ====== MPTCP support ===================================================
   CHECK_C_SOURCE_COMPILES("
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <linux/mptcp.h>

   int main (int argc, char** argv)
   {
      volatile int domain = IPPROTO_MPTCP;
      return 0;
   }"
   HAVE_MPTCP)

   IF (HAVE_MPTCP)
      ADD_DEFINITIONS(-DHAVE_MPTCP)

      # ------ Test whether an MPTCP socket can be created ------------------
      CHECK_C_SOURCE_RUNS("
   #include <sys/types.h>
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <unistd.h>
   #include <linux/mptcp.h>

   int main (int argc, char** argv)
   {
      int sd = socket(AF_INET, SOCK_STREAM, IPPROTO_MPTCP);
      if(sd < 0) {
         return 1;
      }
      close(sd);
      return 0;
   }"
      HAVE_MPTCP_SOCKET)

      IF (HAVE_MPTCP_SOCKET)
         MESSAGE(STATUS "Kernel MPTCP socket creation successful: MPTCP is available for tests")
         SET(HAVE_MPTCP_FOR_TESTS TRUE CACHE INTERNAL "MPTCP socket creation supported for tests")
         ADD_DEFINITIONS(-DHAVE_MPTCP_SOCKET)
      ELSE()
         MESSAGE(STATUS "Kernel MPTCP socket creation failed: MPTCP is NOT available for tests")
         SET(HAVE_MPTCP_FOR_TESTS FALSE CACHE INTERNAL "MPTCP socket creation supported for tests")
      ENDIF()
   ELSE()
      SET(HAVE_MPTCP_FOR_TESTS FALSE CACHE INTERNAL "MPTCP socket creation supported for tests")
   ENDIF()

   # ====== QUIC support ====================================================
   CHECK_C_SOURCE_COMPILES("
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <linux/quic.h>

   int main (int argc, char** argv)
   {
      volatile int domain = IPPROTO_QUIC;
      return 0;
   }"
   HAVE_LINUX_QUIC_H)

   IF (HAVE_LINUX_QUIC_H)
      FIND_LIBRARY(QUIC_LIBRARY NAMES quic)
      FIND_PATH(QUIC_INCLUDE_DIR NAMES netinet/quic.h)
      IF (QUIC_LIBRARY AND QUIC_INCLUDE_DIR)
         FIND_LIBRARY(GNUTLS_LIBRARY NAMES gnutls)
         FIND_PATH(GNUTLS_INCLUDE_DIR NAMES gnutls/gnutls.h)
         IF (NOT GNUTLS_LIBRARY OR NOT GNUTLS_INCLUDE_DIR)
            MESSAGE(FATAL_ERROR
                  "Cannot find GnuTLS library (which is required for QUIC)! Try:\n"
                  " * Ubuntu/Debian: sudo apt install -y libgnutls28-dev\n"
                  " * Fedora:        sudo dnf install -y gnutls-devel\n"
                  " * OpenSUSE:      sudo zypper install -y libgnutls-devel\n"
                  " * Alpine:        sudo apk add gnutls-dev\n"
                  " * FreeBSD:       sudo pkg install -y gnutls\n"
                  " * NetBSD:        sudo pkgin -y install gnutls\n"
                  " * OpenBSD:       sudo pkg_add gnutls\n"
                  " * Solaris:       sudo pkg install library/gnutls\n"
                  " * Apple:         brew install gnutls")
           ENDIF()

         SET(CMAKE_REQUIRED_INCLUDES_BACKUP  ${CMAKE_REQUIRED_INCLUDES})
         SET(CMAKE_REQUIRED_LIBRARIES_BACKUP ${CMAKE_REQUIRED_LIBRARIES})
         LIST(APPEND CMAKE_REQUIRED_INCLUDES  ${QUIC_INCLUDE_DIR} ${GNUTLS_INCLUDE_DIR})
         LIST(APPEND CMAKE_REQUIRED_LIBRARIES ${QUIC_LIBRARY} ${GNUTLS_LIBRARY})
         IF (SOCKET_LIBRARY)
            LIST(APPEND CMAKE_REQUIRED_LIBRARIES ${SOCKET_LIBRARY})
         ENDIF()

         CHECK_SYMBOL_EXISTS(quic_handshake "netinet/quic.h" HAVE_QUIC_HANDSHAKE)

         IF (HAVE_QUIC_HANDSHAKE)
            LIST(APPEND QUIC_LIBRARY ${GNUTLS_LIBRARY})
            ADD_DEFINITIONS(-DHAVE_QUIC)
            MESSAGE(STATUS "QUIC support found (libquic + GnuTLS):")
            MESSAGE(STATUS " QUIC_LIBRARY:       ${QUIC_LIBRARY}")
            MESSAGE(STATUS " QUIC_INCLUDE_DIR:   ${QUIC_INCLUDE_DIR}")
            MESSAGE(STATUS " GNUTLS_INCLUDE_DIR: ${GNUTLS_INCLUDE_DIR}")

            # ------ Test whether a QUIC socket can be created --------------
            CHECK_C_SOURCE_RUNS("
   #include <sys/types.h>
   #include <sys/socket.h>
   #include <netinet/in.h>
   #include <unistd.h>
   #include <linux/quic.h>

   int main (int argc, char** argv)
   {
      int sd = socket(AF_INET, SOCK_DGRAM, IPPROTO_QUIC);
      if(sd < 0) {
         sd = socket(AF_INET, SOCK_STREAM, IPPROTO_QUIC);
      }
      if(sd < 0) {
         return 1;
      }
      close(sd);
      return 0;
   }"
            HAVE_QUIC_SOCKET)

            IF (HAVE_QUIC_SOCKET)
               MESSAGE(STATUS "Kernel QUIC socket creation successful: QUIC is available for tests")
               SET(HAVE_QUIC_FOR_TESTS TRUE CACHE INTERNAL "QUIC socket creation supported for tests")
               ADD_DEFINITIONS(-DHAVE_QUIC_SOCKET)
            ELSE()
               MESSAGE(STATUS "Kernel QUIC socket creation failed: QUIC is NOT available for tests")
               SET(HAVE_QUIC_FOR_TESTS FALSE CACHE INTERNAL "QUIC socket creation supported for tests")
            ENDIF()
         ELSE()
            MESSAGE(WARNING "libquic headers/library found, but quic_handshake() is unavailable!")
            SET(HAVE_QUIC_FOR_TESTS FALSE CACHE INTERNAL "QUIC socket creation supported for tests")
         ENDIF()

         SET(CMAKE_REQUIRED_INCLUDES  ${CMAKE_REQUIRED_INCLUDES_BACKUP})
         SET(CMAKE_REQUIRED_LIBRARIES ${CMAKE_REQUIRED_LIBRARIES_BACKUP})
      ELSE()
         MESSAGE(WARNING "QUIC kernel header is available, but libquic is not!")
         SET(HAVE_QUIC_FOR_TESTS FALSE CACHE INTERNAL "QUIC socket creation supported for tests")
      ENDIF()
   ELSE()
      SET(HAVE_QUIC_FOR_TESTS FALSE CACHE INTERNAL "QUIC socket creation supported for tests")
   ENDIF()
ELSE()
   SET(HAVE_SCTP_FOR_TESTS  FALSE CACHE INTERNAL "SCTP socket creation supported for tests")
   SET(HAVE_DCCP_FOR_TESTS  FALSE CACHE INTERNAL "DCCP socket creation supported for tests")
   SET(HAVE_MPTCP_FOR_TESTS FALSE CACHE INTERNAL "MPTCP socket creation supported for tests")
   SET(HAVE_QUIC_FOR_TESTS  FALSE CACHE INTERNAL "QUIC socket creation supported for tests")
ENDIF()

# ====== Graphics tools for icons and logo ==================================
IF (WITH_ICONS)
   MESSAGE("Building with icons (WITH_ICONS=${WITH_ICONS})")

   # ------ Ghostscript -----------------------------------------------------
   FIND_PROGRAM(GS gs HINTS /bin /usr/bin /usr/local/bin /usr/pkg/bin)
   IF (GS)
      EXECUTE_PROCESS(COMMAND ${GS} -version
                      OUTPUT_VARIABLE GS_OUTPUT
                      ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
      STRING(REGEX MATCH "([0-9]+\\.[0-9]+\\.[0-9]+|[0-9]+\\.[0-9]+)" GS_VERSION "${GS_OUTPUT}")
      MESSAGE(STATUS "Ghostscript found: ${GS} (version ${GS_VERSION})")
   ELSE()
      MESSAGE(FATAL_ERROR
              "Cannot find Ghostscript! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y ghostscript\n"
              " * Fedora:        sudo dnf install -y ghostscript\n"
              " * OpenSUSE:      sudo zypper install -y ghostscript\n"
              " * Alpine:        sudo apk add ghostscript\n"
              " * FreeBSD:       sudo pkg install -y ghostscript10\n"
              " * NetBSD:        sudo pkgin -y install ghostscript\n"
              " * OpenBSD:       sudo pkg_add ghostscript\n"
              " * Solaris:       sudo pkg install ghostscript gnu-gs-fonts-std gnu-gs-fonts-other dejavu\n"
              " * Apple:         brew install ghostscript\n"
              "If desktop icons are not required, they can be disabled by setting WITH_ICONS=OFF (add -DWITH_ICONS=OFF to CMake options)!")
   ENDIF()

   # ------ GraphicsMagick or ImageMagick -----------------------------------
   FIND_PROGRAM(GM gm magick HINTS /bin /usr/bin /usr/local/bin /usr/pkg/bin)
   IF (GM)
      EXECUTE_PROCESS(COMMAND ${GM} -version | head -n1
                      OUTPUT_VARIABLE GM_OUTPUT
                      ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
      STRING(REGEX MATCH "([0-9]+\\.[0-9]+\\.[0-9]+|[0-9]+\\.[0-9]+)" GM_VERSION "${GM_OUTPUT}")
      MESSAGE(STATUS "GraphicsMagick found: ${GM} (version ${GM_VERSION})")
   ELSE()
      MESSAGE(FATAL_ERROR
              "Cannot find GraphicsMagick! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y graphicsmagick\n"
              " * Fedora:        sudo dnf install -y GraphicsMagick\n"
              " * OpenSUSE:      sudo zypper install -y GraphicsMagick\n"
              " * Alpine:        sudo apk add graphicsmagick\n"
              " * FreeBSD:       sudo pkg install -y GraphicsMagick\n"
              " * NetBSD:        sudo pkgin -y install GraphicsMagick\n"
              " * OpenBSD:       sudo pkg_add GraphicsMagick\n"
              " * Solaris:       sudo pkg install graphicsmagick\n"
              " * Apple:         brew install graphicsmagick\n"
              "If desktop icons are not required, they can be disabled by setting WITH_ICONS=OFF (add -DWITH_ICONS=OFF to CMake options)!")
   ENDIF()

   # ------ PDF to SVG Conversion (pdf2svg, mutool, or Inkscape) ------------
   FIND_PROGRAM(PDF2SVG  pdf2svg  HINTS /bin /usr/bin /usr/local/bin /usr/pkg/bin)
   FIND_PROGRAM(MUTOOL   mutool   HINTS /bin /usr/bin /usr/local/bin /usr/pkg/bin)
   FIND_PROGRAM(INKSCAPE inkscape HINTS /bin /usr/bin /usr/local/bin /usr/pkg/bin)
   IF (PDF2SVG)
      MESSAGE(STATUS "PDF2SVG found: ${PDF2SVG}")
   ENDIF()
   IF (MUTOOL)
      EXECUTE_PROCESS(COMMAND ${MUTOOL} -v
                      ERROR_VARIABLE  MUTOOL_OUTPUT
                      OUTPUT_VARIABLE MUTOOL_OUTPUT
                      OUTPUT_STRIP_TRAILING_WHITESPACE)
      STRING(REGEX MATCH "([0-9]+\\.[0-9]+\\.[0-9]+|[0-9]+\\.[0-9]+)" MUTOOL_VERSION "${MUTOOL_OUTPUT}")
      MESSAGE(STATUS "MuPDF mutool found: ${MUTOOL} (version ${MUTOOL_VERSION})")
   ENDIF()
   IF (INKSCAPE)
      EXECUTE_PROCESS(COMMAND ${INKSCAPE} --version
                      ERROR_VARIABLE  INKSCAPE_OUTPUT
                      OUTPUT_VARIABLE INKSCAPE_OUTPUT
                      OUTPUT_STRIP_TRAILING_WHITESPACE)
      STRING(REGEX MATCH "([0-9]+\\.[0-9]+\\.[0-9]+|[0-9]+\\.[0-9]+)" INKSCAPE_VERSION "${INKSCAPE_OUTPUT}")
      MESSAGE(STATUS "Inkscape found: ${INKSCAPE} (version ${INKSCAPE_VERSION})")
   ENDIF()
   IF ((NOT PDF2SVG) AND (NOT MUTOOL) AND (NOT INKSCAPE))
      MESSAGE(FATAL_ERROR
              "Cannot find Inkscape! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y inkscape\n"
              " * Fedora:        sudo dnf install -y inkscape\n"
              " * OpenSUSE:      sudo zypper install -y inkscape\n"
              " * Alpine:        sudo apk add inkscape font-dejavu\n"
              " * FreeBSD:       sudo pkg install -y inkscape\n"
              " * NetBSD:        sudo pkgin -y install inkscape\n"
              " * OpenBSD:       sudo pkg_add inkscape\n"
              " * Solaris:       sudo pkg install inkscape\n"
              " * Apple:         brew install inkscape\n"
              "If desktop icons are not required, they can be disabled by setting WITH_ICONS=OFF (add -DWITH_ICONS=OFF to CMake options)!")
   ENDIF()

ELSE()
   MESSAGE("Building without icons (WITH_ICONS=${WITH_ICONS})")
ENDIF()


#############################################################################
#### INTERNATIONALISATION (I18N)                                         ####
#############################################################################

IF (WITH_I18N)
   FIND_PACKAGE(Intl)
   IF (Intl_FOUND)
      MESSAGE(STATUS "Internationalization (i18n) support found:")
      MESSAGE(STATUS " Intl_INCLUDE_DIRS: ${Intl_INCLUDE_DIRS}")
      MESSAGE(STATUS " Intl_LIBRARIES:    ${Intl_LIBRARIES}")
      MESSAGE(STATUS " Version:           ${Intl_VERSION}")
   ELSE()
      MESSAGE(FATAL_ERROR
            "Cannot find Internationalization (i18n) support! Try:\n"
            " * Ubuntu/Debian: sudo apt install -y gettext libc6-dev\n"
            " * Fedora:        sudo dnf install -y gettext-devel\n"
            " * OpenSUSE:      sudo zypper install -y gettext-devel\n"
            " * Alpine:        sudo apk add gettext-dev\n"
            " * FreeBSD:       sudo pkg install -y gettext\n"
            " * NetBSD:        sudo pkgin -y install gettext\n"
            " * OpenBSD:       sudo pkg_add gettext-runtime gettext-tools\n"
            " * Solaris:       sudo pkg install gnu-gettext\n"
            " * Apple:         brew install gettext\n"
            " * Windows:       vcpkg install gettext[core,tools]:x64-windows\n")
   ENDIF()

   FIND_PROGRAM(XGETTEXT xgettext HINTS /usr/pkg/bin /usr/gnu/bin /opt/homebrew/opt/gettext/bin /usr/local/opt/gettext/bin)
   FIND_PROGRAM(MSGMERGE msgmerge HINTS /usr/pkg/bin /usr/gnu/bin /opt/homebrew/opt/gettext/bin /usr/local/opt/gettext/bin)
   FIND_PROGRAM(MSGFMT   msgfmt   HINTS /usr/pkg/bin /usr/gnu/bin /opt/homebrew/opt/gettext/bin /usr/local/opt/gettext/bin)

   IF (XGETTEXT AND MSGMERGE AND MSGFMT)
      MESSAGE(STATUS "GNU gettext support found:")

      EXECUTE_PROCESS(COMMAND ${XGETTEXT} --version
                      OUTPUT_VARIABLE XGETTEXT_OUTPUT
                      ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
      STRING(REGEX MATCH "([0-9]+\\.[0-9]+\\.[0-9]+|[0-9]+\\.[0-9]+)" XGETTEXT_VERSION "${XGETTEXT_OUTPUT}")

      EXECUTE_PROCESS(COMMAND ${MSGMERGE} --version
                      OUTPUT_VARIABLE MSGMERGE_OUTPUT
                      ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
      STRING(REGEX MATCH "([0-9]+\\.[0-9]+\\.[0-9]+|[0-9]+\\.[0-9]+)" MSGMERGE_VERSION "${MSGMERGE_OUTPUT}")

      EXECUTE_PROCESS(COMMAND ${MSGFMT} --version
                      OUTPUT_VARIABLE MSGFMT_OUTPUT
                      ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
      STRING(REGEX MATCH "([0-9]+\\.[0-9]+\\.[0-9]+|[0-9]+\\.[0-9]+)" MSGFMT_VERSION "${MSGFMT_OUTPUT}")

      MESSAGE(STATUS " xgettext: ${XGETTEXT} (version ${XGETTEXT_VERSION})")
      MESSAGE(STATUS " msgmerge: ${MSGMERGE} (version ${MSGMERGE_VERSION})")
      MESSAGE(STATUS " msgfmt:   ${MSGFMT} (version ${MSGFMT_VERSION})")
   ENDIF()

   SET(GETTEXT_MIN_VERSION 0.19)
   IF ((NOT XGETTEXT) OR (NOT MSGMERGE) OR (NOT MSGFMT)       OR
       (XGETTEXT_VERSION VERSION_LESS ${GETTEXT_MIN_VERSION}) OR
       (MSGMERGE_VERSION VERSION_LESS ${GETTEXT_MIN_VERSION}) OR
       (MSGFMT_VERSION   VERSION_LESS ${GETTEXT_MIN_VERSION}))
      MESSAGE(FATAL_ERROR
              "Cannot find gettext tools >= ${GETTEXT_MIN_VERSION}! Try:\n"
              " * Ubuntu/Debian: sudo apt install -y gettext libc6-dev\n"
              " * Fedora:        sudo dnf install -y gettext-devel\n"
              " * OpenSUSE:      sudo zypper install -y gettext-devel\n"
              " * Alpine:        sudo apk add gettext-dev\n"
              " * FreeBSD:       sudo pkg install -y gettext\n"
              " * NetBSD:        sudo pkgin -y install gettext\n"
              " * OpenBSD:       sudo pkg_add gettext-runtime gettext-tools\n"
              " * Solaris:       sudo pkg install gnu-gettext\n"
              " * Apple:         brew install gettext\n"
              " * Windows:       vcpkg install gettext[core,tools]:x64-windows\n")
   ENDIF()

   ADD_DEFINITIONS(-DENABLE_NLS)
ENDIF()


#############################################################################
#### SUBDIRECTORIES                                                      ####
#############################################################################

ADD_SUBDIRECTORY(src)

IF (WITH_I18N)
   ADD_SUBDIRECTORY(po)
ENDIF()
