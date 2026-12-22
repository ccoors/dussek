"""The recorded player's vibrato, per note and dynamics (throwaway spike).

    python3 spikes/saxophone/vibrato.py   -> out/vibrato.json

Reads the notes with vibrato (data/iowa-mis-woodwinds/notes/AltoSax.Vib/<dyn>/<midi>.wav). Per note: the pitch and
the level every 5 ms (a 40 ms window), then over the sustain the swing's rate (the pitch track's spectral peak, 3 to
9 Hz), its depth in pitch (c, half the peak-to-peak of a sine of the swing's RMS) and in level (dB, the same), the
lag of the level's swing behind the pitch's (as a share of a cycle), and the onset: from the note's rise (its level
within 6 dB of the sustain's) to the swing reaching half its sustained depth.
"""
import json
import os
import sys

import numpy as np
import soundfile as sf
from scipy.signal import butter, sosfiltfilt

import measure as M

NOTES = os.path.join(M.REPO, "data", "iowa-mis-woodwinds", "notes", "AltoSax.Vib")
HOP, WIN = 0.005, 0.040


def tracks(x, sr, m):
    """The pitch (c re the note's mean) and the level (dB) every HOP s."""
    f_near = M.f_of(m)
    h, w = int(HOP * sr), int(WIN * sr)
    t, c, lv = [], [], []
    for a in range(0, len(x) - w, h):
        s = x[a:a + w]
        e = float(np.mean(s ** 2))
        t.append((a + w / 2) / sr)
        lv.append(10 * np.log10(e + 1e-20))
        try:
            c.append(1200 * np.log2(M.pitch(s, sr, f_near) / f_near))
        except Exception:
            c.append(np.nan)
    return np.array(t), np.array(c), np.array(lv)


def swing(t, v, lo=3.0, hi=9.0):
    """The rate (Hz) and the band-passed swing of a track."""
    fs = 1 / HOP
    v = v - np.nanmean(v)
    v = np.nan_to_num(v)
    n = 1 << int(np.ceil(np.log2(len(v) * 8)))
    V = np.abs(np.fft.rfft(v * np.hanning(len(v)), n))
    fr = np.fft.rfftfreq(n, HOP)
    band = (fr >= lo) & (fr <= hi)
    rate = float(fr[band][np.argmax(V[band])])
    b = sosfiltfilt(butter(2, [0.6 * rate, 1.6 * rate], "bandpass", fs=fs, output="sos"), v)
    return rate, b


def measure(x, sr, m):
    t, c, lv = tracks(x, sr, m)
    top = np.percentile(lv, 90)
    on = int(np.argmax(lv > top - 6))  # the note's rise
    off = len(lv) - int(np.argmax(lv[::-1] > top - 6))
    a, b = on + int(0.4 / HOP), off - int(0.15 / HOP)  # the sustain: from 0.4 s after the rise
    if b - a < int(0.6 / HOP):
        return None
    good = np.isfinite(c[a:b])
    if good.mean() < 0.9:
        return None
    rate, sc = swing(t[a:b], c[a:b])
    _, sl = swing(t[a:b], lv[a:b])
    depth_c = float(np.sqrt(2) * np.std(sc))
    depth_db = float(np.sqrt(2) * np.std(sl))
    # the level's lag behind the pitch, as a share of a cycle (cross-correlation's peak within one cycle)
    lags = np.arange(-int(1 / rate / HOP), int(1 / rate / HOP) + 1)
    xc = [np.dot(sc[max(0, -k):len(sc) - max(0, k)], sl[max(0, k):len(sl) - max(0, -k)]) for k in lags]
    lag = float(lags[int(np.argmax(xc))] * HOP * rate)
    # the onset: the swing's envelope from the rise, its half of the sustained depth
    _, full = swing(t[on:b], c[on:b])
    env = np.abs(sosfiltfilt(butter(2, rate / 2, fs=1 / HOP, output="sos"), np.abs(full))) * np.pi / 2
    half = int(np.argmax(env > 0.5 * depth_c)) if np.any(env > 0.5 * depth_c) else 0
    return {"rate_hz": rate, "depth_c": depth_c, "depth_db": depth_db, "level_lag_cycles": lag,
            "onset_s": float(half * HOP), "sustain_s": float((b - a) * HOP)}


def main():
    os.makedirs(M.OUT, exist_ok=True)
    out = {}
    for dyn in ("pp", "mf", "ff"):
        folder = os.path.join(NOTES, dyn)
        for name in sorted(os.listdir(folder), key=lambda n: (len(n), n)):
            if not name.endswith(".wav"):
                continue
            m = int(name[:-4])
            x, sr = sf.read(os.path.join(folder, name), always_2d=True)
            r = measure(x.mean(axis=1), sr, m)
            if r:
                out[f"{m}_{dyn}"] = r
    json.dump(out, open(os.path.join(M.OUT, "vibrato.json"), "w"), indent=1)
    for dyn in ("pp", "mf", "ff"):
        rs = [v for k, v in out.items() if k.endswith(dyn)]
        if not rs:
            continue
        med = lambda key: np.median([r[key] for r in rs])
        q = lambda key: (np.percentile([r[key] for r in rs], 25), np.percentile([r[key] for r in rs], 75))
        print(f"{dyn}: {len(rs)} notes; rate {med('rate_hz'):.2f} Hz ({q('rate_hz')[0]:.2f}-{q('rate_hz')[1]:.2f}),"
              f" pitch {med('depth_c'):.1f} c ({q('depth_c')[0]:.1f}-{q('depth_c')[1]:.1f}),"
              f" level {med('depth_db'):.2f} dB, lag {med('level_lag_cycles'):+.2f} cycle, onset {med('onset_s'):.2f} s")
    for m in range(49, 81, 4):
        r = out.get(f"{m}_mf")
        if r:
            print(m, f"{r['rate_hz']:.2f} Hz {r['depth_c']:5.1f} c {r['depth_db']:4.2f} dB lag {r['level_lag_cycles']:+.2f}"
                     f" onset {r['onset_s']:.2f} s")


if __name__ == "__main__":
    sys.exit(main())
