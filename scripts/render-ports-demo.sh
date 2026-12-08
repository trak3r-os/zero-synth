#!/usr/bin/env bash
# ZERO-OS — render the Felucca port bank (all six engines) to samples/ports/.
# Idempotent. Usage: scripts/render-ports-demo.sh [build-dir]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
OUT="$ROOT/samples/ports"
RENDER() { env -u LD_LIBRARY_PATH "$BUILD_DIR/tools/zero-render-preset" "$@"; }
mkdir -p "$OUT"
for spec in "analog warm_stab" "analog pwm_brass" "analog sync_bass" \
            "phase glass_keys" "phase moving_lead" "phase metal_stab" \
            "lofi chip_bass" "lofi broken_lead" \
            "trio funk_brass" "trio sync_bass" "trio ring_lead" \
            "noise dust_hit" "noise metal_buzz" \
            "wheel dry_organ" "wheel funk_comping" "wheel rotary_gospel"; do
  set -- $spec
  eng="$1"; name="$2"
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}.wav" --seconds 4
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}_vel.wav" --seconds 4 --velocity-sweep
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}_macro.wav" --seconds 4 --macro-sweep
done
echo "Port demo renders in $OUT"
