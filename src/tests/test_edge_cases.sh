#!/bin/sh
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

# Usage:
#   test_edge_cases.sh <netperfmeter_bin> <port> <address> <scenario>

set -eu

LC_ALL=C.UTF-8
LANGUAGE=C
export LC_ALL LANGUAGE

NETPERFMETER="${1:-netperfmeter}"
PORT="${2:-25000}"
ADDRESS="${3:-127.0.0.1}"
SCENARIO="${4:-passive_runtime_expiration}"

CONTROL_PORT=$((PORT + 1))

case "${ADDRESS}" in
    *:*) TARGET="[${ADDRESS}]" ;;
    *)   TARGET="${ADDRESS}" ;;
esac

TMP_DIR=$(mktemp -d 2>/dev/null || mktemp -d -t 'npm_edge_test')
SERVER_PID=""
CLIENT_PID=""
CLIENT2_PID=""
RELAY_PID=""

# shellcheck disable=SC2317,SC2329
cleanup_processes() {
    for _pid in ${CLIENT_PID} ${CLIENT2_PID} ${RELAY_PID} ${SERVER_PID}; do
        if [ -n "${_pid}" ] && kill -0 "${_pid}" 2>/dev/null; then
            kill -TERM "${_pid}" 2>/dev/null || true
        fi
    done
    for _pid in ${CLIENT_PID} ${CLIENT2_PID} ${RELAY_PID} ${SERVER_PID}; do
        if [ -n "${_pid}" ]; then
            wait "${_pid}" 2>/dev/null || true
        fi
    done
    CLIENT_PID=""
    CLIENT2_PID=""
    RELAY_PID=""
    SERVER_PID=""
    if [ -n "${TMP_DIR}" ] && [ -d "${TMP_DIR}" ]; then
        rm -rf "${TMP_DIR}"
    fi
}

# shellcheck disable=SC2317,SC2329
cleanup_exit() {
    trap - EXIT INT TERM
    cleanup_processes
}

# shellcheck disable=SC2317,SC2329
cleanup_signal() {
    _sig="$1"
    trap - EXIT INT TERM
    cleanup_processes
    if [ "${_sig}" = "INT" ]; then
        exit 130
    else
        exit 143
    fi
}

trap cleanup_exit EXIT
trap 'cleanup_signal INT' INT
trap 'cleanup_signal TERM' TERM

wait_for_listener() {
    _host="$1"
    _port="$2"
    _proto="${3:-tcp}"
    _timeout="${4:-5}"
    _elapsed=0

    while [ "$_elapsed" -lt "$_timeout" ]; do
        if [ -n "${SERVER_PID}" ] && ! kill -0 "${SERVER_PID}" 2>/dev/null; then
            echo "FAIL: Passive server process terminated early." >&2
            if [ -s "${TMP_DIR}/server.log" ]; then
                cat "${TMP_DIR}/server.log" >&2
            fi
            return 1
        fi

        if [ "${_proto}" = "quic" ]; then
            if [ -s "${TMP_DIR}/server.log" ] && grep -q "Control Channel = " "${TMP_DIR}/server.log"; then
                return 0
            fi
        elif [ "${_proto}" = "sctp" ]; then
            if perl -e '
                use strict;
                use warnings;
                use Socket qw(AF_INET AF_INET6 SOCK_STREAM sockaddr_in sockaddr_in6 inet_aton inet_pton);

                my ($host, $port) = @ARGV;
                my $is_v6 = ($host =~ /:/);
                my $family = $is_v6 ? AF_INET6 : AF_INET;
                my $proto = 132; # IPPROTO_SCTP

                my $sock;
                if (socket($sock, $family, SOCK_STREAM, $proto)) {
                    my $addr = $is_v6 ? sockaddr_in6($port, inet_pton(AF_INET6, $host))
                                      : sockaddr_in($port, inet_aton($host));
                    if (connect($sock, $addr)) {
                        close($sock);
                        exit 0;
                    }
                    close($sock);
                }
                exit 1;
            ' "$_host" "$_port" 2>/dev/null; then
                return 0
            fi
        elif perl -MIO::Socket::IP -e \
           'exit(!IO::Socket::IP->new(PeerHost => $ARGV[0], PeerPort => $ARGV[1], Proto => "tcp", GetAddrInfoFlags => 0, Timeout => 1))' \
           "$_host" "$_port" 2>/dev/null; then
            return 0
        fi

        sleep 1
        _elapsed=$((_elapsed + 1))
    done

    echo "FAIL: Passive server failed to listen on ${_proto}://${_host}:${_port} within ${_timeout}s." >&2
    if [ -s "${TMP_DIR}/server.log" ]; then
        cat "${TMP_DIR}/server.log" >&2
    fi
    return 1
}

stop_and_check_server() {
    if [ -n "${SERVER_PID}" ]; then
        _srv_rc=0
        if kill -0 "${SERVER_PID}" 2>/dev/null; then
            kill -INT "${SERVER_PID}" 2>/dev/null || true
            wait "${SERVER_PID}" 2>/dev/null || _srv_rc=$?
        else
            wait "${SERVER_PID}" 2>/dev/null || _srv_rc=$?
        fi
        SERVER_PID=""

        if [ "${_srv_rc}" -ne 0 ]; then
            echo "FAIL: Passive server exited with non-zero code ${_srv_rc}." >&2
            if [ -s "${TMP_DIR}/server.log" ]; then
                cat "${TMP_DIR}/server.log" >&2
            fi
            exit 1
        fi
        if [ -s "${TMP_DIR}/server.log" ] && grep -qE "failed in|FATAL ERROR|terminate called|(^|[^* ])Aborted|Avbrutt|SIGABRT|Segmentation fault|assure" "${TMP_DIR}/server.log"; then
            echo "FAIL: Crash or assertion failure detected in passive server log." >&2
            cat "${TMP_DIR}/server.log" >&2
            exit 1
        fi
        if [ -s "${TMP_DIR}/server.log" ]; then
            _eoi_cnt=$(perl -ne '$c++ if /End of input for /; END { print $c+0 }' "${TMP_DIR}/server.log")
            if [ "${_eoi_cnt}" -gt 24 ]; then
                echo "FAIL: Poll-loop spin detected in server log (${_eoi_cnt} 'End of input' messages)!" >&2
                head -n 60 "${TMP_DIR}/server.log" >&2
                exit 1
            fi
        fi
    fi
}

check_clean_client_failure() {
    _rc="$1"
    if [ "${_rc}" -eq 0 ]; then
        echo "FAIL: Expected active client to fail (non-zero exit), but it succeeded (exit code 0)." >&2
        cat "${TMP_DIR}/client.log" >&2
        exit 1
    fi
    if [ "${_rc}" -ge 128 ]; then
        echo "FAIL: Active client terminated via signal (exit code ${_rc})." >&2
        cat "${TMP_DIR}/client.log" >&2
        exit 1
    fi
    if [ -s "${TMP_DIR}/client.log" ] && grep -qE "failed in|terminate called|(^|[^* ])Aborted|Avbrutt|SIGABRT|Segmentation fault|assure" "${TMP_DIR}/client.log"; then
        echo "FAIL: Crash or assertion failure detected in active client log." >&2
        cat "${TMP_DIR}/client.log" >&2
        exit 1
    fi
}

generate_ca_and_certs() {
    _prefix="$1"
    _ca_key="${TMP_DIR}/${_prefix}_ca.key"
    _ca_crt="${TMP_DIR}/${_prefix}_ca.crt"
    _srv_key="${TMP_DIR}/${_prefix}_srv.key"
    _srv_csr="${TMP_DIR}/${_prefix}_srv.csr"
    _srv_crt="${TMP_DIR}/${_prefix}_srv.crt"
    _srv_ext="${TMP_DIR}/${_prefix}_srv.cnf"
    _cli_key="${TMP_DIR}/${_prefix}_cli.key"
    _cli_csr="${TMP_DIR}/${_prefix}_cli.csr"
    _cli_crt="${TMP_DIR}/${_prefix}_cli.crt"
    _cli_ext="${TMP_DIR}/${_prefix}_cli.cnf"

    openssl req -x509 -newkey rsa:2048 -nodes -days 1 \
        -keyout "${_ca_key}" -out "${_ca_crt}" \
        -subj "/CN=NetPerfMeterTestCA_${_prefix}" 2>/dev/null

    openssl req -newkey rsa:2048 -nodes \
        -keyout "${_srv_key}" -out "${_srv_csr}" \
        -subj "/CN=localhost" 2>/dev/null

    cat <<EOF >"${_srv_ext}"
subjectAltName = DNS:localhost,IP:127.0.0.1,IP:::1
extendedKeyUsage = serverAuth
EOF

    openssl x509 -req -in "${_srv_csr}" -CA "${_ca_crt}" -CAkey "${_ca_key}" \
        -CAcreateserial -out "${_srv_crt}" -days 1 \
        -extfile "${_srv_ext}" 2>/dev/null

    openssl req -newkey rsa:2048 -nodes \
        -keyout "${_cli_key}" -out "${_cli_csr}" \
        -subj "/CN=NetPerfMeterTestClient_${_prefix}" 2>/dev/null

    cat <<EOF >"${_cli_ext}"
extendedKeyUsage = clientAuth
EOF

    openssl x509 -req -in "${_cli_csr}" -CA "${_ca_crt}" -CAkey "${_ca_key}" \
        -CAcreateserial -out "${_cli_crt}" -days 1 \
        -extfile "${_cli_ext}" 2>/dev/null
}

case "${SCENARIO}" in
    # 1. Passive server automatic shutdown upon -runtime expiration
    passive_runtime_expiration)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp \
            -runtime=3 \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        # Run a short 1s active measurement while passive server has -runtime=3
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp -runtime=1 \
            -scalar="${TMP_DIR}/passive.sca" \
            -vector="${TMP_DIR}/passive.vec" \
            -tcp const10:const1000:const10:const1000 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""
        if [ "${CLIENT_RC}" -ne 0 ]; then
            echo "FAIL: Active client exited with error ${CLIENT_RC}." >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi

        # Wait for passive server to exit on its own when -runtime=3 expires (no SIGINT)
        _waited=0
        while kill -0 "${SERVER_PID}" 2>/dev/null; do
            if [ "${_waited}" -ge 8 ]; then
                echo "FAIL: Passive server did not terminate automatically after -runtime=3." >&2
                cat "${TMP_DIR}/server.log" >&2
                exit 1
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        SERVER_RC=0
        wait "${SERVER_PID}" || SERVER_RC=$?
        SERVER_PID=""

        if [ "${SERVER_RC}" -ne 0 ]; then
            echo "FAIL: Passive server exited with non-zero code ${SERVER_RC} on -runtime expiration." >&2
            cat "${TMP_DIR}/server.log" >&2
            exit 1
        fi
        if grep -qE "failed in|FATAL ERROR|terminate called|(^|[^* ])Aborted|Avbrutt|SIGABRT|Segmentation fault|assure" "${TMP_DIR}/server.log"; then
            echo "FAIL: Crash or assertion failure in passive server log." >&2
            cat "${TMP_DIR}/server.log" >&2
            exit 1
        fi
        if [ ! -s "${TMP_DIR}/passive-passive.sca" ] || [ ! -s "${TMP_DIR}/passive-passive.vec" ]; then
            echo "FAIL: Passive server did not write expected scalar/vector output files." >&2
            exit 1
        fi
        ;;

    # 2a. Control-channel abort (SCTP ABORT / SO_LINGER=0) mid-measurement
    control_heartbeat_timeout)
        "${NETPERFMETER}" "${PORT}" -no-control-over-tcp -control-over-sctp \
            --control-hbinterval 200 --control-hbpathmaxrtx 1 --control-hbassocmaxrtx 2 \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "sctp" 5; then
            exit 1
        fi

        PROXY_DATA_PORT=$((PORT + 2))
        PROXY_CTRL_PORT=$((PORT + 3))

        # Relay 1-to-1 SCTP control & UDP data during initial handshake (0.6s after
        # first payload byte), then abort the SCTP control association via SO_LINGER=0
        # so the active client detects control channel loss mid-measurement.
        perl -MIO::Socket::IP -MIO::Select -MSocket=AF_INET,SOCK_STREAM,SOL_SOCKET,SO_REUSEADDR,SO_LINGER,sockaddr_in,inet_aton -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $udp_lport, $udp_tport, $sctp_lport, $sctp_tport) = @ARGV;
            my $proto_sctp = 132; # IPPROTO_SCTP

            socket(my $sctp_srv, AF_INET, SOCK_STREAM, $proto_sctp) or die "sctp socket: $!";
            setsockopt($sctp_srv, SOL_SOCKET, SO_REUSEADDR, pack("l", 1));
            bind($sctp_srv, sockaddr_in($sctp_lport, inet_aton($host))) or die "sctp bind: $!";
            listen($sctp_srv, 5) or die "sctp listen: $!";

            my $udp_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $udp_lport,
                Proto => "udp", ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "udp listen: $!";

            my $udp_dst = IO::Socket::IP->new(
                PeerHost => $host, PeerPort => $udp_tport,
                Proto => "udp", GetAddrInfoFlags => 0
            ) or die "udp connect: $!";

            $sctp_srv->blocking(0);
            $udp_srv->blocking(0);
            $udp_dst->blocking(0);

            my $sel = IO::Select->new($sctp_srv, $udp_srv, $udp_dst);
            my %peer;
            my $abort_at;

            while (1) {
                my @ready = $sel->can_read(0.1);
                my $now = time();
                if (defined($abort_at) && $now >= $abort_at) {
                    for my $fh (keys %peer) {
                        my $sock = $peer{$fh};
                        next unless $sock;
                        setsockopt($sock, SOL_SOCKET, SO_LINGER, pack("ii", 1, 0));
                        close($sock);
                    }
                    exit 0;
                }

                for my $fh (@ready) {
                    if ($fh == $sctp_srv) {
                        my $cli;
                        next unless accept($cli, $sctp_srv);
                        socket(my $dst, AF_INET, SOCK_STREAM, $proto_sctp) or do { close($cli); next; };
                        if (!connect($dst, sockaddr_in($sctp_tport, inet_aton($host)))) {
                            close($cli);
                            close($dst);
                            next;
                        }
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$cli} = $dst;
                        $peer{$dst} = $cli;
                        $sel->add($cli, $dst);
                    }
                    elsif ($fh == $udp_srv) {
                        my $buf = "";
                        my $sender = recv($udp_srv, $buf, 65536, 0);
                        send($udp_dst, $buf, 0) if defined($sender);
                    }
                    elsif ($fh == $udp_dst) {
                        my $buf = "";
                        recv($udp_dst, $buf, 65536, 0);
                    }
                    elsif (exists $peer{$fh}) {
                        my $dst = $peer{$fh};
                        my $buf = "";
                        my $n = sysread($fh, $buf, 65536);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($fh, $dst);
                            delete $peer{$fh};
                            delete $peer{$dst};
                            close($fh);
                            close($dst);
                            next;
                        }
                        $abort_at = $now + 0.6 unless defined $abort_at;
                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_DATA_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "sctp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PROXY_DATA_PORT}" -control-over-sctp \
            --control-hbinterval 200 --control-hbpathmaxrtx 1 --control-hbassocmaxrtx 2 \
            -runtime=15 -udp const10:const1000:const0:const0 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        # Client must abort promptly when the control association is reset mid-measurement
        _waited=0
        while kill -0 "${CLIENT_PID}" 2>/dev/null; do
            if [ "${_waited}" -ge 8 ]; then
                echo "FAIL: Active client did not abort on lost SCTP control association within 8s." >&2
                cat "${TMP_DIR}/client.log" >&2
                exit 1
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""
        check_clean_client_failure "${CLIENT_RC}"

        stop_and_check_server
        ;;

    # 2b. Control-channel abort (TCP RST / SO_LINGER=0) mid-measurement
    control_tcp_abort)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_DATA_PORT=$((PORT + 2))
        PROXY_CTRL_PORT=$((PORT + 3))

        perl -MIO::Socket::IP -MIO::Select -MSocket=SOL_SOCKET,SO_LINGER -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $udp_lport, $udp_tport, $tcp_lport, $tcp_tport) = @ARGV;

            my $tcp_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $tcp_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "tcp listen: $!";

            my $udp_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $udp_lport,
                Proto => "udp", ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "udp listen: $!";

            my $udp_dst = IO::Socket::IP->new(
                PeerHost => $host, PeerPort => $udp_tport,
                Proto => "udp", GetAddrInfoFlags => 0
            ) or die "udp connect: $!";

            $tcp_srv->blocking(0);
            $udp_srv->blocking(0);
            $udp_dst->blocking(0);

            my $sel = IO::Select->new($tcp_srv, $udp_srv, $udp_dst);
            my %peer;
            my $abort_at;

            while (1) {
                my @ready = $sel->can_read(0.1);
                my $now = time();
                if (defined($abort_at) && $now >= $abort_at) {
                    for my $fh (keys %peer) {
                        my $sock = $peer{$fh};
                        next unless $sock;
                        setsockopt($sock, SOL_SOCKET, SO_LINGER, pack("ii", 1, 0));
                        close($sock);
                    }
                    exit 0;
                }

                for my $fh (@ready) {
                    if ($fh == $tcp_srv) {
                        my $cli = $tcp_srv->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host, PeerPort => $tcp_tport,
                            Proto => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) {
                            close($cli);
                            next;
                        }
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$cli} = $dst;
                        $peer{$dst} = $cli;
                        $sel->add($cli, $dst);
                    }
                    elsif ($fh == $udp_srv) {
                        my $buf = "";
                        my $sender = recv($udp_srv, $buf, 65536, 0);
                        send($udp_dst, $buf, 0) if defined($sender);
                    }
                    elsif ($fh == $udp_dst) {
                        my $buf = "";
                        recv($udp_dst, $buf, 65536, 0);
                    }
                    elsif (exists $peer{$fh}) {
                        my $dst = $peer{$fh};
                        my $buf = "";
                        my $n = sysread($fh, $buf, 65536);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($fh, $dst);
                            delete $peer{$fh};
                            delete $peer{$dst};
                            close($fh);
                            close($dst);
                            next;
                        }
                        $abort_at = $now + 0.6 unless defined $abort_at;
                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_DATA_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PROXY_DATA_PORT}" -control-over-tcp \
            -runtime=15 -udp const10:const1000:const0:const0 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while kill -0 "${CLIENT_PID}" 2>/dev/null; do
            if [ "${_waited}" -ge 8 ]; then
                echo "FAIL: Active client did not abort on lost TCP control connection within 8s." >&2
                cat "${TMP_DIR}/client.log" >&2
                exit 1
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""
        check_clean_client_failure "${CLIENT_RC}"

        stop_and_check_server
        ;;

    # 2c. Control-channel loss when QUIC passive server terminates mid-measurement
    control_quic_abort)
        generate_ca_and_certs "qhb"

        "${NETPERFMETER}" "${PORT}" -no-control-over-tcp -no-control-over-sctp -control-over-quic \
            --tls-key "${TMP_DIR}/qhb_srv.key" \
            --tls-cert "${TMP_DIR}/qhb_srv.crt" \
            --tls-ca "${TMP_DIR}/qhb_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "quic" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-quic \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qhb_ca.crt" \
            --tls-key "${TMP_DIR}/qhb_cli.key" \
            --tls-cert "${TMP_DIR}/qhb_cli.crt" \
            -runtime=2 -udp const10:const1000:const0:const0 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        # Wait for measurement to start, then kill passive server mid-transfer
        _waited=0
        while [ "${_waited}" -lt 5 ]; do
            if [ -s "${TMP_DIR}/client.log" ] && grep -q "Starting measurement" "${TMP_DIR}/client.log"; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done
        sleep 1

        if [ -n "${SERVER_PID}" ] && kill -0 "${SERVER_PID}" 2>/dev/null; then
            kill -9 "${SERVER_PID}" 2>/dev/null || true
            wait "${SERVER_PID}" 2>/dev/null || true
        fi
        SERVER_PID=""

        _waited=0
        while kill -0 "${CLIENT_PID}" 2>/dev/null; do
            if [ "${_waited}" -ge 10 ]; then
                echo "FAIL: Active client did not abort on lost QUIC control connection within 10s." >&2
                cat "${TMP_DIR}/client.log" >&2
                exit 1
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""
        check_clean_client_failure "${CLIENT_RC}"
        ;;

    # 2d. Graceful SIGINT interruption of active client mid-measurement
    active_sigint_graceful_stop)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp -runtime=15 \
            -scalar="${TMP_DIR}/sigint.sca" \
            -vector="${TMP_DIR}/sigint.vec" \
            -tcp const10:const1000:const10:const1000 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        # Wait for measurement to start and transfer data
        _waited=0
        while [ "${_waited}" -lt 5 ]; do
            if [ -s "${TMP_DIR}/client.log" ] && grep -q "Starting measurement" "${TMP_DIR}/client.log"; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done
        sleep 1

        if ! kill -0 "${CLIENT_PID}" 2>/dev/null; then
            echo "FAIL: Active client exited before SIGINT was sent." >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi

        kill -INT "${CLIENT_PID}" 2>/dev/null || true

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""

        if [ "${CLIENT_RC}" -ne 0 ]; then
            echo "FAIL: Active client exited with non-zero code ${CLIENT_RC} on SIGINT." >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi
        if grep -qE "failed in|FATAL ERROR|terminate called|(^|[^* ])Aborted|Avbrutt|SIGABRT|Segmentation fault|assure" "${TMP_DIR}/client.log"; then
            echo "FAIL: Crash or assertion failure in active client log on SIGINT." >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi
        if [ ! -s "${TMP_DIR}/sigint-active.sca" ] || [ ! -s "${TMP_DIR}/sigint-passive.sca" ] ||
           [ ! -s "${TMP_DIR}/sigint-active.vec" ] || [ ! -s "${TMP_DIR}/sigint-passive.vec" ]; then
            echo "FAIL: Active/passive scalar or vector files missing after graceful SIGINT stop." >&2
            exit 1
        fi

        stop_and_check_server
        ;;

    # 3. Passive control-protocol disable flags (-Y, -X, -W, -Z)
    passive_disable_ctrl_tcp|passive_disable_ctrl_sctp|passive_disable_ctrl_mptcp|passive_disable_ctrl_quic)
        READY_PROTO="tcp"
        READY_PORT="${CONTROL_PORT}"

        case "${SCENARIO}" in
            passive_disable_ctrl_tcp)
                set -- "${NETPERFMETER}" "${PORT}" \
                    -no-control-over-tcp -no-control-over-mptcp -control-over-sctp
                CLIENT_CTRL_ARG="-control-over-tcp"
                READY_PROTO="sctp"
                ;;
            passive_disable_ctrl_sctp)
                set -- "${NETPERFMETER}" "${PORT}" \
                    -control-over-tcp -no-control-over-sctp
                CLIENT_CTRL_ARG="-control-over-sctp"
                ;;
            passive_disable_ctrl_mptcp)
                set -- "${NETPERFMETER}" "${PORT}" \
                    -no-control-over-tcp -no-control-over-mptcp -control-over-sctp
                CLIENT_CTRL_ARG="-control-over-mptcp"
                READY_PROTO="sctp"
                ;;
            passive_disable_ctrl_quic)
                generate_ca_and_certs "qdis"
                set -- "${NETPERFMETER}" "${PORT}" \
                    -control-over-tcp -no-control-over-sctp -no-control-over-quic \
                    --tls-key "${TMP_DIR}/qdis_srv.key" \
                    --tls-cert "${TMP_DIR}/qdis_srv.crt" \
                    --tls-ca "${TMP_DIR}/qdis_ca.crt"
                CLIENT_CTRL_ARG="-control-over-quic"
                ;;
        esac

        "$@" >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${READY_PORT}" "${READY_PROTO}" 5; then
            exit 1
        fi

        set -- "${NETPERFMETER}" "${TARGET}:${PORT}" "${CLIENT_CTRL_ARG}"
        if [ "${SCENARIO}" = "passive_disable_ctrl_quic" ]; then
            set -- "$@" \
                --tls-hostname localhost \
                --tls-ca "${TMP_DIR}/qdis_ca.crt" \
                --tls-key "${TMP_DIR}/qdis_cli.key" \
                --tls-cert "${TMP_DIR}/qdis_cli.crt" \
                --control-hbinterval 500 \
                --control-hbassocmaxrtx 2
        fi
        set -- "$@" -runtime=2 -udp const10:const1000:const10:const1000

        CLIENT_RC=0
        "$@" >"${TMP_DIR}/client.log" 2>&1 || CLIENT_RC=$?
        check_clean_client_failure "${CLIENT_RC}"

        stop_and_check_server
        ;;

    # 4a. QUIC TLS failure: corrupt PEM certificate and private key files
    quic_tls_corrupt_pem)
        CORRUPT_KEY="${TMP_DIR}/corrupt.key"
        CORRUPT_CRT="${TMP_DIR}/corrupt.crt"
        printf "CORRUPT KEY DATA\n" >"${CORRUPT_KEY}"
        printf "CORRUPT CERT DATA\n" >"${CORRUPT_CRT}"

        # Passive server disables QUIC when PEM files are corrupt while keeping TCP control up
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -control-over-quic \
            --tls-key "${CORRUPT_KEY}" --tls-cert "${CORRUPT_CRT}" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi

        # Active client with corrupt PEM files must fail cleanly with non-zero exit code
        CLIENT_RC=0
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-quic \
            --tls-hostname localhost --tls-key "${CORRUPT_KEY}" --tls-cert "${CORRUPT_CRT}" \
            -runtime=2 -quic const10:const1000:const10:const1000 \
            >"${TMP_DIR}/client.log" 2>&1 || CLIENT_RC=$?
        check_clean_client_failure "${CLIENT_RC}"

        stop_and_check_server
        ;;

    # 4b. QUIC TLS failure: untrusted CA, untrusted client cert (mTLS), or hostname mismatch
    quic_tls_untrusted_ca|quic_tls_untrusted_client_cert|quic_tls_hostname_mismatch)
        generate_ca_and_certs "ca1"
        generate_ca_and_certs "ca2"

        "${NETPERFMETER}" "${PORT}" -no-control-over-tcp -no-control-over-sctp -control-over-quic \
            --tls-key "${TMP_DIR}/ca1_srv.key" \
            --tls-cert "${TMP_DIR}/ca1_srv.crt" \
            --tls-ca "${TMP_DIR}/ca1_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "quic" 5; then
            exit 1
        fi

        CLIENT_TLS_HOSTNAME="localhost"
        CLIENT_TLS_CA="${TMP_DIR}/ca1_ca.crt"
        CLIENT_TLS_KEY="${TMP_DIR}/ca1_cli.key"
        CLIENT_TLS_CERT="${TMP_DIR}/ca1_cli.crt"
        case "${SCENARIO}" in
            quic_tls_untrusted_ca)
                CLIENT_TLS_CA="${TMP_DIR}/ca2_ca.crt"
                ;;
            quic_tls_untrusted_client_cert)
                CLIENT_TLS_KEY="${TMP_DIR}/ca2_cli.key"
                CLIENT_TLS_CERT="${TMP_DIR}/ca2_cli.crt"
                ;;
            quic_tls_hostname_mismatch)
                CLIENT_TLS_HOSTNAME="wrong.hostname.example"
                ;;
        esac

        CLIENT_RC=0
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-quic \
            --tls-hostname "${CLIENT_TLS_HOSTNAME}" \
            --tls-ca "${CLIENT_TLS_CA}" \
            --tls-key "${CLIENT_TLS_KEY}" \
            --tls-cert "${CLIENT_TLS_CERT}" \
            -runtime=2 -quic const10:const1000:const10:const1000 \
            >"${TMP_DIR}/client.log" 2>&1 || CLIENT_RC=$?
        check_clean_client_failure "${CLIENT_RC}"

        stop_and_check_server
        ;;

    # 5a. Mid-measurement TCP data EOF while control channel stays open (--loglevel 1 poll-spin check)
    tcp_data_eof_no_spin)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            --loglevel 1 \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Relay TCP control throughout the entire 3s run, but close the TCP data
        # relay after 0.7s so the server sees data EOF for >2s while control stays up.
        perl -MIO::Socket::IP -MIO::Select -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport) = @ARGV;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            my $data_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $data_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "data listen: $!";

            $ctrl_srv->blocking(0);
            $data_srv->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $data_srv);
            my (%peer, %is_data);
            my $drop_data_at;

            while (1) {
                my @ready = $sel->can_read(0.1);
                my $now = time();
                if (defined($drop_data_at) && $now >= $drop_data_at) {
                    for my $fh (keys %is_data) {
                        my $s = $is_data{$fh};
                        next unless $s;
                        $sel->remove($s);
                        delete $peer{$s};
                        close($s);
                    }
                    %is_data = ();
                    $drop_data_at = undef;
                }

                for my $fh (@ready) {
                    if ($fh == $ctrl_srv || ($data_srv && $fh == $data_srv)) {
                        my $is_d = ($data_srv && $fh == $data_srv) ? 1 : 0;
                        my $cli = $fh->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host,
                            PeerPort => ($is_d ? $data_tport : $ctrl_tport),
                            Proto    => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$cli} = $dst;
                        $peer{$dst} = $cli;
                        if ($is_d) {
                            $is_data{$cli} = $cli;
                            $is_data{$dst} = $dst;
                            $drop_data_at = $now + 0.7 unless defined $drop_data_at;
                        }
                        $sel->add($cli, $dst);
                    }
                    elsif (exists $peer{$fh}) {
                        my $dst = $peer{$fh};
                        my $buf = "";
                        my $n = sysread($fh, $buf, 65536);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($fh, $dst);
                            delete $peer{$fh}; delete $peer{$dst};
                            delete $is_data{$fh}; delete $is_data{$dst};
                            close($fh); close($dst);
                            next;
                        }
                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        CLIENT_RC=0
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp -runtime=3 \
            -scalar="${TMP_DIR}/eof.sca" \
            -tcp const20:const500:const20:const500:error_on_abort=off \
            >"${TMP_DIR}/client.log" 2>&1 || CLIENT_RC=$?

        if [ "${CLIENT_RC}" -ne 0 ]; then
            echo "FAIL: Client failed with error_on_abort=off after TCP data EOF (rc=${CLIENT_RC})." >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi

        stop_and_check_server
        ;;

    # 5b. Mid-measurement 3-stream SCTP data EOF while control stays open (poll-spin regression)
    multistream_sctp_data_eof_no_spin)
        # Bind SCTP data on 127.0.0.1:PORT and TCP control on [::1]:(PORT+1) so a
        # delayed-close TCP proxy on 127.0.0.1:(PORT+1) can hold the server's control
        # socket open for 2.0s after the 3-stream SCTP client is killed mid-transfer.
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            -L 127.0.0.1 -l ::1 --loglevel 1 \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "::1" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "127.0.0.1" "${PORT}" "sctp" 5; then
            exit 1
        fi

        perl -MIO::Socket::IP -MIO::Select -MErrno -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            sub write_all {
                my ($sock, $data) = @_;
                my $len = length($data);
                my $off = 0;
                my $wsel = IO::Select->new($sock);
                while ($off < $len) {
                    my $w = syswrite($sock, $data, $len - $off, $off);
                    if (defined $w) {
                        $off += $w;
                    } elsif ($!{EINTR}) {
                        next;
                    } elsif ($!{EAGAIN} || $!{EWOULDBLOCK}) {
                        last unless $wsel->can_write(5.0);
                    } else {
                        return 0;
                    }
                }
                return ($off == $len);
            }

            my ($ctrl_port) = @ARGV;
            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => "127.0.0.1", LocalPort => $ctrl_port,
                Proto => "tcp", Listen => 5, ReuseAddr => 1,
                GetAddrInfoFlags => 0
            ) or die "ctrl listen: $@ ($!)";
            $ctrl_srv->blocking(0);

            my $sel = IO::Select->new($ctrl_srv);
            my (%cli_to_srv, %srv_to_cli, @delayed_close);

            while (1) {
                my @ready = $sel->can_read(0.1);
                my $now = time();
                @delayed_close = grep {
                    my ($srv_sock, $close_at) = @$_;
                    if ($now >= $close_at) {
                        $sel->remove($srv_sock);
                        close($srv_sock);
                        0;
                    } else { 1; }
                } @delayed_close;

                for my $fh (@ready) {
                    if ($fh == $ctrl_srv) {
                        my $cli = $ctrl_srv->accept();
                        next unless $cli;
                        my $srv = IO::Socket::IP->new(
                            PeerHost => "::1", PeerPort => $ctrl_port,
                            Proto => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$srv) {
                            warn "connect [::1]:$ctrl_port failed: $@ ($!)\n";
                            close($cli);
                            next;
                        }
                        $cli->blocking(0);
                        $srv->blocking(0);
                        $cli_to_srv{$cli} = $srv;
                        $srv_to_cli{$srv} = $cli;
                        $sel->add($cli, $srv);
                    }
                    elsif (exists $cli_to_srv{$fh}) {
                        my $srv = $cli_to_srv{$fh};
                        my $buf = "";
                        my $n = sysread($fh, $buf, 65536);
                        if (!defined($n)) {
                            next if $!{EINTR} || $!{EAGAIN} || $!{EWOULDBLOCK};
                        }
                        if (!defined($n) || $n == 0) {
                            # Hold server control connection open for 2.0s while 3-stream SCTP socket is at EOF!
                            $sel->remove($fh);
                            delete $cli_to_srv{$fh};
                            delete $srv_to_cli{$srv};
                            close($fh);
                            push @delayed_close, [$srv, $now + 2.0];
                            next;
                        }
                        if (!write_all($srv, $buf)) {
                            $sel->remove($fh, $srv);
                            delete $cli_to_srv{$fh};
                            delete $srv_to_cli{$srv};
                            close($fh); close($srv);
                        }
                    }
                    elsif (exists $srv_to_cli{$fh}) {
                        my $cli = $srv_to_cli{$fh};
                        my $buf = "";
                        my $n = sysread($fh, $buf, 65536);
                        if (!defined($n)) {
                            next if $!{EINTR} || $!{EAGAIN} || $!{EWOULDBLOCK};
                        }
                        if (!defined($n) || $n == 0 || !write_all($cli, $buf)) {
                            $sel->remove($fh, $cli);
                            delete $srv_to_cli{$fh};
                            delete $cli_to_srv{$cli};
                            close($fh); close($cli);
                            next;
                        }
                    }
                }
            }
        ' "${CONTROL_PORT}" >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "127.0.0.1" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "127.0.0.1:${PORT}" -control-over-tcp --loglevel 2 -runtime=15 \
            -sctp const10:const1000:const10:const1000 \
                  const10:const500:const10:const500 \
                  const10:const500:const10:const500 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while [ "${_waited}" -lt 5 ]; do
            if grep -q "Starting measurement" "${TMP_DIR}/server.log" "${TMP_DIR}/client.log" 2>/dev/null; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done
        sleep 1

        # Abruptly kill client: kernel immediately shuts down the 3-stream SCTP association
        # while the TCP control proxy holds the server's control socket open for 2.0s!
        kill -9 "${CLIENT_PID}" 2>/dev/null || true
        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""
        sleep 3

        # Verify server survived with zero poll-loop spin, and can serve a second 2-stream SCTP run
        CLIENT2_RC=0
        "${NETPERFMETER}" "127.0.0.1:${PORT}" -control-over-tcp -runtime=2 \
            -scalar="${TMP_DIR}/post_eof.sca" \
            -sctp const10:const500:const10:const500 const10:const500:const10:const500 \
            >"${TMP_DIR}/client2.log" 2>&1 || CLIENT2_RC=$?

        if [ "${CLIENT2_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/post_eof-passive.sca" ]; then
            echo "FAIL: Subsequent 2-stream SCTP run failed after multi-stream EOF (rc=${CLIENT2_RC})." >&2
            echo "--- client2.log ---" >&2
            cat "${TMP_DIR}/client2.log" >&2 || true
            echo "--- client.log ---" >&2
            cat "${TMP_DIR}/client.log" >&2 || true
            echo "--- relay.log ---" >&2
            cat "${TMP_DIR}/relay.log" >&2 || true
            echo "--- server.log ---" >&2
            tail -n 80 "${TMP_DIR}/server.log" >&2 || true
            exit 1
        fi

        stop_and_check_server
        ;;

    # 5c. Silent UDP blackhole mid-measurement triggers QUIC control max_idle_timeout
    control_quic_keepalive_timeout)
        generate_ca_and_certs "qbh"

        "${NETPERFMETER}" "${PORT}" -no-control-over-tcp -no-control-over-sctp -control-over-quic \
            --loglevel 1 \
            --control-hbinterval 5000 --control-hbassocmaxrtx 1 \
            --tls-key "${TMP_DIR}/qbh_srv.key" \
            --tls-cert "${TMP_DIR}/qbh_srv.crt" \
            --tls-ca "${TMP_DIR}/qbh_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "quic" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Forward UDP packets for QUIC control (PORT+5 <-> PORT+1) and UDP data (PORT+4 <-> PORT)
        # for 1.2s after first control packet, then silently blackhole all UDP packets
        # (keeping sockets open so no ICMP Port Unreachable is sent).
        perl -MIO::Socket::IP -MIO::Select -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport, $ready_file) = @ARGV;

            my $ctrl_listen = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport, Proto => "udp", ReuseAddr => 1,
                GetAddrInfoFlags => 0
            ) or die "udp ctrl listen: $!";
            my $data_listen = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $data_lport, Proto => "udp", ReuseAddr => 1,
                GetAddrInfoFlags => 0
            ) or die "udp data listen: $!";

            $ctrl_listen->blocking(0);
            $data_listen->blocking(0);

            if (open(my $rf, ">", $ready_file)) { print $rf "ok\n"; close($rf); }

            my $sel = IO::Select->new($ctrl_listen, $data_listen);
            my (%cli_to_up, %up_to_cli, %up_is_ctrl);
            my $blackhole_at;

            while (1) {
                my @ready = $sel->can_read(0.1);
                my $now = time();
                my $blackhole = (defined($blackhole_at) && $now >= $blackhole_at) ? 1 : 0;

                for my $fh (@ready) {
                    my $buf = "";
                    my $sender = recv($fh, $buf, 65536, 0);
                    next unless defined $sender;
                    next if $blackhole;

                    if ($fh == $ctrl_listen || $fh == $data_listen) {
                        my $is_c = ($fh == $ctrl_listen) ? 1 : 0;
                        my $key = ($is_c ? "C:" : "D:") . $sender;
                        my $up = $cli_to_up{$key};
                        if (!$up) {
                            $up = IO::Socket::IP->new(
                                PeerHost => $host,
                                PeerPort => ($is_c ? $ctrl_tport : $data_tport),
                                Proto    => "udp", GetAddrInfoFlags => 0
                            ) or next;
                            $up->blocking(0);
                            $cli_to_up{$key} = $up;
                            $up_to_cli{$up}  = [$fh, $sender];
                            $up_is_ctrl{$up} = $is_c;
                            $sel->add($up);
                        }
                        if ($is_c && !defined($blackhole_at)) {
                            $blackhole_at = $now + 1.2;
                        }
                        send($up, $buf, 0);
                    }
                    elsif (exists $up_to_cli{$fh}) {
                        my ($listen_sock, $cli_addr) = @{$up_to_cli{$fh}};
                        send($listen_sock, $buf, 0, $cli_addr);
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" "${TMP_DIR}/udp_proxy.ready" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        _w=0
        while [ ! -f "${TMP_DIR}/udp_proxy.ready" ] && [ "${_w}" -lt 50 ]; do
            perl -e 'select(undef, undef, undef, 0.1);'
            _w=$((_w + 1))
        done

        # max_idle_timeout = 400ms * 3 = 1.2s; client (-runtime=20) must abort well before 20s!
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-quic \
            --control-hbinterval 5000 --control-hbassocmaxrtx 1 \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qbh_ca.crt" \
            --tls-key "${TMP_DIR}/qbh_cli.key" \
            --tls-cert "${TMP_DIR}/qbh_cli.crt" \
            -runtime=25 -udp const10:const500:const0:const0 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while kill -0 "${CLIENT_PID}" 2>/dev/null; do
            if [ "${_waited}" -ge 15 ]; then
                echo "FAIL: Active client did not time out on blackholed QUIC control connection within 15s." >&2
                cat "${TMP_DIR}/client.log" >&2
                exit 1
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""
        check_clean_client_failure "${CLIENT_RC}"

        # Allow passive server's 1.2s QUIC idle timeout to fire as well, then verify a fresh direct run
        sleep 2
        CLIENT2_RC=0
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-quic \
            --control-hbinterval 5000 --control-hbassocmaxrtx 2 \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qbh_ca.crt" \
            --tls-key "${TMP_DIR}/qbh_cli.key" \
            --tls-cert "${TMP_DIR}/qbh_cli.crt" \
            -runtime=2 -scalar="${TMP_DIR}/qbh_post.sca" \
            -udp const10:const500:const10:const500 \
            >"${TMP_DIR}/client2.log" 2>&1 || CLIENT2_RC=$?

        if [ "${CLIENT2_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/qbh_post-passive.sca" ]; then
            echo "FAIL: Server failed to handle fresh QUIC control session after blackhole timeout (rc=${CLIENT2_RC})." >&2
            cat "${TMP_DIR}/client2.log" >&2 || true
            tail -n 80 "${TMP_DIR}/server.log" >&2 || true
            exit 1
        fi

        stop_and_check_server
        ;;

    # 5d. Mid-measurement 3-stream QUIC data blackhole timeout while TCP control stays open (no poll spin)
    multistream_quic_data_eof_no_spin)
        generate_ca_and_certs "qdeof"

        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            --loglevel 1 \
            --tls-key "${TMP_DIR}/qdeof_srv.key" \
            --tls-cert "${TMP_DIR}/qdeof_srv.crt" \
            --tls-ca "${TMP_DIR}/qdeof_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_QUIC_PORT=$((PROXY_BASE_PORT - 1))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))
        SERVER_QUIC_PORT=$((PORT - 1))

        # Relay TCP control throughout the 9s run, and blackhole QUIC 3-stream data
        # after 1.0s so the 1.2s QUIC data max_idle_timeout fires mid-measurement!
        perl -MIO::Socket::IP -MIO::Select -MErrno -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            sub write_all {
                my ($sock, $data) = @_;
                my $len = length($data);
                my $off = 0;
                my $wsel = IO::Select->new($sock);
                while ($off < $len) {
                    my $w = syswrite($sock, $data, $len - $off, $off);
                    if (defined $w) {
                        $off += $w;
                    } elsif ($!{EINTR}) {
                        next;
                    } elsif ($!{EAGAIN} || $!{EWOULDBLOCK}) {
                        last unless $wsel->can_write(5.0);
                    } else {
                        return 0;
                    }
                }
                return ($off == $len);
            }

            my ($host, $q_lport, $q_tport, $c_lport, $c_tport) = @ARGV;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $c_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "tcp listen: $@ ($!)";
            my $quic_listen = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $q_lport,
                Proto => "udp", ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "udp quic listen: $@ ($!)";

            $ctrl_srv->blocking(0);
            $quic_listen->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $quic_listen);
            my (%tcp_peer, %cli_to_up, %up_to_cli);
            my $blackhole_at;

            while (1) {
                my @ready = $sel->can_read(0.1);
                my $now = time();
                my $blackhole = (defined($blackhole_at) && $now >= $blackhole_at) ? 1 : 0;

                for my $fh (@ready) {
                    if ($fh == $ctrl_srv) {
                        my $cli = $ctrl_srv->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host, PeerPort => $c_tport,
                            Proto => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) {
                            warn "connect $host:$c_tport failed: $@ ($!)\n";
                            close($cli);
                            next;
                        }
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $tcp_peer{$cli} = $dst;
                        $tcp_peer{$dst} = $cli;
                        $sel->add($cli, $dst);
                    }
                    elsif (exists $tcp_peer{$fh}) {
                        my $dst = $tcp_peer{$fh};
                        my $buf = "";
                        my $n = sysread($fh, $buf, 65536);
                        if (!defined($n)) {
                            next if $!{EINTR} || $!{EAGAIN} || $!{EWOULDBLOCK};
                        }
                        if (!defined($n) || $n == 0 || !write_all($dst, $buf)) {
                            $sel->remove($fh, $dst);
                            delete $tcp_peer{$fh}; delete $tcp_peer{$dst};
                            close($fh); close($dst);
                            next;
                        }
                    }
                    elsif ($fh == $quic_listen) {
                        my $buf = "";
                        my $sender = recv($quic_listen, $buf, 65536, 0);
                        next unless defined($sender) && !$blackhole;
                        my $up = $cli_to_up{$sender};
                        if (!$up) {
                            $up = IO::Socket::IP->new(
                                PeerHost => $host, PeerPort => $q_tport,
                                Proto => "udp", GetAddrInfoFlags => 0
                            ) or next;
                            $up->blocking(0);
                            $cli_to_up{$sender} = $up;
                            $up_to_cli{$up}     = $sender;
                            $sel->add($up);
                            $blackhole_at = $now + 1.0 unless defined $blackhole_at;
                        }
                        send($up, $buf, 0);
                    }
                    elsif (exists $up_to_cli{$fh}) {
                        my $buf = "";
                        my $s = recv($fh, $buf, 65536, 0);
                        next unless defined($s) && !$blackhole;
                        send($quic_listen, $buf, 0, $up_to_cli{$fh});
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_QUIC_PORT}" "${SERVER_QUIC_PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        CLIENT_RC=0
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qdeof_ca.crt" \
            --tls-key "${TMP_DIR}/qdeof_cli.key" \
            --tls-cert "${TMP_DIR}/qdeof_cli.crt" \
            -runtime=9 -scalar="${TMP_DIR}/qdeof.sca" \
            -quic const15:const500:const15:const500:hbinterval=5000:hbassocmaxrtx=1:error_on_abort=off \
                  const15:const500:const15:const500:hbinterval=5000:hbassocmaxrtx=1:error_on_abort=off \
                  const15:const500:const15:const500:hbinterval=5000:hbassocmaxrtx=1:error_on_abort=off \
            >"${TMP_DIR}/client.log" 2>&1 || CLIENT_RC=$?

        if [ "${CLIENT_RC}" -ne 0 ]; then
            echo "FAIL: Client failed with error_on_abort=off after 3-stream QUIC data timeout (rc=${CLIENT_RC})." >&2
            echo "--- client.log ---" >&2
            cat "${TMP_DIR}/client.log" >&2 || true
            echo "--- relay.log ---" >&2
            cat "${TMP_DIR}/relay.log" >&2 || true
            echo "--- server.log ---" >&2
            tail -n 80 "${TMP_DIR}/server.log" >&2 || true
            exit 1
        fi

        stop_and_check_server
        ;;

    # 5e. NorNet regression: 3 multi-stream SCTP associations (9 flows) + QUIC control killed mid-run
    nornet_quic_ctrl_sctp_multistream_abort)
        generate_ca_and_certs "nornet"

        "${NETPERFMETER}" "${PORT}" -no-control-over-tcp -no-control-over-sctp -control-over-quic \
            --loglevel 1 \
            --control-hbinterval 5000 --control-hbassocmaxrtx 1 \
            --tls-key "${TMP_DIR}/nornet_srv.key" \
            --tls-cert "${TMP_DIR}/nornet_srv.crt" \
            --tls-ca "${TMP_DIR}/nornet_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "quic" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "sctp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PORT}" --control-over-quic \
            --control-hbinterval 5000 --control-hbassocmaxrtx 1 \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/nornet_ca.crt" \
            --tls-key "${TMP_DIR}/nornet_cli.key" \
            --tls-cert "${TMP_DIR}/nornet_cli.crt" \
            -runtime=30 \
            --sctp const10:const200:const10:const200:tc=BE \
                   const10:const500:const10:const500:tc=BE \
                   const0:const0:const10:const1543:maxmsgsize=1400:tc=BE \
            --sctp const10:const200:const10:const200:tc=AF21 \
                   const10:const500:const10:const500:tc=AF21 \
                   const0:const0:const10:const1543:maxmsgsize=1400:tc=AF21 \
            --sctp const10:const200:const10:const200:tc=EF \
                   const10:const500:const10:const500:tc=EF \
                   const0:const0:const10:const1543:maxmsgsize=1400:tc=EF \
            >"${TMP_DIR}/client1.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while [ "${_waited}" -lt 6 ]; do
            if [ -s "${TMP_DIR}/client1.log" ] && grep -q "Starting measurement" "${TMP_DIR}/client1.log"; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done
        sleep 1

        # Kill client 1 abruptly: SCTP sockets close immediately while QUIC control
        # remains open on the server until max_idle_timeout (1.5s) expires.
        kill -9 "${CLIENT_PID}" 2>/dev/null || true
        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""
        sleep 6

        # Verify server stayed alive without poll-loop spin and handles a fresh run cleanly
        CLIENT2_RC=0
        "${NETPERFMETER}" "${TARGET}:${PORT}" --control-over-quic \
            --control-hbinterval 5000 --control-hbassocmaxrtx 2 \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/nornet_ca.crt" \
            --tls-key "${TMP_DIR}/nornet_cli.key" \
            --tls-cert "${TMP_DIR}/nornet_cli.crt" \
            -runtime=2 -scalar="${TMP_DIR}/nornet2.sca" -vector="${TMP_DIR}/nornet2.vec" \
            --sctp const10:const500:const10:const500 const10:const500:const10:const500 \
            >"${TMP_DIR}/client2.log" 2>&1 || CLIENT2_RC=$?

        if [ "${CLIENT2_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/nornet2-passive.sca" ] || [ ! -s "${TMP_DIR}/nornet2-passive.vec" ]; then
            echo "FAIL: Follow-up run after NorNet abort scenario failed or missed passive outputs (rc=${CLIENT2_RC})." >&2
            cat "${TMP_DIR}/client2.log" >&2 || true
            tail -n 80 "${TMP_DIR}/server.log" >&2 || true
            exit 1
        fi

        stop_and_check_server
        ;;

    # 5f. Port-scan / unidentified incoming connection logging (protocol name + remote IP:port)
    port_scan_peer_logging)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        # Probe 1: TCP connect + immediate FIN close on data PORT
        FIN_PORT=$(perl -MIO::Socket::IP -e '
            my ($h, $p) = @ARGV;
            my $s = IO::Socket::IP->new(PeerHost => $h, PeerPort => $p, Proto => "tcp", GetAddrInfoFlags => 0) or die $!;
            my $lp = $s->sockport();
            close($s);
            print $lp;
        ' "${ADDRESS}" "${PORT}")

        # Probe 2: TCP connect + SO_LINGER={1,0} RST abort on data PORT
        RST_PORT=$(perl -MIO::Socket::IP -MSocket=SOL_SOCKET,SO_LINGER -e '
            my ($h, $p) = @ARGV;
            my $s = IO::Socket::IP->new(PeerHost => $h, PeerPort => $p, Proto => "tcp", GetAddrInfoFlags => 0) or die $!;
            my $lp = $s->sockport();
            setsockopt($s, SOL_SOCKET, SO_LINGER, pack("ii", 1, 0));
            close($s);
            print $lp;
        ' "${ADDRESS}" "${PORT}")

        # Probe 3: HTTP banner on TCP data PORT (triggers TLV / EOF warning + shutdown)
        HTTP_DATA_PORT=$(perl -MIO::Socket::IP -e '
            my ($h, $p) = @ARGV;
            my $s = IO::Socket::IP->new(PeerHost => $h, PeerPort => $p, Proto => "tcp", GetAddrInfoFlags => 0) or die $!;
            my $lp = $s->sockport();
            syswrite($s, "GET / HTTP/1.0\r\n\r\n");
            close($s);
            print $lp;
        ' "${ADDRESS}" "${PORT}")

        # Probe 4: Stray UDP scanner payload on UDP data PORT
        UDP_SCAN_PORT=$(perl -MIO::Socket::IP -e '
            my ($h, $p) = @ARGV;
            my $s = IO::Socket::IP->new(PeerHost => $h, PeerPort => $p, Proto => "udp", GetAddrInfoFlags => 0) or die $!;
            my $lp = $s->sockport();
            send($s, "NMAP_UDP_PROBE_PAYLOAD", 0);
            close($s);
            print $lp;
        ' "${ADDRESS}" "${PORT}")

        # Probe 5: HTTP banner on TCP control PORT+1 (triggers truncated/unrecognized control warning)
        HTTP_CTRL_PORT=$(perl -MIO::Socket::IP -e '
            my ($h, $p) = @ARGV;
            my $s = IO::Socket::IP->new(PeerHost => $h, PeerPort => $p, Proto => "tcp", GetAddrInfoFlags => 0) or die $!;
            my $lp = $s->sockport();
            syswrite($s, "GET / HTTP/1.0\r\n\r\n");
            close($s);
            print $lp;
        ' "${ADDRESS}" "${CONTROL_PORT}")

        sleep 1

        # Verify server remained healthy by running a normal TCP+UDP measurement
        CLIENT_RC=0
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp -runtime=1 \
            -scalar="${TMP_DIR}/scan_ok.sca" \
            -tcp const10:const500:const10:const500 \
            -udp const10:const500:const10:const500 \
            >"${TMP_DIR}/client.log" 2>&1 || CLIENT_RC=$?

        if [ "${CLIENT_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/scan_ok-passive.sca" ]; then
            echo "FAIL: Server failed normal measurement after port-scan probes (rc=${CLIENT_RC})." >&2
            cat "${TMP_DIR}/client.log" >&2 || true
            exit 1
        fi

        stop_and_check_server

        # Validate protocol names and remote IP:port (127.0.0.1 or [::ffff:127.0.0.1] for IPv4; [::1] for IPv6)
        if ! perl -e '
            use strict;
            use warnings;
            my ($log_file, $addr, $fin_p, $rst_p, $http_data_p, $udp_p, $http_ctrl_p) = @ARGV;
            open(my $fh, "<", $log_file) or die "Cannot open $log_file: $!\n";
            local $/;
            my $log = <$fh>;
            close($fh);

            my $addr_rx = ($addr =~ /:/) ? qr/\[::1\]/ : qr/(?:\[::ffff:127\.0\.0\.1\]|127\.0\.0\.1)/;

            die "Missing End of input for FIN probe (port $fin_p)\n"
                unless $log =~ /End of input for unidentified flow on TCP socket \d+ from ${addr_rx}:\Q$fin_p\E!/;
            die "Missing Shutdown for FIN probe (port $fin_p)\n"
                unless $log =~ /Shutdown of still unidentified incoming connection on TCP socket \d+ from ${addr_rx}:\Q$fin_p\E!/;
            die "Unresolved (unknown) peer address in server.log\n"
                if $log =~ /from \(unknown\)!/;
            die "Missing TCP data HTTP banner warning (port $http_data_p)\n"
                unless $log =~ /on TCP socket \d+ from ${addr_rx}:\Q$http_data_p\E!/;
            die "Missing UDP probe garbage warning (port $udp_p)\n"
                unless $log =~ /Received garbage on UDP socket \d+ from ${addr_rx}:\Q$udp_p\E!/;
            die "Missing TCP control HTTP banner warning (port $http_ctrl_p)\n"
                unless $log =~ /on TCP socket \d+ from ${addr_rx}:\Q$http_ctrl_p\E!/;
        ' "${TMP_DIR}/server.log" "${ADDRESS}" "${FIN_PORT}" "${RST_PORT}" "${HTTP_DATA_PORT}" "${UDP_SCAN_PORT}" "${HTTP_CTRL_PORT}" 2>"${TMP_DIR}/check.err"; then
            echo "FAIL: $(cat "${TMP_DIR}/check.err"):" >&2
            cat "${TMP_DIR}/server.log" >&2
            exit 1
        fi
        ;;

    # 7. Saturated sender blocked in send() when peer sends FIN (rwnd=0) must not hang on teardown
    tcp_stalled_sendbuf_disconnect)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Relay TCP control normally, but on TCP data forward only the 26-byte
        # NETPERFMETER_IDENTIFY_FLOW message, stop reading so the client's SO_SNDBUF
        # fills and blocks ext_send(), and 0.6s later send a clean FIN (SHUT_WR)
        # while keeping both sockets open so the kernel advertises rwnd=0 without RST.
        perl -MIO::Socket::IP -MIO::Select -MSocket=SOL_SOCKET,SO_RCVBUF -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport) = @ARGV;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            my $data_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $data_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "data listen: $!";

            $ctrl_srv->blocking(0);
            $data_srv->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $data_srv);
            my (%peer, %is_cli_data, %fwd_bytes, @stalled_cli, @stalled_dst);
            my $send_fin_at;

            while (1) {
                my @ready = $sel->can_read(0.05);
                my $now = time();

                if (defined($send_fin_at) && $now >= $send_fin_at) {
                    for my $s (@stalled_cli) {
                        shutdown($s, 1); # SHUT_WR -> sends FIN with rwnd=0 (no RST)
                    }
                    $send_fin_at = undef;
                }

                for my $fh (@ready) {
                    if ($fh == $ctrl_srv || $fh == $data_srv) {
                        my $is_d = ($fh == $data_srv) ? 1 : 0;
                        my $cli = $fh->accept();
                        next unless $cli;
                        my $k = fileno($cli);
                        if ($is_d) {
                            setsockopt($cli, SOL_SOCKET, SO_RCVBUF, pack("i", 4096));
                        }
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host,
                            PeerPort => ($is_d ? $data_tport : $ctrl_tport),
                            Proto    => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        my $dk = fileno($dst);
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}  = [$cli, $dst, $dk];
                        $peer{$dk} = [$dst, $cli, $k];
                        if ($is_d) {
                            $is_cli_data{$k} = 1;
                            $fwd_bytes{$k}   = 0;
                        }
                        $sel->add($cli, $dst);
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $rem = $is_cli_data{$k} ? (26 - $fwd_bytes{$k}) : 65536;
                        my $buf = "";
                        my $n = sysread($src_s, $buf, $rem);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($src_s, $dst_s);
                            delete $peer{$k}; delete $peer{$dk};
                            delete $is_cli_data{$k}; delete $is_cli_data{$dk};
                            delete $fwd_bytes{$k}; delete $fwd_bytes{$dk};
                            close($src_s); close($dst_s);
                            next;
                        }
                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst_s, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                        if ($is_cli_data{$k}) {
                            $fwd_bytes{$k} += length($buf);
                            if ($fwd_bytes{$k} >= 26) {
                                # Stop reading from client data socket so SO_SNDBUF fills
                                # and ext_send() blocks; keep both sockets open (no RST).
                                $sel->remove($src_s, $dst_s);
                                delete $peer{$k}; delete $peer{$dk};
                                delete $is_cli_data{$k}; delete $fwd_bytes{$k};
                                push @stalled_cli, $src_s;
                                push @stalled_dst, $dst_s;
                                $send_fin_at = $now + 0.6 unless defined $send_fin_at;
                            }
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            --loglevel=0 -runtime=15 \
            -scalar="${TMP_DIR}/stalled.sca" \
            -vector="${TMP_DIR}/stalled.vec" \
            -tcp const0:const16000:const0:const0:sndbuf=16384:error_on_abort=on \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        # FIN arrives at ~0.6s and triggers error_on_abort=on Shutdown;
        # without the fix, client stalls in delete flow before 'Stopped measurement'.
        _waited=0
        while [ "${_waited}" -lt 8 ]; do
            if ! kill -0 "${CLIENT_PID}" 2>/dev/null; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        if kill -0 "${CLIENT_PID}" 2>/dev/null; then
            echo "FAIL: Active client stalled during teardown while sender thread was blocked in send()!" >&2
            echo "--- Client Log ---" >&2
            cat "${TMP_DIR}/client.log" >&2
            echo "--- Server Log ---" >&2
            cat "${TMP_DIR}/server.log" >&2
            kill -9 "${CLIENT_PID}" 2>/dev/null || true
            wait "${CLIENT_PID}" 2>/dev/null || true
            CLIENT_PID=""
            exit 1
        fi

        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""

        if ! perl -ne '$ok = 1 if /Stopped measurement/; END { exit($ok ? 0 : 1) }' "${TMP_DIR}/client.log"; then
            echo "FAIL: Client exited without completing 'Stopped measurement' teardown:" >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi

        stop_and_check_server
        ;;

    # 8. Saturated sender blocked in send() (rwnd=0, no FIN) must stop cleanly on normal -runtime expiration
    tcp_stalled_sendbuf_runtime_stop)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Relay TCP control normally; on TCP data forward only the 26-byte IDENTIFY_FLOW
        # message and stop reading (keeping both sockets open with rwnd=0 and NO FIN)
        # so ext_send() stays blocked until normal -runtime=2 expiration calls Flow::deactivate().
        perl -MIO::Socket::IP -MIO::Select -MSocket=SOL_SOCKET,SO_RCVBUF -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport) = @ARGV;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            my $data_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $data_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "data listen: $!";

            $ctrl_srv->blocking(0);
            $data_srv->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $data_srv);
            my (%peer, %is_cli_data, %fwd_bytes, @stalled_open);

            while (1) {
                for my $fh ($sel->can_read(0.1)) {
                    if ($fh == $ctrl_srv || $fh == $data_srv) {
                        my $is_d = ($fh == $data_srv) ? 1 : 0;
                        my $cli = $fh->accept();
                        next unless $cli;
                        my $k = fileno($cli);
                        if ($is_d) {
                            setsockopt($cli, SOL_SOCKET, SO_RCVBUF, pack("i", 4096));
                        }
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host,
                            PeerPort => ($is_d ? $data_tport : $ctrl_tport),
                            Proto    => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        my $dk = fileno($dst);
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}  = [$cli, $dst, $dk];
                        $peer{$dk} = [$dst, $cli, $k];
                        if ($is_d) {
                            $is_cli_data{$k} = 1;
                            $fwd_bytes{$k}   = 0;
                            $sel->add($cli);
                        } else {
                            $sel->add($cli, $dst);
                        }
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $rem = $is_cli_data{$k} ? (26 - $fwd_bytes{$k}) : 65536;
                        my $buf = "";
                        my $n = sysread($src_s, $buf, $rem);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($src_s, $dst_s);
                            delete $peer{$k}; delete $peer{$dk};
                            delete $is_cli_data{$k}; delete $fwd_bytes{$k};
                            close($src_s); close($dst_s);
                            next;
                        }
                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst_s, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                        if ($is_cli_data{$k}) {
                            $fwd_bytes{$k} += length($buf);
                            if ($fwd_bytes{$k} >= 26) {
                                $sel->remove($src_s);
                                delete $peer{$k}; delete $peer{$dk};
                                delete $is_cli_data{$k}; delete $fwd_bytes{$k};
                                push @stalled_open, $src_s, $dst_s;
                            }
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            --loglevel=0 -runtime=2 \
            -scalar="${TMP_DIR}/rtstop.sca" \
            -vector="${TMP_DIR}/rtstop.vec" \
            -tcp const0:const16000:const0:const0:sndbuf=16384 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while [ "${_waited}" -lt 8 ]; do
            if ! kill -0 "${CLIENT_PID}" 2>/dev/null; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        if kill -0 "${CLIENT_PID}" 2>/dev/null; then
            echo "FAIL: Active client stalled at -runtime expiration with full send buffer!" >&2
            cat "${TMP_DIR}/client.log" >&2
            kill -9 "${CLIENT_PID}" 2>/dev/null || true
            wait "${CLIENT_PID}" 2>/dev/null || true
            CLIENT_PID=""
            exit 1
        fi

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""

        if [ "${CLIENT_RC}" -ne 0 ]; then
            echo "FAIL: Active client exited with code ${CLIENT_RC} on stalled sendbuf runtime stop." >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi
        if [ ! -s "${TMP_DIR}/rtstop-active.sca" ] || [ ! -s "${TMP_DIR}/rtstop-passive.sca" ]; then
            echo "FAIL: Scalar files missing after stalled sendbuf runtime stop." >&2
            exit 1
        fi

        stop_and_check_server
        ;;

    # 9. Passive saturated download sender blocked in send() (rwnd=0) under normal STOP and client SIGKILL
    passive_download_stalled_sendbuf_cleanup)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Forward 26-byte IDENTIFY_FLOW from client to server, but never read from
        # the server-facing data socket ($dst, SO_RCVBUF=4096) so the passive server's
        # saturated download Flow thread parks inside blocking ext_send().
        perl -MIO::Socket::IP -MIO::Select -MSocket=SOL_SOCKET,SO_RCVBUF -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport) = @ARGV;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            my $data_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $data_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "data listen: $!";

            $ctrl_srv->blocking(0);
            $data_srv->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $data_srv);
            my (%peer, %is_cli_data, %fwd_bytes, @stalled_open);

            while (1) {
                for my $fh ($sel->can_read(0.1)) {
                    if ($fh == $ctrl_srv || $fh == $data_srv) {
                        my $is_d = ($fh == $data_srv) ? 1 : 0;
                        my $cli = $fh->accept();
                        next unless $cli;
                        my $k = fileno($cli);
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host,
                            PeerPort => ($is_d ? $data_tport : $ctrl_tport),
                            Proto    => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        if ($is_d) {
                            setsockopt($dst, SOL_SOCKET, SO_RCVBUF, pack("i", 4096));
                        }
                        my $dk = fileno($dst);
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}  = [$cli, $dst, $dk];
                        $peer{$dk} = [$dst, $cli, $k];
                        if ($is_d) {
                            $is_cli_data{$k} = 1;
                            $fwd_bytes{$k}   = 0;
                            $sel->add($cli); # Never read server->client download data
                        } else {
                            $sel->add($cli, $dst);
                        }
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $rem = $is_cli_data{$k} ? (26 - $fwd_bytes{$k}) : 65536;
                        my $buf = "";
                        my $n = sysread($src_s, $buf, $rem);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($src_s, $dst_s);
                            delete $peer{$k}; delete $peer{$dk};
                            delete $is_cli_data{$k}; delete $fwd_bytes{$k};
                            close($src_s); close($dst_s);
                            next;
                        }
                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst_s, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                        if ($is_cli_data{$k}) {
                            $fwd_bytes{$k} += length($buf);
                            if ($fwd_bytes{$k} >= 26) {
                                $sel->remove($src_s);
                                delete $peer{$k}; delete $peer{$dk};
                                delete $is_cli_data{$k}; delete $fwd_bytes{$k};
                                push @stalled_open, $src_s, $dst_s;
                            }
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        # Part A: Normal -runtime=2 STOP + REMOVE_FLOW while passive server is blocked in ext_send()
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            -runtime=2 -scalar="${TMP_DIR}/dl1.sca" \
            -tcp const0:const0:const0:const16000:sndbuf=16384 \
            >"${TMP_DIR}/client1.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while [ "${_waited}" -lt 8 ]; do
            if ! kill -0 "${CLIENT_PID}" 2>/dev/null; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        if kill -0 "${CLIENT_PID}" 2>/dev/null; then
            echo "FAIL: Passive server stalled during STOP/REMOVE_FLOW with full download send buffer!" >&2
            cat "${TMP_DIR}/client1.log" >&2
            cat "${TMP_DIR}/server.log" >&2
            kill -9 "${CLIENT_PID}" 2>/dev/null || true
            wait "${CLIENT_PID}" 2>/dev/null || true
            CLIENT_PID=""
            exit 1
        fi

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""
        if [ "${CLIENT_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/dl1-passive.sca" ]; then
            echo "FAIL: Client 1 failed during stalled passive download teardown (rc=${CLIENT_RC})." >&2
            cat "${TMP_DIR}/client1.log" >&2
            exit 1
        fi

        # Part B: Abrupt client SIGKILL while passive server is blocked in ext_send()
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            -runtime=15 \
            -tcp const0:const0:const0:const16000:sndbuf=16384 \
            >"${TMP_DIR}/client2.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while [ "${_waited}" -lt 5 ]; do
            if [ -s "${TMP_DIR}/client2.log" ] && grep -q "Starting measurement" "${TMP_DIR}/client2.log"; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done
        sleep 1

        kill -9 "${CLIENT_PID}" 2>/dev/null || true
        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""
        sleep 1

        # Part C: Verify passive server did not hang in removeAllMeasurements()
        CLIENT3_RC=0
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -runtime=1 -scalar="${TMP_DIR}/dl3.sca" \
            -tcp const10:const500:const10:const500 \
            >"${TMP_DIR}/client3.log" 2>&1 || CLIENT3_RC=$?

        if [ "${CLIENT3_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/dl3-passive.sca" ]; then
            echo "FAIL: Server failed follow-up measurement after stalled download SIGKILL (rc=${CLIENT3_RC})." >&2
            cat "${TMP_DIR}/client3.log" >&2 || true
            exit 1
        fi

        stop_and_check_server
        ;;

    # 10a. Multi-stream SCTP saturated sender blocked in sctp_send() when association aborts mid-run
    multistream_sctp_stalled_sendbuf_disconnect)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "sctp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Relay TCP control normally; on 3-stream SCTP data forward the 3x26-byte
        # IDENTIFY_FLOW messages (78 B), stop reading so all 3 saturated stream
        # threads block in sctp_send(), then abort the client SCTP association at +0.6s.
        perl -MIO::Socket::IP -MIO::Select -MSocket=AF_INET,SOCK_STREAM,SOL_SOCKET,SO_REUSEADDR,SO_RCVBUF,SO_LINGER,sockaddr_in,inet_aton -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport) = @ARGV;
            my $proto_sctp = 132; # IPPROTO_SCTP

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            $ctrl_srv->blocking(0);

            socket(my $sctp_srv, AF_INET, SOCK_STREAM, $proto_sctp) or die "sctp socket: $!";
            setsockopt($sctp_srv, SOL_SOCKET, SO_REUSEADDR, pack("i", 1));
            bind($sctp_srv, sockaddr_in($data_lport, inet_aton($host))) or die "sctp bind: $!";
            listen($sctp_srv, 5) or die "sctp listen: $!";
            $sctp_srv->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $sctp_srv);
            my (%peer, %is_cli_sctp, %fwd_bytes, @stalled_cli, @stalled_dst);
            my $abort_at;

            while (1) {
                my @ready = $sel->can_read(0.05);
                my $now = time();

                if (defined($abort_at) && $now >= $abort_at) {
                    for my $s (@stalled_cli) {
                        setsockopt($s, SOL_SOCKET, SO_LINGER, pack("ii", 1, 0));
                        close($s);
                    }
                    @stalled_cli = ();
                    $abort_at = undef;
                }

                for my $fh (@ready) {
                    if ($fh == $ctrl_srv) {
                        my $cli = $ctrl_srv->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host, PeerPort => $ctrl_tport, Proto => "tcp",
                            GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}  = [$cli, $dst, $dk];
                        $peer{$dk} = [$dst, $cli, $k];
                        $sel->add($cli, $dst);
                    }
                    elsif ($fh == $sctp_srv) {
                        my $cli;
                        next unless accept($cli, $sctp_srv);
                        setsockopt($cli, SOL_SOCKET, SO_RCVBUF, pack("i", 4096));
                        socket(my $dst, AF_INET, SOCK_STREAM, $proto_sctp) or do { close($cli); next; };
                        if (!connect($dst, sockaddr_in($data_tport, inet_aton($host)))) {
                            close($cli); close($dst); next;
                        }
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}        = [$cli, $dst, $dk];
                        $peer{$dk}       = [$dst, $cli, $k];
                        $is_cli_sctp{$k} = 1;
                        $fwd_bytes{$k}   = 0;
                        $sel->add($cli);
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $read_len = $is_cli_sctp{$k} ? 26 : 65536;
                        my $buf = "";
                        my $n = sysread($src_s, $buf, $read_len);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($src_s, $dst_s);
                            delete $peer{$k}; delete $peer{$dk};
                            delete $is_cli_sctp{$k}; delete $fwd_bytes{$k};
                            close($src_s); close($dst_s);
                            next;
                        }
                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst_s, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                        if ($is_cli_sctp{$k}) {
                            $fwd_bytes{$k} += length($buf);
                            if ($fwd_bytes{$k} >= 78) {
                                # All 3 stream IDENTIFY_FLOW messages forwarded: stop reading
                                $sel->remove($src_s);
                                delete $peer{$k}; delete $peer{$dk};
                                delete $is_cli_sctp{$k}; delete $fwd_bytes{$k};
                                push @stalled_cli, $src_s;
                                push @stalled_dst, $dst_s;
                                $abort_at = $now + 0.6 unless defined $abort_at;
                            }
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            --loglevel=0 -runtime=15 \
            -scalar="${TMP_DIR}/sctp_stalled.sca" \
            -vector="${TMP_DIR}/sctp_stalled.vec" \
            -sctp const0:const16000:const0:const0:sndbuf=16384:error_on_abort=on \
                  const0:const16000:const0:const0:sndbuf=16384:error_on_abort=on \
                  const0:const16000:const0:const0:sndbuf=16384:error_on_abort=on \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while [ "${_waited}" -lt 8 ]; do
            if ! kill -0 "${CLIENT_PID}" 2>/dev/null; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        if kill -0 "${CLIENT_PID}" 2>/dev/null; then
            echo "FAIL: Active 3-stream SCTP client stalled during teardown while blocked in sctp_send()!" >&2
            cat "${TMP_DIR}/client.log" >&2
            cat "${TMP_DIR}/server.log" >&2
            kill -9 "${CLIENT_PID}" 2>/dev/null || true
            wait "${CLIENT_PID}" 2>/dev/null || true
            CLIENT_PID=""
            exit 1
        fi

        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""

        if ! perl -ne '$ok = 1 if /Stopped measurement/; END { exit($ok ? 0 : 1) }' "${TMP_DIR}/client.log"; then
            echo "FAIL: 3-stream SCTP client exited without completing 'Stopped measurement' teardown:" >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi

        stop_and_check_server
        ;;

    # 10b. Multi-stream QUIC saturated sender blocked in quic_sendmsg() when data path blackholes
    multistream_quic_stalled_sendbuf_disconnect)
        generate_ca_and_certs "qstall"

        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            --tls-key "${TMP_DIR}/qstall_srv.key" \
            --tls-cert "${TMP_DIR}/qstall_srv.crt" \
            --tls-ca "${TMP_DIR}/qstall_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_QUIC_PORT=$((PROXY_BASE_PORT - 1))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))
        SERVER_QUIC_PORT=$((PORT - 1))

        # Relay TCP control throughout; forward QUIC UDP packets for 0.8s (handshake +
        # 3-stream IDENTIFY_FLOW + initial burst), then blackhole UDP so all 3 saturated
        # QUIC streams block in quic_sendmsg() until the 5s QUIC idle timeout fires.
        perl -MIO::Socket::IP -MIO::Select -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $q_lport, $q_tport, $c_lport, $c_tport) = @ARGV;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $c_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "tcp listen: $!";
            my $quic_listen = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $q_lport,
                Proto => "udp", ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "udp quic listen: $!";

            $ctrl_srv->blocking(0);
            $quic_listen->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $quic_listen);
            my (%tcp_peer, %cli_to_up, %up_to_cli);
            my $blackhole_at;

            while (1) {
                my @ready = $sel->can_read(0.05);
                my $now = time();
                my $blackhole = (defined($blackhole_at) && $now >= $blackhole_at) ? 1 : 0;

                for my $fh (@ready) {
                    if ($fh == $ctrl_srv) {
                        my $cli = $ctrl_srv->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host, PeerPort => $c_tport, Proto => "tcp",
                            GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $tcp_peer{$k}  = [$cli, $dst, $dk];
                        $tcp_peer{$dk} = [$dst, $cli, $k];
                        $sel->add($cli, $dst);
                    }
                    elsif ($fh == $quic_listen) {
                        my $buf = "";
                        my $sender = recv($quic_listen, $buf, 65536, 0);
                        next unless defined($sender) && !$blackhole;
                        my $up = $cli_to_up{$sender};
                        if (!$up) {
                            $up = IO::Socket::IP->new(
                                PeerHost => $host, PeerPort => $q_tport, Proto => "udp",
                                GetAddrInfoFlags => 0
                            ) or next;
                            $up->blocking(0);
                            $cli_to_up{$sender}        = $up;
                            $up_to_cli{fileno($up)}    = [$up, $sender];
                            $sel->add($up);
                            $blackhole_at = $now + 0.8 unless defined $blackhole_at;
                        }
                        send($up, $buf, 0);
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k);
                        if (exists $tcp_peer{$k}) {
                            my ($src_s, $dst_s, $dk) = @{$tcp_peer{$k}};
                            my $buf = "";
                            my $n = sysread($src_s, $buf, 65536);
                            if (!defined($n) || $n <= 0) {
                                $sel->remove($src_s, $dst_s);
                                delete $tcp_peer{$k}; delete $tcp_peer{$dk};
                                close($src_s); close($dst_s);
                                next;
                            }
                            my $off = 0;
                            while ($off < length($buf)) {
                                my $w = syswrite($dst_s, $buf, length($buf) - $off, $off);
                                last unless defined $w;
                                $off += $w;
                            }
                        }
                        elsif (exists $up_to_cli{$k}) {
                            my ($up_s, $cli_addr) = @{$up_to_cli{$k}};
                            my $buf = "";
                            my $s = recv($up_s, $buf, 65536, 0);
                            next unless defined($s) && !$blackhole;
                            send($quic_listen, $buf, 0, $cli_addr);
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_QUIC_PORT}" "${SERVER_QUIC_PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            --loglevel=0 \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qstall_ca.crt" \
            --tls-key "${TMP_DIR}/qstall_cli.key" \
            --tls-cert "${TMP_DIR}/qstall_cli.crt" \
            -runtime=20 \
            -scalar="${TMP_DIR}/quic_stalled.sca" \
            -vector="${TMP_DIR}/quic_stalled.vec" \
            -quic const0:const16000:const0:const0:sndbuf=16384:hbinterval=5000:hbassocmaxrtx=1:error_on_abort=on \
                  const0:const16000:const0:const0:sndbuf=16384:hbinterval=5000:hbassocmaxrtx=1:error_on_abort=on \
                  const0:const16000:const0:const0:sndbuf=16384:hbinterval=5000:hbassocmaxrtx=1:error_on_abort=on \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while [ "${_waited}" -lt 14 ]; do
            if ! kill -0 "${CLIENT_PID}" 2>/dev/null; then
                break
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        if kill -0 "${CLIENT_PID}" 2>/dev/null; then
            echo "FAIL: Active 3-stream QUIC client stalled during teardown while blocked in quic_sendmsg()!" >&2
            cat "${TMP_DIR}/client.log" >&2
            cat "${TMP_DIR}/server.log" >&2
            kill -9 "${CLIENT_PID}" 2>/dev/null || true
            wait "${CLIENT_PID}" 2>/dev/null || true
            CLIENT_PID=""
            exit 1
        fi

        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""

        if ! perl -ne '$ok = 1 if /Stopped measurement/; END { exit($ok ? 0 : 1) }' "${TMP_DIR}/client.log"; then
            echo "FAIL: 3-stream QUIC client exited without completing 'Stopped measurement' teardown:" >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi

        stop_and_check_server
        ;;

    # 11. Premature NETPERFMETER_REMOVE_FLOW (before STOP) & server SIGINT while download sendbuf is stalled
    passive_premature_remove_flow_tcp|passive_premature_remove_flow_multistream_sctp)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi

        if [ "${SCENARIO}" = "passive_premature_remove_flow_multistream_sctp" ]; then
            DATA_MODE="sctp"
            ID_TARGET_BYTES=52
            if ! wait_for_listener "${ADDRESS}" "${PORT}" "sctp" 5; then
                exit 1
            fi
        else
            DATA_MODE="tcp"
            ID_TARGET_BYTES=26
            if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
                exit 1
            fi
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Capture MeasurementID from IDENTIFY_FLOW on the data socket, stall server->client
        # download (SO_RCVBUF=4096, never read), and 0.6s after NETPERFMETER_START inject a
        # premature 18-byte NETPERFMETER_REMOVE_FLOW for FlowID=0, StreamID=0 without STOP.
        perl -MIO::Socket::IP -MIO::Select -MSocket=AF_INET,SOCK_STREAM,SOL_SOCKET,SO_REUSEADDR,SO_RCVBUF,sockaddr_in,inet_aton -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $mode, $id_need, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport, $injected_file) = @ARGV;
            my $proto_sctp = 132;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            $ctrl_srv->blocking(0);

            my $data_srv;
            if ($mode eq "sctp") {
                socket($data_srv, AF_INET, SOCK_STREAM, $proto_sctp) or die "sctp socket: $!";
                setsockopt($data_srv, SOL_SOCKET, SO_REUSEADDR, pack("i", 1));
                bind($data_srv, sockaddr_in($data_lport, inet_aton($host))) or die "sctp bind: $!";
                listen($data_srv, 5) or die "sctp listen: $!";
                $data_srv->blocking(0);
            } else {
                $data_srv = IO::Socket::IP->new(
                    LocalHost => $host, LocalPort => $data_lport,
                    Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
                ) or die "tcp data listen: $!";
                $data_srv->blocking(0);
            }

            my $sel = IO::Select->new($ctrl_srv, $data_srv);
            my (%peer, %is_cli_ctrl, %is_srv_ctrl, %is_cli_data, %ctrl_rx_buf, %fwd_bytes, @stalled_open);
            my ($active_meas_id, $inject_at, $inject_srv_sock, $swallow_ack_bytes);

            while (1) {
                my @ready = $sel->can_read(0.05);
                my $now = time();

                if (defined($inject_at) && $now >= $inject_at && defined($active_meas_id) && $inject_srv_sock) {
                    my $pkt = pack("CCnN", 0x03, 0x00, 18, 0) . $active_meas_id . pack("n", 0);
                    syswrite($inject_srv_sock, $pkt, 18);
                    $swallow_ack_bytes = 24;
                    $inject_at = undef;
                    if (open(my $f, ">", $injected_file)) { print $f "injected\n"; close($f); }
                }

                for my $fh (@ready) {
                    if ($fh == $ctrl_srv) {
                        my $cli = $ctrl_srv->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host, PeerPort => $ctrl_tport, Proto => "tcp",
                            GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}         = [$cli, $dst, $dk];
                        $peer{$dk}        = [$dst, $cli, $k];
                        $is_cli_ctrl{$k}  = 1;
                        $is_srv_ctrl{$dk} = 1;
                        $ctrl_rx_buf{$k}  = "";
                        $sel->add($cli, $dst);
                    }
                    elsif ($fh == $data_srv) {
                        my ($cli, $dst);
                        if ($mode eq "sctp") {
                            next unless accept($cli, $data_srv);
                            socket($dst, AF_INET, SOCK_STREAM, $proto_sctp) or do { close($cli); next; };
                            if (!connect($dst, sockaddr_in($data_tport, inet_aton($host)))) {
                                close($cli); close($dst); next;
                            }
                        } else {
                            $cli = $data_srv->accept();
                            next unless $cli;
                            $dst = IO::Socket::IP->new(
                                PeerHost => $host, PeerPort => $data_tport, Proto => "tcp",
                                GetAddrInfoFlags => 0
                            );
                            if (!$dst) { close($cli); next; }
                        }
                        setsockopt($dst, SOL_SOCKET, SO_RCVBUF, pack("i", 4096));
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}        = [$cli, $dst, $dk];
                        $peer{$dk}       = [$dst, $cli, $k];
                        $is_cli_data{$k} = 1;
                        $fwd_bytes{$k}   = 0;
                        $sel->add($cli);
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $read_len = $is_cli_data{$k} ? 26 : 65536;
                        my $buf = "";
                        my $n = sysread($src_s, $buf, $read_len);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($src_s, $dst_s);
                            delete $peer{$k}; delete $peer{$dk};
                            delete $is_cli_ctrl{$k}; delete $is_srv_ctrl{$k};
                            delete $is_cli_ctrl{$dk}; delete $is_srv_ctrl{$dk};
                            delete $is_cli_data{$k}; delete $fwd_bytes{$k};
                            close($src_s); close($dst_s);
                            next;
                        }

                        if ($is_srv_ctrl{$k} && defined($swallow_ack_bytes) && $swallow_ack_bytes > 0) {
                            if (length($buf) <= $swallow_ack_bytes) {
                                $swallow_ack_bytes -= length($buf);
                                next;
                            } else {
                                $buf = substr($buf, $swallow_ack_bytes);
                                $swallow_ack_bytes = 0;
                            }
                        }

                        if ($is_cli_ctrl{$k}) {
                            $ctrl_rx_buf{$k} .= $buf;
                            while (length($ctrl_rx_buf{$k}) >= 4) {
                                my ($mtype, $mflags, $mlen) = unpack("CCn", substr($ctrl_rx_buf{$k}, 0, 4));
                                last if $mlen < 4 || length($ctrl_rx_buf{$k}) < $mlen;
                                substr($ctrl_rx_buf{$k}, 0, $mlen, "");
                                if ($mtype == 6 && !defined($inject_at)) {
                                    $inject_srv_sock = $dst_s;
                                    $inject_at       = $now + 0.6;
                                }
                            }
                        }

                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst_s, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }

                        if ($is_cli_data{$k}) {
                            if ($fwd_bytes{$k} == 0 && length($buf) >= 24) {
                                $active_meas_id = substr($buf, 16, 8);
                            }
                            $fwd_bytes{$k} += length($buf);
                            if ($fwd_bytes{$k} >= $id_need) {
                                $sel->remove($src_s);
                                delete $peer{$k}; delete $peer{$dk};
                                delete $is_cli_data{$k}; delete $fwd_bytes{$k};
                                push @stalled_open, $src_s, $dst_s;
                            }
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${DATA_MODE}" "${ID_TARGET_BYTES}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" "${TMP_DIR}/injected.flag" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        if [ "${DATA_MODE}" = "sctp" ]; then
            "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
                -runtime=20 \
                -sctp const0:const0:const0:const16000:sndbuf=16384:error_on_abort=off \
                      const0:const0:const0:const16000:sndbuf=16384:error_on_abort=off \
                >"${TMP_DIR}/client1.log" 2>&1 &
        else
            "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
                -runtime=20 \
                -tcp const0:const0:const0:const16000:sndbuf=16384:error_on_abort=off \
                >"${TMP_DIR}/client1.log" 2>&1 &
        fi
        CLIENT_PID=$!

        _w=0
        while [ ! -f "${TMP_DIR}/injected.flag" ] && [ "${_w}" -lt 50 ]; do
            perl -e 'select(undef, undef, undef, 0.1);'
            _w=$((_w + 1))
        done
        if [ ! -f "${TMP_DIR}/injected.flag" ]; then
            echo "FAIL: Relay did not inject premature REMOVE_FLOW within 5s." >&2
            cat "${TMP_DIR}/client1.log" >&2
            exit 1
        fi
        sleep 1

        # Verify passive server did NOT deadlock on premature REMOVE_FLOW by running a concurrent direct client
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -runtime=1 -scalar="${TMP_DIR}/concurrent_ok.sca" \
            -tcp const10:const500:const10:const500 \
            >"${TMP_DIR}/client2.log" 2>&1 &
        CLIENT2_PID=$!

        _c2_wait=0
        while [ "${_c2_wait}" -lt 6 ]; do
            if ! kill -0 "${CLIENT2_PID}" 2>/dev/null; then
                break
            fi
            sleep 1
            _c2_wait=$((_c2_wait + 1))
        done
        if kill -0 "${CLIENT2_PID}" 2>/dev/null; then
            echo "FAIL: Passive server deadlocked in mainLoop() after premature REMOVE_FLOW!" >&2
            cat "${TMP_DIR}/server.log" >&2
            kill -9 "${CLIENT2_PID}" 2>/dev/null || true
            wait "${CLIENT2_PID}" 2>/dev/null || true
            exit 1
        fi
        wait "${CLIENT2_PID}" 2>/dev/null || true

        if [ ! -s "${TMP_DIR}/concurrent_ok-passive.sca" ]; then
            echo "FAIL: Server failed concurrent client run after premature REMOVE_FLOW." >&2
            cat "${TMP_DIR}/client2.log" >&2
            exit 1
        fi

        if ! perl -ne '$ok = 1 if /NETPERFMETER_REMOVE_FLOW received while measurement is still running/; END { exit($ok ? 0 : 1) }' "${TMP_DIR}/server.log"; then
            echo "FAIL: Expected premature REMOVE_FLOW warning in server.log:" >&2
            cat "${TMP_DIR}/server.log" >&2
            exit 1
        fi

        # Send SIGINT to passive server WHILE Client 1's stalled download (incl. 2-stream SCTP)
        # is still active & blocked in send(), exercising FlowManager::~FlowManager() exit teardown
        kill -INT "${SERVER_PID}" 2>/dev/null || true
        _srv_wait=0
        while [ "${_srv_wait}" -lt 6 ]; do
            if ! kill -0 "${SERVER_PID}" 2>/dev/null; then
                break
            fi
            sleep 1
            _srv_wait=$((_srv_wait + 1))
        done
        if kill -0 "${SERVER_PID}" 2>/dev/null; then
            echo "FAIL: Passive server deadlocked in FlowManager::~FlowManager() on SIGINT while download sendbuf was full!" >&2
            cat "${TMP_DIR}/server.log" >&2
            kill -9 "${SERVER_PID}" 2>/dev/null || true
            wait "${SERVER_PID}" 2>/dev/null || true
            SERVER_PID=""
            exit 1
        fi
        stop_and_check_server

        kill -9 "${CLIENT_PID}" 2>/dev/null || true
        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""
        ;;

    # 12. Active control-channel stall recovery: dropped STOP ACK, partial ACK TLV, or truncated RESULTS download
    control_stop_ack_blackhole_timeout|control_partial_ack_timeout|control_truncated_results_download_timeout)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        perl -MIO::Socket::IP -MIO::Select -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $fault_mode, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport) = @ARGV;

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            my $data_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $data_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "data listen: $!";

            $ctrl_srv->blocking(0);
            $data_srv->blocking(0);

            my $sel = IO::Select->new($ctrl_srv, $data_srv);
            my (%peer, %is_cli_ctrl, %is_srv_ctrl, %cli_buf, %srv_buf, %srv_seen_stop, @stalled_open);

            while (1) {
                for my $fh ($sel->can_read(0.05)) {
                    if ($fh == $ctrl_srv || $fh == $data_srv) {
                        my $is_c = ($fh == $ctrl_srv) ? 1 : 0;
                        my $cli = $fh->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host,
                            PeerPort => ($is_c ? $ctrl_tport : $data_tport),
                            Proto    => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        $cli->blocking(0);
                        $dst->blocking(0);
                        $peer{$k}  = [$cli, $dst, $dk];
                        $peer{$dk} = [$dst, $cli, $k];
                        if ($is_c) {
                            $is_cli_ctrl{$k}  = 1;
                            $is_srv_ctrl{$dk} = 1;
                            $cli_buf{$k}      = "";
                            $srv_buf{$dk}     = "";
                        }
                        $sel->add($cli, $dst);
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $buf = "";
                        my $n = sysread($src_s, $buf, 65536);
                        if (!defined($n) || $n <= 0) {
                            $sel->remove($src_s, $dst_s);
                            delete $peer{$k}; delete $peer{$dk};
                            delete $is_cli_ctrl{$k}; delete $is_srv_ctrl{$k};
                            delete $is_cli_ctrl{$dk}; delete $is_srv_ctrl{$dk};
                            delete $cli_buf{$k}; delete $srv_buf{$k};
                            delete $srv_seen_stop{$k}; delete $srv_seen_stop{$dk};
                            close($src_s); close($dst_s);
                            next;
                        }

                        if ($is_cli_ctrl{$k}) {
                            $cli_buf{$k} .= $buf;
                            my $saw_stop = 0;
                            while (length($cli_buf{$k}) >= 4) {
                                my ($mtype, $mflags, $mlen) = unpack("CCn", substr($cli_buf{$k}, 0, 4));
                                last if $mlen < 4 || length($cli_buf{$k}) < $mlen;
                                substr($cli_buf{$k}, 0, $mlen, "");
                                if ($mtype == 0x07) { # NETPERFMETER_STOP
                                    $saw_stop = 1;
                                }
                            }
                            if ($saw_stop && $fault_mode eq "control_stop_ack_blackhole_timeout") {
                                # Drop STOP and hold client TCP control socket open without FIN/RST
                                $sel->remove($src_s, $dst_s);
                                delete $peer{$k}; delete $peer{$dk};
                                push @stalled_open, $src_s;
                                close($dst_s);
                                next;
                            }
                            if ($saw_stop) {
                                $srv_seen_stop{$dk} = 1;
                            }
                        }
                        elsif ($is_srv_ctrl{$k} && $srv_seen_stop{$k}) {
                            $srv_buf{$k} .= $buf;
                            if ($fault_mode eq "control_partial_ack_timeout") {
                                next if length($srv_buf{$k}) < 8;
                                # Forward only 8 of 24 bytes of NETPERFMETER_ACKNOWLEDGE, then stall
                                my $partial = substr($srv_buf{$k}, 0, 8);
                                syswrite($dst_s, $partial, length($partial));
                                $sel->remove($src_s, $dst_s);
                                delete $peer{$k}; delete $peer{$dk};
                                push @stalled_open, $dst_s;
                                close($src_s);
                                next;
                            }
                            elsif ($fault_mode eq "control_truncated_results_download_timeout") {
                                next if length($srv_buf{$k}) < 24;
                                # Forward 24-byte STOP ACK + 1 non-EOF RESULTS chunk (20B)
                                # + 8 of 20 bytes of a second RESULTS chunk, then stall
                                my $ack         = substr($srv_buf{$k}, 0, 24);
                                my $chunk1      = pack("CCn", 0x08, 0x00, 20) . "0123456789ABCDEF";
                                my $chunk2_half = pack("CCn", 0x08, 0x01, 20) . "0123";
                                my $out         = $ack . $chunk1 . $chunk2_half;
                                syswrite($dst_s, $out, length($out));
                                $sel->remove($src_s, $dst_s);
                                delete $peer{$k}; delete $peer{$dk};
                                push @stalled_open, $dst_s;
                                close($src_s);
                                next;
                            }
                        }

                        my $off = 0;
                        while ($off < length($buf)) {
                            my $w = syswrite($dst_s, $buf, length($buf) - $off, $off);
                            last unless defined $w;
                            $off += $w;
                        }
                    }
                }
            }
        ' "${ADDRESS}" "${SCENARIO}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        # Control timeout = 1000ms * 2 = 2000ms -> client must time out and exit cleanly in ~3s
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            --control-hbinterval 1000 --control-hbassocmaxrtx 2 \
            -runtime=1 \
            -scalar="${TMP_DIR}/out.sca" \
            -vector="${TMP_DIR}/out.vec" \
            -tcp const10:const500:const10:const500 \
            >"${TMP_DIR}/client.log" 2>&1 &
        CLIENT_PID=$!

        _waited=0
        while kill -0 "${CLIENT_PID}" 2>/dev/null; do
            if [ "${_waited}" -ge 8 ]; then
                echo "FAIL: Active client stalled in ${SCENARIO} instead of timing out!" >&2
                cat "${TMP_DIR}/client.log" >&2
                kill -9 "${CLIENT_PID}" 2>/dev/null || true
                wait "${CLIENT_PID}" 2>/dev/null || true
                CLIENT_PID=""
                exit 1
            fi
            sleep 1
            _waited=$((_waited + 1))
        done

        CLIENT_RC=0
        wait "${CLIENT_PID}" || CLIENT_RC=$?
        CLIENT_PID=""
        check_clean_client_failure "${CLIENT_RC}"

        if ! perl -ne '$ok = 1 if /Timeout \(2000 ms\) waiting for NETPERFMETER_/; END { exit($ok ? 0 : 1) }' "${TMP_DIR}/client.log"; then
            echo "FAIL: Expected 2000 ms control timeout warning in client.log:" >&2
            cat "${TMP_DIR}/client.log" >&2
            exit 1
        fi

        # Verify passive server remained healthy and serves a follow-up session
        CLIENT2_RC=0
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -runtime=1 -scalar="${TMP_DIR}/ok.sca" \
            -tcp const10:const500:const10:const500 \
            >"${TMP_DIR}/client2.log" 2>&1 || CLIENT2_RC=$?

        if [ "${CLIENT2_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/ok-passive.sca" ]; then
            echo "FAIL: Passive server failed follow-up session after ${SCENARIO} (rc=${CLIENT2_RC})." >&2
            cat "${TMP_DIR}/client2.log" >&2 || true
            exit 1
        fi

        stop_and_check_server
        ;;


    # 13. Passive uploadOutputFile() must not freeze mainLoop() when a downloading client stalls
    passive_upload_results_stalled_client)
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -no-control-over-quic \
            --control-hbinterval 1000 --control-hbassocmaxrtx 2 \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "tcp" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Lossless non-blocking TCP relay (with write-buffering, TCP backpressure, and
        # SIGPIPE ignored so smaller macOS/NetBSD socket buffers never drop TLV bytes):
        # sets SO_RCVBUF=4096 BEFORE connect() on the server-facing control socket ($dst)
        # and stops reading from $dst once NETPERFMETER_REMOVE_FLOW (0x03) is flushed so
        # the server's send buffer fills inside uploadOutputFile().
        perl -MErrno=EAGAIN,EWOULDBLOCK,EINTR -MIO::Handle -MIO::Socket::IP -MIO::Select -MSocket=AF_INET,AF_INET6,SOCK_STREAM,SOL_SOCKET,SO_RCVBUF,sockaddr_in,sockaddr_in6,inet_aton,inet_pton -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $data_lport, $data_tport, $ctrl_lport, $ctrl_tport, $stalled_flag) = @ARGV;
            my $is_v6 = ($host =~ /:/);

            my $ctrl_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $ctrl_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            my $data_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $data_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "data listen: $!";

            $ctrl_srv->blocking(0);
            $data_srv->blocking(0);

            my $rsel = IO::Select->new($ctrl_srv, $data_srv);
            my $wsel = IO::Select->new();
            my (%peer, %outbuf, %eof_in, %eof_out, %is_cli_ctrl, %cli_buf, %stall_after_flush, @stalled_open);

            my $close_pair = sub {
                my ($id) = @_;
                return unless exists $peer{$id};
                my ($s1, $s2, $oid) = @{$peer{$id}};
                $rsel->remove($s1, $s2);
                $wsel->remove($s1, $s2);
                delete $peer{$id};              delete $peer{$oid};
                delete $outbuf{$id};            delete $outbuf{$oid};
                delete $eof_in{$id};            delete $eof_in{$oid};
                delete $eof_out{$id};           delete $eof_out{$oid};
                delete $is_cli_ctrl{$id};       delete $is_cli_ctrl{$oid};
                delete $cli_buf{$id};           delete $cli_buf{$oid};
                delete $stall_after_flush{$id}; delete $stall_after_flush{$oid};
                close($s1);
                close($s2);
            };

            my $freeze_stalled_pair = sub {
                my ($dk) = @_;
                return unless exists $peer{$dk};
                my ($dst_s, $src_s, $k) = @{$peer{$dk}};
                $rsel->remove($src_s, $dst_s);
                $wsel->remove($src_s, $dst_s);
                delete $peer{$k};               delete $peer{$dk};
                delete $outbuf{$k};             delete $outbuf{$dk};
                delete $is_cli_ctrl{$k};        delete $cli_buf{$k};
                delete $stall_after_flush{$dk};
                push @stalled_open, $src_s, $dst_s;
                if (open(my $sf, ">", $stalled_flag)) { print $sf "1\n"; close($sf); }
            };

            my $flush_out = sub {
                my ($dk) = @_;
                return unless exists $peer{$dk};
                my ($dst_s, $src_s, $k) = @{$peer{$dk}};
                while (length($outbuf{$dk}) > 0) {
                    my $w = syswrite($dst_s, $outbuf{$dk});
                    if (defined($w) && $w > 0) {
                        substr($outbuf{$dk}, 0, $w, "");
                    }
                    elsif (!defined($w) && ($!{EAGAIN} || $!{EWOULDBLOCK} || $!{EINTR})) {
                        last;
                    }
                    else {
                        $close_pair->($dk);
                        return;
                    }
                }
                return unless exists $peer{$dk};
                if (length($outbuf{$dk}) > 0) {
                    $rsel->remove($src_s);
                    $wsel->add($dst_s);
                }
                else {
                    $wsel->remove($dst_s);
                    if ($stall_after_flush{$dk}) {
                        $freeze_stalled_pair->($dk);
                        return;
                    }
                    if ($eof_in{$k} && !$eof_out{$dk}) {
                        shutdown($dst_s, 1);
                        $eof_out{$dk} = 1;
                        if ($eof_out{$k}) {
                            $close_pair->($dk);
                        }
                    }
                    elsif (!$eof_in{$k}) {
                        $rsel->add($src_s);
                    }
                }
            };

            while (1) {
                my ($rready, $wready) = IO::Select->select($rsel, $wsel, undef, 0.05);

                for my $fh (@{$wready || []}) {
                    my $dk = fileno($fh);
                    next unless defined($dk) && exists($peer{$dk});
                    $flush_out->($dk);
                }

                for my $fh (@{$rready || []}) {
                    if ($fh == $ctrl_srv || $fh == $data_srv) {
                        my $is_c = ($fh == $ctrl_srv) ? 1 : 0;
                        my $cli = $fh->accept();
                        next unless $cli;
                        my $dst;
                        if ($is_c) {
                            # Set SO_RCVBUF=4096 BEFORE connect() so SYN advertises tiny rwnd!
                            my $fam = $is_v6 ? AF_INET6 : AF_INET;
                            socket($dst, $fam, SOCK_STREAM, 0) or do { close($cli); next; };
                            setsockopt($dst, SOL_SOCKET, SO_RCVBUF, pack("i", 4096));
                            my $saddr = $is_v6 ? sockaddr_in6($ctrl_tport, inet_pton(AF_INET6, $host))
                                               : sockaddr_in($ctrl_tport, inet_aton($host));
                            if (!connect($dst, $saddr)) {
                                close($cli); close($dst); next;
                            }
                        } else {
                            $dst = IO::Socket::IP->new(
                                PeerHost => $host, PeerPort => $data_tport, Proto => "tcp",
                                GetAddrInfoFlags => 0
                            );
                            if (!$dst) { close($cli); next; }
                        }
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        IO::Handle::blocking($cli, 0);
                        IO::Handle::blocking($dst, 0);
                        $peer{$k}    = [$cli, $dst, $dk];
                        $peer{$dk}   = [$dst, $cli, $k];
                        $outbuf{$k}  = "";
                        $outbuf{$dk} = "";
                        if ($is_c) {
                            $is_cli_ctrl{$k} = 1;
                            $cli_buf{$k}     = "";
                        }
                        $rsel->add($cli, $dst);
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $buf = "";
                        my $n = sysread($src_s, $buf, 65536);
                        if (!defined($n)) {
                            next if ($!{EAGAIN} || $!{EWOULDBLOCK} || $!{EINTR});
                            $close_pair->($k);
                            next;
                        }
                        if ($n == 0) {
                            $eof_in{$k} = 1;
                            $rsel->remove($src_s);
                            $flush_out->($dk);
                            next;
                        }

                        if ($is_cli_ctrl{$k}) {
                            $cli_buf{$k} .= $buf;
                            while (length($cli_buf{$k}) >= 4) {
                                my ($mtype, $mflags, $mlen) = unpack("CCn", substr($cli_buf{$k}, 0, 4));
                                last if $mlen < 4 || length($cli_buf{$k}) < $mlen;
                                substr($cli_buf{$k}, 0, $mlen, "");
                                if ($mtype == 0x03) { # NETPERFMETER_REMOVE_FLOW
                                    $stall_after_flush{$dk} = 1;
                                    $rsel->remove($src_s, $dst_s);
                                }
                            }
                        }

                        $outbuf{$dk} .= $buf;
                        $flush_out->($dk);
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" "${TMP_DIR}/upload_stalled.flag" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${PROXY_CTRL_PORT}" "tcp" 5; then
            exit 1
        fi

        # Saturated small-frame TCP run generates multi-MB plain per-flow .vec lines in 1s,
        # overflowing SO_SNDBUF during REMOVE_FLOW uploadOutputFile()!
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-tcp \
            --control-hbinterval 1000 --control-hbassocmaxrtx 4 \
            -runtime=1 \
            -scalar="${TMP_DIR}/c1.sca" \
            -vector="${TMP_DIR}/c1.vec" \
            -tcp const0:const48:const0:const0 \
            >"${TMP_DIR}/client1.log" 2>&1 &
        CLIENT_PID=$!

        _w=0
        while [ ! -f "${TMP_DIR}/upload_stalled.flag" ] && [ "${_w}" -lt 80 ]; do
            perl -e 'select(undef, undef, undef, 0.1);'
            _w=$((_w + 1))
        done
        if [ ! -f "${TMP_DIR}/upload_stalled.flag" ]; then
            echo "FAIL: Client 1 did not reach NETPERFMETER_REMOVE_FLOW within 8s." >&2
            cat "${TMP_DIR}/client1.log" >&2
            if [ -s "${TMP_DIR}/relay.log" ]; then
                echo "--- Relay Log ---" >&2
                cat "${TMP_DIR}/relay.log" >&2
            fi
            exit 1
        fi
        perl -e 'select(undef, undef, undef, 0.2);'

        # Client 2 connects directly while Client 1's vector upload is stalled;
        # on an unpatched server, mainLoop() is blocked inside ext_send() and Client 2 hangs!
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -runtime=1 -scalar="${TMP_DIR}/c2.sca" \
            -tcp const10:const500:const10:const500 \
            >"${TMP_DIR}/client2.log" 2>&1 &
        CLIENT2_PID=$!

        _c2_wait=0
        while kill -0 "${CLIENT2_PID}" 2>/dev/null; do
            if [ "${_c2_wait}" -ge 8 ]; then
                echo "FAIL: Passive mainLoop() stalled during result upload to a stalled client!" >&2
                cat "${TMP_DIR}/server.log" >&2
                kill -9 "${CLIENT2_PID}" 2>/dev/null || true
                wait "${CLIENT2_PID}" 2>/dev/null || true
                CLIENT2_PID=""
                exit 1
            fi
            sleep 1
            _c2_wait=$((_c2_wait + 1))
        done

        CLIENT2_RC=0
        wait "${CLIENT2_PID}" || CLIENT2_RC=$?
        CLIENT2_PID=""
        if [ "${CLIENT2_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/c2-passive.sca" ]; then
            echo "FAIL: Concurrent Client 2 failed while Client 1 upload was stalled (rc=${CLIENT2_RC})." >&2
            cat "${TMP_DIR}/client2.log" >&2
            exit 1
        fi

        kill -9 "${CLIENT_PID}" 2>/dev/null || true
        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""

        stop_and_check_server
        ;;

    # 14. Half-open QUIC handshake (valid Initial forwarded, Finished dropped) must not stall mainLoop()
    passive_quic_half_open_handshake_nonblocking)
        generate_ca_and_certs "qho"

        # Use --control-hbinterval 0 so max_idle_timeout=0 (matching passive QUIC data sockets);
        # without a bounded handshake timeout, quicServerHandshake() blocks mainLoop() indefinitely!
        "${NETPERFMETER}" "${PORT}" -control-over-tcp -no-control-over-sctp -control-over-quic \
            --control-hbinterval 0 \
            --tls-key "${TMP_DIR}/qho_srv.key" \
            --tls-cert "${TMP_DIR}/qho_srv.crt" \
            --tls-ca "${TMP_DIR}/qho_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "quic" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # UDP relay forwards ONLY the first UDP datagram (valid QUIC Initial + ClientHello)
        # from Client 1 to the server's QUIC control port, then blackholes all packets
        # while keeping sockets open so the server enters quicServerHandshake(newSD) and stalls!
        perl -MIO::Socket::IP -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $lport, $tport, $ready_file, $fwd_file) = @ARGV;
            my $srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $lport, Proto => "udp", ReuseAddr => 1,
                GetAddrInfoFlags => 0
            ) or die "udp listen: $!";
            my $up = IO::Socket::IP->new(
                PeerHost => $host, PeerPort => $tport, Proto => "udp",
                GetAddrInfoFlags => 0
            ) or die "udp upstream: $!";

            if (open(my $rf, ">", $ready_file)) { print $rf "1\n"; close($rf); }

            my $buf = "";
            my $sender = recv($srv, $buf, 65536, 0);
            if (defined $sender) {
                send($up, $buf, 0);
                if (open(my $ff, ">", $fwd_file)) { print $ff "1\n"; close($ff); }
            }
            # Blackhole all subsequent packets without closing sockets (no ICMP unreachable)
            sleep 30;
        ' "${ADDRESS}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" "${TMP_DIR}/qho_ready.flag" "${TMP_DIR}/qho_fwd.flag" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        _w=0
        while [ ! -f "${TMP_DIR}/qho_ready.flag" ] && [ "${_w}" -lt 50 ]; do
            perl -e 'select(undef, undef, undef, 0.1);'
            _w=$((_w + 1))
        done

        # Client 1 sends a real QUIC Initial (ClientHello) via the one-packet UDP relay
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-quic \
            --control-hbinterval 5000 --control-hbassocmaxrtx 1 \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qho_ca.crt" \
            --tls-key "${TMP_DIR}/qho_cli.key" \
            --tls-cert "${TMP_DIR}/qho_cli.crt" \
            -runtime=1 -quic const10:const500:const10:const500 \
            >"${TMP_DIR}/client1.log" 2>&1 &
        CLIENT_PID=$!

        _w=0
        while [ ! -f "${TMP_DIR}/qho_fwd.flag" ] && [ "${_w}" -lt 50 ]; do
            perl -e 'select(undef, undef, undef, 0.1);'
            _w=$((_w + 1))
        done
        perl -e 'select(undef, undef, undef, 0.2);'

        # Client 2 connects directly while the server is inside quicServerHandshake() for Client 1;
        # if quicServerHandshake() blocks mainLoop() > 8s, Client 2 stalls and fails!
        "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-quic \
            --control-hbinterval 5000 --control-hbassocmaxrtx 2 \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qho_ca.crt" \
            --tls-key "${TMP_DIR}/qho_cli.key" \
            --tls-cert "${TMP_DIR}/qho_cli.crt" \
            -runtime=1 -scalar="${TMP_DIR}/qho.sca" \
            -quic const10:const500:const10:const500 \
            >"${TMP_DIR}/client2.log" 2>&1 &
        CLIENT2_PID=$!

        _c2_wait=0
        while kill -0 "${CLIENT2_PID}" 2>/dev/null; do
            if [ "${_c2_wait}" -ge 8 ]; then
                echo "FAIL: Passive mainLoop() stalled inside half-open quicServerHandshake()!" >&2
                cat "${TMP_DIR}/server.log" >&2
                cat "${TMP_DIR}/client2.log" >&2
                kill -9 "${CLIENT2_PID}" 2>/dev/null || true
                wait "${CLIENT2_PID}" 2>/dev/null || true
                CLIENT2_PID=""
                exit 1
            fi
            sleep 1
            _c2_wait=$((_c2_wait + 1))
        done

        CLIENT2_RC=0
        wait "${CLIENT2_PID}" || CLIENT2_RC=$?
        CLIENT2_PID=""
        if [ "${CLIENT2_RC}" -ne 0 ] || [ ! -s "${TMP_DIR}/qho-passive.sca" ]; then
            echo "FAIL: Concurrent QUIC Client 2 failed during half-open QUIC handshake (rc=${CLIENT2_RC})." >&2
            cat "${TMP_DIR}/client2.log" >&2
            exit 1
        fi

        kill -9 "${CLIENT_PID}" 2>/dev/null || true
        wait "${CLIENT_PID}" 2>/dev/null || true
        CLIENT_PID=""

        stop_and_check_server
        ;;


    # 15. Active CLI flow-specification & multi-stream mismatch validation must fail BEFORE opening control connections
    active_flowspec_validated_before_connect)
        # Listen on CONTROL_PORT and write ctrl_touched.flag if any client attempts to connect
        perl -MIO::Socket::IP -e '
            use strict;
            use warnings;
            my ($host, $port, $ready_file, $touched_file) = @ARGV;
            my $srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $port,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "ctrl listen: $!";
            if (open(my $rf, ">", $ready_file)) { print $rf "1\n"; close($rf); }
            my $cli = $srv->accept();
            if ($cli) {
                if (open(my $tf, ">", $touched_file)) { print $tf "1\n"; close($tf); }
                close($cli);
            }
        ' "${ADDRESS}" "${CONTROL_PORT}" "${TMP_DIR}/ctrl_ready.flag" "${TMP_DIR}/ctrl_touched.flag" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        _w=0
        while [ ! -f "${TMP_DIR}/ctrl_ready.flag" ] && [ "${_w}" -lt 50 ]; do
            perl -e 'select(undef, undef, undef, 0.1);'
            _w=$((_w + 1))
        done
        if [ ! -f "${TMP_DIR}/ctrl_ready.flag" ]; then
            echo "FAIL: Test control listener failed to start on ${ADDRESS}:${CONTROL_PORT}." >&2
            cat "${TMP_DIR}/relay.log" >&2
            exit 1
        fi

        run_expect_early_cli_error() {
            _desc="$1"
            _regex="$2"
            shift 2
            _rc=0
            "$@" >"${TMP_DIR}/client.log" 2>&1 || _rc=$?
            check_clean_client_failure "${_rc}"
            if [ -f "${TMP_DIR}/ctrl_touched.flag" ]; then
                echo "FAIL: Active client connected to control port before rejecting ${_desc}!" >&2
                cat "${TMP_DIR}/client.log" >&2
                exit 1
            fi
            if ! perl -ne 'BEGIN { $rx = shift @ARGV; $ok = 0 } $ok = 1 if /$rx/; END { exit($ok ? 0 : 1) }' "${_regex}" "${TMP_DIR}/client.log"; then
                echo "FAIL: Expected '${_regex}' for ${_desc}, got:" >&2
                cat "${TMP_DIR}/client.log" >&2
                exit 1
            fi
        }

        # 15a. Duplicate Flow ID across two TCP flows
        run_expect_early_cli_error "duplicate Flow ID" \
            "ERROR: Flow ID 7 is used twice" \
            "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -tcp default:id=7 -tcp default:id=7

        # 15b. Valid first flow + invalid option on second flow
        run_expect_early_cli_error "invalid option on second flow" \
            'ERROR: Bad probability for "ordered" option' \
            "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -tcp default -tcp default:ordered=2.5

        # 15c. Multi-stream SCTP Traffic Class / Flow Label / Heartbeat mismatches
        run_expect_early_cli_error "SCTP multi-stream tc mismatch" \
            "ERROR: Different Traffic Class settings" \
            "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -sctp default:tc=EF default:tc=AF21

        run_expect_early_cli_error "SCTP multi-stream fl mismatch" \
            "ERROR: Different Flow Label settings" \
            "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -sctp default:fl=0x12345 default:fl=auto

        run_expect_early_cli_error "SCTP multi-stream hbinterval mismatch" \
            "ERROR: Different heartbeat/keep-alive settings" \
            "${NETPERFMETER}" "${TARGET}:${PORT}" -control-over-tcp \
            -sctp default:hbinterval=5000 default:hbinterval=10000
        ;;

    # 16. Multi-chunk result upload over QUIC control Stream 0 exceeding 256 KiB initial MAX_STREAM_DATA
    quic_ctrl_large_results_upload)
        generate_ca_and_certs "qlrg"

        "${NETPERFMETER}" "${PORT}" -no-control-over-tcp -no-control-over-sctp -control-over-quic \
            --tls-key "${TMP_DIR}/qlrg_srv.key" \
            --tls-cert "${TMP_DIR}/qlrg_srv.crt" \
            --tls-ca "${TMP_DIR}/qlrg_ca.crt" \
            >"${TMP_DIR}/server.log" 2>&1 &
        SERVER_PID=$!

        if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "quic" 5; then
            exit 1
        fi
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "tcp" 5; then
            exit 1
        fi

        PROXY_BASE_PORT=$((PORT + 4))
        PROXY_CTRL_PORT=$((PROXY_BASE_PORT + 1))

        # Add a 30 ms Client->Server delay on QUIC control UDP packets (matching a real
        # WAN RTT) while forwarding TCP data directly: without this delay, loopback
        # (~15 us RTT) lets the client return MAX_STREAM_DATA before uploadOutputFile()
        # fills lxin/quic's 256 KiB initial max_stream_data_bidi_local window (~0.8 ms).
        perl -MErrno=EAGAIN,EWOULDBLOCK,EINTR -MIO::Handle -MIO::Select -MIO::Socket::IP -MTime::HiRes=time -e '
            use strict;
            use warnings;

            $SIG{PIPE} = "IGNORE";

            my ($host, $tcp_lport, $tcp_tport, $udp_lport, $udp_tport, $delay_sec, $ready_file) = @ARGV;

            my $tcp_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $tcp_lport,
                Proto => "tcp", Listen => 5, ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "tcp listen: $!";
            my $udp_srv = IO::Socket::IP->new(
                LocalHost => $host, LocalPort => $udp_lport,
                Proto => "udp", ReuseAddr => 1, GetAddrInfoFlags => 0
            ) or die "udp listen: $!";

            IO::Handle::blocking($tcp_srv, 0);
            IO::Handle::blocking($udp_srv, 0);

            if (open(my $rf, ">", $ready_file)) { print $rf "1\n"; close($rf); }

            my $rsel = IO::Select->new($tcp_srv, $udp_srv);
            my $wsel = IO::Select->new();
            my (%peer, %outbuf, %eof_in, %eof_out);
            my (%cli_to_up, %up_to_cli, @c2s_queue);

            my $close_pair = sub {
                my ($id) = @_;
                return unless exists $peer{$id};
                my ($s1, $s2, $oid) = @{$peer{$id}};
                $rsel->remove($s1, $s2);
                $wsel->remove($s1, $s2);
                delete $peer{$id};    delete $peer{$oid};
                delete $outbuf{$id};  delete $outbuf{$oid};
                delete $eof_in{$id};  delete $eof_in{$oid};
                delete $eof_out{$id}; delete $eof_out{$oid};
                close($s1);
                close($s2);
            };

            my $flush_out = sub {
                my ($dk) = @_;
                return unless exists $peer{$dk};
                my ($dst_s, $src_s, $k) = @{$peer{$dk}};
                while (length($outbuf{$dk}) > 0) {
                    my $w = syswrite($dst_s, $outbuf{$dk});
                    if (defined($w) && $w > 0) {
                        substr($outbuf{$dk}, 0, $w, "");
                    }
                    elsif (!defined($w) && ($!{EAGAIN} || $!{EWOULDBLOCK} || $!{EINTR})) {
                        last;
                    }
                    else {
                        $close_pair->($dk);
                        return;
                    }
                }
                return unless exists $peer{$dk};
                if (length($outbuf{$dk}) > 0) {
                    $rsel->remove($src_s);
                    $wsel->add($dst_s);
                }
                else {
                    $wsel->remove($dst_s);
                    if ($eof_in{$k} && !$eof_out{$dk}) {
                        shutdown($dst_s, 1);
                        $eof_out{$dk} = 1;
                        if ($eof_out{$k}) {
                            $close_pair->($dk);
                        }
                    }
                    elsif (!$eof_in{$k}) {
                        $rsel->add($src_s);
                    }
                }
            };

            while (1) {
                my $now = time();
                my $timeout = 0.05;
                if (@c2s_queue) {
                    my $rem = $c2s_queue[0][0] - $now;
                    $timeout = ($rem <= 0) ? 0 : (($rem < $timeout) ? $rem : $timeout);
                }

                my ($rready, $wready) = IO::Select->select($rsel, $wsel, undef, $timeout);
                $now = time();

                while (@c2s_queue && $c2s_queue[0][0] <= $now) {
                    my ($due, $up_s, $pkt) = @{shift @c2s_queue};
                    send($up_s, $pkt, 0);
                }

                for my $fh (@{$wready || []}) {
                    my $dk = fileno($fh);
                    next unless defined($dk) && exists($peer{$dk});
                    $flush_out->($dk);
                }

                for my $fh (@{$rready || []}) {
                    if ($fh == $udp_srv) {
                        my $buf = "";
                        my $sender = recv($udp_srv, $buf, 65536, 0);
                        next unless defined $sender;
                        my $up = $cli_to_up{$sender};
                        if (!$up) {
                            $up = IO::Socket::IP->new(
                                PeerHost => $host, PeerPort => $udp_tport,
                                Proto => "udp", GetAddrInfoFlags => 0
                            ) or next;
                            IO::Handle::blocking($up, 0);
                            $cli_to_up{$sender}     = $up;
                            $up_to_cli{fileno($up)} = [$up, $sender];
                            $rsel->add($up);
                        }
                        push @c2s_queue, [time() + $delay_sec, $up, $buf];
                    }
                    elsif (defined(fileno($fh)) && exists($up_to_cli{fileno($fh)})) {
                        my ($up_s, $cli_addr) = @{$up_to_cli{fileno($fh)}};
                        my $buf = "";
                        my $s = recv($up_s, $buf, 65536, 0);
                        next unless defined $s;
                        send($udp_srv, $buf, 0, $cli_addr);
                    }
                    elsif ($fh == $tcp_srv) {
                        my $cli = $tcp_srv->accept();
                        next unless $cli;
                        my $dst = IO::Socket::IP->new(
                            PeerHost => $host, PeerPort => $tcp_tport,
                            Proto => "tcp", GetAddrInfoFlags => 0
                        );
                        if (!$dst) { close($cli); next; }
                        my ($k, $dk) = (fileno($cli), fileno($dst));
                        IO::Handle::blocking($cli, 0);
                        IO::Handle::blocking($dst, 0);
                        $peer{$k}    = [$cli, $dst, $dk];
                        $peer{$dk}   = [$dst, $cli, $k];
                        $outbuf{$k}  = "";
                        $outbuf{$dk} = "";
                        $rsel->add($cli, $dst);
                    }
                    else {
                        my $k = fileno($fh);
                        next unless defined($k) && exists($peer{$k});
                        my ($src_s, $dst_s, $dk) = @{$peer{$k}};
                        my $buf = "";
                        my $n = sysread($src_s, $buf, 65536);
                        if (!defined($n)) {
                            next if ($!{EAGAIN} || $!{EWOULDBLOCK} || $!{EINTR});
                            $close_pair->($k);
                            next;
                        }
                        if ($n == 0) {
                            $eof_in{$k} = 1;
                            $rsel->remove($src_s);
                            $flush_out->($dk);
                            next;
                        }
                        $outbuf{$dk} .= $buf;
                        $flush_out->($dk);
                    }
                }
            }
        ' "${ADDRESS}" "${PROXY_BASE_PORT}" "${PORT}" "${PROXY_CTRL_PORT}" "${CONTROL_PORT}" "0.030" "${TMP_DIR}/qlrg_proxy.ready" \
            >"${TMP_DIR}/relay.log" 2>&1 &
        RELAY_PID=$!

        _w=0
        while [ ! -f "${TMP_DIR}/qlrg_proxy.ready" ] && [ "${_w}" -lt 50 ]; do
            perl -e 'select(undef, undef, undef, 0.1);'
            _w=$((_w + 1))
        done
        if [ ! -f "${TMP_DIR}/qlrg_proxy.ready" ]; then
            echo "FAIL: QUIC delay relay did not start within 5s." >&2
            cat "${TMP_DIR}/relay.log" >&2
            exit 1
        fi

        # ~12,000 frames/s for 1s produces ~950 KiB (>3.5x the 256 KiB initial
        # max_stream_data_bidi_local window) without excessive multi-MB upload time
        CLIENT_RC=0
        "${NETPERFMETER}" "${TARGET}:${PROXY_BASE_PORT}" -control-over-quic \
            --tls-hostname localhost \
            --tls-ca "${TMP_DIR}/qlrg_ca.crt" \
            --tls-key "${TMP_DIR}/qlrg_cli.key" \
            --tls-cert "${TMP_DIR}/qlrg_cli.crt" \
            -runtime=1 \
            -scalar="${TMP_DIR}/qlrg.sca" \
            -vector="${TMP_DIR}/qlrg.vec" \
            -tcp const12000:const48:const0:const0 \
            >"${TMP_DIR}/client.log" 2>&1 || CLIENT_RC=$?

        if [ "${CLIENT_RC}" -ne 0 ]; then
            echo "FAIL: Active client failed downloading >256 KiB results over QUIC control (rc=${CLIENT_RC}):" >&2
            cat "${TMP_DIR}/client.log" >&2
            echo "--- Server Log ---" >&2
            cat "${TMP_DIR}/server.log" >&2
            exit 1
        fi

        FLOW_VEC="${TMP_DIR}/qlrg-passive-00000000-0000.vec"
        if [ ! -s "${FLOW_VEC}" ]; then
            echo "FAIL: Missing downloaded passive flow vector file over QUIC control:" >&2
            cat "${TMP_DIR}/client.log" >&2
            cat "${TMP_DIR}/server.log" >&2
            exit 1
        fi
        VEC_BYTES=$(wc -c <"${FLOW_VEC}" | tr -d ' ')
        if [ "${VEC_BYTES}" -le 262144 ]; then
            echo "FAIL: Expected >262144 bytes (>256 KiB) to exceed QUIC initial max_stream_data_bidi_local, got ${VEC_BYTES}." >&2
            exit 1
        fi

        stop_and_check_server
        ;;

    *)
        echo "FAIL: Unknown scenario '${SCENARIO}'" >&2
        exit 1
        ;;
esac

echo "PASS: Edge case test (${SCENARIO}) passed."
exit 0
