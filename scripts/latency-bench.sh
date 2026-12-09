#!/usr/bin/env bash
# ZERO-OS — measure MIDI -> sound latency and daemon xruns on the board, without touching the
# installed service: start a SECOND zero-os-daemon on one ALSA Loopback subdevice, probe it
# with zero-latency-probe, stop it and print the daemon's own counters.
#
#   scripts/latency-bench.sh rt|nonrt ENGINE [latency|chord|both] [NOTES] [SECONDS]
#
#   rt     run as root so the daemon's SCHED_FIFO request succeeds (sudo scripts/latency-bench.sh rt ...)
#   nonrt  run as an ordinary user (RLIMIT_RTPRIO 0): the daemon falls back to normal scheduling
#
# Environment: ZERO_DAEMON_ARGS (extra daemon options, e.g. "--block 128"), ZERO_DAEMON (default /opt/zero-os/bin/zero-os-daemon), ZERO_LATENCY_PROBE (default
# next to the daemon), ZERO_WORKDIR (default /opt/zero-os/share/zero-os, where `presets` lives),
# ZERO_LOOPBACK_SUBDEV (default 3; must be closed: the live service normally uses subdevice 0).
#
# What it measures: the path MIDI (ALSA sequencer) -> daemon -> ALSA playback buffer -> Loopback
# capture, in a process that is not real time. What it does not: USB/UAC2 or DAC latency, a real
# MIDI source's own jitter, anything about other hosts. Needs `aconnect`, snd-aloop loaded.
set -euo pipefail

MODE="${1:-}"; ENGINE="${2:-}"; WHAT="${3:-both}"; NOTES="${4:-8}"; SECS="${5:-20}"
if [[ "$MODE" != rt && "$MODE" != nonrt || -z "$ENGINE" ]]; then sed -n '2,10p' "$0"; exit 2; fi
if [[ "$MODE" == rt && $EUID -ne 0 ]]; then echo "rt mode needs root: sudo $0 $*" >&2; exit 1; fi
if [[ "$MODE" == nonrt && $EUID -eq 0 ]]; then echo "nonrt mode must run as an ordinary user" >&2; exit 1; fi

DAEMON="${ZERO_DAEMON:-/opt/zero-os/bin/zero-os-daemon}"
PROBE="${ZERO_LATENCY_PROBE:-$(dirname "$DAEMON")/zero-latency-probe}"
WORKDIR="${ZERO_WORKDIR:-/opt/zero-os/share/zero-os}"
SUB="${ZERO_LOOPBACK_SUBDEV:-3}"
PCM="hw:CARD=Loopback,DEV=0,SUBDEV=$SUB"; CAP="hw:CARD=Loopback,DEV=1,SUBDEV=$SUB"
[[ -x "$DAEMON" && -x "$PROBE" ]] || { echo "need $DAEMON and $PROBE (set ZERO_DAEMON / ZERO_LATENCY_PROBE)" >&2; exit 1; }
[[ -d /proc/asound/Loopback ]] || { echo "no ALSA Loopback card (sudo modprobe snd-aloop)" >&2; exit 1; }
if ! grep -q closed "/proc/asound/Loopback/pcm0p/sub$SUB/status" 2>/dev/null; then
  echo "Loopback subdevice $SUB is in use; pick another with ZERO_LOOPBACK_SUBDEV" >&2; exit 1
fi
[[ -d "$WORKDIR" ]] && cd "$WORKDIR"

LOG="$(mktemp /tmp/zero-latency-bench.XXXXXX)"
# shellcheck disable=SC2086  # ZERO_DAEMON_ARGS is intentionally word-split (e.g. "--block 128")
"$DAEMON" --engine "$ENGINE" --pcm "$PCM" --require-alsa --no-link ${ZERO_DAEMON_ARGS:-} > "$LOG" 2>&1 &
DPID=$!
trap 'kill -TERM $DPID 2>/dev/null || true; rm -f "$LOG"' EXIT
sleep 4
kill -0 "$DPID" 2>/dev/null || { echo "daemon died:"; cat "$LOG"; exit 1; }
DEST="$(aconnect -l | awk -v pid="$DPID" '/^client/ { c=$2; sub(":","",c); hit = ($0 ~ "pid=" pid "\\]") } hit && /^ +[0-9]+ / { print c ":" $1; exit }')"
[[ -n "$DEST" ]] || { echo "could not find the daemon's sequencer port" >&2; exit 1; }
echo "== mode=$MODE engine=$ENGINE user=$(id -un) daemon pid=$DPID dest=$DEST pcm=$PCM"
echo "-- daemon threads (CLS FF = SCHED_FIFO, TS = normal):"; ps -L -o tid,cls,rtprio,comm -p "$DPID" | sed 's/^/   /'
if [[ "$WHAT" == latency || "$WHAT" == both ]]; then "$PROBE" --cap "$CAP" --dest "$DEST" --count 40 --period 64; fi
if [[ "$WHAT" == chord   || "$WHAT" == both ]]; then "$PROBE" --cap "$CAP" --dest "$DEST" --mode chord --notes "$NOTES" --seconds "$SECS" --period 64; fi
echo "-- daemon CPU over the run:"; ps -L -o tid,cls,rtprio,pcpu,time,comm -p "$DPID" | sed 's/^/   /'
kill -TERM "$DPID"; wait "$DPID" 2>/dev/null || true
echo "-- daemon:"; grep -E "audio stopped|running on|engine:|warn" "$LOG" | sed 's/^/   /'
