"""The phrase's evenness (throwaway spike): per note its level (A-weighted, dB) and its breath (the floor between
the harmonics over 2-10 kHz, dB re the note), in the phrase, alone (the fitted mf note) and in the recording.

    python3 spikes/saxophone/even.py
"""
import os
import sys

import numpy as np
import soundfile as sf
from scipy.signal import bilinear, lfilter

import measure as M
import render as R

SR = R.SR


def a_weight(x, sr):
    f1, f2, f3, f4 = 20.598997, 107.65265, 737.86223, 12194.217
    nums = [(2 * np.pi * f4) ** 2 * 10 ** (1.9997 / 20), 0, 0, 0, 0]
    dens = np.polymul([1, 4 * np.pi * f4, (2 * np.pi * f4) ** 2], [1, 4 * np.pi * f1, (2 * np.pi * f1) ** 2])
    dens = np.polymul(np.polymul(dens, [1, 2 * np.pi * f3]), [1, 2 * np.pi * f2])
    b, a = bilinear(nums, dens, sr)
    return lfilter(b, a, x)


def level(s, sr):
    return 10 * np.log10(np.mean(a_weight(s, sr)[int(0.01 * sr):] ** 2) + 1e-20)


def breath(s, sr, m, lo=2000, hi=10000):
    """The floor between the harmonics, lo-hi Hz, as power per Hz times the band, dB re the note's power."""
    n = 4096
    w = np.hanning(n)
    frames = [s[i:i + n] * w for i in range(0, len(s) - n, n // 2)]
    if not frames:
        return np.nan
    P = np.mean(np.abs(np.fft.rfft(frames, axis=1)) ** 2, axis=0)
    fr = np.fft.rfftfreq(n, 1 / sr)
    f0 = M.f_of(m)
    off = np.abs(fr / f0 - np.round(fr / f0))
    band = (fr > lo) & (fr < hi) & (off > 0.3)
    allb = fr > 50
    return 10 * np.log10(np.median(P[band]) * ((fr > lo) & (fr < hi)).sum() / P[allb].sum())


def table(events, x, gain):
    t, rows = 0.0, []
    for m, d, _ in events:
        a, b = int((t + 0.1) * SR), int((t + d - 0.03) * SR)
        s = x[a:b] * gain
        rows.append((m, level(s, SR), breath(s, SR, m)))
        t += d
    return rows


def main():
    R.load_fit()
    slurred, tongued = R.lines()
    keys = sorted(set(R.LINE))
    gain = R.model_gain(keys, R.REC_ROOT)
    with R.pool() as ex:
        xs = list(ex.map(R.phrase, [slurred, tongued]))
        alone = dict(zip(keys, ex.map(R.fitted, [(m, "mf") for m in keys])))
    al, rec = {}, {}
    for m in keys:
        s = alone[m][int(0.4 * SR):int(1.0 * SR)] * gain
        al[m] = (level(s, SR), breath(s, SR, m))
        y, sr = sf.read(R.rec_path("mf", m), always_2d=True)
        y = M.sustained(y.mean(axis=1), sr)
        rec[m] = (level(y, sr), breath(y, sr, m))
    for name, ev, x in (("slurred", slurred, xs[0]), ("tongued", tongued, xs[1])):
        rows = table(ev, x, gain)
        lv = np.array([r[1] for r in rows])
        br = np.array([r[2] for r in rows])
        print(f"{name}: level spread {lv.max() - lv.min():.1f} dB (sd {lv.std():.1f}), breath spread "
              f"{br.max() - br.min():.1f} dB (sd {br.std():.1f})")
        print("  note  level  alone  rec   | breath alone  rec")
        for (m, l, b) in rows:
            print(f"  {m:4d} {l:6.1f} {al[m][0]:6.1f} {rec[m][0]:6.1f} | {b:6.1f} {al[m][1]:6.1f} {rec[m][1]:6.1f}")
    ra = np.array([rec[m][0] for m in keys]); rb = np.array([rec[m][1] for m in keys])
    print(f"recordings over these keys: level spread {ra.max() - ra.min():.1f} dB, breath spread {rb.max() - rb.min():.1f} dB")


if __name__ == "__main__":
    main()
