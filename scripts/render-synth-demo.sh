#!/usr/bin/env bash
# ZERO-OS — render the original synth bank (chorus_poly / ladder_mono /
# layered_pcm / padsynth) to samples/synth/. Idempotent.
# Usage: scripts/render-synth-demo.sh [build-dir]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
OUT="$ROOT/samples/synth"
RENDER() { env -u LD_LIBRARY_PATH "$BUILD_DIR/tools/zero-render-preset" "$@"; }
mkdir -p "$OUT"
for spec in "chorus_poly midnight_ensemble" "chorus_poly amber_comp" \
            "chorus_poly soft_focus" "chorus_poly polar_keys" \
            "ladder_mono rubber_pocket" "ladder_mono chrome_line" \
            "ladder_mono low_beam" "ladder_mono hot_contour" \
            "layered_pcm orbital_choir" "layered_pcm metro_strings" \
            "layered_pcm prism_keys" "layered_pcm soft_relay" \
            "padsynth tape_horizon" "padsynth glass_weather" \
            "padsynth tide_choir" "padsynth afterlight"; do
  set -- $spec
  eng="$1"; name="$2"
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}.wav" --seconds 5
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}_vel.wav" --seconds 5 --velocity-sweep
  RENDER --engine "$eng" --preset "$ROOT/presets/$eng/$name.json" --out "$OUT/${name}_macro.wav" --seconds 5 --macro-sweep
done
# Ladder Mono audition phrases: a syncopated detached bass and a legato lead
# (glide audible) on the two characteristic patches.
RENDER --engine ladder_mono --preset "$ROOT/presets/ladder_mono/rubber_pocket.json" \
  --out "$OUT/ladder_bass_phrase.wav" --seconds 5
RENDER --engine ladder_mono --preset "$ROOT/presets/ladder_mono/chrome_line.json" \
  --out "$OUT/ladder_lead_legato.wav" --seconds 5 --legato
echo "Synth demo renders in $OUT"
