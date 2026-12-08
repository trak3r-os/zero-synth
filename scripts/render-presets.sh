#!/bin/sh
# ZERO-OS — render every factory preset of an engine to comparable WAVs.
# Same MIDI phrase (C minor pentatonic, 8ths @ 120 BPM, 4 s @ 44.1 kHz stereo
# S16) and comparable level (peak/RMS printed by zero-render-preset).
# Three variants per preset:
#   <preset>.wav            fixed velocity 0.9
#   <preset>_velocity.wav   alternating soft/loud (timbre response)
#   <preset>_macros.wav     macro 21 swept up, macro 22 swept down (automation)
# Usage: scripts/render-presets.sh <engine> [build/tools dir]
#        scripts/render-presets.sh all
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
RENDER="${2:-$ROOT/build/tools/zero-render-preset}"
OUT="$ROOT/samples"
ENGINE="${1:-all}"

render_engine() {
    eng="$1"
    dir="$ROOT/presets/$eng"
    [ -d "$dir" ] || { echo "no presets for engine '$eng'" >&2; return 0; }
    mkdir -p "$OUT/$eng"
    for p in "$dir"/*.json; do
        name="$(basename "$p" .json)"
        echo "== $eng/$name"
        "$RENDER" --engine "$eng" --preset "$p" --out "$OUT/$eng/$name.wav" --seconds 4
        "$RENDER" --engine "$eng" --preset "$p" --out "$OUT/$eng/${name}_velocity.wav" --seconds 4 --velocity-sweep
        "$RENDER" --engine "$eng" --preset "$p" --out "$OUT/$eng/${name}_macros.wav" --seconds 4 --macro-sweep
    done
}

if [ "$ENGINE" = "all" ]; then
    for d in "$ROOT"/presets/*/; do
        render_engine "$(basename "$d")"
    done
else
    render_engine "$ENGINE"
fi
echo "renders in $OUT"
