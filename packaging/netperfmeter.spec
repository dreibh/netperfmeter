Name: netperfmeter
Version: 3.0.0
Release: 1
Summary: Network performance meter for the UDP, TCP, MPTCP, SCTP, DCCP and QUIC protocols
License: GPL-3.0-or-later
Group: Applications/Internet
URL: https://www.nntb.no/~dreibh/netperfmeter/
Source: https://www.nntb.no/~dreibh/netperfmeter/download/%{name}-%{version}.tar.xz

AutoReqProv: on
BuildRequires: (bzip2-devel or libbz2-devel)
BuildRequires: cmake
BuildRequires: gcc-c++
BuildRequires: gettext
BuildRequires: (gettext-devel or gettext-tools)
BuildRequires: ghostscript
BuildRequires: GraphicsMagick
BuildRequires: libzstd-devel
BuildRequires: lksctp-tools-devel
BuildRequires: pdf2svg
BuildRequires: (perl-interpreter or perl)
BuildRequires: perl(IO::Socket::IP)
BuildRequires: perl(Locale::gettext)
BuildRequires: perl(strict)
BuildRequires: perl(subs)
BuildRequires: perl(warnings)
BuildRequires: perl-PDF-API2
BuildRequires: (procps-ng or procps)
BuildRequires: qpdf
%if !0%{?suse_version}
# Fedora does not provide R packages for i386:
ExcludeArch: %{ix86}
BuildRequires: R-core
BuildRequires: R-data.table
BuildRequires: R-dplyr
BuildRequires: R-ggplot2
%endif
BuildRequires: util-linux
BuildRequires: xz-devel
BuildRequires: zlib-devel

Requires: %{name}-common = %{version}-%{release}
Requires: findutils
Recommends: (gnutls or libgnutls30)
Recommends: hipercontracer
Recommends: iputils
Recommends: (wireshark-cli or wireshark)
Recommends: subnetcalc
Suggests: %{name}-examples = %{version}-%{release}
Suggests: %{name}-plotting = %{version}-%{release}
Suggests: %{name}-service = %{version}-%{release}
Suggests: dynmhs
Suggests: td-system-info
Suggests: traceroute


%description
NetPerfMeter is a network performance meter for the TCP, MPTCP, SCTP, UDP,
DCCP, and QUIC transport protocols over IPv4 and IPv6. It simultaneously
transmits bidirectional flows to an endpoint and measures the resulting flow
bandwidths and QoS. Flows can be saturated (i.e. “send as much as possible”
or non-saturated with frame rate and frame sizes (like a multimedia
transmission). Non-saturated flows can be configured with constant or
variable frame rate/frame size, i.e. to realise Constant Bit Rate (CBR) or
Variable Bit Rate (VBR) traffic. For both, frame rate and frame size, it is
not only possible to set constant values but to also to use random
distributions. Furthermore, flows can be set up as on/off flows. Of course,
the flow parameters can be configured individually per flow and flow
direction. The measurement results can be recorded as scalar files (summary
of the run) and vector files (time series). These files can be processed
further, e.g. for detailed analysis and plotting of the results. The
Wireshark network protocol analyser provides out-of-the-box support for
analysing NetPerfMeter packet traffic.
This package contains the measurement program.

%prep
%setup -q

%build
%cmake \
   -DCMAKE_INSTALL_PREFIX:PATH=/usr \
   -DCMAKE_INSTALL_SYSCONFDIR:PATH=/etc \
   -DWITH_STATIC_LIBRARIES=OFF \
   -DWITH_SHARED_LIBRARIES=ON \
   -DWITH_I18N=ON \
   -DWITH_ICONS=ON \
   -DWITH_PLOT_PROGRAMS=ON \
   -DWITH_EXAMPLE_SCRIPTS=ON \
   -DWITH_EXAMPLE_RESULTS=ON
%cmake_build

%install
%cmake_install
%find_lang combinesummaries
%find_lang createsummary
%find_lang extractvectors
%find_lang getabstime
%find_lang getrelativepath
%find_lang netperfmeter
%find_lang pdfembedfonts
%find_lang plot-netperfmeter-results
%find_lang runtimeestimator
%find_lang setpdfmetadata

# ====== Apply shebang fix for scripts (skip ELF binaries) ==================
for directory in %{_bindir} %{_datadir}/netperfmeter ; do
   [ -d "%{buildroot}${directory}" ] || continue
   find "%{buildroot}${directory}" -type f -exec sh -c '
      for f in "$@" ; do
         if [ "$(head -c 2 "$f" 2>/dev/null | tr -d "\0")" = "#!" ] ; then
            sed -i \
               -e "s|^#!/usr/bin/env bash|#!/usr/bin/bash|" \
               -e "s|^#!/usr/bin/env perl|#!/usr/bin/perl|" \
               -e "s|^#!/usr/bin/env python3|#!/usr/bin/python3|" \
               -e "s|^#!/usr/bin/env Rscript|#!/usr/bin/Rscript|" \
               "$f"
         fi
      done
   ' _ {} +
done
# ===========================================================================

%check
%ctest

%files -f combinesummaries.lang -f createsummary.lang -f extractvectors.lang -f getabstime.lang -f getrelativepath.lang -f netperfmeter.lang -f runtimeestimator.lang
%{_bindir}/combinesummaries
%{_bindir}/createsummary
%{_bindir}/extractvectors
%{_bindir}/getabstime
%{_bindir}/getrelativepath
%{_bindir}/netperfmeter
%{_bindir}/netperfmeter-module-loader
%{_bindir}/runtimeestimator
%{_libdir}/libfileio.so.*
%{_datadir}/bash-completion/completions/combinesummaries
%{_datadir}/bash-completion/completions/createsummary
%{_datadir}/bash-completion/completions/extractvectors
%{_datadir}/bash-completion/completions/getabstime
%{_datadir}/bash-completion/completions/getrelativepath
%{_datadir}/bash-completion/completions/netperfmeter
%{_datadir}/bash-completion/completions/netperfmeter-module-loader
%{_datadir}/bash-completion/completions/runtimeestimator
%{_mandir}/man1/combinesummaries.1*
%{_mandir}/man1/createsummary.1*
%{_mandir}/man1/extractvectors.1*
%{_mandir}/man1/getabstime.1*
%{_mandir}/man1/getrelativepath.1*
%{_mandir}/man1/netperfmeter.1*
%{_mandir}/man1/netperfmeter-module-loader.1*
%{_mandir}/man1/runtimeestimator.1*
%{_prefix}/lib/systemd/system/netperfmeter-module-loader.service


%package devel
Summary: Network Performance Meter (development files for libfileio)
Group: Development/Libraries
Requires: %{name}%{?_isa} = %{version}-%{release}

%description devel
Development headers, shared library symlink, and pkg-config metadata for
NetPerfMeter's libfileio compressed file I/O library.

%files devel
%{_includedir}/fileio
%{_libdir}/libfileio.so
%{_libdir}/pkgconfig/libfileio.pc


%package common
Summary: Network Performance Meter (common files)
Group: Applications/Internet
BuildArch: noarch

%description common
NetPerfMeter is a network performance meter for the TCP, MPTCP, SCTP, UDP,
DCCP, and QUIC transport protocols over IPv4 and IPv6. It simultaneously
transmits bidirectional flows to an endpoint and measures the resulting flow
bandwidths and QoS. Flows can be saturated (i.e. “send as much as possible”
or non-saturated with frame rate and frame sizes (like a multimedia
transmission). Non-saturated flows can be configured with constant or
variable frame rate/frame size, i.e. to realise Constant Bit Rate (CBR) or
Variable Bit Rate (VBR) traffic. For both, frame rate and frame size, it is
not only possible to set constant values but to also to use random
distributions. Furthermore, flows can be set up as on/off flows. Of course,
the flow parameters can be configured individually per flow and flow
direction. The measurement results can be recorded as scalar files (summary
of the run) and vector files (time series). These files can be processed
further, e.g. for detailed analysis and plotting of the results. The
Wireshark network protocol analyser provides out-of-the-box support for
analysing NetPerfMeter packet traffic.
This package contains common NetPerfMeter files.

%files common
%dir %attr(0755, root, root) %{_datadir}/icons/hicolor
%dir %attr(0755, root, root) %{_datadir}/icons/hicolor/*
%dir %attr(0755, root, root) %{_datadir}/icons/hicolor/*/apps
%{_datadir}/icons/hicolor/*x*/apps/netperfmeter.png
%{_datadir}/icons/hicolor/scalable/apps/netperfmeter.svg
%{_datadir}/mime/packages/netperfmeter.xml
%dir %attr(0755, root, root) %{_datadir}/netperfmeter
%{_datadir}/netperfmeter/netperfmeter.bib
%{_datadir}/netperfmeter/netperfmeter.pdf
%{_datadir}/netperfmeter/netperfmeter.png


%package examples
Summary: Network Performance Meter (example scripts and results files)
Group: Applications/Internet
BuildArch: noarch
%if 0%{?suse_version}
Requires: R-base
Recommends: R-data.table
Recommends: R-dplyr
Recommends: R-ggplot2
%else
Requires: R-core
Requires: R-data.table
Requires: R-dplyr
Requires: R-ggplot2
%endif

%description examples
NetPerfMeter is a network performance meter for the TCP, MPTCP, SCTP, UDP,
DCCP, and QUIC transport protocols over IPv4 and IPv6. It simultaneously
transmits bidirectional flows to an endpoint and measures the resulting flow
bandwidths and QoS. Flows can be saturated (i.e. “send as much as possible”
or non-saturated with frame rate and frame sizes (like a multimedia
transmission). Non-saturated flows can be configured with constant or
variable frame rate/frame size, i.e. to realise Constant Bit Rate (CBR) or
Variable Bit Rate (VBR) traffic. For both, frame rate and frame size, it is
not only possible to set constant values but to also to use random
distributions. Furthermore, flows can be set up as on/off flows. Of course,
the flow parameters can be configured individually per flow and flow
direction. The measurement results can be recorded as scalar files (summary
of the run) and vector files (time series). These files can be processed
further, e.g. for detailed analysis and plotting of the results. The
Wireshark network protocol analyser provides out-of-the-box support for
analysing NetPerfMeter packet traffic.
This package contains some NetPerfMeter example scripts and results files.

%files examples
%{_datadir}/netperfmeter/plot-experiment
%dir %attr(0755, root, root) %{_datadir}/netperfmeter/results-examples
%{_datadir}/netperfmeter/results-examples/*.pcap*
%{_datadir}/netperfmeter/results-examples/*.sca*
%{_datadir}/netperfmeter/results-examples/*.vec*
%{_datadir}/netperfmeter/run-experiment1


%package service
Summary: Network Performance Meter (server service)
Group: Applications/Internet
BuildArch: noarch
Requires: %{name} = %{version}-%{release}
Suggests: hipercontracer
Suggests: hipercontracer-trigger
Suggests: td-system-tools

%description service
NetPerfMeter is a network performance meter for the TCP, MPTCP, SCTP, UDP,
DCCP, and QUIC transport protocols over IPv4 and IPv6. It simultaneously
transmits bidirectional flows to an endpoint and measures the resulting flow
bandwidths and QoS. Flows can be saturated (i.e. “send as much as possible”
or non-saturated with frame rate and frame sizes (like a multimedia
transmission). Non-saturated flows can be configured with constant or
variable frame rate/frame size, i.e. to realise Constant Bit Rate (CBR) or
Variable Bit Rate (VBR) traffic. For both, frame rate and frame size, it is
not only possible to set constant values but to also to use random
distributions. Furthermore, flows can be set up as on/off flows. Of course,
the flow parameters can be configured individually per flow and flow
direction. The measurement results can be recorded as scalar files (summary
of the run) and vector files (time series). These files can be processed
further, e.g. for detailed analysis and plotting of the results. The
Wireshark network protocol analyser provides out-of-the-box support for
analysing NetPerfMeter packet traffic.
This package sets up a service running a NetPerfMeter server instance.

%files service
%{_prefix}/lib/systemd/system/netperfmeter.service
%config(noreplace) %{_sysconfdir}/netperfmeter.conf


%package pdfproctools
Summary: PDF Processing Tools
Group: Applications/Internet
BuildArch: noarch
Requires: bash
Requires: gettext-runtime
Requires: ghostscript
Requires: (perl-interpreter or perl)
Requires: perl(Locale::gettext)
Requires: perl(strict)
Requires: perl(subs)
Requires: perl(warnings)
Requires: perl-PDF-API2
Requires: qpdf
Requires: util-linux

%description pdfproctools
This package contains tools for PDF file processing.
SetPDFMetadata updates the metadata of a PDF file. In particular, it can be
used to add outlines (bookmarks) to a document. Furthermore, it can set the
document properties (e.g. author, title, keywords, creator, producer).
PDFEmbedFonts embeds all referenced fonts into a PDF file. Optionally, it
can also linearize the PDF file for online publication
("fast web view", "optimized").

%files pdfproctools -f pdfembedfonts.lang -f setpdfmetadata.lang
%{_bindir}/pdfembedfonts
%{_bindir}/setpdfmetadata
%{_datadir}/bash-completion/completions/pdfembedfonts
%{_datadir}/bash-completion/completions/setpdfmetadata
%{_mandir}/man1/pdfembedfonts.1*
%{_mandir}/man1/setpdfmetadata.1*


%package plotting
Summary: Network Performance Meter (plotting program)
Group: Applications/Internet
BuildArch: noarch
Requires: %{name} = %{version}-%{release}
Requires: %{name}-pdfproctools = %{version}-%{release}
Requires: bash
Requires: gettext-runtime
Requires: util-linux
%if 0%{?suse_version}
Requires: R-base
Recommends: R-data.table
Recommends: R-dplyr
Recommends: R-ggplot2
%else
Requires: R-core
Requires: R-data.table
Requires: R-dplyr
Requires: R-ggplot2
%endif
Recommends: %{name}-examples = %{version}-%{release}

%description plotting
NetPerfMeter is a network performance meter for the TCP, MPTCP, SCTP, UDP,
DCCP, and QUIC transport protocols over IPv4 and IPv6. It simultaneously
transmits bidirectional flows to an endpoint and measures the resulting flow
bandwidths and QoS. Flows can be saturated (i.e. “send as much as possible”
or non-saturated with frame rate and frame sizes (like a multimedia
transmission). Non-saturated flows can be configured with constant or
variable frame rate/frame size, i.e. to realise Constant Bit Rate (CBR) or
Variable Bit Rate (VBR) traffic. For both, frame rate and frame size, it is
not only possible to set constant values but to also to use random
distributions. Furthermore, flows can be set up as on/off flows. Of course,
the flow parameters can be configured individually per flow and flow
direction. The measurement results can be recorded as scalar files (summary
of the run) and vector files (time series). These files can be processed
further, e.g. for detailed analysis and plotting of the results. The
Wireshark network protocol analyser provides out-of-the-box support for
analysing NetPerfMeter packet traffic.
This package contains a plotting program for the results.

%files plotting -f plot-netperfmeter-results.lang
%{_bindir}/plot-netperfmeter-results
%{_datadir}/bash-completion/completions/plot-netperfmeter-results
%{_datadir}/netperfmeter/plot-netperfmeter-results.R
%{_datadir}/netperfmeter/plotter.R
%{_mandir}/man1/plot-netperfmeter-results.1*


%package all
Summary: NetPerfMeter metapackage for all sub-packages
Group: Applications/Internet
BuildArch: noarch
Requires: %{name} = %{version}-%{release}
Requires: %{name}-common = %{version}-%{release}
Requires: %{name}-examples = %{version}-%{release}
Requires: %{name}-plotting = %{version}-%{release}
Requires: %{name}-pdfproctools = %{version}-%{release}
Requires: %{name}-service = %{version}-%{release}

%description all
NetPerfMeter is a network performance meter for the TCP, MPTCP, SCTP, UDP,
DCCP, and QUIC transport protocols over IPv4 and IPv6. It simultaneously
transmits bidirectional flows to an endpoint and measures the resulting flow
bandwidths and QoS. Flows can be saturated (i.e. “send as much as possible”
or non-saturated with frame rate and frame sizes (like a multimedia
transmission). Non-saturated flows can be configured with constant or
variable frame rate/frame size, i.e. to realise Constant Bit Rate (CBR) or
Variable Bit Rate (VBR) traffic. For both, frame rate and frame size, it is
not only possible to set constant values but to also to use random
distributions. Furthermore, flows can be set up as on/off flows. Of course,
the flow parameters can be configured individually per flow and flow
direction. The measurement results can be recorded as scalar files (summary
of the run) and vector files (time series). These files can be processed
further, e.g. for detailed analysis and plotting of the results. The
Wireshark network protocol analyser provides out-of-the-box support for
analysing NetPerfMeter packet traffic.
This metapackage installs all sub-packages of NetPerfMeter.

%files all


%changelog
* Sat Dec 12 2026 Thomas Dreibholz <dreibh@simula.no> - 3.0.0-1
- New upstream release.
* Mon Dec 07 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.20-1
- New upstream release.
* Fri Dec 04 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.19-1
- New upstream release.
* Thu Nov 26 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.18-1
- New upstream release.
* Mon Nov 23 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.17-1
- New upstream release.
* Fri Nov 20 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.16-1
- New upstream release.
* Thu Nov 19 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.15-1
- New upstream release.
* Mon Oct 26 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.14-1
- New upstream release.
* Fri Oct 23 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.13-1
- New upstream release.
* Tue Oct 06 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.12-1
- New upstream release.
* Thu Sep 10 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.11-1
- New upstream release.
* Fri Jul 31 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.10-1
- New upstream release.
* Sat Jul 11 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.9-1
- New upstream release.
* Wed Jul 01 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.8-1
- New upstream release.
* Tue Jun 23 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.7-1
- New upstream release.
* Fri Jun 12 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.6-1
- New upstream release.
* Fri May 29 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.5-1
- New upstream release.
* Thu May 28 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.4-1
- New upstream release.
* Tue May 05 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.3-1
- New upstream release.
* Wed Apr 29 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.2-1
- New upstream release.
* Wed Feb 25 2026 Thomas Dreibholz <dreibh@simula.no> - 2.0.1-1
- New upstream release.
* Thu Dec 18 2025 Thomas Dreibholz <dreibh@simula.no> - 2.0.0-1
- New upstream release.
* Sat Feb 10 2024 Thomas Dreibholz <thomas.dreibholz@gmail.com> - 1.9.7
- New upstream release.
* Mon Dec 18 2023 Thomas Dreibholz <thomas.dreibholz@gmail.com> - 1.9.6
- New upstream release.
* Wed Dec 06 2023 Thomas Dreibholz <thomas.dreibholz@gmail.com> - 1.9.5
- New upstream release.
* Sun Jan 22 2023 Thomas Dreibholz <thomas.dreibholz@gmail.com> - 1.9.4
- New upstream release.
* Sun Sep 11 2022 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.9.3
- New upstream release.
* Sun Nov 07 2021 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.9.2
- New upstream release.
* Mon Nov 01 2021 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.9.1
- New upstream release.
* Sat Mar 06 2021 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.9.0
- New upstream release.
* Fri Nov 13 2020 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.7
- New upstream release.
* Fri Feb 07 2020 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.6
- New upstream release.
* Tue Sep 10 2019 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.5
- New upstream release.
* Wed Aug 07 2019 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.4
- New upstream release.
* Wed Aug 07 2019 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.4
- New upstream release.
* Fri Jul 26 2019 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.3
- New upstream release.
* Mon Jul 22 2019 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.2
- New upstream release.
* Tue May 21 2019 Thomas Dreibholz <dreibh@iem.uni-due.de> - 1.8.1
- New upstream release.
* Thu May 18 2017 Thomas Dreibholz <dreibh@simula.no> 1.7.1
- Initial RPM release
