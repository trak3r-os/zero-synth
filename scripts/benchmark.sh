#!/usr/bin/env bash
# ZERO-OS — benchmark the SINE engine offline: DSP time per block and
# effective polyphony headroom on this CPU. No audio hardware needed.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
BIN="$BUILD_DIR/tools/zero-render-demo"

if [[ ! -x "$BIN" ]]; then
  "$ROOT/scripts/build.sh"
fi

echo "== ZERO-OS offline benchmark (engine: sine, 48 kHz, 256-frame blocks) =="
for secs in 1 5; do
  echo "-- render ${secs}s:"
  env -u LD_LIBRARY_PATH "$BIN" "/tmp/zero_bench_${secs}s.wav" "$secs" sine
done
echo "Note: 'max block time' is wall-clock DSP time for one 256-frame block."
echo "On the Pi Zero ARMv6, compare against the 5.33 ms block budget (256/48000)."
