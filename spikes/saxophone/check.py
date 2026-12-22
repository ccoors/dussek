"""The phrase's checks (throwaway spike): each note's pitch, the note changes' bursts over 6 kHz against the steady
notes', the tongued starts' peaks against the note.

    python3 spikes/saxophone/check.py
"""
import numpy as np
from scipy.signal import butter, sosfilt

import measure as M
import render as R

SR = R.SR


def env(x, win=0.01):
    n = int(win * SR)
    k = len(x) // n
    return np.sqrt(np.mean(x[:k * n].reshape(k, n) ** 2, axis=1)), n


def report(name, events, x):
    hi = sosfilt(butter(4, 6000, "highpass", fs=SR, output="sos"), x)
    e_hi, n = env(hi)
    e, _ = env(x)
    t, cents, bursts, peaks = 0.0, [], [], []
    for i, (m, d, tongued) in enumerate(events):
        a, b = int(t * SR), int((t + d) * SR)
        mid = x[a + int(0.12 * SR):b - int(0.04 * SR)]
        f0 = R.period_f0(mid, SR)
        cents.append(1200 * np.log2(f0 / M.f_of(m)) if np.isfinite(f0) else np.nan)
        steady = np.median(e_hi[(a + int(0.12 * SR)) // n:(b - int(0.04 * SR)) // n])
        if i:
            w = e_hi[max(0, a // n - 4):a // n + 4]
            bursts.append(20 * np.log10(w.max() / (steady + 1e-12) + 1e-12))
        if tongued:
            lv = np.sqrt(np.mean(mid ** 2)) * np.sqrt(2)
            peaks.append(20 * np.log10(np.abs(x[a:a + int(0.1 * SR)]).max() / lv))
        t += d
    print(f"{name}: pitch {np.nanmin(cents):+.0f} to {np.nanmax(cents):+.0f} c (worst {events[int(np.nanargmax(np.abs(cents)))][0]}),",
          f"bursts over 6 kHz {max(bursts):+.1f} dB at most (median {np.median(bursts):+.1f}) re the note's own,",
          f"tongued starts' peaks {max(peaks):+.1f} dB at most re the note's sine peak" if peaks else "")
    print("   per note c:", " ".join(f"{m}:{c:+.0f}" for (m, _, _), c in zip(events, cents)))
    print("   bursts dB:", " ".join(f"{b:+.0f}" for b in bursts))


def main():
    slurred, tongued = R.lines()
    with R.pool() as ex:
        xs = list(ex.map(R.phrase, [slurred, tongued]))
    report("slurred", slurred, xs[0])
    report("tongued", tongued, xs[1])




def onset(x, sr, start):
    """The start's peak over 6 kHz in the 80 ms from `start` (s), in 10 ms frames, dB re the sustained part's."""
    hi = sosfilt(butter(4, 6000, "highpass", fs=sr, output="sos"), x)
    n = int(0.01 * sr)
    k = len(hi) // n
    e = np.sqrt(np.mean(hi[:k * n].reshape(k, n) ** 2, axis=1))
    a = int(start * sr) // n
    steady = np.median(e[a + 25:a + 60])
    return 20 * np.log10(e[a:a + 8].max() / (steady + 1e-12))


def rise(x, sr, start):
    """The time (ms) from `start` until the level (10 ms frames) first reaches 3 dB under the sustained part's."""
    n = int(0.005 * sr)
    k = len(x) // n
    e = np.sqrt(np.mean(x[:k * n].reshape(k, n) ** 2, axis=1))
    a = int(start * sr) // n
    steady = np.median(e[a + 50:a + 120])
    hit = np.nonzero(e[a:] > steady / np.sqrt(2))[0]
    return 5.0 * hit[0] if len(hit) else np.nan


def starts(keys=None):
    """The model's tongued starts against the recordings' (Iowa's notes start tongued), per key and dynamics."""
    import os
    import soundfile as sf
    R.load_fit()
    keys = keys or sorted(R.FIT)
    jobs = [(m, d) for m in keys for d in R.DYN]
    with R.pool() as ex:
        xs = dict(zip(jobs, ex.map(R.fitted, jobs)))
    for d in R.DYN:
        row = []
        for m in keys:
            y, sr = sf.read(R.rec_path(d, m), always_2d=True)
            y = y.mean(axis=1)
            t0 = np.argmax(np.abs(y) > 0.1 * np.abs(y).max()) / sr - 0.01
            row.append((onset(xs[(m, d)], SR, R.HOLD - 0.01), onset(y, sr, max(0.0, t0)),
                        rise(xs[(m, d)], SR, R.HOLD), rise(y, sr, max(0.0, t0))))
        diff = [r[0] - r[1] for r in row]
        print(f"{d}: model - recording, dB:", " ".join(f"{m}:{v:+.0f}" for m, v in zip(keys, diff)),
              f"| median {np.median(diff):+.1f}, model's own median {np.median([r[0] for r in row]):+.1f}")
        print(f"   rise to -3 dB, ms, model/recording:", " ".join(f"{m}:{r[2]:.0f}/{r[3]:.0f}" for m, r in zip(keys, row)))


if __name__ == "__main__":
    import sys
    starts() if sys.argv[1:] == ["starts"] else main()
