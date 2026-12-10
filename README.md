<h1 align="center">
 NetPerfMeter<br />
 <span style="font-size: 75%">A TCP/MPTCP/UDP/SCTP/DCCP/QUIC Network Performance Meter Tool</span><br />
 <a href="https://www.nntb.no/~dreibh/netperfmeter/">
  <img alt="NetPerfMeter Logo" src="src/figures/EN-Logo-NetPerfMeter.svg" width="25%" /><br />
  <span style="font-size: 75%;">https://www.nntb.no/~dreibh/netperfmeter</span>
 </a>
</h1>


# 💡 What is Network Performance Meter&nbsp;(NetPerfMeter)?

NetPerfMeter is a network performance meter for the [TCP](http://www.tcpipguide.com/free/t_TCPIPTransmissionControlProtocolTCP.htm), [MPTCP](https://www.nntb.no/~dreibh/mptcp/), [SCTP](https://www.nntb.no/~dreibh/sctp/), [UDP](http://www.tcpipguide.com/free/t_TCPIPUserDatagramProtocolUDP.htm), [DCCP](https://www.kernel.org/doc/html/v5.8/networking/dccp.html), and [QUIC](https://www.rfc-editor.org/rfc/rfc9000.html) transport protocols over [IPv4](http://www.tcpipguide.com/free/t_InternetProtocolVersion4IPIPv4.htm) and [IPv6](http://www.tcpipguide.com/free/t_InternetProtocolVersion6IPv6IPNextGenerationIPng.htm). It simultaneously transmits bidirectional flows to an endpoint and measures the resulting flow bandwidths and QoS. Flows can be saturated (i.e., "send as much as possible") or non-saturated with frame rate and frame sizes (like a multimedia transmission). Non-saturated flows can be configured with constant or variable frame rate/frame size, i.e., to realise [Constant Bit Rate&nbsp;(CBR)](https://wiki.hydrogenaudio.org/index.php?title=Constant_bitrate) or [Variable Bit Rate&nbsp;(VBR)](https://wiki.hydrogenaudio.org/index.php?title=VBR) traffic. For both frame rate and frame size, it is not only possible to set constant values, but also to use random distributions. Furthermore, flows can be set up as on/off flows. Of course, the flow parameters can be configured individually per flow and flow direction.
The measurement results can be recorded as scalar files (summary of the run) and vector files (time series). These files can be processed further, e.g., for detailed analysis and plotting of the results.
The [Wireshark](https://www.wireshark.org/) network protocol analyser provides out-of-the-box support for analysing NetPerfMeter packet traffic.

<p align="center">
 <a href="src/figures/NetPerfMeter-Active-Screenshot.webp"><img alt="Screenshot of NetPerfMeter run" src="src/figures/NetPerfMeter-Active-Screenshot.webp" style="width: 768pt;" /></a><br />
 A NetPerfMeter Run with an SCTP Flow
</p>

NetPerfMeter provides internationalisation&nbsp;(i18n) support using [GNU gettext](https://www.gnu.org/software/gettext/). That is, translation files for the output of the programs are supported (currently in 48&nbsp;languages across all 10&nbsp;program domains). You can support the project by contributing or improving translations for your language. See [Internationalisation&nbsp;(I18N)](#-internationalisation) for details!


## Design Goals and Features

The key goal of NetPerfMeter is to provide a tool for the performance comparison of multiple transport connections, which are further denoted as *Flows*. That is, it is possible to configure different flows between two systems using varying parameters, in order to run a configured measurement, collect the obtained results and post-process them for statistical analyses. Particularly, all six relevant IETF Transport Layer protocols are supported:

   * [UDP](http://www.tcpipguide.com/free/t_TCPIPUserDatagramProtocolUDP.htm) (User Datagram Protocol; see [RFC&nbsp;768](https://www.rfc-editor.org/rfc/rfc768.html)),
   * [DCCP](https://www.kernel.org/doc/html/v5.8/networking/dccp.html) (Datagram Congestion Control Protocol; see [RFC&nbsp;4340](https://www.rfc-editor.org/rfc/rfc4340.html)),
   * [TCP](http://www.tcpipguide.com/free/t_TCPIPTransmissionControlProtocolTCP.htm) (Transmission Control Protocol; see [RFC&nbsp;9293](https://www.rfc-editor.org/rfc/rfc9293.html)),
   * [MPTCP](https://www.nntb.no/~dreibh/mptcp/) (Multipath TCP; see [RFC&nbsp;8684](https://www.rfc-editor.org/rfc/rfc8684.html)),
   * [SCTP](https://www.nntb.no/~dreibh/sctp/) (Stream Control Transmission Protocol; see [RFC&nbsp;9260](https://www.rfc-editor.org/rfc/rfc9260.html)),
   * [QUIC](https://www.rfc-editor.org/rfc/rfc9000.html) (Quick UDP Internet Connections; see [RFC&nbsp;9000](https://www.rfc-editor.org/rfc/rfc9000.html)).

Of course, this support includes the possibility to parametrise various protocol-specific options. Note that the protocol support by NetPerfMeter depends on the underlying operating system. DCCP, MPTCP, as well as some SCTP extensions are not available on all platforms, yet.

Furthermore, each flow is able to apply its specific traffic behaviour:

   * Each flow may use its own Transport Layer protocol (i.e., UDP, DCCP, TCP, MPTCP, SCTP or QUIC).
   * Bidirectional data transfer is possible, with individual parameters for each direction.
   * Flows may either be saturated (i.e., try to send as much as possible) or non-saturated. In the latter case, a frame rate and a frame size have to be configured. Both may be distributed randomly, using a certain distribution (like uniform, negative exponential, etc.). This feature allows mimicking multimedia traffic.
   * For the stream-oriented SCTP and QUIC, an independent traffic configuration is possible for each stream.
   * Support for on-off traffic is provided by allowing users to specify a sequence of time stamps when to start, stop and restart a flow or stream.
   * Also, for SCTP, it is possible to configure partial reliability (see [RFC&nbsp;3758](https://www.rfc-editor.org/rfc/rfc3758.html)) as well as ordered and unordered delivery (see [RFC&nbsp;9260](https://www.rfc-editor.org/rfc/rfc9260.html)).

Clearly, the NetPerfMeter application provides features similar to the [NetPerfMeter simulation model in OMNeT++](https://doc.omnetpp.org/inet/api-4.4.0/neddoc/inet.applications.netperfmeter.NetPerfMeter.html). It is therefore relatively easy – from the parametrisation perspective – to reproduce NetPerfMeter simulation scenarios in reality.


## Instances and Protocols

<p align="center">
 <a href="src/figures/EN-NetPerfMeter-MeasurementScenario.svg"><img alt="Figure of the Concept of a NetPerfMeter Measurement" src="src/figures/EN-NetPerfMeter-MeasurementScenario.svg" style="width: 512pt;" /></a><br />
 The Concept of a NetPerfMeter Measurement
</p>

Similar to the [NetPerfMeter simulation model in OMNeT++](https://doc.omnetpp.org/inet/api-4.4.0/neddoc/inet.applications.netperfmeter.NetPerfMeter.html), an application instance may either be in *Active Mode* (client side) or *Passive Mode* (server side). The figure above illustrates the concept of a NetPerfMeter measurement. The passive instance accepts incoming NetPerfMeter connections from the active instance. The active instance controls the passive instance, by using a control protocol denoted as NetPerfMeter Control Protocol&nbsp;(NPMP-CONTROL). That is, the passive instance may run as a daemon; no manual interaction by the user – e.g., to restart it before a new measurement run – is required. This feature is highly practical for a setup distributed over multiple Internet sites (e.g., the [NorNet Testbed](https://www.nntb.no/)) and allows for parameter studies consisting of many measurement runs.

The payload data between active and passive instances is transported using the NetPerfMeter Data Protocol&nbsp;(NPMP-DATA). The figure below shows the protocol stack of a NetPerfMeter node.

<p align="center">
 <a href="src/figures/EN-NetPerfMeter-ProtocolStack.svg"><img alt="Figure of the NetPerfMeter Protocol Stack" src="src/figures/EN-NetPerfMeter-ProtocolStack.svg" style="width: 256pt;" /></a><br />
 The NetPerfMeter Protocol Stack
</p>

The NPMP-DATA protocol transmits data as frames, with a given frame rate. In case of a saturated sender, the flow tries to send as many frames as possible (i.e., as allowed by the underlying transport and its flow and congestion control). Otherwise, the configured frame rate is used (e.g., 25 frames/s as for typical video transmissions). NPMP-DATA breaks down frames into messages, to make sure that large frames can be transported over the underlying transport protocol. The maximum message size can be configured. Frames larger than the message size limit are split into multiple messages before sending them. On the receiving side, the messages are combined back into frames. The underlying transport protocol handles the messages as its payload.


## Measurement Processing

The following figure presents the message sequence of a NetPerfMeter measurement run:

<p align="center">
 <a href="src/figures/EN-NetPerfMeter-Measurement-SeqDiagram.svg"><img alt="Figure of a Measurement Run with NetPerfMeter" src="src/figures/EN-NetPerfMeter-Measurement-SeqDiagram.svg" style="width: 384pt;" /></a><br />
 A Measurement Run with NetPerfMeter
</p>

Note that the [Wireshark](https://www.wireshark.org/) network protocol analyser provides out-of-the-box support for NetPerfMeter. That is, it is able to dissect and further analyse NPMP-CONTROL and NPMP-DATA packets using all supported Transport Layer protocols.


## Measurement Setup

A new measurement run setup is initiated by the active NetPerfMeter instance by establishing an NPMP-CONTROL association to the passive instance first. The NPMP-CONTROL association by default uses SCTP for transport. If SCTP is not possible in the underlying networks (e.g., due to firewalling restrictions), it is optionally possible to use TCP, MPTCP, or QUIC for the NPMP-CONTROL association instead. Then, the configured NPMP-DATA connections are established by their configured Transport Layer protocols. For the connection-less UDP, the message transfer is just started. The passive NetPerfMeter instance is informed about the identification and parameters of each new flow by using NPMP-CONTROL&nbsp;Add&nbsp;Flow messages. On startup of the NPMP-DATA flow, an NPMP-DATA&nbsp;Identify message allows the mapping of a newly incoming connection to a configured flow by the passive instance. It acknowledges each newly set up flow by an NPMP-CONTROL&nbsp;Acknowledge message. After setting up all flows, the scenario is ready to start the measurement run.


## Measurement Run

The actual measurement run is initiated from the active NetPerfMeter instance using an NPMP-CONTROL&nbsp;Start&nbsp;Measurement message, which is also acknowledged by an NPMP-CONTROL&nbsp;Acknowledge message. Then, both instances start running the configured scenario by transmitting NPMP-DATA&nbsp;Data messages over their configured flows.

During the measurement run, incoming and outgoing flow bandwidths may be recorded as vectors – i.e., time series – at both instances, since NPMP-DATA&nbsp;Data traffic may be bidirectional. Furthermore, the CPU utilisations – separately for each CPU and CPU&nbsp;core – are also tracked. This allows identifying performance bottlenecks, which is particularly useful when debugging and comparing transport protocol implementation performance. Furthermore, the one-way delay of messages can be recorded. Of course, in order to use this feature, the clocks of both nodes need to be appropriately synchronised, e.g., by using the [Network Time Protocol&nbsp;(NTP)](https://www.geeksforgeeks.org/computer-networks/network-time-protocol-ntp/).


## Measurement Termination

The end of a measurement run is initiated – from the active NetPerfMeter instance – by using an NPMP-CONTROL&nbsp;Stop&nbsp;Measurement message. Again, it is acknowledged by an NPMP-CONTROL&nbsp;Acknowledge message. At the end of the measurement, average bandwidth and one-way delay of each flow and stream are recorded as scalars (i.e., single values). They may provide an overview of the long-term system performance.


## Result Collection

After stopping the measurement, the passive NetPerfMeter instance sends its global vector and scalar results (i.e., over all flows) to the active instance, by using one or more NPMP-CONTROL&nbsp;Results messages.
Then, the active NetPerfMeter instance sequentially removes the flows by using NPMP-CONTROL&nbsp;Remove&nbsp;Flow messages, which are acknowledged by NPMP-CONTROL Acknowledge messages. On flow removal, the passive instance sends its per-flow results for the corresponding flow, again by using NPMP-CONTROL&nbsp;Results messages.

The active instance, as well, archives its local vector and scalar results data and stores them – together with the results received from its peer – locally.
Result data can be compressed on the fly using BZip2 (`.bz2`, see [bzip2](https://sourceware.org/bzip2/)), GZip (`.gz`), XZ/LZMA (`.xz`), or Zstandard (`.zst`), which may save a significant amount of bandwidth (of course, the passive node compresses the data *before* transfer) and disk space.


## Measurement Execution, Result Post-Processing and Visualisation

By using shell scripts, it is possible to apply NetPerfMeter for parameter studies, i.e., to create a set of runs for each input parameter combination. For example, a script could iterate over a send buffer size&nbsp;σ from&nbsp;64&nbsp;KiB to 192&nbsp;KiB in steps of 64&nbsp;KiB as well as a path bandwidth&nbsp;ρ from&nbsp;10&nbsp;Mbit/s to 100&nbsp;Mbit/s in steps of 10&nbsp;Mbit/s and perform 5&nbsp;measurement runs for each parameter combination.

When all measurement runs have eventually been processed, the results have to be visualised for analysis and interpretation. The NetPerfMeter package provides support to visualise the scalar results, which are distributed over the scalar files written by measurement runs. Therefore, the first step necessary is to bring the data from the various scalar files into an appropriate form for further post-processing. This step is denoted as *Summarisation*; an introduction is also provided in "[SimProcTC – The Design and Realization of a Powerful Tool-Chain for OMNeT++ Simulations](https://www.nntb.no/~dreibh/netperfmeter/#Publications-OMNeT__Workshop2009)".

The summarisation task is performed by the tool `createsummary`. An external program – instead of just using [GNU&nbsp;R](https://www.r-project.org/) itself to perform this step – is used due to the requirements on memory and CPU power. `createsummary` iterates over all scalar files of a measurement&nbsp;M. Each file is read – with transparent on-the-fly decompression (BZip2, GZip, XZ/LZMA, or Zstandard) – and each scalar value as well as the configuration&nbsp;m∈M having led to this value – are stored in memory. Depending on the number of scalars, the required storage space may have a size of multiple&nbsp;GiB.

Since usually not all scalars of a measurement are required for analysis (e.g., for an SCTP measurement, it may be unnecessary to include unrelated statistics), a list of scalar name prefixes to be excluded from summarisation can be provided to `createsummary`, in the form of the so-called *Summary Skip List*. This feature may significantly reduce the memory and disk space requirements of the summarisation step. Since the skipped scalars still remain stored in the scalar files themselves, it is possible to simply re-run `createsummary` with an updated summary skip list later, in order to also include them.

Having all relevant scalars stored in memory, a data file – which can be processed by [GNU&nbsp;R](https://www.r-project.org/), [LibreOffice](https://www.libreoffice.org/) or other programs – is written for each scalar. The data file is simply a table in text form, containing the column names on the first line. Each following line contains the data, with an optional line number and an entry for each column (separated by TAB characters by default); an example is provided in Listing&nbsp;3 of "[SimProcTC – The Design and Realization of a Powerful Tool-Chain for OMNeT++ Simulations](https://www.nntb.no/~dreibh/netperfmeter/#Publications-OMNeT__Workshop2009)". That is, each line consists of the settings of all parameters and the resulting scalar value. The data files are compressed on the fly as well (BZip2 by default, or GZip, XZ, Zstandard, or plain text via `-F`), in order to reduce the storage space requirements.


# 😀 Examples

## Preparations

NetPerfMeter by default uses the SCTP protocol for control communication (which can be changed by the `-control-over-tcp`, `-control-over-mptcp`, or `-control-over-quic` options, see later). It may be useful to allow loading the SCTP kernel module first, if not already enabled. The following code blocks show how to enable it permanently.

### SCTP on Linux

```bash
echo "sctp" | sudo tee /etc/modules-load.d/sctp.conf
if [ -e /etc/modprobe.d/sctp-blacklist.conf ] ; then
   sudo sed -e 's/^blacklist sctp/# blacklist sctp/g' -i /etc/modprobe.d/sctp-blacklist.conf
fi
sudo modprobe sctp
lsmod | grep sctp
```

### SCTP on FreeBSD

```bash
echo 'sctp_load="YES"' | sudo tee --append /boot/loader.conf
sudo kldload sctp
kldstat | grep sctp
```

### SCTP on NetBSD

NetBSD requires a custom kernel, with SCTP enabled.

### SCTP on OpenBSD

Unfortunately, OpenBSD does not support SCTP. Therefore, NetPerfMeter on OpenBSD uses TCP for control communication by default.

### TCP Congestion Control Modules

NetPerfMeter provides a helper script to load, unload, and show the available congestion control modules:

* Show status:

  ```bash
  netperfmeter-module-loader status
  ```

* Load modules:

  ```bash
  sudo netperfmeter-module-loader start
  ```

* Unload modules:

  ```bash
  sudo netperfmeter-module-loader stop
  ```


## Protocols and Ports

NetPerfMeter's usage of protocols and ports depends on the base port parameter of the passive instance (server).

| Protocol   | NPMP-DATA      | NPMP-CONTROL   |
| ---------- | -------------- | -------------- |
| TCP        | _BASE_         | _BASE_ + 1     |
| MPTCP      | _BASE_ - 1     | _BASE_ + 1     |
| UDP        | _BASE_         | —              |
| SCTP       | _BASE_         | _BASE_ + 1     |
| DCCP       | _BASE_         | —              |
| QUIC (UDP) | _BASE_ - 1     | _BASE_ + 1     |

Notes:

* To allow TCP and MPTCP simultaneously, there is NPMP-DATA with TCP (port _BASE_) and MPTCP (port _BASE_ - 1).
* To allow UDP and QUIC simultaneously, there is NPMP-DATA with UDP (port _BASE_) and QUIC (port _BASE_ - 1), while NPMP-CONTROL over QUIC uses port _BASE_ + 1.

For the following examples, the base port is usually set to 9000.


## Starting the Passive Instance (Server)

### Manual Run

* Run a passive instance (i.e., server side), using base port 9000:

  ```bash
  netperfmeter 9000
  ```

  NetPerfMeter supports SCTP, TCP (or MPTCP), and QUIC for the NPMP-CONTROL control communication. By default, the passive side accepts incoming control connections on SCTP, TCP, and — when `--tls-key` and `--tls-cert` are provided — QUIC. In case of unavailability of SCTP, e.g., the SCTP kernel module is not loaded, a warning is printed. Obviously, control communication in this case will only be possible via TCP (or QUIC if TLS credentials are configured).


* Run a passive instance (i.e., server side), using base port 9000, and allowing NPMP-CONTROL control communication only over TCP (this disables checking for SCTP, and the warning if unavailable):

  ```bash
  netperfmeter 9000 -no-control-over-sctp
  ```

  Note that the active instance (i.e., client side) can only connect via TCP in this case, and it needs to be instructed (as explained below, also using the `-control-over-tcp` option) to do so!


### Run as a Service

#### Linux

A NetPerfMeter service unit for SystemD is available:

* [`netperfmeter.service`](src/netperfmeter.service)
* [`/etc/netperfmeter.conf`](src/netperfmeter.conf)

In addition, a service unit for loading and allowing all available congestion control modules is provided as well: [`netperfmeter-module-loader.service`](src/netperfmeter-module-loader.service). The module loader service is optional, i.e., without it, only manually-enabled congestion control modules will be available.

Enable and start:

```bash
# Optional:
sudo systemctl enable netperfmeter-module-loader.service
sudo systemctl start netperfmeter-module-loader.service

sudo systemctl enable netperfmeter.service
sudo systemctl start netperfmeter.service
sudo systemctl status netperfmeter.service
```

Stop and disable:

```bash
sudo systemctl stop netperfmeter.service
sudo systemctl disable netperfmeter.service

sudo systemctl stop netperfmeter-module-loader.service
sudo systemctl disable netperfmeter-module-loader.service
```

#### FreeBSD and NetBSD

A NetPerfMeter service script for RC is available: [`netperfmeter.rc`](src/netperfmeter.rc).

In addition, an RC service script for loading and allowing all available congestion control modules is provided as well: [`netperfmeter-module-loader.rc`](src/netperfmeter-module-loader.rc). The module loader service is optional, i.e., without it, only manually-enabled congestion control modules will be available.

In `/etc/rc.conf`:

```bash
# Optional:
netperfmeter_module_loader_enable="YES"

netperfmeter_enable="YES"
netperfmeter_port="9000"
netperfmeter_loglevel="2"
netperfmeter_options="-control-over-tcp"
```

Enable and start:

```bash
sudo service netperfmeter-module-loader enable
sudo service netperfmeter-module-loader start

sudo service netperfmeter enable
sudo service netperfmeter start
```

Stop and disable:

```bash
sudo service netperfmeter stop
sudo service netperfmeter disable

sudo service netperfmeter-module-loader stop
sudo service netperfmeter-module-loader disable
```


## Running the Active Instance (Client)


### Simple TCP Communication

* Run an active instance (i.e., client side), with a saturated bidirectional TCP flow:

  ```bash
  netperfmeter $SERVER:9000 -tcp const0:const1400:const0:const1400
  ```

  Replace $SERVER with the IP&nbsp;address or hostname of the passive instance, or set an environment variable `SERVER=<address>`!

  The flow parameter specifies a saturated flow (frame rate&nbsp;0 – send as much as possible) with a constant frame size of 1400&nbsp;B. The first block specifies the direction from active (client) to passive (server) instance, the second block specifies the direction from passive (server) to active (client) instance.

  ⚠️Important: By default, SCTP transport is used for the NPMP-CONTROL control communication. In certain setups, this can cause problems. In this case, it may be necessary to use control over TCP, MPTCP, or QUIC instead (to be shown in the next example, using the `-control-over-tcp` option):

  - Firewalls blocking SCTP traffic, e.g., many public Wi-Fi networks.
  - Routing over NAT/PAT may not work well due to lack of support for SCTP.
  - The Docker daemon, by default, creates a local interface <em>dummy0</em> with IP address&nbsp;172.17.0.1 for the default [bridge network setup](https://docs.docker.com/engine/network/drivers/bridge/). If this is enabled on active and passive side, the SCTP out-of-the-blue&nbsp;(OOTB) message handling causes the SCTP association to be aborted, since both devices have an identical IP&nbsp;address.

  In case of connectivity problems try control over TCP (or QUIC) as shown next.

* Run an active instance (i.e., client side), with a saturated bidirectional TCP flow, using NPMP-CONTROL control communication over TCP.

  ```bash
  netperfmeter $SERVER:9000 -control-over-tcp -tcp const0:const1400:const0:const1400
  ```

  Or, using the short option `-y`:
  ```bash
  netperfmeter $SERVER:9000 -y -t const0:const1400:const0:const1400
  ```


* Run an active instance (i.e., client side), with a saturated bidirectional TCP flow, using NPMP-CONTROL control communication over SCTP (this is the default):

  ```bash
  netperfmeter $SERVER:9000 -tcp const0:const1400:const0:const1400
  ```


* Run an active instance (i.e., client side), with a download-only TCP flow (server to client):

  ```bash
  netperfmeter $SERVER:9000 -tcp const0:const0:const0:const1400
  ```
  Setting both frame rate and frame size to 0 means sending nothing in the corresponding direction.


* Run an active instance (i.e., client side), with an upload-only TCP flow (client to server):

  ```bash
  netperfmeter $SERVER:9000 -tcp const0:const1400:const0:const0
  ```


### Simple Non-TCP Communication

* Run an active instance (i.e., client side), with bidirectional UDP flow:

  - Active to passive instance: constant 2&nbsp;frames/s, constant 200&nbsp;B/frame;
  - Passive to active instance: constant 25&nbsp;frames/s, constant 5000&nbsp;B/frame.

  ```bash
  netperfmeter $SERVER:9000 -udp const2:const200:const25:const5000
  ```

  Setting both frame rate and frame size to constant 0 means sending nothing in the corresponding direction.

  Note: UDP does not have flow and congestion control. A saturated UDP flow is therefore <em>not</em> possible!


* Run an active instance (i.e., client side), with bidirectional DCCP flow:

  - Active to passive instance: constant 10&nbsp;frames/s, constant 128&nbsp;B/frame;
  - Passive to active instance: constant 25&nbsp;frames/s, constant 1200&nbsp;B/frame.

  ```bash
  netperfmeter $SERVER:9000 -dccp const10:const128:const25:const1200
  ```
  Note: DCCP is only available when provided by the operating system kernel, and DCCP support needs to be compiled into NetPerfMeter.

* Run an active instance (i.e., client side), with 2&nbsp;bidirectional SCTP flows over a single SCTP association (i.e., 2&nbsp;streams):

  Stream 0:

  - Active to passive instance: constant 2&nbsp;frames/s, constant 200&nbsp;B/frame;
  - Passive to active instance: constant 25&nbsp;frames/s, constant 5000&nbsp;B/frame.

  Stream 1:

  - Active to passive instance: constant 10&nbsp;frames/s, constant 128&nbsp;B/frame;
  - Passive to active instance: constant 25&nbsp;frames/s, constant 1200&nbsp;B/frame.

  ```bash
  netperfmeter $SERVER:9000 -sctp const2:const200:const25:const5000 const10:const128:const25:const1200
  ```


* Run an active instance (i.e., client side), with a saturated bidirectional MPTCP flow:

  ```bash
  netperfmeter $SERVER:9000 -mptcp const0:const1400:const0:const1400
  ```

  Notes:

  - MPTCP is only available when provided by the operating system kernel!
  - NetPerfMeter &ge;2.0 is required! Older versions &lt;2.0 only support the experimental Linux MTCP with incompatible API!


### DCCP Communication

Only Linux provides DCCP support at the moment. While the DCCP protocol was removed from the mainline kernel in version&nbsp;6.16, there is a module port for current kernel versions (e.g., 7.3.0) available. This module can also be installed conveniently using Dynamic Kernel Module Support&nbsp;(DKMS). See the [Linux DCCP](https://github.com/dreibh/linux-dccp) repository for details.

### QUIC Communication

[QUIC](https://www.rfc-editor.org/rfc/rfc9000.html) uses built-in security based on [Transport Layer Security&nbsp;(TLS)](https://www.internetsociety.org/deploy360/tls/basics/). To use QUIC (for NPMP-DATA data flows and/or for the NPMP-CONTROL control channel via `-control-over-quic`), it is therefore necessary to properly set up TLS first. NetPerfMeter supports both **server-only TLS authentication** and **mutual TLS&nbsp;(mTLS) authentication** (where the passive side also requests and verifies a client certificate). Furthermore, NetPerfMeter has to be built with QUIC support. Currently, it supports [Linux Kernel QUIC](https://github.com/lxin/quic).

* Install [Linux Kernel QUIC](https://github.com/lxin/quic) and load the QUIC kernel module. Also see the helper script [install-linux-quic](https://github.com/dreibh/netperfmeter/blob/master/src/install-linux-quic).

* Build NetPerfMeter from sources (see [Build from Sources](#-build-from-sources)). Make sure that Linux Kernel QUIC is detected during the CMake configuration!

* Generate keys and corresponding [X.509](https://www.geeksforgeeks.org/computer-networks/public-key-infrastructure/) TLS certificates for the server (and optionally for the client when using mTLS). For details, see e.g., the various documentations and tutorials for [OpenSSL](https://www.openssl.org/), [GnuTLS](https://www.gnutls.org/), or [NSS](https://nss-crypto.org/). Also, the directory [`src/quic-setup`](src/quic-setup) provides some example scripts. The following commands use these scripts to generate a test certification authority *TestCA*, signing a server certificate for *server.domain.example* (with the local machine's IP addresses in SubjectAltName) and an optional client certificate for *client.domain.example*:

  ```bash
  cd src/quic-setup
  ./generate-test-certificates TestCA -K 4096 -k 4096 --server --san LOCAL server.domain.example
  # Optional, for mutual TLS (mTLS) client authentication:
  ./generate-test-certificates TestCA -K 4096 -k 4096 --client client.domain.example
  ```

  These commands generate the following files:

  * `TestCA/TestLevel1/certs/TestLevel1.crt`: The top-level CA certificate.
  * `TestCA/server.domain.example/server.domain.example.key`: The server private key.
  * `TestCA/server.domain.example/server.domain.example.crt`: The corresponding server certificate.
  * `TestCA/client.domain.example/client.domain.example.key`: The client private key (for mTLS).
  * `TestCA/client.domain.example/client.domain.example.crt`: The corresponding client certificate (for mTLS).

  The [X.509-Tools](https://www.nntb.no/~dreibh/system-tools/index.html#x.509-tools) from the [System-Tools](https://www.nntb.no/~dreibh/system-tools/) package provide further helpful utilities to handle X.509 certificates. Particularly, [Check-Certificate](https://www.nntb.no/~dreibh/system-tools/#check-certificate) verifies a certificate and its chain from a trusted CA certificate. With X.509-Tools installed, the server certificate can be verified using the CA certificate:

  ```bash
  check-certificate \
     TestCA/TestLevel1/certs/TestLevel1.crt \
     TestCA/server.domain.example/server.domain.example.crt
  ```

* Run a passive instance (i.e., server side), using base port 9000 (listening for QUIC data on port 8999 and QUIC control on port 9001 unless `-no-control-over-quic` is specified):

  - **Server-only TLS authentication** (specifying `-tls-key` and `-tls-cert` only):

    ```bash
    netperfmeter 9000 \
       -tls-key  $DIRECTORY/TestCA/server.domain.example/server.domain.example.key \
       -tls-cert $DIRECTORY/TestCA/server.domain.example/server.domain.example.crt
    ```

  - **Mutual TLS&nbsp;(mTLS) authentication** (additionally specifying `-tls-ca` to request and verify a client certificate against the given CA truststore):

    ```bash
    netperfmeter 9000 \
       -tls-key  $DIRECTORY/TestCA/server.domain.example/server.domain.example.key \
       -tls-cert $DIRECTORY/TestCA/server.domain.example/server.domain.example.crt \
       -tls-ca   $DIRECTORY/TestCA/TestLevel1/certs/TestLevel1.crt
    ```

  with `DIRECTORY` the path where `TestCA` is located.

* Run an active instance (i.e., client side), with bidirectional QUIC flow, and specifying the TLS hostname of the server for certificate validation (if `-tls-ca` is omitted, the system CA truststore is used):

  - Active to passive instance: constant 10&nbsp;frames/s, constant 128&nbsp;B/frame;
  - Passive to active instance: constant 25&nbsp;frames/s, constant 1200&nbsp;B/frame.

  - **Server-only TLS authentication** (specifying `-tls-hostname` and `-tls-ca`):

    ```bash
    netperfmeter $SERVER:9000 \
       -tls-hostname server.domain.example \
       -tls-ca $DIRECTORY/TestCA/TestLevel1/certs/TestLevel1.crt \
       -quic const10:const128:const25:const1200
    ```

  - **Mutual TLS&nbsp;(mTLS) authentication** (additionally specifying `-tls-key` and `-tls-cert` together):

    ```bash
    netperfmeter $SERVER:9000 \
       -tls-hostname server.domain.example \
       -tls-ca   $DIRECTORY/TestCA/TestLevel1/certs/TestLevel1.crt \
       -tls-key  $DIRECTORY/TestCA/client.domain.example/client.domain.example.key \
       -tls-cert $DIRECTORY/TestCA/client.domain.example/client.domain.example.crt \
       -quic const10:const128:const25:const1200
    ```

  - **Using QUIC for the NPMP-CONTROL control channel as well** (adding `-control-over-quic`, or short `-z`):

    ```bash
    netperfmeter $SERVER:9000 \
       -control-over-quic \
       -tls-hostname server.domain.example \
       -tls-ca   $DIRECTORY/TestCA/TestLevel1/certs/TestLevel1.crt \
       -tls-key  $DIRECTORY/TestCA/client.domain.example/client.domain.example.key \
       -tls-cert $DIRECTORY/TestCA/client.domain.example/client.domain.example.crt \
       -quic const10:const128:const25:const1200
    ```

  with:

  * `DIRECTORY` the path where `TestCA` is located;
  * `SERVER` the IP address of the passive instance.

  Make sure that the server name matches the information in the server certificate provided by the passive instance. TLS is verifying it, and the TLS handshake will fail (as intended) if it does not match!

  Note: In case of problems with TLS session establishment, `GNUTLS_DEBUG_LEVEL=<LEVEL>` can be set to let GnuTLS provide debugging information, e.g.:

    ```bash
    GNUTLS_DEBUG_LEVEL=5 netperfmeter ...
    ```

* See [Wireshark](#-wireshark-dissector-for-netperfmeter-packets) for details on how to examine the NetPerfMeter QUIC traffic with Wireshark!


### Variable Bitrate Flows

NetPerfMeter supports randomised frame rate and frame size, to create variable bitrate&nbsp;(VBR) flows. The following distributions are currently available:

* <tt>const<em>&lt;value&gt;</em></tt>: Constant, i.e., always the same setting <em>&lt;value&gt;</em>. Example: a frame size const1000 means that all frames have a size of 1000&nbsp;bytes.
* <tt>uniform<em>&lt;a&gt;</em>,<em>&lt;b&gt;</em></tt>: Uniform distribution from the interval [a,b). Example: uniform900,1100.
* <tt>exp<em>&lt;mean&gt;</em></tt>: Exponential distribution with mean <em>&lt;mean&gt;</em>. Example: exp1000.
* <tt>pareto<em>&lt;location&gt;</em>,<em>&lt;shape&gt;</em></tt>: Pareto distribution with location <em>&lt;location&gt;</em> and shape <em>&lt;shape&gt;</em>. Example: pareto0.166667,1.5.
* <tt>normal<em>&lt;mean&gt;</em>,<em>&lt;stddev&gt;</em></tt>: Normal distribution with mean <em>&lt;mean&gt;</em> and standard deviation <em>&lt;stddev&gt;</em>. Example: normal1000,500.
Note that normal distribution may result in negative values, which may be ignored (frame size) or interpreted as saturated traffic (frame rate). Use truncnormal to prevent negative values.
* <tt>truncnormal<em>&lt;mean&gt;</em>,<em>&lt;stddev&gt;</em></tt>: Truncated normal distribution with mean <em>&lt;mean&gt;</em> and standard deviation <em>&lt;stddev&gt;</em>, i.e., normal distribution without negative values. Example: truncnormal1000,500.

A configured distribution is used to determine:

* The time for generating the next frame (when used for frame rate),
* The size of the next frame (when used for frame size),
* The next flow on/off time (when used for on/off flow configuration).

Some examples:

* A unidirectional TCP flow with constant 2&nbsp;frames/s and uniformly distributed frame sizes between 100&nbsp;bytes and 20000&nbsp;bytes:

  ```bash
  netperfmeter $SERVER:9000 -tcp const2:uniform100,20000
  ```

* A bidirectional SCTP flow with constant 2&nbsp;frames/s and uniformly distributed frame sizes between 100&nbsp;bytes and 1000&nbsp;bytes outgoing, and a uniform frame rate from [0.2, 10.5) frames/s and frame sizes with an average of 1000&nbsp;bytes using exponential distribution incoming:

  ```bash
  netperfmeter $SERVER:9000 -sctp const2:uniform100,1000:uniform0.2,10.5:exp1000
  ```

* An incoming UDP flow, with constant 25&nbsp;frames/s of constant 1000&nbsp;bytes, on-time and off-time pareto-distributed with location&nbsp;0.166667 and shape&nbsp;1.5, repeating in a loop:

  ```bash
  netperfmeter $SERVER:9000 -udp const0:const0:const25:const1000:onoff=+pareto0.166667,1.5,+pareto0.166667,1.5,repeat
  ```


### Multiple Flows and Measurement Results Recording

* Create 10 flows with the same parameters:

  ```bash
  netperfmeter $SERVER:9000 \
     -runtime=60 \
     -count=10 \
     -tcp  const10:const4096:const10:const4096
  ```

* Run an active instance (i.e., client side), with 7&nbsp;flows, stopping the measurement after 60&nbsp;s:

  - TCP flow, constant 10&nbsp;frames/s, constant 4096&nbsp;B/frame, in both directions;
  - UDP flow, constant 10&nbsp;frames/s, constant 1024&nbsp;B/frame, in both directions;
  - SCTP flows with 5&nbsp;streams, and for each stream constant 1, 2, 3, 4, or 5&nbsp;frames/s, constant 512&nbsp;B/frame, in both directions, but with reversed frame rate order in backwards direction, all over a single SCTP association.

  ```bash
  netperfmeter $SERVER:9000 \
     -runtime=60 \
     -tcp  const10:const4096:const10:const4096 \
     -udp  const10:const1024:const10:const1024 \
     -sctp \
        const1:const512:const5:const512 \
        const2:const512:const4:const512 \
        const3:const512:const3:const512 \
        const4:const512:const2:const512 \
        const5:const512:const1:const512
  ```

* Run an active instance (i.e., client side), with 9&nbsp;flows, stopping the measurement after 60&nbsp;s:

  - TCP flow, constant 10&nbsp;frames/s, constant 4096&nbsp;B/frame, in both directions;
  - MPTCP flow, constant 10&nbsp;frames/s, constant 4096&nbsp;B/frame, in both directions;
  - UDP flow, constant 10&nbsp;frames/s, constant 1024&nbsp;B/frame, in both directions;
  - DCCP flow, constant 10&nbsp;frames/s, constant 1024&nbsp;B/frame, in both directions;
  - SCTP flows with 5&nbsp;streams, and for each stream constant 1, 2, 3, 4, or 5&nbsp;frames/s, constant 512&nbsp;B/frame, in both directions, but with reversed frame rate order in backwards direction, all over a single SCTP association.

  The example above, but recording measurement data and flow information into files, including descriptions for active/passive instance and the flows:

  - Configuration file: `multi.config`;
  - Vector files: <tt>multi-&lt;active|passive&gt;-&lt;<em>FLOW</em>&gt;-&lt;<em>STREAM</em>&gt;.vec</tt>;
  - Scalar files: <tt>multi-&lt;active|passive&gt;.sca</tt>.

  ```bash
  netperfmeter $SERVER:9000 \
    -runtime=60 \
    -config=multi.config \
    -vector=multi.vec \
    -scalar=multi.sca \
    -activenodename "Active Instance" \
    -passivenodename "Passive Instance" \
    -tcp   const10:const4096:const10:const4096:description="TCP" \
    -mptcp const10:const4096:const10:const4096:description="MPTCP" \
    -udp   const10:const1024:const10:const1024:description="UDP" \
    -dccp  const10:const1024:const10:const1024:description="DCCP" \
    -sctp \
        const1:const512:const5:const512:description="SCTP Stream 0" \
        const2:const512:const4:const512:description="SCTP Stream 1" \
        const3:const512:const3:const512:description="SCTP Stream 2" \
        const4:const512:const2:const512:description="SCTP Stream 3" \
        const5:const512:const1:const512:description="SCTP Stream 4"
  ```

  Notes:
  - DCCP and MPTCP are only available when provided by the operating system kernel!
  - NetPerfMeter &ge;2.0 is required! Older versions &lt;2.0 only support the experimental Linux MTCP with incompatible API!


* An example output of the multi-flow example above, measured in a multi-homed testbed setup, provides the following output:

  - The configuration file [`multi.config`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi.config). It contains the flows and their parameters. It can be used to further process the scalar and vector output. Particularly, it is also used by [`plot-netperfmeter-results`](https://github.com/dreibh/netperfmeter/blob/master/src/plot-netperfmeter-results) to plot an overview of the recorded vectors.

  - Scalar files (i.e., summaries of the single measurement run) from active side ([`multi-active.sca`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active.sca)) and passive side ([`multi-passive.sca`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive.sca)). The scalar file format is the same as used by [OMNeT++](https://omnetpp.org/).

  - Vector files (i.e., time series) for each flow, from active and passive side:

    + Flow 0 (TCP flow):
      [`multi-active-00000000-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000000-0000.vec),
      [`multi-passive-00000000-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000000-0000.vec).

    + Flow 1 (MPTCP flow):
      [`multi-active-00000001-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000001-0000.vec),
      [`multi-passive-00000001-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000001-0000.vec).

    + Flow 2 (UDP flow):
      [`multi-active-00000002-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000002-0000.vec),
      [`multi-passive-00000002-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000002-0000.vec).

    + Flow 3 (DCCP flow):
      [`multi-active-00000003-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000003-0000.vec),
      [`multi-passive-00000003-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000003-0000.vec).

    + Flow 4 (SCTP flow for SCTP stream 0):
      [`multi-active-00000004-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000004-0000.vec),
      [`multi-passive-00000004-0000.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000004-0000.vec).

    + Flow 5 (SCTP flow for SCTP stream 1):
      [`multi-active-00000005-0001.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000005-0001.vec),
      [`multi-passive-00000005-0001.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000005-0001.vec).

    + Flow 6 (SCTP flow for SCTP stream 2):
      [`multi-active-00000006-0002.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000006-0002.vec),
      [`multi-passive-00000006-0002.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000006-0002.vec).

    + Flow 7 (SCTP flow for SCTP stream 3):
      [`multi-active-00000007-0003.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000007-0003.vec),
      [`multi-passive-00000007-0003.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000007-0003.vec).

    + Flow 8 (SCTP flow for SCTP stream 4):
      [`multi-active-00000008-0004.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-active-00000008-0004.vec),
      [`multi-passive-00000008-0004.vec`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi-passive-00000008-0004.vec).

  The vector file format is a table, which can be read with CSV import of tools like [GNU&nbsp;R](https://www.r-project.org/), [LibreOffice](https://www.libreoffice.org/), etc.


## Miscellaneous

* Take a look into the manual page of NetPerfMeter for further information and options:

  ```bash
  man netperfmeter
  ```

* Obtain the NetPerfMeter version:

  ```bash
  netperfmeter -version
  ```
  Note: NetPerfMeter &ge;2.0 is required!


# 🦈 Wireshark Dissector for NetPerfMeter Packets

<p align="center">
 <a href="src/figures/NetPerfMeter-Wireshark-Screenshot.webp"><img alt="Screenshot of NetPerfMeter run" src="src/figures/NetPerfMeter-Wireshark-Screenshot.webp" style="width: 768pt;" /></a><br />
 A Wireshark Run with NetPerfMeter Traffic from [`multi.pcap.gz`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi.pcap.gz)
</p>

* Run T-Shark (the command-line version of the [Wireshark](https://www.wireshark.org/) network protocol analyser) to record a PCAP trace:

  ```bash
  sudo tshark -i any -n -w output.pcap \
     -f '(sctp and portrange 9000-9001) or (tcp and portrange 8999-9001) or (udp and portrange 8999-9001) or (ip proto 33)'
  ```

  Notes:

  - Filter parameters for protocols and ports can ensure to record only the relevant NetPerfMeter traffic.
  - In case of using port&nbsp;9000 for NetPerfMeter, record:

    + SCTP, port 9000 and 9001 (data and control traffic over SCTP);
    + TCP, port 8999, 9000 and 9001 (data and control traffic over TCP and MPTCP);
    + UDP, port 8999, 9000 and 9001 (data and control traffic over QUIC, and data traffic over UDP);
    + DCCP, port 9000 (`ip proto 33`; PCAP filtering does not support DCCP).

* Run [Wireshark](https://www.wireshark.org/) network protocol analyser to display the packet flow of the [multi-flows example](#multiple-flows-and-measurement-results-recording) above in PCAP file [`multi.pcap.gz`](https://github.com/dreibh/netperfmeter/blob/master/src/results-examples/multi.pcap.gz):

  ```bash
  wireshark multi.pcap.gz
  ```

  Notes:

  - Wireshark provides out-of-the-box support for NetPerfMeter, i.e., a dissector is included in all recent Wireshark packages.

  - To decode NetPerfMeter packets, particularly over TCP and UDP, it may be necessary to configure ["Decode As" rules](https://www.wireshark.org/docs/wsug_html_chunked/ChCustProtocolDissectionSection.html#ChAdvDecodeAs). While SCTP (by [Payload Protocol Identifiers](https://www.iana.org/assignments/sctp-parameters/sctp-parameters.xhtml) 36 and&nbsp;37), DCCP (by [Service Code](https://www.iana.org/assignments/service-codes/service-codes.xhtml) "npmp") and QUIC (by [ALPNs](https://www.iana.org/assignments/tls-extensiontype-values/tls-extensiontype-values.xhtml#alpn-protocol-ids) "netperfmeter/control" and "netperfmeter/data") allow for unambiguous identification of the NetPerfMeter payload, Wireshark has to rely on heuristics for TCP and UDP. They may fail to recognise the NetPerfMeter payload. The "Decode As" rules configuration in the "Analyze" menu allows users to set explicit rules for TCP ports (e.g., 8999, 9000, and 9001) and UDP port numbers (e.g., 8999 and 9000) for decoding matching packets as NetPerfMeter payload.

  - To simplify SCTP packet filtering, it is recommended to activate "Enable association indexing" in the SCTP protocol settings (Preferences → Protocols/SCTP → Enable association indexing).

  - [Coloring rules](https://www.wireshark.org/docs/wsug_html_chunked/ChCustColorizationSection.html#ChCustColoringRulesDialog), [filters](https://www.wireshark.org/docs/wsug_html_chunked/ChWorkDefineFilterSection.html) and ["Decode As" rules](https://www.wireshark.org/docs/wsug_html_chunked/ChCustProtocolDissectionSection.html#ChAdvDecodeAs) can be found in the directory [`netperfmeter/src/wireshark`](https://github.com/dreibh/netperfmeter/tree/master/src/wireshark). Simply copy [`colorfilters`](https://github.com/dreibh/netperfmeter/blob/master/src/wireshark/colorfilters), [`dfilters`](https://github.com/dreibh/netperfmeter/blob/master/src/wireshark/dfilters), [`decode_as_entries`](https://github.com/dreibh/netperfmeter/blob/master/src/wireshark/decode_as_entries), and optionally [`preferences`](https://github.com/dreibh/netperfmeter/blob/master/src/wireshark/preferences) to `$HOME/.config/wireshark` (or `$HOME/.wireshark` for older Wireshark versions).


* To decode TLS-encrypted QUIC traffic (or other TLS-encrypted traffic), it is necessary to let QUIC/TLS log the session keys.

  1. Prepare a directory and file for key export:

     ```bash
     mkdir -m700 -p "$HOME/keylog"
     touch "$HOME/keylog/sslkeylog.log"
     chmod 600 "$HOME/keylog/sslkeylog.log"
     ```

  2. Configure Wireshark:

     - Preferences → Protocols/TLS → (Pre)-Master Secret log filename: `$HOME/keylog/sslkeylog.log` (use the expanded absolute path).
     - Preferences → Protocols/QUIC → QUIC UDP port(s): `8999-9001` (or your used ports).

  3. When running NetPerfMeter, set the environment variable `SSLKEYLOGFILE` to your session key logfile:

     ```bash
     SSLKEYLOGFILE="$HOME/keylog/sslkeylog.log" netperfmeter ...
     ```

  4. When recording a NetPerfMeter QUIC communication, make sure to also include the QUIC connection handshake!


# 📚 Running Larger-Scale Measurements using the CreateSummary and CombineSummaries Tools

The goal of many NetPerfMeter measurements is likely to perform larger-scale measurements, with multiple NetPerfMeter runs for every combination of NetPerfMeter as well as non-NetPerfMeter parameters.

## Creating a Run Script

Example "experiment1":

* Destinations: 10.10.10.10, 172.20.30.40, fd91:b3aa:b9c:beef::10, fdd8:c818:a429:cafe::40
* Flows: const0:const1024:const0:const1024 (saturated, bidirectional)
* Protocols: TCP, SCTP
* Option 1: value1, value2, value3
* Option 2: test1, test2, test3
* ...

The corresponding measurement can be implemented as a script (in arbitrary language, e.g., as a simple shell script), basically implementing something like this:

```bash
#!/bin/sh -eu

NAME="experiment1"
RUNTIME=60
CONTROL="--control-over-tcp"   # E.g.: --control-over-tcp --local=... --controllocal=...
DESTINATIONS="10.10.10.10 172.20.30.40 fd91:b3aa:b9c:beef::10 fdd8:c818:a429:cafe::40"
FLOWS="const0:const1024:const0:const1024"
PROTOCOLS="tcp sctp"
OPTION1="value1"
OPTION2="test1"

# ------ Prepare results directory --------------------------------------------------------
mkdir -p "$NAME"
cd "$NAME"

for destination in $DESTINATIONS ; do
   for flow in $FLOWS ; do
      for protocol in $PROTOCOLS ; do
         for option1 in $OPTION1 ; do
            for option2 in $OPTION2 ; do

               # ------ Prepare a unique directory for the results ------------------------
               now="$(date -u -Iseconds)"   # <- Unique name by using date
               run="$now:$destination-$flow-$protocol-$option1-$option2"
               directory="run-$(echo "$run" | sha1sum | cut -d' ' -f1)"
               mkdir -p "$directory"
               timestamp="$(getabstime)"   # Current time as Unix timestamp in microseconds

               # Do something, to configure non-NetPerfMeter options
               # something-to-configure-option1 "$option1"
               # something-to-configure-option2 "$option2"
               # ...

               # ------ Run NetPerfMeter --------------------------------------------------
               (
                  cd "$directory"
                  # *******************************************************************
                  # NOTE: Add option `--vector "run.vec.bz2"` only when necessary!
                  # Vectors may use a lot of storage capacity for high-bandwidth flows!
                  # *******************************************************************
                  netperfmeter "[$destination]:9000" \
                     --config "run.config"  \
                     --scalar "run.sca.bz2" \
                     --vector "run.vec.bz2" \
                     --runtime "$RUNTIME"   \
                     ${CONTROL}             \
                     "--$protocol" "$flow"
               )

            done
         done
      done
   done
done
```

Notes:

* The current date (from `date -u -Iseconds`) is used to create a unique identifier for each run.
* The parameter combination (in `run`) may contain special characters, e.g., spaces and slashes. To create a usable and reasonably short directory name, it is [SHA-1](https://www.rfc-editor.org/info/rfc3174/)-hashed, to assemble a directoryName in `directory`.
* ⚠️Important: The example NetPerfMeter run includes `--vector "run.vec.bz2"` to write vector files. However, in larger-scale or high-bandwidth measurements, vectors are often unnecessary, and their output can be very large. Therefore, omit `--vector ...` unless time-series vector data is actually needed!

The result of the script execution is a directory `experiment1`, with one subdirectory <tt>run-<em>&lt;HASH&gt;</em></tt> for each NetPerfMeter run. Each of these subdirectories will contain the scalar files `run-active.sca.bz2` (active-side results) and `run-passive.sca.bz2` (passive-side results), with all written scalars.

## Applying CreateSummary

Clearly, the goal is to create a summary for each scalar, i.e., a table with columns for each parameter setting and the resulting scalar value, i.e., for the scalar *passive.flow-ReceivedBitRate*:

<table summary="Summary Example">
 <tr>
  <th>Timestamp</th>
  <th>Destination</th>
  <th>Protocol</th>
  <th>Flow</th>
  <th>Option1</th>
  <th>Option2</th>
  <th>Directory</th>
  <th>passive.flow-ReceivedBitRate</th>
 </tr>
 <tr> <td>1765557402276097</td> <td>10.10.10.10</td> <td>tcp</td> <td>...</td> <td>value1</td> <td>test1</td> <td>run-<em>&lt;HASH1&gt;</em></td> <td>12345678</td> </tr>
 <tr> <td>1765557493682363</td> <td>10.10.10.10</td> <td>tcp</td> <td>...</td> <td>value1</td> <td>test2</td> <td>run-<em>&lt;HASH2&gt;</em></td> <td>11111111</td> </tr>
 <tr> <td>1765557567874323</td> <td>...</td> <td>...</td> <td>...</td> <td>...</td> <td>...</td> <td>run-<em>&lt;HASH...&gt;</em></td> <td>...</td> </tr>
 <tr> <td>1765557789993130</td> <td>fdd8:c818:a429:cafe::40</td> <td>sctp</td> <td>...</td> <td>value3</td> <td>test3</td> <td>run-<em>&lt;HASH_LAST&gt;</em></td> <td>11223344</td> </tr>
</table>

The summarisation task can be realised by the tool CreateSummary. It generates the output tables (BZip2-compressed CSV format, using TAB as delimiter) from all the scalar files of the measurement. For this summarisation, it needs information about:

* Variables used;
* Each combination of variable settings and their corresponding scalar files;
* For debugging convenience, the directory name of each run.


In the example above, this information needs to be added by preparing an input file `results.summary`, and then processing this input by CreateSummary:

```bash
...

# ------ Prepare results directory --------------------------------------------------------
mkdir -p "$NAME"
cd "$NAME"
if [ ! -e results.summary ] ; then
   echo "--varnames=Timestamp Destination Protocol Flow Option1 Option2 Directory" >results.summary
fi

for destination in $DESTINATIONS ; do
   ...
            ...

               # ------ Run NetPerfMeter --------------------------------------------------
               ...

               # ------ Append run to results.summary -------------------------------------
               (
                  echo "--values=$timestamp $destination $protocol $flow $option1 $option2 $directory"
                  echo "--input=$directory/run-active.sca.bz2"
                  echo "--values=$timestamp $destination $protocol $flow $option1 $option2 $directory"
                  echo "--input=$directory/run-passive.sca.bz2"
               ) >>results.summary

            ...
   ...
done

# ------ Run CreateSummary ----------------------------------------------------------------
createsummary --batch <results.summary
```

The full script is available in: [`run-experiment1`](src/examples/run-experiment1).

Notes:

* Rerunning the measurement script appends new results. That is, the whole measurement may be repeated multiple times to create more accurate data, e.g., to calculate averages.
* Of course, in case of change of the parameters (like adding/removing a parameter), the measurement needs to be started from scratch!

The result of the script execution is a BZip2-compressed CSV table for each scalar, e.g., `active.flow-ReceivedBitRate.data.bz2` and `passive.flow-ReceivedBitRate.data.bz2` containing the received bit rates of active and passive side. These files can be loaded into arbitrary tools handling CSV files. If necessary TAB needs to be specified as delimiter. For example, in [GNU&nbsp;R](https://www.r-project.org/):

```r
library("data.table")

results <- fread("experiment1/active.flow-ReceivedBitRate.data.bz2")

print(summary(results))                                    # Show data summary
print(colnames(results))                                   # Show table columns
print(results$"active.flow-ReceivedBitRate" / 1000000.0)   # Received bit rate in Mbit/s
```

## Applying CombineSummaries

In some cases, it may be necessary to combine summary tables written by CreateSummary. For example, measurements have been conducted from hosts *host1.example* and *host2.example*, now having collected data from both hosts. For analysis, the results in separate files (i.e., tables) for each host can be combined into a single file, with a new table column "Host" containing the measurement host:

```bash
(
  echo '--values="host1.example"'
  echo '--input=host1/experiment1/active.flow-ReceivedBitRate.data.bz2'
  echo '--values="host2.example"'
  echo '--input=host2/experiment1/active.flow-ReceivedBitRate.data.bz2'
) | combinesummaries combined-active.flow-ReceivedBitRate.data.bz2 "Host"
```

Then, after loading the resulting combined file `combined-active.flow-ReceivedBitRate.data.bz2` into an analysis tool like [GNU&nbsp;R](https://www.r-project.org/), the information about the host is in the added table column "Host".

## Processing Scalar Data

An example for processing the generated scalar data is provided by the script [`plot-experiment`](https://github.com/dreibh/netperfmeter/blob/master/src/examples/plot-experiment):

```bash
./plot-experiment experiment1/active.flow-ReceivedBitRate.data.bz2
./plot-experiment combined-active.flow-ReceivedBitRate.data.bz2
...
```

Note that this script is only a very basic example.

## Plotting a Vector Overview

[`plot-netperfmeter-results`](https://github.com/dreibh/netperfmeter/blob/master/src/plot-netperfmeter-results) (internally calling [`plot-netperfmeter-results.R`](https://github.com/dreibh/netperfmeter/blob/master/src/plot-netperfmeter-results.R) for plotting) can be used to get an overview of the vector outputs for a certain run.

1. Identify the run of interest.

2. In the corresponding <tt>run-<em>&lt;HASH&gt;</em></tt> directory:

   ```bash
   plot-netperfmeter-results run.config
   ```

   The resulting PDF plot file will be `run.pdf`.

## Additional Post-Processing and Helper Tools

In addition to `createsummary`, `combinesummaries`, and `plot-netperfmeter-results`, NetPerfMeter includes the following companion utilities (see their `man` pages for full option details):

* `extractvectors`: Extracts selected time-series vectors from OMNeT++/NetPerfMeter vector files into CSV/TSV tables (`man extractvectors`).
* `runtimeestimator`: Estimates remaining batch-job runtime based on total and completed runs (`man runtimeestimator`).
* `getabstime`: Prints the current Unix timestamp (e.g., in microseconds for measurement scripts; `man getabstime`).
* `getrelativepath`: Computes a relative filesystem path between two paths (`man getrelativepath`).
* `pdfembedfonts`: Embeds all referenced fonts into a PDF file and optionally linearises it (`man pdfembedfonts`).
* `setpdfmetadata`: Updates PDF document metadata and hierarchical outline bookmarks (`man setpdfmetadata`).


# 📦 Binary Package Installation

Please use the issue tracker at [https://github.com/dreibh/netperfmeter/issues](https://github.com/dreibh/netperfmeter/issues) to report bugs and issues!

## Ubuntu Linux

For ready-to-install [Ubuntu Linux](https://ubuntu.com/) packages of NetPerfMeter, see the [Launchpad PPA for Thomas Dreibholz](https://launchpad.net/~dreibh/+archive/ubuntu/ppa/+packages?field.name_filter=netperfmeter&field.status_filter=published&field.series_filter=)!

Add the PPA repository:

```bash
sudo apt-add-repository -sy ppa:dreibh/ppa
sudo apt-get update
```

For the basic NetPerfMeter (without the dependency-heavy plotting scripts and examples):

```bash
sudo apt-get install netperfmeter
```

For the complete NetPerfMeter (including plotting scripts and examples):

```bash
sudo apt-get install netperfmeter-all
```

## Debian Linux

For ready-to-install [Debian Linux](https://www.debian.org/) packages of NetPerfMeter, see the [Open Build Service PPA for Thomas Dreibholz](https://build.opensuse.org/project/show/home:dreibh)!

Add the PPA repository:

```bash
. /etc/os-release
DISTRIBUTION="Debian_${VERSION_ID:-$([ "${VERSION_CODENAME:-}" = sid ] && echo Unstable || echo Testing)}"
URL="https://download.opensuse.org/repositories/home:/dreibh/${DISTRIBUTION}"
KEY="/etc/apt/keyrings/dreibh-obs.gpg"

curl -fsSL "${URL}/Release.key" | sudo gpg --batch --yes --dearmor -o "${KEY}"
printf "deb [signed-by=%s] %s/ /\ndeb-src [signed-by=%s] %s/ /\n" "${KEY}" "${URL}" "${KEY}" "${URL}" | \
   sudo tee /etc/apt/sources.list.d/obs-dreibh.list
sudo apt update
```

For the basic NetPerfMeter (without the dependency-heavy plotting scripts and examples):

```bash
sudo apt-get install netperfmeter
```

For the complete NetPerfMeter (including plotting scripts and examples):

```bash
sudo apt-get install netperfmeter-all
```

## Fedora Linux

For ready-to-install [Fedora Linux](https://fedoraproject.org/) packages of NetPerfMeter, see the [COPR PPA for Thomas Dreibholz](https://copr.fedorainfracloud.org/coprs/dreibh/ppa/package/netperfmeter/)!

Add the PPA repository:

```bash
sudo dnf copr enable -y dreibh/ppa
```

For the basic NetPerfMeter (without the dependency-heavy plotting scripts and examples):

```bash
sudo dnf install netperfmeter
```

For the complete NetPerfMeter (including plotting scripts and examples):

```bash
sudo dnf install netperfmeter-all
```

## OpenSUSE Linux

For ready-to-install [OpenSUSE Linux](https://www.opensuse.org/) packages of NetPerfMeter, see the [Open Build Service PPA for Thomas Dreibholz](https://build.opensuse.org/project/show/home:dreibh)!

Add the PPA repository:

```bash
. /etc/os-release
[[ $VERSION_ID =~ ^[0-9]+\.[0-9]+$ ]] && DISTRIBUTION="${VERSION_ID}" || DISTRIBUTION="${NAME// /_}"
URL="https://download.opensuse.org/repositories/home:/dreibh/${DISTRIBUTION}"
sudo rpm --import "${URL}/repodata/repomd.xml.key"
sudo zypper addrepo -f "${URL}/" dreibh-obs
```

For the basic NetPerfMeter (without the dependency-heavy plotting scripts and examples):

```bash
sudo zypper install netperfmeter
```

For the complete NetPerfMeter (including plotting scripts and examples):

```bash
sudo zypper install netperfmeter-all
```

## Alpine Linux

For ready-to-install [Alpine Linux](https://alpinelinux.org/) packages of NetPerfMeter, see the [Open Build Service PPA for Thomas Dreibholz](https://build.opensuse.org/project/show/home:dreibh)!

Add the PPA repository:

```bash
DISTRIBUTION="Alpine_Latest_community"
URL="https://download.opensuse.org/repositories/home:/dreibh"
sudo wget -O \
   /etc/apk/keys/home:dreibh@build.opensuse.org-527a4e72.rsa.pub \
   "${URL}/${DISTRIBUTION}/x86_64/home:dreibh%40build.opensuse.org-527a4e72.rsa.pub"
if ! grep -q "^${URL}/${DISTRIBUTION}" /etc/apk/repositories ; then
   echo "${URL}/${DISTRIBUTION}" | sudo tee -a /etc/apk/repositories
fi
```

For the basic NetPerfMeter (without the dependency-heavy plotting scripts and examples):

```bash
sudo apk add netperfmeter
```

For the complete NetPerfMeter (including plotting scripts and examples):

```bash
sudo apk add netperfmeter-all
```

## FreeBSD

For ready-to-install [FreeBSD](https://www.freebsd.org/) packages of NetPerfMeter, it is included in the ports collection; see [FreeBSD ports tree index of benchmarks/netperfmeter/](https://cgit.freebsd.org/ports/tree/benchmarks/netperfmeter/)!

```bash
sudo pkg install netperfmeter
```

Alternatively, to compile it from the ports sources:

```bash
cd /usr/ports/benchmarks/netperfmeter
make
sudo make install
```

## NetBSD

NetPerfMeter supports [NetBSD](https://netbsd.org/). A [pkgsrc](https://www.pkgsrc.org/) package definition is provided in [`packaging/netbsd`](packaging/netbsd), or you can build directly from sources!

## OpenBSD

NetPerfMeter supports [OpenBSD](https://www.openbsd.org/). However, there is no OpenBSD packaging yet. Just build from sources!

## Solaris (OpenIndiana)

NetPerfMeter supports [Solaris (OpenIndiana)](https://www.openindiana.org/). However, there is no Solaris packaging yet. Just build from sources!

## GNU Hurd

NetPerfMeter supports [GNU Hurd](https://www.gnu.org/software/hurd/) ([Debian GNU/Hurd](https://www.debian.org/ports/hurd/)). However, there is no Debian GNU/Hurd PPA on Open Build Service available yet. Just build from sources!

## Homebrew (Apple, Linux)

For the [Homebrew](https://brew.sh/) formula of NetPerfMeter, see [Thomas Dreibholz's Homebrew Tap](https://github.com/dreibh/homebrew-tap)!

Add tap:

```bash
brew tap dreibh/tap
brew trust dreibh/tap
```

For the complete NetPerfMeter (including plotting scripts and examples):

```bash
brew install dreibh/tap/netperfmeter
```


# 💾 Build from Sources

NetPerfMeter is released under the [GNU General Public License&nbsp;(GPL)](https://www.gnu.org/licenses/gpl-3.0.en.html#license-text).

Please use the issue tracker at [https://github.com/dreibh/netperfmeter/issues](https://github.com/dreibh/netperfmeter/issues) to report bugs and issues!

## Development Version

The Git repository of the NetPerfMeter sources can be found at [https://github.com/dreibh/netperfmeter](https://github.com/dreibh/netperfmeter):

```bash
git clone https://github.com/dreibh/netperfmeter
cd netperfmeter
sudo ci/get-dependencies --install
cmake .
make
```

Optionally, to run the automated test suite:

```bash
ctest --output-on-failure
```

Optionally, for installation to the standard paths (usually under `/usr/local`):

```bash
sudo make install
```

CMake build options allow enabling or disabling individual components and features (all `ON` by default unless noted):
`-DWITH_I18N=ON|OFF`, `-DWITH_ICONS=ON|OFF`, `-DWITH_LIBFILEIO=ON|OFF`, `-DWITH_NETPERFMETER=ON|OFF`, `-DWITH_CREATESUMMARY=ON|OFF`, `-DWITH_COMBINESUMMARIES=ON|OFF`, `-DWITH_EXTRACTVECTORS=ON|OFF`, `-DWITH_RUNTIMEESTIMATOR=ON|OFF`, `-DWITH_GETABSTIME=ON|OFF`, `-DWITH_GETRELATIVEPATH=ON|OFF`, `-DWITH_PLOT_PROGRAMS=ON|OFF`, `-DWITH_PDFEMBEDFONTS=ON|OFF`, `-DWITH_SETPDFMETADATA=ON|OFF`, `-DWITH_EXAMPLE_SCRIPTS=ON|OFF`, `-DWITH_EXAMPLE_RESULTS=ON|OFF`, `-DWITH_KERNEL_SCTP=ON|OFF`, `-DWITH_SHARED_LIBRARIES=ON|OFF`, `-DWITH_STATIC_LIBRARIES=ON|OFF`, `-DSTATIC_BUILD=OFF|ON`, and `-DBUILD_TESTING=ON|OFF`.

Note: The script [`ci/get-dependencies`](https://github.com/dreibh/netperfmeter/blob/master/ci/get-dependencies) automatically installs the build dependencies under Debian/Ubuntu Linux, Fedora Linux, OpenSUSE Linux, Alpine Linux, FreeBSD, and Debian GNU/Hurd. For manual handling of the build dependencies, take a look at the packaging configuration files:

* [`debian/control`](https://github.com/dreibh/netperfmeter/blob/master/debian/control) (Debian/Ubuntu Linux, Debian GNU/Hurd),
* [`packaging/netperfmeter.spec`](https://github.com/dreibh/netperfmeter/blob/master/packaging/netperfmeter.spec) (Fedora Linux, OpenSUSE Linux),
* [`packaging/APKBUILD`](https://github.com/dreibh/netperfmeter/blob/master/packaging/APKBUILD) (Alpine Linux),
* [`packaging/freebsd/Makefile`](https://github.com/dreibh/netperfmeter/blob/master/packaging/freebsd/Makefile) (FreeBSD),
* [`packaging/netbsd/Makefile`](https://github.com/dreibh/netperfmeter/blob/master/packaging/netbsd/Makefile) (NetBSD pkgsrc), and
* [`packaging/netperfmeter.rb`](https://github.com/dreibh/netperfmeter/blob/master/packaging/netperfmeter.rb) (Homebrew).

Contributions:

* Issue tracker: [https://github.com/dreibh/netperfmeter/issues](https://github.com/dreibh/netperfmeter/issues).
  Please submit bug reports, issues, questions, etc. in the issue tracker!

* Pull Requests for NetPerfMeter: [https://github.com/dreibh/netperfmeter/pulls](https://github.com/dreibh/netperfmeter/pulls).
  Your contributions to NetPerfMeter are always welcome!

* CI build tests of NetPerfMeter: [https://github.com/dreibh/netperfmeter/actions](https://github.com/dreibh/netperfmeter/actions).

* Coverity Scan analysis of NetPerfMeter: [https://scan.coverity.com/projects/dreibh-netperfmeter](https://scan.coverity.com/projects/dreibh-netperfmeter).

## Release Versions

See [https://www.nntb.no/~dreibh/netperfmeter/#current-stable-release](https://www.nntb.no/~dreibh/netperfmeter/#current-stable-release) for release packages!


# 🌏 Internationalisation

To provide or improve a translation of one or more components of NetPerfMeter into your language, apply the following steps:

1. Build NetPerfMeter from the Git sources (see [Development Version](#development-version)), i.e., use the "master" branch with the latest development version. The build will create `.pot` translation template files (`netperfmeter.pot`, `createsummary.pot`, `combinesummaries.pot`, `extractvectors.pot`, `runtimeestimator.pot`, `getabstime.pot`, `getrelativepath.pot`, `plot-netperfmeter-results.pot`, `pdfembedfonts.pot`, and `setpdfmetadata.pot`) under `po` in the build directory (i.e., [`po`](po) for an in-source build).

2. Create a new Git branch for your translations, e.g., `my_username/translations_language_XX` (where `XX` is the language code for your language, e.g., `da` for Danish):

   ```bash
   git branch my_username/translations_language_XX
   git checkout my_username/translations_language_XX
   ```

3. Take a look at the existing `.po` files (translation files) in [`po/de`](po/de) (German) and [`po/nb`](po/nb) (Bokmål) as examples, e.g., [`po/de/netperfmeter.po`](po/de/netperfmeter.po) or [`po/nb/netperfmeter.po`](po/nb/netperfmeter.po). Then, prepare a translation for program `PROGRAM` (e.g., `netperfmeter`; see the name of the `.pot` translation template file) for your language `XX` under [`po`](po):

   ```bash
   mkdir -p XX
   msginit --input PROGRAM.pot \
           --locale XX.UTF-8 \
           --output-file XX/PROGRAM.po
   git add XX/PROGRAM.po
   ```

4. Add your translations into `XX/PROGRAM.po`, with a text editor or PO file editor like [Poedit](https://poedit.com/), making sure that the `"Language: XX\n"` header matches the directory name `XX`.

5. Test, commit and push your changes.

6. Finally, make a pull request: [https://github.com/dreibh/netperfmeter/pulls](https://github.com/dreibh/netperfmeter/pulls).


# 🖋️ Citing NetPerfMeter in Publications

NetPerfMeter BibTeX entries can be found in [netperfmeter.bib](https://github.com/dreibh/netperfmeter/blob/master/src/netperfmeter.bib)!

 * [Dreibholz, Thomas](https://www.nntb.no/~dreibh/); [Becke, Martin](https://www.haw-hamburg.de/hochschule/beschaeftigte/detail/person/person/show/martin-becke/); [Adhari, Hakim](https://web.archive.org/web/20240909081216/https://tdr.informatik.uni-due.de/en/team/former-staff/hakim-adhari/) and [Rathgeb, Erwin Paul](https://web.archive.org/web/20241126012608/https://tdr.informatik.uni-due.de/en/team/erwin-p-rathgeb/): «[Evaluation of A New Multipath Congestion Control Scheme using the NetPerfMeter Tool-Chain](https://www.wiwi.uni-due.de/fileadmin/fileupload/I-TDR/SCTP/Paper/SoftCOM2011.pdf)» ([PDF](https://www.wiwi.uni-due.de/fileadmin/fileupload/I-TDR/SCTP/Paper/SoftCOM2011.pdf), 360&nbsp;KiB, 6&nbsp;pages, 🇬🇧), in *Proceedings of the 19th IEEE International Conference on Software, Telecommunications and Computer Networks&nbsp;(SoftCOM)*, pp.&nbsp;1–6, ISBN&nbsp;978-953-290-027-9, Hvar, Dalmacija/Croatia, September&nbsp;16, 2011.

 * [Dreibholz, Thomas](https://www.nntb.no/~dreibh/): «[Evaluation and Optimisation of Multi-Path Transport using the Stream Control Transmission Protocol](https://duepublico2.uni-due.de/servlets/MCRFileNodeServlet/duepublico_derivate_00029737/Dre2012_final.pdf)» ([PDF](https://duepublico2.uni-due.de/servlets/MCRFileNodeServlet/duepublico_derivate_00029737/Dre2012_final.pdf), 36779&nbsp;KiB, 264&nbsp;pages, 🇬🇧), Habilitation Treatise, University of Duisburg-Essen, Faculty of Economics, Institute for Computer Science and Business Information Systems, URN&nbsp;[urn:nbn:de:hbz:464-20120315-103208-1](https://www.nbn-resolving.de/urn:nbn:de:hbz:464-20120315-103208-1), March&nbsp;13, 2012.


# 🔗 Useful Links

* [HiPerConTracer – High-Performance Connectivity Tracer](https://www.nntb.no/~dreibh/hipercontracer/)
* [Dynamic Multi-Homing Setup (DynMHS)](https://www.nntb.no/~dreibh/dynmhs/)
* [SubNetCalc – An IPv4/IPv6 Subnet Calculator](https://www.nntb.no/~dreibh/subnetcalc/)
* [TSCTP – An SCTP Test Tool](https://www.nntb.no/~dreibh/tsctp/)
* [Virtual Machine Image Builder and System Installation Scripts](https://www.nntb.no/~dreibh/vmimage-builder-scripts/)
* [System-Tools – Tools for Basic System Management](https://www.nntb.no/~dreibh/system-tools/)
* [Thomas Dreibholz's Multi-Path TCP (MPTCP) Page](https://www.nntb.no/~dreibh/mptcp/)
* [Thomas Dreibholz's SCTP Page](https://www.nntb.no/~dreibh/sctp/)
* [Michael Tüxen's SCTP page](https://www.sctp.de/)
* [Linux DCCP](https://github.com/dreibh/linux-dccp)
* [QUIC in Linux Kernel](https://github.com/lxin/quic)
* [NorNet – A Real-World, Large-Scale Multi-Homing Testbed](https://www.nntb.no/)
* [GAIA – Cyber Sovereignty](https://gaia.nntb.no/)
* [NEAT – A New, Evolutive API and Transport-Layer Architecture for the Internet](https://neat.nntb.no/)
* [Wireshark](https://www.wireshark.org/)