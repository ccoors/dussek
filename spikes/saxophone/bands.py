"""The spectrum's top per octave band (throwaway spike): per key the harmonics' median peak and the floor between
them, dB re the note's power, model (fitted) against the recording.

    python3 spikes/saxophone/bands.py [pp|mf|ff]
"""
import os
import sys

import numpy as np
import soundfile as sf

import measure as M
import render as R

SR = R.SR
BANDS = ((1000, 2000), (2000, 4000), (4000, 8000), (8000, 16000))


def bands(s, sr, m):
    n = 8192
    w = np.hanning(n)
    P = np.mean([np.abs(np.fft.rfft(s[i:i + n] * w)) ** 2 for i in range(0, len(s) - n, n // 2)], axis=0)
    fr = np.fft.rfftfreq(n, 1 / sr)
    tot = P[fr > 50].sum()
    f0 = M.pitch(s, sr, M.f_of(m))
    out = []
    for lo, hi in BANDS:
        pk, fl = [], []
        for k in range(1, int(hi / f0) + 1):
            f = k * f0
            if f < lo or f > hi:
                continue
            near = np.abs(fr - f) < 0.15 * f0
            between = (np.abs(fr - f) > 0.3 * f0) & (np.abs(fr - f) < 0.5 * f0)
            pk.append(P[near].max())
            fl.append(np.median(P[between]))
        out.append((10 * np.log10(np.median(pk) / tot), 10 * np.log10(np.median(fl) / tot)) if pk else (np.nan, np.nan))
    return out


def main(d="mf", keys=R.KEYS):
    R.load_fit()
    with R.pool() as ex:
        xs = dict(zip(keys, ex.map(R.fitted, [(m, d) for m in keys])))
    print(f"{d}: per band the harmonics' median peak / the floor between them, dB re the note; model - recording")
    print("key  " + "  ".join(f"{lo // 1000}-{hi // 1000} kHz peak/floor".ljust(26) for lo, hi in BANDS))
    for m in keys:
        y, sr = sf.read(R.rec_path(d, m), always_2d=True)
        r = bands(M.sustained(y.mean(axis=1), sr), sr, m)
        x = bands(xs[m][int(0.4 * SR):int(1.3 * SR)], SR, m)
        print(f"{m:3d}  " + "  ".join(f"{a[0]:4.0f}/{a[1]:4.0f} vs {b[0]:4.0f}/{b[1]:4.0f}".ljust(26) for a, b in zip(x, r)))


if __name__ == "__main__":
    main(*(sys.argv[1:2] or ["mf"]))
