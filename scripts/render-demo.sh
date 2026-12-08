#!/usr/bin/env bash
# ZERO-OS — render a demo WAV with the offline backend (no audio hardware).
# Usage: scripts/render-demo.sh [output.wav] [seconds] [engine]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
OUT="${1:-$ROOT/zero_demo.wav}"
SECONDS_ARG="${2:-4.0}"
ENGINE="${3:-sine}"

BIN="$BUILD_DIR/tools/zero-render-demo"
if [[ ! -x "$BIN" ]]; then
  echo "render-demo not built; running scripts/build.sh first" >&2
  "$ROOT/scripts/build.sh"
fi

env -u LD_LIBRARY_PATH "$BIN" "$OUT" "$SECONDS_ARG" "$ENGINE"
echo "WAV written to $OUT"
