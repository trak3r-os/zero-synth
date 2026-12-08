#!/usr/bin/env bash
# ZERO-OS — record the synth's UAC2 USB audio on the HOST computer and compare
# it with what the Pi sent.
#
# Prerequisite (on the Pi): `sudo scripts/uac2-bench.sh up` so the Pi enumerates as
# a UAC2 sound card on this host, and WAVs rendered on the Pi, e.g.
#   zero-engine-check --presets <presets> --out ~/wavs
#
# Per WAV: start `arecord` here on the "ZERO-OS Synth" card, make the Pi play the
# WAV into its UAC2 gadget (`aplay` over SSH), then align + compare with
# tools/uac2_compare.py. Verdicts EXACT / CLOSE / FAIL, see that tool.
#
#   scripts/uac2-capture.sh --pi user@host --pi-wavs DIR [--out DIR]
#                           [--only REGEX] [--card hw:N,0] [--pi-pcm hw:UAC2Gadget,0]
# Needs: arecord (alsa-utils) and python3 + numpy here; aplay on the Pi.
set -euo pipefail

PI="" PI_WAVS="" OUT="uac2-capture" ONLY="." CARD="" PI_PCM="hw:CARD=UAC2Gadget,DEV=0"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --pi) PI="$2"; shift ;;
    --pi-wavs) PI_WAVS="$2"; shift ;;
    --out) OUT="$2"; shift ;;
    --only) ONLY="$2"; shift ;;
    --card) CARD="$2"; shift ;;
    --pi-pcm) PI_PCM="$2"; shift ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
  shift
done
[[ -n "$PI" && -n "$PI_WAVS" ]] || { sed -n '2,19p' "$0"; exit 2; }

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CMP="$HERE/../tools/uac2_compare.py"
SSH=(ssh -o ConnectTimeout=10 -o BatchMode=yes "$PI")

if [[ -z "$CARD" ]]; then
  # `card N: Name [Long name], device 0: ...` -> the card whose name mentions the gadget.
  n="$(arecord -l | awk '/^card [0-9]+:.*(ZERO|UAC2|Synth)/ {gsub(":","",$2); print $2; exit}')"
  [[ -n "$n" ]] || { echo "No ZERO-OS / UAC2 capture card on this host. Is 'uac2-bench.sh up' active?" >&2
                      arecord -l >&2; exit 1; }
  CARD="hw:$n,0"
fi
echo "[capture] host capture device: $CARD   Pi playback device: $PI_PCM"
mkdir -p "$OUT"

mapfile -t files < <("${SSH[@]}" "ls -1 $PI_WAVS/*.wav" | grep -E "$ONLY")
(( ${#files[@]} > 0 )) || { echo "no WAVs matched on the Pi" >&2; exit 1; }

exact=0 close=0 fail=0
printf '%-42s %s\n' "file" "verdict"
for f in "${files[@]}"; do
  base="$(basename "$f" .wav)"
  bytes="$("${SSH[@]}" "stat -c %s '$f'")"
  secs=$(( (bytes - 44) / 4 / 44100 + 4 ))          # play time + lead-in/out margin
  arecord -q -D "$CARD" -f S16_LE -r 44100 -c 2 -d "$secs" -t wav "$OUT/$base.wav" &
  rec=$!
  sleep 0.7                                          # recorder must be streaming first
  if ! "${SSH[@]}" "aplay -q -D '$PI_PCM' '$f'"; then
    echo "  aplay failed on the Pi for $f" >&2
  fi
  wait "$rec" || true
  # original = the Pi's WAV, fetched over the SSH link only for comparison
  scp -q "$PI:$f" "$OUT/$base.orig.wav"
  res="$(python3 -I "$CMP" "$OUT/$base.orig.wav" "$OUT/$base.wav" || true)"
  v="${res%% *}"
  case "$v" in EXACT) exact=$((exact+1)) ;; CLOSE) close=$((close+1)) ;; *) fail=$((fail+1)) ;; esac
  printf '%-42s %s\n' "$base" "$(cut -c1-160 <<<"$res")"
done
echo
echo "[capture] ${#files[@]} files: $exact EXACT, $close CLOSE, $fail FAIL (captures in $OUT/)"
(( fail == 0 ))
