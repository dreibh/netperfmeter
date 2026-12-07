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

#include <algorithm>
#include <cctype>
#include <clocale>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
#include <getopt.h>

#if !defined(_WIN32)
#include <unistd.h>
#else
#include <io.h>
#endif

#if defined(ENABLE_NLS)
#include <libintl.h>
#else
#define gettext(s) (s)
#endif

#if defined(HAVE_LIBIBERTY)
#include <libiberty.h>
extern "C" {
int getopt_long_only(int argc, char* const* argv, const char* optstring,
                     const struct option* longopts, int* longindex);
}
#endif

template<typename... Args>
static inline std::string formatText(const std::string_view fmt, const Args&... args)
{
   try {
      return std::vformat(fmt, std::make_format_args(args...));
   }
   catch(const std::format_error&) {
      return std::string(fmt);
   }
}

#include "fileio.h"
#include "inputfile.h"
#include "outputfile.h"
#include "package-version.h"
#include "propertyformatter.h"


// ###### Tokenize column list respecting double quotes & escapes ###########
static bool tryTokenizeColumns(std::string_view          input,
                               std::string_view          separator,
                               std::vector<std::string>& tokens)
{
   tokens.clear();
   const bool hasCustomSep = (!separator.empty()) &&
                             (separator != " ") &&
                             (separator != "\t");

   auto isWhitespace = [](const char c) -> bool {
      return (c == ' ') || (c == '\t');
   };

   auto atSeparator = [&](const size_t pos) -> bool {
      return hasCustomSep && input.substr(pos).starts_with(separator);
   };

   auto atDelimiter = [&](const size_t pos) -> bool {
      return (pos < input.size()) && (isWhitespace(input[pos]) || atSeparator(pos));
   };

   size_t i = 0;
   while(i < input.size()) {
      while(i < input.size()) {
         if(isWhitespace(input[i])) {
            i++;
         }
         else if(atSeparator(i)) {
            i += separator.size();
         }
         else {
            break;
         }
      }
      if(i >= input.size()) {
         break;
      }

      if(input[i] == '"') {
         const size_t start = i;
         i++;
         bool closed = false;
         while(i < input.size()) {
            if(input[i] == '\\') {
               if(i + 1 >= input.size()) {
                  return false;
               }
               i += 2;
            }
            else if(input[i] == '"') {
               i++;
               closed = true;
               break;
            }
            else {
               i++;
            }
         }
         if(!closed) {
            return false;
         }
         if((i < input.size()) && !atDelimiter(i)) {
            return false;
         }
         tokens.emplace_back(input.substr(start, i - start));
      }
      else {
         const size_t start = i;
         while((i < input.size()) && !atDelimiter(i)) {
            if(input[i] == '\\') {
               if(i + 1 >= input.size()) {
                  i++;
                  break;
               }
               i += 2;
            }
            else if(input[i] == '"') {
               return false;
            }
            else {
               i++;
            }
         }
         tokens.emplace_back(input.substr(start, i - start));
      }
   }

   return true;
}


// ###### Validate and normalize column list to output separator ############
static bool formatColumns(std::string_view input,
                          std::string_view separator,
                          std::string&     output,
                          const bool       allowOuterUnwrap)
{
   std::vector<std::string> tokens;
   const bool parsedDirectly = tryTokenizeColumns(input, separator, tokens);

   if(!parsedDirectly) {
      // Handle legacy outer-wrapped strings such as --values=""Active Instance"\t1"
      if(allowOuterUnwrap && (input.size() >= 2) &&
         (input.front() == '"') && (input.back() == '"')) {
         if(!tryTokenizeColumns(input.substr(1, input.size() - 2), separator, tokens)) {
            return false;
         }
      }
      else {
         return false;
      }
   }
   else if(allowOuterUnwrap && (tokens.size() == 1) &&
           (input.size() >= 2) && (input.front() == '"') && (input.back() == '"') &&
           (tokens[0].size() == input.size())) {
      // Unwrap a single outer-quoted wrapper around a separator-delimited list
      // (e.g. --varnames="Protocol\tRate" or --values="TCP;10") or a single
      // unspaced token (e.g. --values="host1.example"), while keeping a single
      // quoted value containing spaces (e.g. --values="Test 1") intact.
      const std::string_view inner = input.substr(1, input.size() - 2);
      const bool hasNonSpaceSep =
         (inner.find('\t') != std::string_view::npos) ||
         ((!separator.empty()) && (separator != " ") &&
          (inner.find(separator) != std::string_view::npos));
      const bool hasSpace = (inner.find(' ') != std::string_view::npos);
      if(hasNonSpaceSep) {
         std::vector<std::string> innerTokens;
         if(tryTokenizeColumns(inner, separator, innerTokens) && !innerTokens.empty()) {
            tokens = std::move(innerTokens);
         }
      }
      else if(!hasSpace && (inner.find('"') == std::string_view::npos) && !inner.empty()) {
         tokens[0] = std::string(inner);
      }
   }

   output.clear();
   for(size_t i = 0; i < tokens.size(); i++) {
      if(i > 0) {
         output += separator;
      }
      output += tokens[i];
   }
   return true;
}


// ###### Read and process data file ########################################
static void addDataFile(OutputFile&         outputFile,
                        const bool          withLineNumbers,
                        unsigned long long& outputLineNumber,
                        const std::string&  varNames,
                        const std::string&  varValues,
                        const std::string&  inputFileName,
                        const char*         separator = "\t")
{
   // ====== Open input file ================================================
   InputFile inputFile;
   try {
      inputFile.initialize(inputFileName, detectFormat(inputFileName));
   }
   catch(const InputFileException& exception) {
      std::cerr << "ERROR: " << exception.what() << "\n";
      std::exit(1);
   }

   char buffer[4096];
   try {
      for(;;) {
         // ====== Read line from input file ================================
         bool eof = false;
         const ssize_t bytesRead = inputFile.readLine(buffer, sizeof(buffer), eof);
         if((bytesRead < 0) || eof) {
            break;
         }

         // Strip any trailing \r from DOS line endings
         size_t len = std::strlen(buffer);
         if(len > 0 && buffer[len - 1] == '\r') {
            buffer[--len] = '\0';
         }

         // ====== Process line =============================================
         if(withLineNumbers) {
            if(inputFile.getLine() == 1) {
               if(outputLineNumber == 0) {
                  outputFile.printf("%s%sSubLineNo%s%s\n",
                                    varNames.c_str(), separator, separator, buffer);
                  outputLineNumber++;
               }
            }
            else {
               outputFile.printf("%llu%s%s%s%s\n",
                                 outputLineNumber, separator,
                                 varValues.c_str(), separator,
                                 buffer);
               outputLineNumber++;
            }
         }
         else {
            if(inputFile.getLine() == 1) {
               if(outputLineNumber == 0) {
                  outputFile.printf("%s%s%s\n",
                                    varNames.c_str(), separator, buffer);
                  outputLineNumber++;
               }
            }
            else {
               outputFile.printf("%s%s%s\n",
                                 varValues.c_str(), separator, buffer);
               outputLineNumber++;
            }
         }
      }

      inputFile.finish();
   }
   catch(const InputFileException& exception) {
      std::cerr << "ERROR: " << exception.what() << "\n";
      std::exit(1);
   }
}


// ###### Version ###########################################################
[[noreturn]] static void version()
{
   std::cout << "CombineSummaries " << COMBINESUMMARIES_VERSION << "\n";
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
                              (rtl ? std::string("\xe2\x80\x8f") : std::string("")));
   const std::string repository((rtl ? std::string("\xe2\x80\x8e") : std::string("")) +
                                std::string("[\x1b[1m\x1b]8;;") +
                                std::string(PROJECT_SOURCE_URL) +
                                "\a" + std::string(PROJECT_SOURCE_URL) + "\a" +
                                std::string("\x1b]8;;\a\x1b[0m]") +
                                (rtl ? std::string("\xe2\x80\x8f") : std::string("")));

   // TRANSLATORS: Command-line syntax message prefix:
   // "Usage: <program> [options]".
   std::cerr << HEADER(gettext("Usage:")) << "\n"
             << CMD(program) << "\n"
                   ENTRY(OPT("-b") PIPE OPT("--batch") PIPE OPT("-i") PIPE OPT("--interactive"))
                   ENTRY(OPT("-c") " " ARG("level") PIPE OPT("--compress") " " ARG("level"))
                   ENTRY(OPT("-s") " " ARG("separator") PIPE OPT("--separator") " " ARG("separator"))
                   ENTRY(OPT("-l") PIPE OPT("--line-numbers") PIPE OPT("-n") PIPE OPT("--no-line-numbers"))
                   ENTRY(OPT("-q") PIPE OPT("--quiet"))
                   "\t" ARG("output_file") "\n"
                   ENTRY(ARG("variable_names"))
             << CMD(program) << "\n"
                   ENTRY(OPT("-h") PIPE OPT("--help"))
             << CMD(program) << "\n"
                   ENTRY(OPT("-v") PIPE OPT("--version"))
             << "\n"
             // TRANSLATORS: Informational message at the end of usage:
             // {0} = manpage name, {1} = documentation URL, {2} = repository URL
             << formatText(gettext("For further information, see the man page for {0}, read the documentation at {1}, examine the source code at {2}, or consult your favourite LLM."),
                           manpage, homepage, repository) << "\n";
   std::exit(exitCode);
}
// ------ END-OF-USAGE-BLOCK ------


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
   bindtextdomain("combinesummaries",
                  ( ((textdomaindir) && (textdomaindir[0] != 0x00)) ?
                       textdomaindir : PROJECT_LOCALEDIR ));
#if defined(_WIN32)
   if(textdomaindir) {
       free(textdomaindir);
   }
#endif
   bind_textdomain_codeset("combinesummaries", "UTF-8");
   textdomain("combinesummaries");
#endif

#if !defined(_WIN32)
   bool        interactiveMode = (isatty(STDIN_FILENO) != 0);
#else
   bool        interactiveMode = (_isatty(_fileno(stdin)) != 0);
#endif
   bool        quietMode       = false;
   bool        withLineNumbers = false;
   int         explicitLevel   = -1;
   const char* separator       = "\t";

   // ====== Handle command-line arguments ==================================
   static const struct option long_options[] = {
      { "interactive",     no_argument,       nullptr, 'i' },
      { "batch",           no_argument,       nullptr, 'b' },

      { "compress",        required_argument, nullptr, 'c' },
      { "separator",       required_argument, nullptr, 's' },
      { "line-numbers",    no_argument,       nullptr, 'l' },
      { "no-line-numbers", no_argument,       nullptr, 'n' },
      { "quiet",           no_argument,       nullptr, 'q' },

      { "help",            no_argument,       nullptr, 'h' },
      { "version",         no_argument,       nullptr, 'v' },
      { nullptr,           0,                 nullptr, 0   }
   };

   int option = 0;
   int longIndex = 0;
   while((option = getopt_long_only(argc, argv, "ibc:s:lnqhv", long_options, &longIndex)) != -1) {
      switch(option) {
         case 'i':
            interactiveMode = true;
            break;
         case 'b':
            interactiveMode = false;
            break;
         case 'c':
            explicitLevel = std::atoi(optarg);
            break;
         case 's':
            separator = optarg;
            break;
         case 'l':
            withLineNumbers = true;
            break;
         case 'n':
            withLineNumbers = false;
            break;
         case 'q':
            quietMode = true;
            break;
         case 'v':
            version();
            break;
         case 'h':
         case '?':
            usage(argv[0], (option == 'h') ? 0 : 1);
            break;
         case '-':
            break;
         default:
            std::cerr << "INTERNAL ERROR: Unhandled option code=" << option << "!\n";
            return 1;
      }
   }

   if(optind >= argc) {
      usage(argv[0], 1);
   }
   const std::string outputFileName(argv[optind++]);
   std::string       varNames;
   if(optind < argc) {
      if(!formatColumns(argv[optind++], separator, varNames, false)) {
         // TRANSLATORS: Error message when variable_names contains unbalanced quotation marks.
         std::cerr << gettext("ERROR: Invalid quotation in variable names string!") << "\n";
         std::exit(1);
      }
   }
   if(optind < argc) {
      // TRANSLATORS: Error message when an unexpected positional argument or invalid option is given. {} is the argument.
      std::cerr << formatText(gettext("ERROR: Invalid option {}!"), argv[optind]) << "\n";
      usage(argv[0], 1);
   }

   // ====== Detect output format & validate compression level ==============
   const FileFormat outputFileFormat = detectFormat(outputFileName);
   unsigned int compressionLevel = 0;
   if(explicitLevel >= 0) {
      if(!isValidCompressionLevel(outputFileFormat, explicitLevel)) {
         // TRANSLATORS: Error message when requested compression level is invalid for the output format. Placeholders: {} 1: compression level, 2: format name.
         std::cerr << formatText(gettext("ERROR: Compression level {} is invalid for format {}!"),
                                 explicitLevel, getFormatName(outputFileFormat)) << "\n";
         if(outputFileFormat == FileFormat::Plain) {
            // TRANSLATORS: Hint that Plain (uncompressed) output only accepts compression level 0.
            std::cerr << gettext("Compression level for Plain format must be 0.") << "\n";
         }
         else {
            // TRANSLATORS: Allowed compression level range hint. Placeholders: {} 1: minimum level, 2: maximum level.
            std::cerr << formatText(gettext("Allowed range: {} to {}"),
                                    getMinCompressionLevel(outputFileFormat),
                                    getMaxCompressionLevel(outputFileFormat)) << "\n";
         }
         std::exit(1);
      }
      compressionLevel = static_cast<unsigned int>(explicitLevel);
   }
   else {
      compressionLevel = getDefaultCompressionLevel(outputFileFormat);
   }

   // ====== Print information ==============================================
   if(!quietMode) {
      // TRANSLATORS: Text direction: LTR (Left-to-Right) or RTL (Right-to-Left)
      const bool rtl = (std::string_view(gettext("LTR")) == "RTL");
      PropertyFormatter formatter("   ", { "", "- ", "+ " }, "=", rtl);
      formatter.addLine(0, std::format("CombineSummaries {}", COMBINESUMMARIES_VERSION));
      formatter.add(1,
                    // TRANSLATORS: Status label for interactive mode.
                    gettext("Interactive Mode"),
                    interactiveMode ? /* TRANSLATORS: Boolean state label when an option is enabled. */  gettext("on")
                                    : /* TRANSLATORS: Boolean state label when an option is disabled. */ gettext("off"));
      formatter.add(1,
                    // TRANSLATORS: Status label for detected output file compression format.
                    gettext("Output Format"),
                    std::string(getFormatName(outputFileFormat)));
      formatter.add(1,
                    // TRANSLATORS: Status label for selected output compression level.
                    gettext("Compression Level"),
                    std::to_string(compressionLevel));
      formatter.add(1,
                    // TRANSLATORS: Status label for output column separator.
                    gettext("Separator"),
                    std::format("\"{}\"", separator));
      formatter.add(1,
                    // TRANSLATORS: Status label for output line numbering.
                    gettext("Line Numbers"),
                    withLineNumbers ? /* TRANSLATORS: Boolean state label when an option is enabled. */  gettext("on")
                                    : /* TRANSLATORS: Boolean state label when an option is disabled. */ gettext("off"));
      std::cout << formatter << "\n";
   }

   // ====== Open output file and process input =============================
   try {
      OutputFile outputFile;
      outputFile.initialize(outputFileName, outputFileFormat, compressionLevel);

      unsigned long long outputLineNumber = 0;
      std::string        varValues;
      std::string        simulationsDirectory = ".";
      std::string        line;

      if(interactiveMode) {
         std::cout << "Ready> " << std::flush;
      }
      else if(!quietMode) {
         // TRANSLATORS: Status message in batch mode when starting to read commands from standard input.
         std::cout << gettext("Processing input ...") << "\n";
      }

      while(std::getline(std::cin, line)) {
         if(line.ends_with('\r')) {
            line.pop_back();
         }

         if(line.empty()) {
            if(interactiveMode) {
               std::cout << "Ready> " << std::flush;
            }
            continue;
         }

         if(line.starts_with("--values=")) {
            if(!formatColumns(std::string_view(line).substr(9), separator, varValues, true)) {
               // TRANSLATORS: Error message when --values contains unbalanced quotation marks.
               std::cerr << gettext("ERROR: Invalid quotation in variable values string!") << "\n";
               std::exit(1);
            }
         }
         else if(line.starts_with("--input=")) {
            if(varValues.empty()) {
               // TRANSLATORS: Error message when --input is specified without a preceding --values setting.
               std::cerr << gettext("ERROR: No values given (parameter --values=...)!") << "\n";
               std::exit(1);
            }
            const std::string inputFilePath = simulationsDirectory + "/" + std::string(line.substr(8));
            addDataFile(outputFile, withLineNumbers, outputLineNumber,
                        varNames, varValues,
                        inputFilePath,
                        separator);
            varValues.clear();
         }
         else if(line.starts_with("--varnames=")) {
            if(!formatColumns(std::string_view(line).substr(11), separator, varNames, true)) {
               // TRANSLATORS: Error message when variable_names contains unbalanced quotation marks.
               std::cerr << gettext("ERROR: Invalid quotation in variable names string!") << "\n";
               std::exit(1);
            }
         }
         else if(line.starts_with("--simulationsdirectory=")) {
            simulationsDirectory = line.substr(23);
         }
         else {
            // TRANSLATORS: Error message when an unrecognized command is read from standard input. {} is the command line.
            std::cerr << formatText(gettext("ERROR: Invalid command \"{}\"!"), line) << "\n"
                      // TRANSLATORS: Header for stdin command syntax examples.
                      << gettext("Examples:") << "\n"
                      << "   --simulationsdirectory=MySimulationsDirectory\n"
                      << "   --varnames=Alpha Beta Gamma\n"
                      << "   --values=alpha100 beta200 gamma300\n"
                      << "   --input=Results/scalar-file.data.bz2\n"
                      << "   (Ctrl-D, EOF)\n";
            if(!interactiveMode) {
               std::exit(1);
            }
         }

         if(interactiveMode) {
            std::cout << "Ready> " << std::flush;
         }
      }

      // ====== Close output file ===========================================
      if(interactiveMode) {
         std::cout << "\n\n";
      }

      unsigned long long in = 0;
      unsigned long long out = 0;
      outputFile.finish(true, &in, &out);

      if(!quietMode) {
         // TRANSLATORS: Summary message showing number of written output lines. {} is the line count.
         std::cout << formatText(gettext("Wrote {} lines"), outputLineNumber);
         if(in > 0) {
            std::cout << " (" << in << " -> " << out << " - "
                      << (static_cast<double>(out) * 100.0 / static_cast<double>(in)) << "%)";
         }
         std::cout << "\n";
      }
   }
   catch(const OutputFileException& ex) {
      std::cerr << "ERROR: " << ex.what() << "\n";
      std::exit(1);
   }
   catch(const std::exception& ex) {
      std::cerr << "ERROR: " << ex.what() << "\n";
      std::exit(1);
   }

   return 0;
}
