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
#   test_flow.sh <bin> <port> <addr> <proto> <spec> [format] [runtime] [extra_args...]

set -eu

LC_ALL=C.UTF-8
LANGUAGE=C
export LC_ALL LANGUAGE

NETPERFMETER="${1:-netperfmeter}"
PORT="${2:-25000}"
ADDRESS="${3:-127.0.0.1}"
PROTOCOL="${4:-tcp}"
SPEC="${5:-const10:const1000:const10:const1000}"
FORMAT="${6:-plain}"
RUNTIME="${7:-5}"

ENABLE_SCALAR=1
ENABLE_VECTOR=1
ENABLE_MTLS=1
MAX_RETRIES=1
CONTROL_OVER_SCTP=0
CONTROL_OVER_MPTCP=0
CONTROL_OVER_QUIC=0
EXPECTED_FLOWS=1
FLOW_COUNT=1
VERIFY_LOGFILE=0
VERIFY_LOGAPPEND=0
EXPECT_CONFIG=""
SERVER_EXTRA_ARGS=""
GENERAL_EXTRA_ARGS=""
STREAM_ARGS=""
EXTRA_CONN_ARGS=""

ALL_FLOW_PROTOS="${PROTOCOL}"
ALL_FLOW_SPECS="${SPEC}"
LAST_CONN_PROTO="${PROTOCOL}"

# Automatic retry budget for stochastic specs
case "${SPEC}" in
    *exp*|*pareto*|*uniform*|*truncnormal*|*normal*)
        MAX_RETRIES=5
        ;;
esac

if [ "$#" -ge 7 ]; then
    shift 7
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --no-scalar|--without-scalar) ENABLE_SCALAR=0 ;;
            --no-vector|--without-vector) ENABLE_VECTOR=0 ;;
            --no-mtls)                    ENABLE_MTLS=0 ;;
            --retries=*|--max-retries=*)  MAX_RETRIES="${1#*=}" ;;
            --control-over-sctp|-control-over-sctp)   CONTROL_OVER_SCTP=1 ;;
            --control-over-mptcp|-control-over-mptcp) CONTROL_OVER_MPTCP=1 ;;
            --control-over-quic|-control-over-quic)   CONTROL_OVER_QUIC=1 ;;
            --verify-logfile)             VERIFY_LOGFILE=1 ;;
            --verify-logappend)           VERIFY_LOGAPPEND=1 ;;
            --expect-config=*)            EXPECT_CONFIG="${1#*=}" ;;
            --expect-config)              EXPECT_CONFIG="$2"; shift ;;
            --server-arg=*)               SERVER_EXTRA_ARGS="${SERVER_EXTRA_ARGS} ${1#*=}" ;;
            --server-arg)                 SERVER_EXTRA_ARGS="${SERVER_EXTRA_ARGS} $2"; shift ;;
            -N|--count)
                FLOW_COUNT="$2"
                GENERAL_EXTRA_ARGS="${GENERAL_EXTRA_ARGS} $1 $2"
                shift
                ;;
            --count=*)
                FLOW_COUNT="${1#*=}"
                GENERAL_EXTRA_ARGS="${GENERAL_EXTRA_ARGS} $1"
                ;;
            --stream|-stream)
                # Additional stream within the most recently opened association/connection
                _spec="$2"
                ALL_FLOW_PROTOS="${ALL_FLOW_PROTOS};${LAST_CONN_PROTO}"
                ALL_FLOW_SPECS="${ALL_FLOW_SPECS};${_spec}"
                EXPECTED_FLOWS=$((EXPECTED_FLOWS + 1))
                case "${_spec}" in
                    *exp*|*pareto*|*uniform*|*truncnormal*|*normal*)
                        MAX_RETRIES=5
                        ;;
                esac
                if [ -z "${EXTRA_CONN_ARGS}" ]; then
                    STREAM_ARGS="${STREAM_ARGS} ${_spec}"
                else
                    EXTRA_CONN_ARGS="${EXTRA_CONN_ARGS} ${_spec}"
                fi
                shift
                ;;
            -tcp|-mptcp|-udp|-dccp|-sctp|-quic|--tcp|--mptcp|--udp|--dccp|--sctp|--quic|-t|-m|-u|-d|-s|-k)
                # Additional separate transport connection / flow
                case "$1" in
                    -t|-tcp|--tcp)     _proto="tcp"   ;;
                    -m|-mptcp|--mptcp) _proto="mptcp" ;;
                    -u|-udp|--udp)     _proto="udp"   ;;
                    -d|-dccp|--dccp)   _proto="dccp"  ;;
                    -s|-sctp|--sctp)   _proto="sctp"  ;;
                    -k|-quic|--quic)   _proto="quic"  ;;
                esac
                LAST_CONN_PROTO="${_proto}"
                _spec="$2"
                ALL_FLOW_PROTOS="${ALL_FLOW_PROTOS};${_proto}"
                ALL_FLOW_SPECS="${ALL_FLOW_SPECS};${_spec}"
                EXPECTED_FLOWS=$((EXPECTED_FLOWS + 1))
                case "${_spec}" in
                    *exp*|*pareto*|*uniform*|*truncnormal*|*normal*)
                        MAX_RETRIES=5
                        ;;
                esac
                EXTRA_CONN_ARGS="${EXTRA_CONN_ARGS} $1 $2"
                shift
                ;;
            *) GENERAL_EXTRA_ARGS="${GENERAL_EXTRA_ARGS} $1" ;;
        esac
        shift
    done
fi

# Replicate flow specs/protos if -N / --count > 1 was specified
if [ "${FLOW_COUNT}" -gt 1 ]; then
    _base_protos="${ALL_FLOW_PROTOS}"
    _base_specs="${ALL_FLOW_SPECS}"
    _base_flows="${EXPECTED_FLOWS}"
    _rep=1
    while [ "${_rep}" -lt "${FLOW_COUNT}" ]; do
        ALL_FLOW_PROTOS="${ALL_FLOW_PROTOS};${_base_protos}"
        ALL_FLOW_SPECS="${ALL_FLOW_SPECS};${_base_specs}"
        EXPECTED_FLOWS=$((EXPECTED_FLOWS + _base_flows))
        _rep=$((_rep + 1))
    done
fi

CONTROL_PORT=$((PORT + 1))

case "${FORMAT}" in
    gz|gzip)     EXT=".gz" ;;
    bz2|bzip2)   EXT=".bz2" ;;
    xz|lzma)     EXT=".xz" ;;
    zst|zstd)    EXT=".zst" ;;
    plain|none)  EXT="" ;;
    .*)          EXT="${FORMAT}" ;;
    *)           EXT=".${FORMAT}" ;;
esac

case "${ADDRESS}" in
    *:*) TARGET="[${ADDRESS}]" ;;
    *)   TARGET="${ADDRESS}" ;;
esac

parse_mean() {
    _dist="$1"
    perl -e '
        my $d = $ARGV[0] // "0";
        $d =~ s/^\+//;
        if ($d =~ /^const([0-9.]+)/) { print $1; }
        elsif ($d =~ /^uniform([0-9.]+),([0-9.]+)/) { print (($1 + $2) / 2.0); }
        elsif ($d =~ /^exp([0-9.]+)/) { print $1; }
        elsif ($d =~ /^pareto([0-9.]+),([0-9.]+)/) {
            my ($k, $a) = ($1 + 0, $2 + 0);
            print ($a > 1.0 ? ($a * $k) / ($a - 1.0) : $k);
        }
        elsif ($d =~ /^(?:trunc)?normal([0-9.]+),([0-9.]+)/) { print $1; }
        else { print 0; }
    ' "${_dist}"
}

# Deduce global TX and RX expectations aggregated across ALL flows
GLOBAL_ACTIVE_EXPECT_TX=0
GLOBAL_ACTIVE_EXPECT_RX=0
GLOBAL_ACTIVE_FRAG_TX=0
GLOBAL_ACTIVE_FRAG_RX=0
HAS_DEFAULT_FLOW=0

_specs_rem="${ALL_FLOW_SPECS};"
while [ -n "${_specs_rem}" ]; do
    _fspec="${_specs_rem%%;*}"
    _specs_rem="${_specs_rem#*;}"
    if [ -z "${_fspec}" ]; then
        continue
    fi

    _fields_rem="${_fspec}:"
    _first="${_fields_rem%%:*}"
    _fields_rem="${_fields_rem#*:}"
    _first="${_first:-0}"

    if [ "${_first}" = "default" ]; then
        HAS_DEFAULT_FLOW=1
    else
        _o_size="${_fields_rem%%:*}"
        _fields_rem="${_fields_rem#*:}"
        # Skip incoming frame rate field
        _fields_rem="${_fields_rem#*:}"
        _i_size="${_fields_rem%%:*}"
        _fields_rem="${_fields_rem#*:}"
        _o_size="${_o_size:-0}"
        _i_size="${_i_size:-0}"

        _f_maxmsgsize=0
        while [ -n "${_fields_rem}" ]; do
            _opt="${_fields_rem%%:*}"
            _fields_rem="${_fields_rem#*:}"
            case "${_opt}" in
                maxmsgsize=*) _f_maxmsgsize="${_opt#maxmsgsize=}" ;;
            esac
        done

        # A flow is active if its frame size > 0 (supports both constant/stochastic rate and saturated const0 bulk)
        case "${_o_size}" in
            0|const0) ;;
            *)
                GLOBAL_ACTIVE_EXPECT_TX=1
                if [ "${_f_maxmsgsize}" -gt 0 ] && perl -e "exit(!($(parse_mean "${_o_size}") > ${_f_maxmsgsize}))"; then
                    GLOBAL_ACTIVE_FRAG_TX=1
                fi
                ;;
        esac

        case "${_i_size}" in
            0|const0) ;;
            *)
                GLOBAL_ACTIVE_EXPECT_RX=1
                if [ "${_f_maxmsgsize}" -gt 0 ] && perl -e "exit(!($(parse_mean "${_i_size}") > ${_f_maxmsgsize}))"; then
                    GLOBAL_ACTIVE_FRAG_RX=1
                fi
                ;;
        esac
    fi
done

GLOBAL_PASSIVE_EXPECT_TX="${GLOBAL_ACTIVE_EXPECT_RX}"
GLOBAL_PASSIVE_EXPECT_RX="${GLOBAL_ACTIVE_EXPECT_TX}"
GLOBAL_PASSIVE_FRAG_TX="${GLOBAL_ACTIVE_FRAG_RX}"
GLOBAL_PASSIVE_FRAG_RX="${GLOBAL_ACTIVE_FRAG_TX}"

decompress_cat() {
    _file="$1"
    case "${_file}" in
        *.gz)         gzip -dc "${_file}" ;;
        *.bz2)        bzip2 -dc "${_file}" ;;
        *.xz)         xz -dc "${_file}" ;;
        *.zst|*.zstd) zstd -dc "${_file}" ;;
        *)            cat "${_file}" ;;
    esac
}

# ====== Check Scalar Results ==============================================
# Returns:
#   0 = Success
#   1 = Fatal failure (crash, invariant failure, deterministic const deviation) -> DO NOT RETRY
#   2 = Statistical value comparison deviation on random distributions -> RETRYABLE
check_scalar() {
    _role="$1"
    _all_specs="$2"
    _all_protos="$3"
    _runtime="${4:-$RUNTIME}"
    _file="${TMP_DIR}/test-${_role}.sca${EXT}"

    if [ ! -s "${_file}" ]; then
        echo "FAIL: Scalar output '${_file}' is missing or empty." >&2
        return 1
    fi

    _scalar_eval_rc=0
    decompress_cat "${_file}" | perl -e '
        use strict;
        use warnings;

        my ($filename, $role, $all_specs_str, $all_protos_str, $runtime) = @ARGV;

        my @flow_specs = split(/;/, $all_specs_str);
        my @flow_protos = split(/;/, $all_protos_str);
        my $expected_flows = scalar(@flow_specs);

        my (%stats, %rates, %flow_objects);
        my ($fatal_errors, $stat_errors) = (0, 0);

        sub parse_mean {
            my ($dist) = @_;
            return 0 if !$dist || $dist eq "0";
            $dist =~ s/^\+//;
            if ($dist =~ /^const([0-9.]+)/) { return $1 + 0; }
            elsif ($dist =~ /^uniform([0-9.]+),([0-9.]+)/) { return ($1 + $2) / 2.0; }
            elsif ($dist =~ /^exp([0-9.]+)/) { return $1 + 0; }
            elsif ($dist =~ /^pareto([0-9.]+),([0-9.]+)/) {
                my ($k, $a) = ($1 + 0, $2 + 0);
                return $a > 1.0 ? ($a * $k) / ($a - 1.0) : $k;
            } elsif ($dist =~ /^(?:trunc)?normal([0-9.]+),([0-9.]+)/) { return $1 + 0; }
            elsif ($dist =~ /^([0-9.]+)$/) { return $1 + 0; }
            return 0;
        }

        sub parse_dist {
            my ($dist, $is_rate) = @_;
            return (0, 0) if !$dist || $dist eq "0";
            if ($dist =~ /^const([0-9.]+)/) {
                return ($1 + 0, 0.20);
            } elsif ($dist =~ /^uniform([0-9.]+),([0-9.]+)/) {
                my ($a, $b) = ($1 + 0, $2 + 0);
                if ($is_rate) {
                    my $hm = ($b > $a && $a > 0) ? ($b - $a) / log($b / $a) : ($a + $b) / 2.0;
                    return ($hm, 0.20);
                } else {
                    return (($a + $b) / 2.0, 0.20);
                }
            } elsif ($dist =~ /^exp([0-9.]+)/) {
                return ($is_rate ? (0, 0) : ($1 + 0, 0.40));
            } elsif ($dist =~ /^pareto([0-9.]+),([0-9.]+)/) {
                my ($k, $a) = ($1 + 0, $2 + 0);
                return ($is_rate ? (($a > 0 ? (($a + 1.0)/$a)*$k : $k), 0.30)
                                 : (($a > 1.0 ? ($a*$k)/($a - 1.0) : $k), 0.35));
            } elsif ($dist =~ /^(?:trunc)?normal([0-9.]+),([0-9.]+)/) { return ($1 + 0, 0.25); }
            return (0, 0);
        }

        sub tokenize_onoff {
            my ($dur_str) = @_;
            my @raw = split(/,/, $dur_str);
            my $repeat = 0;
            if (@raw && $raw[-1] eq "repeat") {
                $repeat = 1;
                pop @raw;
            }
            my @tokens;
            while (@raw) {
                my $tok = shift @raw;
                if ($tok =~ /^\+?(?:uniform|pareto|normal|truncnormal)[0-9.]+$/ && @raw && $raw[0] =~ /^[0-9.]+$/) {
                    $tok .= "," . shift(@raw);
                }
                push @tokens, $tok;
            }
            return (\@tokens, $repeat);
        }

        sub compute_on_time {
            my ($dur_str, $rt) = @_;
            return ($rt, 0) if !$dur_str;
            my ($toks_ref, $repeat) = tokenize_onoff($dur_str);
            return ($rt, 0) if !@$toks_ref;

            my $has_random = 0;
            my @durs;
            foreach my $tok (@$toks_ref) {
                $has_random = 1 if $tok =~ /(?:exp|pareto|uniform|truncnormal|normal)/;
                push @durs, parse_mean($tok);
            }

            my $on_time = 0.0;
            my $state = 0;
            my $prev_t = 0.0;
            my $cum_t = 0.0;
            my $safety = 0;
            while ($cum_t < $rt && $safety < 10000) {
                foreach my $d (@durs) {
                    $safety++;
                    $cum_t += $d;
                    my $t = ($cum_t < $rt) ? $cum_t : ($rt + 0);
                    if ($t > $prev_t) {
                        $on_time += ($t - $prev_t) if $state == 1;
                        $prev_t = $t;
                    }
                    $state = 1 - $state;
                    last if $cum_t >= $rt || $safety >= 10000;
                }
                last unless $repeat;
            }
            if ($prev_t < $rt && $state == 1) {
                $on_time += ($rt - $prev_t);
            }
            return ($on_time, $has_random);
        }

        while (<STDIN>) {
            if (/^scalar\s+"([^"]+)"\s+"(Transmitted|Received)\s+(Bytes|Packets|Frames)"\s+([0-9.]+)/) {
                my ($obj, $dir, $metric, $val) = ($1, $2, $3, $4 + 0);
                $stats{$obj}{$dir}{$metric} = $val;
                $flow_objects{$obj} = 1 if $obj =~ /\.flow\[\d+\]$/;
            } elsif (/^scalar\s+"([^"]+)"\s+"(Transmitted|Received)\s+Frame Rate"\s+([0-9.]+)/) {
                my ($obj, $dir, $val) = ($1, $2, $3 + 0);
                $rates{$obj}{$dir} = $val;
            }
        }

        my $num_flows_found = scalar(keys %flow_objects);
        if ($expected_flows > 1 && $num_flows_found != $expected_flows) {
            warn "FAIL in $filename: Expected $expected_flows flows, found $num_flows_found\n";
            $fatal_errors++;
        }

        # Multi-connection aggregation verification: .total must equal sum of flows
        if ($num_flows_found > 1) {
            foreach my $dir ("Transmitted", "Received") {
                foreach my $metric ("Bytes", "Packets", "Frames") {
                    my $sum = 0;
                    foreach my $flow_obj (keys %flow_objects) {
                        $sum += $stats{$flow_obj}{$dir}{$metric} // 0;
                    }
                    my ($total_key) = grep { /\.total$/ } keys %stats;
                    if ($total_key) {
                        my $total_val = $stats{$total_key}{$dir}{$metric} // 0;
                        if ($sum != $total_val) {
                            warn "FAIL in $filename: Multi-connection aggregation mismatch for $dir $metric (Sum of flows=$sum, Total=$total_val)\n";
                            $fatal_errors++;
                        }
                    }
                }
            }
        }

        # Validate each flow object individually against its respective spec
        for (my $idx = 0; $idx < $expected_flows; $idx++) {
            my $spec = $flow_specs[$idx];
            my $proto = $flow_protos[$idx] // "tcp";

            my ($is_default, $out_r, $out_s, $in_r, $in_s, @opts);
            if ($spec =~ /^default(?::(.*))?$/) {
                $is_default = 1;
                @opts = defined($1) ? split(/:/, $1) : ();
            } else {
                $is_default = 0;
                ($out_r, $out_s, $in_r, $in_s, @opts) = split(/:/, $spec);
                $out_r //= "0"; $out_s //= "0"; $in_r //= "0"; $in_s //= "0";
            }

            my ($maxmsgsize, $onoff_str, $expected_id) = (0, "", $idx);
            foreach my $opt (@opts) {
                if ($opt =~ /^maxmsgsize=(\d+)/) { $maxmsgsize = $1 + 0; }
                elsif ($opt =~ /^(?:onoff|events)=(.+)/) { $onoff_str = $1; }
                elsif ($opt =~ /^id=(\d+)/) { $expected_id = $1 + 0; }
            }

            my ($flow_obj) = grep { /\.flow\[$expected_id\]$/ } keys %stats;
            if (!$flow_obj) {
                warn "FAIL in $filename: Missing metrics for flow[$expected_id]\n";
                $fatal_errors++;
                next;
            }

            if ($is_default) {
                foreach my $dir ("Transmitted", "Received") {
                    my $b = $stats{$flow_obj}{$dir}{Bytes} // 0;
                    my $p = $stats{$flow_obj}{$dir}{Packets} // 0;
                    my $f = $stats{$flow_obj}{$dir}{Frames} // 0;
                    if ($b < $p || $p < $f) {
                        warn "FAIL in $filename ($flow_obj): Default flow invariant violation in $dir (B=$b, P=$p, F=$f)\n";
                        $fatal_errors++;
                    }
                    if (($b > 0 || $p > 0 || $f > 0) && ($b <= 0 || $p <= 0 || $f <= 0)) {
                        warn "FAIL in $filename ($flow_obj): Default flow partial counters in $dir (B=$b, P=$p, F=$f)\n";
                        $fatal_errors++;
                    }
                }
                my $tot_b = ($stats{$flow_obj}{Transmitted}{Bytes}   // 0) + ($stats{$flow_obj}{Received}{Bytes}   // 0);
                my $tot_p = ($stats{$flow_obj}{Transmitted}{Packets} // 0) + ($stats{$flow_obj}{Received}{Packets} // 0);
                my $tot_f = ($stats{$flow_obj}{Transmitted}{Frames}  // 0) + ($stats{$flow_obj}{Received}{Frames}  // 0);
                if ($tot_b <= 0 || $tot_p <= 0 || $tot_f <= 0) {
                    warn "FAIL in $filename ($flow_obj): Default flow transferred no data (B=$tot_b, P=$tot_p, F=$tot_f)\n";
                    $fatal_errors++;
                }
                next;
            }

            my ($on_time, $onoff_is_random) = compute_on_time($onoff_str, $runtime + 0);
            my $out_active = (!($out_s =~ /^(?:0|const0)$/)) ? 1 : 0;
            my $in_active  = (!($in_s  =~ /^(?:0|const0)$/)) ? 1 : 0;

            my ($expect_tx, $expect_rx);
            my ($flow_tx_r, $flow_tx_s, $flow_rx_r, $flow_rx_s);
            if ($role eq "active") {
                $expect_tx = $out_active;
                $expect_rx = $in_active;
                ($flow_tx_r, $flow_tx_s) = ($out_r, $out_s);
                ($flow_rx_r, $flow_rx_s) = ($in_r, $in_s);
            } else {
                $expect_tx = $in_active;
                $expect_rx = $out_active;
                ($flow_tx_r, $flow_tx_s) = ($in_r, $in_s);
                ($flow_rx_r, $flow_rx_s) = ($out_r, $out_s);
            }

            my $frag_tx = ($maxmsgsize > 0 && parse_mean($flow_tx_s) > $maxmsgsize) ? 1 : 0;
            my $frag_rx = ($maxmsgsize > 0 && parse_mean($flow_rx_s) > $maxmsgsize) ? 1 : 0;

            foreach my $dir ("Transmitted", "Received") {
                my $expected = ($dir eq "Transmitted") ? $expect_tx : $expect_rx;
                my $frag     = ($dir eq "Transmitted") ? $frag_tx   : $frag_rx;
                my $dist_r   = ($dir eq "Transmitted") ? $flow_tx_r : $flow_rx_r;
                my $dist_s   = ($dir eq "Transmitted") ? $flow_tx_s : $flow_rx_s;

                my $b = $stats{$flow_obj}{$dir}{Bytes} // 0;
                my $p = $stats{$flow_obj}{$dir}{Packets} // 0;
                my $f = $stats{$flow_obj}{$dir}{Frames} // 0;
                my $r = $rates{$flow_obj}{$dir} // 0;

                my $is_rand_r = ($dist_r =~ /^(?:exp|pareto|uniform|truncnormal|normal)/);
                my $is_rand_s = ($dist_s =~ /^(?:exp|pareto|uniform|truncnormal|normal)/);
                my $flow_has_random = ($is_rand_r || $is_rand_s || $onoff_is_random);

                if ($expected) {
                    if ($b <= 0 || $p <= 0 || $f <= 0) {
                        warn "FAIL in $filename ($flow_obj): Expected $dir B/P/F > 0 (got B=$b, P=$p, F=$f)\n";
                        $fatal_errors++;
                    }
                    if ($b < $p) {
                        warn "FAIL in $filename ($flow_obj): Invariant violation: $dir Bytes ($b) < Packets ($p)\n";
                        $fatal_errors++;
                    }
                    if ($b < $f) {
                        warn "FAIL in $filename ($flow_obj): Invariant violation: $dir Bytes ($b) < Frames ($f)\n";
                        $fatal_errors++;
                    }
                    if ($p < $f) {
                        warn "FAIL in $filename ($flow_obj): Invariant violation: $dir Packets ($p) < Frames ($f)\n";
                        $fatal_errors++;
                    }

                    if ($frag) {
                        if ($p <= $f) {
                            warn "FAIL in $filename ($flow_obj): Expected fragmented $dir Packets ($p) > Frames ($f)\n";
                            $fatal_errors++;
                        }
                    } else {
                        if ($dist_s =~ /^const/ && !($dist_r =~ /^(?:0|const0)$/)) {
                            if ($p != $f) {
                                warn "FAIL in $filename ($flow_obj): Expected unfragmented constant $dir Packets ($p) == Frames ($f)\n";
                                $fatal_errors++;
                            }
                        }
                    }

                    my ($target_rate, $tol_rate) = parse_dist($dist_r, 1);
                    my ($target_size, $tol_size) = parse_dist($dist_s, 0);

                    my $eff_tol_size = ($f > 0 && $f <= 30) ? ($tol_size * 1.5) : $tol_size;
                    my $eff_tol_rate = ($runtime > 0 && ($runtime <= 5 || $f <= 30 || $expected_flows > 1)) ? ($tol_rate * 1.5) : $tol_rate;

                    # On-off schedule validation
                    if ($onoff_str && $target_rate > 0) {
                        my $cont_frames = $target_rate * $runtime;
                        my $expected_onoff_frames = $target_rate * $on_time;

                        if ($on_time < ($runtime * 0.85)) {
                            my $upper_bound = $cont_frames * 0.90;
                            if ($f > $upper_bound) {
                                warn "FAIL in $filename ($flow_obj): On-off flow transmitted $f frames, expected < $upper_bound\n";
                                if ($flow_has_random) { $stat_errors++; }
                                else { $fatal_errors++; }
                            }
                        }

                        if ($expected_onoff_frames > 0) {
                            my $diff = abs($f - $expected_onoff_frames);
                            if ($diff > ($expected_onoff_frames * ($eff_tol_rate + 0.15))) {
                                warn "FAIL in $filename ($flow_obj): Measured frames ($f) deviated from expected ($expected_onoff_frames)\n";
                                if ($flow_has_random) { $stat_errors++; }
                                else { $fatal_errors++; }
                            }
                        }
                    } else {
                        # Standard rate validation (bypassed for saturated bulk flows where target_rate == 0)
                        if ($target_rate > 0) {
                            my $diff = abs($r - $target_rate);
                            if ($diff > ($target_rate * $eff_tol_rate)) {
                                my $pct = sprintf("%.1f%%", ($diff / $target_rate) * 100);
                                warn "FAIL in $filename ($flow_obj): $dir Frame Rate ($r) deviated from expected ($target_rate) by $pct\n";
                                if ($flow_has_random) { $stat_errors++; }
                                else { $fatal_errors++; }
                            }
                        }
                    }

                    # Average frame size check during active transmissions
                    # (Under fragmentation, Bytes includes at most one incomplete trailing in-flight frame < target_size at stop)
                    if ($target_size > 0 && $f > 0) {
                        my $adj_b = $b;
                        if ($frag && !$is_rand_s && $b > ($f * $target_size) &&
                            ($b - ($f * $target_size)) < $target_size) {
                            $adj_b = $f * $target_size;
                        }
                        my $avg_size = $adj_b / $f;
                        my $diff = abs($avg_size - $target_size);
                        if ($diff > ($target_size * $eff_tol_size)) {
                            my $raw_avg = $b / $f;
                            my $pct = sprintf("%.1f%%", ($diff / $target_size) * 100);
                            warn "FAIL in $filename ($flow_obj): $dir Avg Frame Size ($raw_avg) deviated from expected ($target_size) by $pct\n";
                            if ($is_rand_s) { $stat_errors++; }
                            else { $fatal_errors++; }
                        }
                    }
                } else {
                    if ($b != 0 || $p != 0 || $f != 0) {
                        warn "FAIL in $filename ($flow_obj): Expected zero $dir metrics (got B=$b, P=$p, F=$f)\n";
                        $fatal_errors++;
                    }
                }
            }
        }

        # Check total object invariants
        my ($total_obj) = grep { /\.total$/ } keys %stats;
        if ($total_obj) {
            foreach my $dir ("Transmitted", "Received") {
                my $b = $stats{$total_obj}{$dir}{Bytes} // 0;
                my $p = $stats{$total_obj}{$dir}{Packets} // 0;
                my $f = $stats{$total_obj}{$dir}{Frames} // 0;
                if ($b < $p) {
                    warn "FAIL in $filename ($total_obj): Total Bytes ($b) < Packets ($p)\n";
                    $fatal_errors++;
                }
                if ($p < $f) {
                    warn "FAIL in $filename ($total_obj): Total Packets ($p) < Frames ($f)\n";
                    $fatal_errors++;
                }
            }
        }

        if ($fatal_errors > 0) { exit 1; }
        elsif ($stat_errors > 0) { exit 2; }
        else { exit 0; }
    ' "${_file}" "${_role}" "${_all_specs}" "${_all_protos}" "${_runtime}" || _scalar_eval_rc=$?

    if [ "${_scalar_eval_rc}" -eq 2 ]; then
        echo "WARNING: Statistical value comparison deviation detected in '${_file}'." >&2
        return 2
    elif [ "${_scalar_eval_rc}" -ne 0 ]; then
        echo "FAIL: Scalar verification failed for '${_file}'." >&2
        echo "--- Content of ${_file} ---" >&2
        decompress_cat "${_file}" >&2
        return 1
    fi
}

# ====== Check Vector Results ==============================================
# All vector checks test structural invariants (monotonicity, framing, intervals).
# Any failure in vector verification is fatal (return 1).
check_vector() {
    _role="$1"
    _expect_tx="$2"
    _expect_rx="$3"
    _frag_tx="$4"
    _frag_rx="$5"
    _all_specs="$6"
    _has_default="${7:-0}"

    _global_file="${TMP_DIR}/test-${_role}.vec${EXT}"
    if [ ! -s "${_global_file}" ]; then
        echo "FAIL: Global vector output '${_global_file}' is missing or empty." >&2
        return 1
    fi

    set -- "${TMP_DIR}"/test-"${_role}"-*.vec"${EXT}"
    if [ ! -e "$1" ] || [ ! -s "$1" ]; then
        echo "FAIL: Per-flow vector output for role '${_role}' (test-${_role}-*.vec${EXT}) is missing or empty." >&2
        return 1
    fi

    for _file in "${_global_file}" "$@"; do
        if [ ! -s "${_file}" ]; then
            continue
        fi

        if ! decompress_cat "${_file}" | grep -q "^AbsTime"; then
            echo "FAIL in ${_file}: Missing valid 'AbsTime' header." >&2
            echo "--- Content of ${_file} ---" >&2
            decompress_cat "${_file}" >&2
            return 1
        fi

        if ! decompress_cat "${_file}" | perl -e '
            use strict;
            use warnings;

            my ($filename, $expect_tx, $expect_rx, $frag_tx, $frag_rx, $all_specs_str, $role, $has_default) = @ARGV;
            my $line_num = 0;
            my $is_flow_vector = 0;
            my $data_rows = 0;
            my $errors = 0;

            my ($last_seq, $last_b, $last_p, $last_f);
            my (%max_b, %max_p, %max_f, %last_meas_b, %last_meas_p, %last_meas_f);

            my @flow_specs = split(/;/, $all_specs_str);
            my %flow_onoff;
            for (my $i = 0; $i < @flow_specs; $i++) {
                my $fid = $i;
                if ($flow_specs[$i] =~ /(?:^|:)id=(\d+)/) {
                    $fid = $1 + 0;
                }
                if ($flow_specs[$i] =~ /(?:onoff|events)=([^:]+)/) {
                    $flow_onoff{$fid} = $1;
                }
            }

            sub tokenize_onoff {
                my ($dur_str) = @_;
                my @raw = split(/,/, $dur_str);
                my $repeat = 0;
                if (@raw && $raw[-1] eq "repeat") {
                    $repeat = 1;
                    pop @raw;
                }
                my @tokens;
                while (@raw) {
                    my $tok = shift @raw;
                    if ($tok =~ /^\+?(?:uniform|pareto|normal|truncnormal)[0-9.]+$/ && @raw && $raw[0] =~ /^[0-9.]+$/) {
                        $tok .= "," . shift(@raw);
                    }
                    push @tokens, $tok;
                }
                return (\@tokens, $repeat);
            }

            sub build_onoff_deltas {
                my ($dur_str) = @_;
                my ($toks_ref, $repeat) = tokenize_onoff($dur_str);
                my @durs;
                foreach my $tok (@$toks_ref) {
                    $tok =~ s/^\+//;
                    return (undef, $repeat) unless $tok =~ /^[0-9.]+$/;
                    push @durs, $tok + 0;
                }
                return (\@durs, $repeat);
            }

            sub interval_active_time {
                my ($dur_str, $t_start, $t_end) = @_;
                return ($t_end - $t_start) if !$dur_str;
                my ($durs_ref, $repeat) = build_onoff_deltas($dur_str);
                return ($t_end - $t_start) if !defined($durs_ref) || !@$durs_ref;
                my @durs = @$durs_ref;

                my $state = 0;
                my $prev_t = 0.0;
                my $cum_t = 0.0;
                my $act = 0.0;
                my $safety = 0;

                while ($cum_t < $t_end && $safety < 10000) {
                    foreach my $d (@durs) {
                        $safety++;
                        $cum_t += $d;
                        if ($cum_t > $t_start) {
                            my $sub_start = ($t_start > $prev_t) ? $t_start : $prev_t;
                            my $sub_end   = ($t_end < $cum_t)     ? $t_end   : $cum_t;
                            if ($sub_end > $sub_start && $state == 1) {
                                $act += ($sub_end - $sub_start);
                            }
                        }
                        $prev_t = $cum_t;
                        $state = 1 - $state;
                        last if $cum_t >= $t_end || $safety >= 10000;
                    }
                    last unless $repeat;
                }
                if ($prev_t < $t_end && $state == 1) {
                    my $sub_start = ($t_start > $prev_t) ? $t_start : $prev_t;
                    $act += ($t_end - $sub_start) if $t_end > $sub_start;
                }
                return $act;
            }

            sub is_near_active_boundary {
                my ($dur_str, $t_start) = @_;
                return 0 if !$dur_str;
                my ($durs_ref, $repeat) = build_onoff_deltas($dur_str);
                return 1 if !defined($durs_ref);
                my @durs = @$durs_ref;

                my $state = 0;
                my $cum_t = 0.0;
                my $safety = 0;
                while ($cum_t <= ($t_start + 1.0) && $safety < 10000) {
                    foreach my $d (@durs) {
                        $safety++;
                        $cum_t += $d;
                        if ($state == 1) {
                            # Transition from ON -> OFF at $cum_t; allow up to 250ms scheduler jitter under load
                            if ($t_start >= $cum_t && ($t_start - $cum_t) <= 0.250) {
                                return 1;
                            }
                        }
                        $state = 1 - $state;
                    }
                    last unless $repeat;
                }
                return 0;
            }

            while (<STDIN>) {
                $line_num++;
                chomp;
                next if /^\s*$/;

                if (/^AbsTime/) {
                    $is_flow_vector = 1 if /SeqNumber/;
                    next;
                }

                my @fields = split(/\t/);
                $data_rows++;

                if ($is_flow_vector) {
                    if (@fields < 7) {
                        warn "FAIL in $filename (line $line_num): Malformed flow vector row\n";
                        $errors++;
                        next;
                    }

                    my $seq   = $fields[3] + 0;
                    my $bytes = $fields[4] + 0;
                    my $pkts  = $fields[5] + 0;
                    my $frms  = $fields[6] + 0;

                    if ($bytes < $pkts) {
                        warn "FAIL in $filename (line $line_num): AbsBytes ($bytes) < AbsPackets ($pkts)\n";
                        $errors++;
                    }
                    if ($pkts < $frms) {
                        warn "FAIL in $filename (line $line_num): AbsPackets ($pkts) < AbsFrames ($frms)\n";
                        $errors++;
                    }

                    if (defined $last_seq && $seq < $last_seq) {
                        warn "FAIL in $filename (line $line_num): Non-monotonic SeqNumber ($seq < $last_seq)\n";
                        $errors++;
                    }
                    if (defined $last_b && $bytes < $last_b) {
                        warn "FAIL in $filename (line $line_num): Non-monotonic AbsBytes ($bytes < $last_b)\n";
                        $errors++;
                    }
                    if (defined $last_p && $pkts < $last_p) {
                        warn "FAIL in $filename (line $line_num): Non-monotonic AbsPackets ($pkts < $last_p)\n";
                        $errors++;
                    }
                    if (defined $last_f && $frms < $last_f) {
                        warn "FAIL in $filename (line $line_num): Non-monotonic AbsFrames ($frms < $last_f)\n";
                        $errors++;
                    }

                    $last_seq = $seq;
                    $last_b   = $bytes;
                    $last_p   = $pkts;
                    $last_f   = $frms;

                } else {
                    next if @fields < 11;
                    my $rel_time = $fields[2] + 0;
                    my $interval = $fields[3] + 0;
                    my $flow_id  = $fields[4] + 0;
                    my $action   = $fields[7];
                    $action =~ s/^"|"$//g;

                    next unless ($action eq "Sent" || $action eq "Received");

                    my $bytes     = $fields[8]  + 0;
                    my $pkts      = $fields[9]  + 0;
                    my $frms      = $fields[10] + 0;
                    my $rel_bytes = (@fields > 11) ? ($fields[11] + 0) : 0;
                    my $rel_pkts  = (@fields > 12) ? ($fields[12] + 0) : 0;
                    my $rel_frms  = (@fields > 13) ? ($fields[13] + 0) : 0;

                    if ($bytes < $pkts) {
                        warn "FAIL in $filename (line $line_num): $action AbsBytes ($bytes) < AbsPackets ($pkts)\n";
                        $errors++;
                    }
                    if ($pkts < $frms) {
                        warn "FAIL in $filename (line $line_num): $action AbsPackets ($pkts) < AbsFrames ($frms)\n";
                        $errors++;
                    }

                    if (!defined $max_b{$action} || $bytes > $max_b{$action}) { $max_b{$action} = $bytes; }
                    if (!defined $max_p{$action} || $pkts  > $max_p{$action}) { $max_p{$action} = $pkts; }
                    if (!defined $max_f{$action} || $frms  > $max_f{$action}) { $max_f{$action} = $frms; }

                    # On-off silence check during OFF intervals (checked per-flow, skip Total aggregate)
                    if ($flow_id >= 0 && defined $flow_onoff{$flow_id}) {
                        my $onoff_spec = $flow_onoff{$flow_id};
                        if ($action eq "Sent" && $interval > 0) {
                            my $t_start = ($rel_time > $interval) ? ($rel_time - $interval) : 0.0;
                            my $t_end   = $rel_time;
                            my $act     = interval_active_time($onoff_spec, $t_start, $t_end);

                            if ($act == 0.0) {
                                my $is_boundary = is_near_active_boundary($onoff_spec, $t_start);
                                if ($is_boundary) {
                                    # Allow at most 1 trailing boundary frame from the active interval
                                    if ($rel_frms > 1) {
                                        warn "FAIL in $filename (line $line_num): Continuous traffic ($rel_frms frames) sent during OFF period [$t_start, $t_end]\n";
                                        $errors++;
                                    }
                                } else {
                                    if ($rel_frms != 0 || $rel_bytes != 0) {
                                        warn "FAIL in $filename (line $line_num): Traffic sent during OFF period [$t_start, $t_end] (RelFrames=$rel_frms, RelBytes=$rel_bytes)\n";
                                        $errors++;
                                    }
                                }
                            }
                        }
                    }

                    my $key = "$action:$flow_id";
                    if (defined $last_meas_b{$key} && $bytes < $last_meas_b{$key}) {
                        warn "FAIL in $filename (line $line_num): Non-monotonic $action AbsBytes ($bytes < $last_meas_b{$key})\n";
                        $errors++;
                    }
                    if (defined $last_meas_p{$key} && $pkts < $last_meas_p{$key}) {
                        warn "FAIL in $filename (line $line_num): Non-monotonic $action AbsPackets ($pkts < $last_meas_p{$key})\n";
                        $errors++;
                    }
                    if (defined $last_meas_f{$key} && $frms < $last_meas_f{$key}) {
                        warn "FAIL in $filename (line $line_num): Non-monotonic $action AbsFrames ($frms < $last_meas_f{$key})\n";
                        $errors++;
                    }

                    $last_meas_b{$key} = $bytes;
                    $last_meas_p{$key} = $pkts;
                    $last_meas_f{$key} = $frms;
                }
            }

            if (!$is_flow_vector) {
                if ($has_default) {
                    foreach my $dir ("Sent", "Received") {
                        my $b = $max_b{$dir} // 0;
                        my $p = $max_p{$dir} // 0;
                        my $f = $max_f{$dir} // 0;
                        if (($b > 0 || $p > 0 || $f > 0) && ($b <= 0 || $p <= 0 || $f <= 0)) {
                            warn "FAIL in $filename (line $line_num): Partial $dir vector metrics for default flow (B=$b, P=$p, F=$f)\n";
                            $errors++;
                        }
                    }
                    my $tot_b = ($max_b{Sent} // 0) + ($max_b{Received} // 0);
                    my $tot_p = ($max_p{Sent} // 0) + ($max_p{Received} // 0);
                    my $tot_f = ($max_f{Sent} // 0) + ($max_f{Received} // 0);
                    if ($tot_b <= 0 || $tot_p <= 0 || $tot_f <= 0) {
                        warn "FAIL in $filename (line $line_num): Expected non-zero vector traffic for default flow (B=$tot_b, P=$tot_p, F=$tot_f)\n";
                        $errors++;
                    }
                } else {
                    foreach my $dir ("Sent", "Received") {
                        my $expected  = ($dir eq "Sent") ? $expect_tx : $expect_rx;
                        my $expect_fg = ($dir eq "Sent") ? $frag_tx   : $frag_rx;

                        my $b = $max_b{$dir} // 0;
                        my $p = $max_p{$dir} // 0;
                        my $f = $max_f{$dir} // 0;

                        if ($expected) {
                            if ($b <= 0 || $p <= 0 || $f <= 0) {
                                warn "FAIL in $filename (line $line_num): Expected max $dir B/P/F > 0 (got B=$b, P=$p, F=$f)\n";
                                $errors++;
                            }
                            if ($expect_fg && $p <= $f) {
                                warn "FAIL in $filename (line $line_num): Expected $dir Packets ($p) > Frames ($f) under fragmentation\n";
                                $errors++;
                            }
                        } else {
                            if ($b != 0 || $p != 0 || $f != 0) {
                                warn "FAIL in $filename (line $line_num): Expected zero $dir traffic (got B=$b, P=$p, F=$f)\n";
                                $errors++;
                            }
                        }
                    }
                }
            }

            exit($errors ? 1 : 0);
        ' "${_file}" "${_expect_tx}" "${_expect_rx}" "${_frag_tx}" "${_frag_rx}" "${_all_specs}" "${_role}" "${_has_default}"; then
            echo "FAIL: Vector verification failed for '${_file}'." >&2
            echo "--- Content of ${_file} ---" >&2
            decompress_cat "${_file}" >&2
            return 1
        fi
    done
}

# ====== Listener Readiness Probe (TCP, MPTCP, SCTP & QUIC) =================
wait_for_listener() {
    _host="$1"
    _port="$2"
    _proto="${3:-tcp}"
    _timeout="${4:-5}"
    _elapsed=0

    while [ "$_elapsed" -lt "$_timeout" ]; do
        if [ -n "${SERVER_PID}" ] && ! kill -0 "${SERVER_PID}" 2>/dev/null; then
            echo "FAIL: Passive server process (PID ${SERVER_PID}) terminated early." >&2
            if [ -s "${TMP_DIR}/server.log" ]; then
                echo "--- Server Log ---" >&2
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
        else
            if perl -MIO::Socket::IP -e \
               'exit(!IO::Socket::IP->new(PeerHost => $ARGV[0], PeerPort => $ARGV[1], Proto => "tcp", GetAddrInfoFlags => 0, Timeout => 1))' \
               "$_host" "$_port" 2>/dev/null; then
                return 0
            fi
        fi

        sleep 1
        _elapsed=$((_elapsed + 1))
    done

    echo "FAIL: Passive server failed to listen on ${_proto}://${_host}:${_port} within ${_timeout}s." >&2
    if [ -s "${TMP_DIR}/server.log" ]; then
        echo "--- Server Log ---" >&2
        cat "${TMP_DIR}/server.log" >&2
    fi
    return 1
}

# ====== Single Attempt Execution ==========================================
run_attempt() {
    _attempt="$1"

    TMP_DIR=$(mktemp -d 2>/dev/null || mktemp -d -t 'npm_test')
    SERVER_PID=""
    CLIENT_PID=""

    stop_server() {
        if [ -n "${SERVER_PID}" ]; then
            _server_rc=0
            if kill -0 "${SERVER_PID}" 2>/dev/null; then
                kill -INT "${SERVER_PID}" 2>/dev/null || true
                wait "${SERVER_PID}" 2>/dev/null || _server_rc=$?
            else
                wait "${SERVER_PID}" 2>/dev/null || _server_rc=$?
            fi
            SERVER_PID=""

            # Fail if passive instance crashed (e.g., exit status 134 on SIGABRT)
            if [ "${_server_rc}" -ne 0 ]; then
                echo "FAIL: Passive server instance crashed with exit code ${_server_rc}." >&2
                if [ -s "${TMP_DIR}/server.log" ]; then
                    echo "--- Server Log ---" >&2
                    cat "${TMP_DIR}/server.log" >&2
                fi
                return 1
            fi

            # Fail if assertion errors or core dump notices appear in server.log
            if [ -s "${TMP_DIR}/server.log" ] && grep -qE "failed in|FATAL ERROR|Aborted|Avbrutt" "${TMP_DIR}/server.log"; then
                echo "FAIL: Assertion failure or crash detected in server log." >&2
                echo "--- Server Log ---" >&2
                cat "${TMP_DIR}/server.log" >&2
                return 1
            fi

            # Fail if poll-loop spin flooded 'End of input' messages into server.log
            if [ -s "${TMP_DIR}/server.log" ]; then
                _eoi_cnt=$(perl -ne '$c++ if /End of input for /; END { print $c+0 }' "${TMP_DIR}/server.log")
                if [ "${_eoi_cnt}" -gt 32 ]; then
                    echo "FAIL: Poll-loop spin detected in server log (${_eoi_cnt} 'End of input' messages)!" >&2
                    head -n 60 "${TMP_DIR}/server.log" >&2
                    return 1
                fi
            fi
        fi
        return 0
    }

    # Check if QUIC is used in any data flow or for the control channel
    HAS_QUIC=0
    if [ "${CONTROL_OVER_QUIC}" -eq 1 ]; then
        HAS_QUIC=1
    else
        case "${ALL_FLOW_PROTOS}" in
            *quic*) HAS_QUIC=1 ;;
        esac
    fi

    if [ "${HAS_QUIC}" -eq 1 ]; then
        CA_KEY="${TMP_DIR}/test_ca.key"
        CA_CRT="${TMP_DIR}/test_ca.crt"
        SRV_KEY="${TMP_DIR}/test_server.key"
        SRV_CSR="${TMP_DIR}/test_server.csr"
        SRV_CRT="${TMP_DIR}/test_server.crt"
        SRV_EXT="${TMP_DIR}/server.cnf"
        CLI_KEY="${TMP_DIR}/test_client.key"
        CLI_CSR="${TMP_DIR}/test_client.csr"
        CLI_CRT="${TMP_DIR}/test_client.crt"
        CLI_EXT="${TMP_DIR}/client.cnf"

        # 1. Root CA
        openssl req -x509 -newkey rsa:2048 -nodes -days 1 \
            -keyout "${CA_KEY}" -out "${CA_CRT}" \
            -subj "/CN=NetPerfMeterTestCA" 2>/dev/null

        # 2. Server Certificate (signed by CA)
        openssl req -newkey rsa:2048 -nodes \
            -keyout "${SRV_KEY}" -out "${SRV_CSR}" \
            -subj "/CN=localhost" 2>/dev/null

        cat <<EOF >"${SRV_EXT}"
subjectAltName = DNS:localhost,IP:127.0.0.1,IP:::1
extendedKeyUsage = serverAuth
EOF

        openssl x509 -req -in "${SRV_CSR}" -CA "${CA_CRT}" -CAkey "${CA_KEY}" \
            -CAcreateserial -out "${SRV_CRT}" -days 1 \
            -extfile "${SRV_EXT}" 2>/dev/null

        # 3. Client Certificate (signed by CA)
        openssl req -newkey rsa:2048 -nodes \
            -keyout "${CLI_KEY}" -out "${CLI_CSR}" \
            -subj "/CN=NetPerfMeterTestClient" 2>/dev/null

        cat <<EOF >"${CLI_EXT}"
extendedKeyUsage = clientAuth
EOF

        openssl x509 -req -in "${CLI_CSR}" -CA "${CA_CRT}" -CAkey "${CA_KEY}" \
            -CAcreateserial -out "${CLI_CRT}" -days 1 \
            -extfile "${CLI_EXT}" 2>/dev/null
    fi

    if [ "${VERIFY_LOGAPPEND}" -eq 1 ]; then
        printf "SENTINEL_SERVER_HEADER\n" >"${TMP_DIR}/server_append.log"
        printf "SENTINEL_CLIENT_HEADER\n" >"${TMP_DIR}/client_append.log"
    fi

    # 1. Start passive node
    set -- "${NETPERFMETER}" "${PORT}"
    if [ "${CONTROL_OVER_QUIC}" -eq 1 ]; then
        set -- "$@" -no-control-over-tcp -no-control-over-sctp -control-over-quic
        CLIENT_CONTROL_ARG="-control-over-quic"
        CTRL_PROBE_PROTO="quic"
    elif [ "${CONTROL_OVER_SCTP}" -eq 1 ]; then
        set -- "$@" -control-over-tcp -control-over-sctp
        CLIENT_CONTROL_ARG="-control-over-sctp"
        CTRL_PROBE_PROTO="sctp"
    elif [ "${CONTROL_OVER_MPTCP}" -eq 1 ]; then
        set -- "$@" -control-over-tcp -control-over-mptcp -no-control-over-sctp
        CLIENT_CONTROL_ARG="-control-over-mptcp"
        CTRL_PROBE_PROTO="tcp"
    else
        set -- "$@" -control-over-tcp -no-control-over-sctp
        CLIENT_CONTROL_ARG="-control-over-tcp"
        CTRL_PROBE_PROTO="tcp"
    fi
    if [ "${HAS_QUIC}" -eq 1 ]; then
        set -- "$@" --tls-key "${SRV_KEY}" --tls-cert "${SRV_CRT}"
        if [ "${ENABLE_MTLS}" -eq 1 ]; then
            set -- "$@" --tls-ca "${CA_CRT}"
        fi
    fi
    if [ "${VERIFY_LOGFILE}" -eq 1 ]; then
        set -- "$@" --loglevel=2 "--logfile=${TMP_DIR}/server_custom.log"
    elif [ "${VERIFY_LOGAPPEND}" -eq 1 ]; then
        set -- "$@" --loglevel=2 "--logappend=${TMP_DIR}/server_append.log"
    fi
    if [ -n "${SERVER_EXTRA_ARGS}" ]; then
        set -f
        # shellcheck disable=SC2086
        set -- "$@" ${SERVER_EXTRA_ARGS}
        set +f
    fi

    "$@" >"${TMP_DIR}/server.log" 2>&1 &
    SERVER_PID=$!

    # 2. Wait until control channel (PORT + 1) is ready
    if ! wait_for_listener "${ADDRESS}" "${CONTROL_PORT}" "${CTRL_PROBE_PROTO}" 5; then
        stop_server || true
        return 1
    fi

    # For connection-oriented data flows, also wait for data port readiness
    if [ "${PROTOCOL}" = "tcp" ] || [ "${PROTOCOL}" = "sctp" ]; then
        if ! wait_for_listener "${ADDRESS}" "${PORT}" "${PROTOCOL}" 5; then
            stop_server || true
            return 1
        fi
    elif [ "${PROTOCOL}" = "mptcp" ]; then
        if ! wait_for_listener "${ADDRESS}" "$((PORT - 1))" "tcp" 5; then
            stop_server || true
            return 1
        fi
    fi

    # 3. Run active node (client) in background and wait so signals interrupt immediately
    # General options precede flow specifications, allowing extra stream specs
    # passed in ${STREAM_ARGS} to follow "-${PROTOCOL}" "${SPEC}"
    set -- "${NETPERFMETER}" "${TARGET}:${PORT}" "${CLIENT_CONTROL_ARG}"
    if [ "${HAS_QUIC}" -eq 1 ]; then
        set -- "$@" --tls-hostname localhost --tls-ca "${CA_CRT}"
        if [ "${ENABLE_MTLS}" -eq 1 ]; then
            set -- "$@" --tls-key "${CLI_KEY}" --tls-cert "${CLI_CRT}"
        fi
    fi
    if [ "${VERIFY_LOGFILE}" -eq 1 ]; then
        set -- "$@" --loglevel=2 "--logfile=${TMP_DIR}/client_custom.log"
    elif [ "${VERIFY_LOGAPPEND}" -eq 1 ]; then
        set -- "$@" --loglevel=2 "--logappend=${TMP_DIR}/client_append.log"
    fi
    set -- "$@" -runtime="${RUNTIME}" "--config=${TMP_DIR}/test.config"
    if [ "${ENABLE_SCALAR}" -eq 1 ]; then
        set -- "$@" "-scalar=${TMP_DIR}/test.sca${EXT}"
    fi
    if [ "${ENABLE_VECTOR}" -eq 1 ]; then
        set -- "$@" "-vector=${TMP_DIR}/test.vec${EXT}"
    fi
    set -f
    # shellcheck disable=SC2086
    set -- "$@" ${GENERAL_EXTRA_ARGS} "-${PROTOCOL}" "${SPEC}" ${STREAM_ARGS} ${EXTRA_CONN_ARGS}
    set +f

    "$@" >"${TMP_DIR}/client.log" 2>&1 &
    CLIENT_PID=$!

    _client_rc=0
    wait "${CLIENT_PID}" || _client_rc=$?
    CLIENT_PID=""

    if [ "${_client_rc}" -ne 0 ]; then
        echo "FAIL: Active instance exited with an error (exit code ${_client_rc})." >&2
        cat "${TMP_DIR}/client.log" >&2
        stop_server || true
        return 1
    fi

    # Explicitly check server shutdown status
    if ! stop_server; then
        return 1
    fi

    # Verify custom logfile / logappend behavior if requested
    if [ "${VERIFY_LOGFILE}" -eq 1 ]; then
        if [ ! -s "${TMP_DIR}/server_custom.log" ] || [ ! -s "${TMP_DIR}/client_custom.log" ]; then
            echo "FAIL: --logfile output file(s) missing or empty." >&2
            return 1
        fi
        if grep -q "Network Performance Meter" "${TMP_DIR}/server.log" "${TMP_DIR}/client.log"; then
            echo "FAIL: Console output was not suppressed when --logfile was specified." >&2
            return 1
        fi
    fi

    if [ "${VERIFY_LOGAPPEND}" -eq 1 ]; then
        if ! grep -q "SENTINEL_SERVER_HEADER" "${TMP_DIR}/server_append.log" || \
           ! grep -q "Network Performance Meter" "${TMP_DIR}/server_append.log"; then
            echo "FAIL: --logappend did not preserve existing server log content and append new logs." >&2
            return 1
        fi
        if ! grep -q "SENTINEL_CLIENT_HEADER" "${TMP_DIR}/client_append.log" || \
           ! grep -q "Network Performance Meter" "${TMP_DIR}/client_append.log"; then
            echo "FAIL: --logappend did not preserve existing client log content and append new logs." >&2
            return 1
        fi
    fi

    # 4. Verify Configuration output (--config)
    if [ ! -s "${TMP_DIR}/test.config" ]; then
        echo "FAIL: Configuration file (--config) missing or empty." >&2
        return 1
    fi
    if [ -n "${EXPECT_CONFIG}" ]; then
        if ! grep -qE "${EXPECT_CONFIG}" "${TMP_DIR}/test.config"; then
            echo "FAIL: Configuration file did not match expected pattern '${EXPECT_CONFIG}'." >&2
            cat "${TMP_DIR}/test.config" >&2
            return 1
        fi
    fi

    # 5. Verify Scalar outputs
    if [ "${ENABLE_SCALAR}" -eq 1 ]; then
        _scalar_rc=0
        check_scalar "active"  "${ALL_FLOW_SPECS}" "${ALL_FLOW_PROTOS}" "${RUNTIME}" || _scalar_rc=$?
        if [ "${_scalar_rc}" -ne 0 ]; then
            return "${_scalar_rc}"
        fi

        check_scalar "passive" "${ALL_FLOW_SPECS}" "${ALL_FLOW_PROTOS}" "${RUNTIME}" || _scalar_rc=$?
        if [ "${_scalar_rc}" -ne 0 ]; then
            return "${_scalar_rc}"
        fi
    else
        set -- "${TMP_DIR}"/test-*.sca*
        if [ -e "$1" ]; then
            echo "FAIL: Scalar output '$1' was generated, but --no-scalar was requested." >&2
            return 1
        fi
    fi

    # 6. Verify Vector outputs
    if [ "${ENABLE_VECTOR}" -eq 1 ]; then
        if ! check_vector "active"  "${GLOBAL_ACTIVE_EXPECT_TX}"  "${GLOBAL_ACTIVE_EXPECT_RX}"  "${GLOBAL_ACTIVE_FRAG_TX}"  "${GLOBAL_ACTIVE_FRAG_RX}" "${ALL_FLOW_SPECS}" "${HAS_DEFAULT_FLOW}"; then
            return 1
        fi
        if ! check_vector "passive" "${GLOBAL_PASSIVE_EXPECT_TX}" "${GLOBAL_PASSIVE_EXPECT_RX}" "${GLOBAL_PASSIVE_FRAG_TX}" "${GLOBAL_PASSIVE_FRAG_RX}" "${ALL_FLOW_SPECS}" "${HAS_DEFAULT_FLOW}"; then
            return 1
        fi
    else
        set -- "${TMP_DIR}"/test-*.vec*
        if [ -e "$1" ]; then
            echo "FAIL: Vector output '$1' was generated, but --no-vector was requested." >&2
            return 1
        fi
    fi

    return 0
}

# ====== Main Execution Loop with Retries ==================================
TMP_DIR=""
SERVER_PID=""
CLIENT_PID=""

# shellcheck disable=SC2317,SC2329
cleanup_processes() {
    for _pid in ${CLIENT_PID} ${SERVER_PID}; do
        if [ -n "${_pid}" ] && kill -0 "${_pid}" 2>/dev/null; then
            kill -TERM "${_pid}" 2>/dev/null || true
        fi
    done
    for _pid in ${CLIENT_PID} ${SERVER_PID}; do
        if [ -n "${_pid}" ]; then
            wait "${_pid}" 2>/dev/null || true
        fi
    done
    CLIENT_PID=""
    SERVER_PID=""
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
    if [ -n "${TMP_DIR}" ] && [ -d "${TMP_DIR}" ]; then
        rm -rf "${TMP_DIR}"
    fi
    if [ "${_sig}" = "INT" ]; then
        exit 130
    else
        exit 143
    fi
}

trap cleanup_exit EXIT
trap 'cleanup_signal INT' INT
trap 'cleanup_signal TERM' TERM

ATTEMPT=1
SUCCESS=0

while [ "${ATTEMPT}" -le "${MAX_RETRIES}" ]; do
    _attempt_rc=0
    run_attempt "${ATTEMPT}" || _attempt_rc=$?

    if [ "${_attempt_rc}" -eq 0 ]; then
        SUCCESS=1
        rm -rf "${TMP_DIR}"
        TMP_DIR=""
        break
    elif [ "${_attempt_rc}" -eq 2 ]; then
        echo "WARNING: Attempt ${ATTEMPT}/${MAX_RETRIES} for ${PROTOCOL} flow (${SPEC}) failed due to statistical outlier in random distribution." >&2
        if [ "${ATTEMPT}" -lt "${MAX_RETRIES}" ]; then
            rm -rf "${TMP_DIR}"
            TMP_DIR=""
            sleep 1
        else
            echo "All ${MAX_RETRIES} attempts failed; artifacts preserved in ${TMP_DIR}" >&2
        fi
    else
        echo "FAIL: Attempt ${ATTEMPT} for ${PROTOCOL} flow (${SPEC}) failed with non-retryable error (exit code ${_attempt_rc}). Aborting." >&2
        echo "Artifacts preserved in ${TMP_DIR}" >&2
        exit 1
    fi
    ATTEMPT=$((ATTEMPT + 1))
done

if [ "${SUCCESS}" -eq 1 ]; then
    echo "PASS: ${PROTOCOL} flow test (Port: ${PORT}, Host: ${ADDRESS}, Spec: ${SPEC}, Flows: ${EXPECTED_FLOWS}) passed after ${ATTEMPT} attempt(s)."
    exit 0
else
    exit 1
fi
