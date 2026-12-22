"""The dynamics (throwaway spike): per key the A-weighted level of pp and ff re mf, and the harmonics 2-6 re the
1st, model (fitted, trimmed) against the recording.

    python3 spikes/saxophone/dyn.py
"""
import os

import numpy as np
import soundfile as sf

import even as E
import measure as M
import render as R

SR = R.SR


def stats(x, sr, m):
    h = M.measure(x, sr, m)["harm_db"][:6]
    return E.level(x, sr), np.array([(v if v is not None else np.nan) - h[0] for v in h[1:]])


def table():
    R.load_fit()
    keys = sorted(R.FIT)
    jobs = [(m, d) for m in keys for d in R.DYN]
    with R.pool() as ex:
        mod = {j: stats(x[int(0.4 * SR):int(1.3 * SR)], SR, j[0]) for j, x in zip(jobs, ex.map(R.fitted, jobs))}
    rec = {}
    for m, d in jobs:
        y, sr = sf.read(R.rec_path(d, m), always_2d=True)
        rec[(m, d)] = stats(M.sustained(y.mean(axis=1), sr), sr, m)
    return keys, mod, rec


def main():
    keys, mod, rec = table()
    print("key | pp-mf model/rec | ff-mf model/rec | bright (h2-6 mean re h1) pp mf ff: model - rec")
    rows = []
    for m in keys:
        st = lambda t, d: t[(m, d)][0] - t[(m, "mf")][0]
        br = [np.nanmean(mod[(m, d)][1] - rec[(m, d)][1]) for d in R.DYN]
        rows.append((st(mod, "pp"), st(rec, "pp"), st(mod, "ff"), st(rec, "ff"), *br))
        print(f"{m} | {rows[-1][0]:+5.1f} / {rows[-1][1]:+5.1f} | {rows[-1][2]:+5.1f} / {rows[-1][3]:+5.1f} | "
              + " ".join(f"{v:+5.1f}" for v in br))
    r = np.array(rows)
    for name, sel in (("first", np.array(keys) < 65), ("upper", np.array(keys) >= 65)):
        md = np.median(r[sel], axis=0)
        print(f"{name}: pp-mf {md[0]:+.1f}/{md[1]:+.1f}, ff-mf {md[2]:+.1f}/{md[3]:+.1f}, bright {md[4]:+.1f} {md[5]:+.1f} {md[6]:+.1f}")


if __name__ == "__main__":
    main()
