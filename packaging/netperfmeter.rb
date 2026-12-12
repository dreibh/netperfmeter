class Netperfmeter < Formula
  desc "Network Performance Meter"
  homepage "https://www.nntb.no/~dreibh/netperfmeter/"
  url "https://www.nntb.no/~dreibh/netperfmeter/download/netperfmeter-3.0.0~rc1.tar.xz"
  sha256 "d166ab9570071a6056791cd6c45cf15facdfb3e55a5c6105a34891ff77e1079a"
  license "GPL-3.0-or-later"

  # Options ON by default (matching FreeBSD OPTIONS_DEFAULT)
  option "without-combinesummaries", "Build without CombineSummaries tool"
  option "without-createsummary", "Build without CreateSummary tool"
  option "without-example-results", "Build without example results"
  option "without-example-scripts", "Build without example scripts"
  option "without-extractvectors", "Build without ExtractVectors tool"
  option "without-getabstime", "Build without GetAbsTime tool"
  option "without-getrelativepath", "Build without GetRelativePath tool"
  option "without-icons", "Build without icon files"
  option "without-libfileio", "Build without File I/O library (libfileio)"
  option "without-netperfmeter", "Build without NetPerfMeter"
  option "without-nls", "Build without Internationalization (i18n) support"
  option "without-pdfembedfonts", "Build without PDFEmbedFonts tool"
  option "without-plot-programs", "Build without plot programs"
  option "without-runtimeestimator", "Build without RuntimeEstimator tool"
  option "without-setpdfmetadata", "Build without SetPDFMetadata tool"

  # Build-time dependencies
  depends_on "cmake" => :build
  depends_on "ninja" => :build
  depends_on "pkgconf" => :build

  # Feature dependencies (strictly sorted alphabetically)
  depends_on "bash" if build.with?("netperfmeter") || build.with?("pdfembedfonts") || build.with?("plot-programs")
  depends_on "gettext" if build.with?("nls")
  depends_on "ghostscript" if build.with?("icons") || build.with?("pdfembedfonts") || build.with?("plot-programs")
  depends_on "gnu-getopt" if build.with?("netperfmeter") || build.with?("pdfembedfonts") || build.with?("plot-programs")
  depends_on "graphicsmagick" if build.with?("icons")
  depends_on "pdf2svg" if build.with?("icons")
  depends_on "qpdf" if build.with?("pdfembedfonts") || build.with?("plot-programs")
  depends_on "r" if build.with?("example-scripts") || build.with?("plot-programs")
  depends_on "shared-mime-info" if build.with?("netperfmeter")
  depends_on "xz" if build.with?("libfileio") || build.with?("netperfmeter") ||
                     build.with?("createsummary") || build.with?("combinesummaries") ||
                     build.with?("extractvectors")
  depends_on "zstd" if build.with?("libfileio") || build.with?("netperfmeter") ||
                       build.with?("createsummary") || build.with?("combinesummaries") ||
                       build.with?("extractvectors")

  uses_from_macos "bzip2"
  uses_from_macos "perl"
  uses_from_macos "zlib"

  # Perl CPAN dependencies for setpdfmetadata (PDF::API2 -> Font::TTF)
  resource "Font::TTF" do
    url "https://www.cpan.org/modules/by-module/Font/Font-TTF-1.06.tar.gz"
    sha256 "4b697d444259759ea02d2c442c9bffe5ffe14c9214084a01f743693a944cc293"
  end

  resource "PDF::API2" do
    url "https://www.cpan.org/modules/by-module/PDF/PDF-API2-2.048.tar.gz"
    sha256 "369de1a4a5652899a39a45598326248d9c72f02c16812a50e868b7401f634d89"
  end

  def install
    plot_programs = build.with?("plot-programs")
    pdfembedfonts = build.with?("pdfembedfonts") || plot_programs
    setpdfmetadata = build.with?("setpdfmetadata") || plot_programs
    combinesummaries = build.with?("combinesummaries") || plot_programs
    createsummary = build.with?("createsummary")
    extractvectors = build.with?("extractvectors")
    netperfmeter = build.with?("netperfmeter")
    libfileio = build.with?("libfileio") || netperfmeter || createsummary || combinesummaries || extractvectors

    if setpdfmetadata
      ENV.prepend_create_path "PERL5LIB", libexec/"perl5/lib/perl5"
      %w[Font::TTF PDF::API2].each do |r|
        resource(r).stage do
          system "perl", "Makefile.PL", "INSTALL_BASE=#{libexec}/perl5"
          system "make"
          system "make", "install"
        end
      end
    end

    args = std_cmake_args + %W[
      -GNinja
      -DCMAKE_MACOSX_RPATH=ON
      -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON
      -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=ON
      -DCMAKE_INSTALL_RPATH=#{rpath}
      -DWITH_COMBINESUMMARIES=#{combinesummaries ? "ON" : "OFF"}
      -DWITH_CREATESUMMARY=#{createsummary ? "ON" : "OFF"}
      -DWITH_EXAMPLE_RESULTS=#{build.with?("example-results") ? "ON" : "OFF"}
      -DWITH_EXAMPLE_SCRIPTS=#{build.with?("example-scripts") ? "ON" : "OFF"}
      -DWITH_EXTRACTVECTORS=#{extractvectors ? "ON" : "OFF"}
      -DWITH_GETABSTIME=#{build.with?("getabstime") ? "ON" : "OFF"}
      -DWITH_GETRELATIVEPATH=#{build.with?("getrelativepath") ? "ON" : "OFF"}
      -DWITH_I18N=#{build.with?("nls") ? "ON" : "OFF"}
      -DWITH_ICONS=#{build.with?("icons") ? "ON" : "OFF"}
      -DWITH_LIBFILEIO=#{libfileio ? "ON" : "OFF"}
      -DWITH_NETPERFMETER=#{netperfmeter ? "ON" : "OFF"}
      -DWITH_PDFEMBEDFONTS=#{pdfembedfonts ? "ON" : "OFF"}
      -DWITH_PLOT_PROGRAMS=#{plot_programs ? "ON" : "OFF"}
      -DWITH_RUNTIMEESTIMATOR=#{build.with?("runtimeestimator") ? "ON" : "OFF"}
      -DWITH_SETPDFMETADATA=#{setpdfmetadata ? "ON" : "OFF"}
    ]

    system "cmake", "-S", ".", "-B", "build", *args
    system "cmake", "--build", "build"
    system "cmake", "--install", "build"

    script_path_dirs = []
    script_path_dirs << Formula["gnu-getopt"].opt_bin if netperfmeter || pdfembedfonts || plot_programs
    script_path_dirs << Formula["gettext"].opt_bin if build.with?("nls")
    extra_path = (script_path_dirs + ["${PATH}"]).join(":")

    if setpdfmetadata
      (libexec/"bin").install bin/"setpdfmetadata"
      (bin/"setpdfmetadata").write_env_script libexec/"bin/setpdfmetadata",
        PERL5LIB: "#{libexec}/perl5/lib/perl5"
    end

    if pdfembedfonts
      (libexec/"bin").install bin/"pdfembedfonts"
      (bin/"pdfembedfonts").write_env_script libexec/"bin/pdfembedfonts",
        PATH: extra_path
    end

    if plot_programs
      (libexec/"bin").install bin/"plot-netperfmeter-results"
      (bin/"plot-netperfmeter-results").write_env_script libexec/"bin/plot-netperfmeter-results",
        PATH: extra_path,
        R_LIBS_SITE: "#{libexec}/r-library"
    end

    if build.with?("example-scripts") || plot_programs
      (libexec/"post-install").write <<~SH
        #!/bin/sh
        set -eu
        mkdir -p "#{libexec}/r-library"
        exec "#{formula_opt_bin("r")}/Rscript" -e "install.packages(c('data.table', 'dplyr', 'ggplot2'), lib='#{libexec}/r-library', repos='https://cloud.r-project.org')"
      SH
      chmod 0755, libexec/"post-install"
    end
  end

  if build.with?("example-scripts") || build.with?("plot-programs")
    post_install_steps do
      run "post-install", base: :libexec
    end
  end

  test do
    system bin/"netperfmeter", "--version" if build.with?("netperfmeter")
    system bin/"setpdfmetadata", "--help" if build.with?("setpdfmetadata") || build.with?("plot-programs")
    system bin/"pdfembedfonts", "--version" if build.with?("pdfembedfonts") || build.with?("plot-programs")
    if build.with?("example-scripts") || build.with?("plot-programs")
      system formula_opt_bin("r")/"Rscript", "-e",
        ".libPaths(c('#{libexec}/r-library', .libPaths())); " \
        "library(data.table); library(dplyr); library(ggplot2)"
    end
  end
end
