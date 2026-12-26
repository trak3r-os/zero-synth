#!/usr/bin/env bash
# ZERO-OS — run every unit test once, in parallel processes.
# Same coverage as `zero_tests` without arguments: each test case runs exactly
# once in its own process, except the PanelHw suite (its cases share one
# settings file, so it stays serial). The two preset sweeps are split into
# shards. Fails if any case fails or if a case is missing from the results.
# Usage: scripts/test-parallel.sh [build-dir] [jobs] [name-regex]
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${1:-$ROOT/build}"
JOBS="${2:-8}"
MATCH="${3:-.}"
BIN="$BUILD/tests/zero_tests"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
unset LD_LIBRARY_PATH

"$BIN" --list | grep -E "$MATCH" > "$OUT/all"
{
    grep -E '^PanelHw\.' "$OUT/all" > /dev/null && echo "suite PanelHw. 0/1"
    grep -vE '^PanelHw\.' "$OUT/all" | while read -r t; do
        case "$t" in
        EngineStress.NoDcOffsetOnDefaultPatchesAndFactoryPresets | EngineStress.EveryFactoryPresetLoadsAndRendersCleanly)
            for i in 0 1 2 3 4 5 6 7; do echo "exact $t $i/8"; done ;;
        *) echo "exact $t 0/1" ;;
        esac
    done
} > "$OUT/jobs"

run_one() { # kind name shard
    local flag=--exact
    [ "$1" = suite ] && flag=--filter
    ZERO_TEST_SHARD="$3" "$BIN" $flag "$2" > "$OUT/$2.${3/\//of}.log" 2>&1 || echo "$2 ($3)" >> "$OUT/failed"
}
export -f run_one
export OUT BIN
xargs -P "$JOBS" -L 1 bash -c 'run_one "$1" "$2" "$3"' _ < "$OUT/jobs"

want=$(sort -u "$OUT/all" | wc -l)
passed=$(cat "$OUT"/*.log | sed -n 's/^\[ PASS \] //p' | sort -u | wc -l)
if [ -s "$OUT/failed" ]; then
    echo "FAILED:"; sort "$OUT/failed"
    cat "$OUT"/*.log | grep -E "CHECK failed|EXCEPTION|^  " | sort -u | head -80
    exit 1
fi
[ "$passed" -eq "$want" ] || { echo "only $passed of $want cases reported PASS"; exit 1; }
echo "$passed test cases passed"
