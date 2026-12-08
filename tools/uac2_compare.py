#!/usr/bin/env python3
"""Compare a WAV played by the Pi into the UAC2 gadget with what the host captured.

    uac2_compare.py ORIGINAL.wav CAPTURED.wav [--json]

Both files are 16-bit stereo PCM. The capture starts at an unknown offset (the
host recorder is started before the Pi plays) and has extra silence at both ends,
so the capture is aligned to the original by cross-correlation, then compared
sample by sample.

Verdicts (mechanical):
  EXACT  every sample identical after alignment: the USB audio path is bit-exact
  CLOSE  not identical but relative RMS error < 1e-3 (e.g. a few lost samples)
  FAIL   anything else (dropouts, drift, wrong level, alignment not found)

Dev-host tool; Python is not part of the audio path (AGENTS.md).
"""
import json
import sys
import wave

import numpy as np


def read_wav(path):
    with wave.open(path, "rb") as w:
        if w.getsampwidth() != 2 or w.getnchannels() != 2:
            raise SystemExit(f"{path}: expected 16-bit stereo, got "
                             f"{8 * w.getsampwidth()}-bit x{w.getnchannels()}")
        raw = w.readframes(w.getnframes())
        rate = w.getframerate()
    return np.frombuffer(raw, dtype="<i2").reshape(-1, 2).astype(np.int64), rate


def find_offset(orig, cap, probe_frames=44100 * 2):
    """Frame offset in `cap` where `orig` starts, by FFT cross-correlation of a
    probe taken from the loudest 2 s of the original (so silent intros don't
    confuse it). Returns (offset, probe_start)."""
    mono_o = orig.sum(axis=1).astype(np.float64)
    mono_c = cap.sum(axis=1).astype(np.float64)
    n = min(probe_frames, len(mono_o))
    # loudest window of the original
    csum = np.concatenate([[0.0], np.cumsum(mono_o ** 2)])
    energy = csum[n:] - csum[:-n]
    p0 = int(np.argmax(energy)) if len(energy) else 0
    probe = mono_o[p0:p0 + n]
    size = 1 << int(np.ceil(np.log2(len(mono_c) + n)))
    corr = np.fft.irfft(np.fft.rfft(mono_c, size) * np.conj(np.fft.rfft(probe, size)), size)
    corr = corr[:len(mono_c) - n + 1]
    pos = int(np.argmax(corr))
    return pos - p0, p0


def compare(orig, cap):
    off, _ = find_offset(orig, cap)
    res = {"offset_frames": off, "orig_frames": int(len(orig)), "cap_frames": int(len(cap))}
    if off < 0 or off + len(orig) > len(cap):
        res.update(verdict="FAIL", reason="capture shorter than original after alignment "
                                          "(stream cut off or alignment wrong)")
        return res
    seg = cap[off:off + len(orig)]
    diff = seg - orig
    bad = np.any(diff != 0, axis=1)
    nbad = int(bad.sum())
    ref = np.sqrt(np.mean(orig.astype(np.float64) ** 2)) + 1e-12
    rel = float(np.sqrt(np.mean(diff.astype(np.float64) ** 2)) / ref)
    # zero runs in the capture where the original is not silent = dropouts
    dropped = int(np.sum(np.all(seg == 0, axis=1) & np.any(orig != 0, axis=1)))
    res.update(mismatched_frames=nbad, max_abs_diff=int(np.abs(diff).max()) if len(diff) else 0,
               rel_rms_error=rel, dropout_frames=dropped)
    if nbad == 0:
        res["verdict"] = "EXACT"
    elif rel < 1e-3:
        res["verdict"] = "CLOSE"
    else:
        res["verdict"] = "FAIL"
        res["reason"] = "samples differ (dropouts, drift or level change)"
    return res


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    if len(args) != 2:
        print(__doc__)
        return 2
    orig, r1 = read_wav(args[0])
    cap, r2 = read_wav(args[1])
    if r1 != r2:
        print(f"sample rate mismatch: original {r1} Hz, capture {r2} Hz")
        return 1
    res = compare(orig, cap)
    if "--json" in argv:
        print(json.dumps(res))
    else:
        extra = "".join(f" {k}={v}" for k, v in res.items() if k != "verdict")
        print(f"{res['verdict']}{extra}")
    return 0 if res["verdict"] in ("EXACT", "CLOSE") else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
