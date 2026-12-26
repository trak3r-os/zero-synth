#!/usr/bin/env bash
# ZERO-OS — render the G-funk bank and a combined lead+bass groove.
# Idempotent. Usage: scripts/render-gfunk-demo.sh [build-dir]
# Outputs land in samples/gfunk/ (44.1 kHz stereo S16 WAV).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
OUT="$ROOT/samples/gfunk"
RENDER() { env -u LD_LIBRARY_PATH "$BUILD_DIR/tools/zero-render-preset" "$@"; }
MIX() { env -u LD_LIBRARY_PATH "$BUILD_DIR/tools/zero-mix-wav" "$@"; }
mkdir -p "$OUT"

P="$ROOT/presets/gfunk" # the FM and Digital patches of the bank live with their engines

# 1. Each patch rendered separately (plain, velocity sweep, macro sweep).
for spec in "gfunk glide_whistle 72" "gfunk cruise_bass 36" "gfunk rubber_bass 40" \
            "fm electric_keys 60" "fm soft_chord_stab 57" "digital vowel_hook 55"; do
  set -- $spec
  eng="$1"; name="$2"; note="$3"
  # render-preset plays a fixed phrase; the note argument only documents pitch
  # register. Plain render:
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}.wav" --seconds 4
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}_vel.wav" --seconds 4 --velocity-sweep
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}_macro.wav" --seconds 4 --macro-sweep
done

# 2. First acceptance: Glide Whistle + Cruise Bass, separately and together.
#    Lead with overlapping notes (legato glide), velocity changes and a macro
#    sweep; bass detached with occasional slides.
RENDER --engine gfunk --preset "$P/glide_whistle.json" --out "$OUT/groove_lead.wav" \
  --seconds 4 --legato --velocity-sweep --macro-sweep
RENDER --engine gfunk --preset "$P/cruise_bass.json" --out "$OUT/groove_bass.wav" \
  --seconds 4 --velocity-sweep
MIX "$OUT/groove_lead.wav" "$OUT/groove_bass.wav" "$OUT/groove_mix.wav"

echo "G-funk demo renders in $OUT"
