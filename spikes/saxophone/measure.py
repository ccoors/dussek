"""The recordings' sustained parts, per note and dynamics: level, pitch and harmonics (throwaway spike).

    python3 spikes/saxophone/measure.py   -> out/recorded.json

Reads data/iowa-mis-woodwinds/notes/AltoSax.NoVib/<dyn>/<midi>.wav (analysis/split_brass.py's cut of Iowa's runs,
the notes without vibrato).
"""
import json
import os
import sys

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
NOTES = os.path.join(REPO, "data", "iowa-mis-woodwinds", "notes", "AltoSax.NoVib")
OUT = os.path.join(HERE, "out")
NH = 16


def f_of(m):
    return 440.0 * 2 ** ((m - 69) / 12)


def pitch(x, sr, near):
    s = x - x.mean()
    ac = np.fft.irfft(np.abs(np.fft.rfft(s, 2 * len(s))) ** 2)[: len(s)]
    lo, hi = int(sr / (near * 1.2)), int(sr / (near / 1.2))
    i = lo + int(np.argmax(ac[lo:hi]))
    a, b, c = ac[i - 1:i + 2]
    return sr / (i + 0.5 * (a - c) / (a - 2 * b + c))


def harmonics(x, sr, f0, nh=NH):
    """dB of each harmonic's peak in a Hann window, re full scale of a sine."""
    n = len(x)
    w = np.hanning(n)
    X = np.abs(np.fft.rfft(x * w)) * 2 / w.sum()
    fr = np.fft.rfftfreq(n, 1 / sr)
    out = []
    for k in range(1, nh + 1):
        f = k * f0
        if f > sr / 2 - 500:
            out.append(None)
            continue
        band = (fr > f - 0.3 * f0) & (fr < f + 0.3 * f0)
        out.append(float(20 * np.log10(X[band].max() + 1e-12)))
    return out


def sustained(x, sr):
    """The steady middle: from 0.25 s after the start to 0.25 s before the end, at most 1 s."""
    a = int(0.25 * sr)
    b = min(len(x) - int(0.25 * sr), a + sr)
    return x[a:b] if b - a > sr // 5 else x[len(x) // 4: 3 * len(x) // 4]


def measure(x, sr, m):
    s = sustained(x, sr)
    f0 = pitch(s, sr, f_of(m))
    h = harmonics(s, sr, f0)
    return {"level_db": float(10 * np.log10(np.mean(s ** 2) + 1e-20)), "cents": float(1200 * np.log2(f0 / f_of(m))),
            "harm_db": h}


def main():
    os.makedirs(OUT, exist_ok=True)
    rec = {}
    for dyn in ("pp", "mf", "ff"):
        for name in sorted(os.listdir(os.path.join(NOTES, dyn))):
            if not name.endswith(".wav"):
                continue
            m = int(name[:-4])
            x, sr = sf.read(os.path.join(NOTES, dyn, name), always_2d=True)
            rec[f"{m}_{dyn}"] = measure(x.mean(axis=1), sr, m)
    # a key the recording lacks (pp 56, 57 and 79) takes its nearest neighbor's at that dynamics in its register
    for dyn in ("pp", "mf", "ff"):
        for lo, hi in ((49, 65), (65, 81)):
            for m in range(lo, hi):
                if f"{m}_{dyn}" not in rec:
                    k = min((k for k in range(lo, hi) if f"{k}_{dyn}" in rec), key=lambda k: (abs(k - m), k))
                    rec[f"{m}_{dyn}"] = dict(rec[f"{k}_{dyn}"], stand_in=k)
    json.dump(rec, open(os.path.join(OUT, "recorded.json"), "w"), indent=1)
    for m in range(49, 81, 3):
        r = rec.get(f"{m}_mf")
        if r:
            h = r["harm_db"]
            print(m, f"{r['level_db']:6.1f} dB {r['cents']:+5.0f} c", " ".join(f"{v - h[0]:+4.0f}" for v in h[:8] if v is not None))


if __name__ == "__main__":
    sys.exit(main())
