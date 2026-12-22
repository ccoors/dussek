"""The vibrato's depths per register and dynamics (throwaway spike): the cents as recorded, the width's share for the
recorded level.

    python3 spikes/saxophone/vib_fit.py   -> out/vib.json {"<register>_<dyn>": [cents, width share]}

Per register and dynamics a few fitted keys render 2.5 s with the width alone swinging (B0); the level's track
(vibrato.py's) projected on the bite gives dB per unit share, and the share follows for the recordings' median level
depth, its sign as recorded: with the pitch at pp (lag near 0), against it at mf and ff (lag near half a cycle). The
pitch's depth is the recordings' median (vib.bend puts it on the sound).
"""
import json
import os
import sys

import numpy as np

import render as R
import sbore as S
import vib as V
import vibrato as VB

B0 = 0.05
DUR = 2.5
KEYS = {"first": (52, 56, 60, 63), "upper": (66, 70, 74, 78)}


def _render(a):
    m, d, depth = a
    return a, R.fitted((m, d), vib=(None, d, depth), dur=DUR)


def project(x, m, d):
    """cents and dB per unit bite: the tracks projected on the bite over the sustain."""
    t, c, lv = VB.tracks(x, R.SR, m)
    start = R.HOLD  # the tongue lets the reed go here: the vibrato's start
    s = V.swing(len(x), R.SR, V.RATE[d], start)
    st = np.interp(t, np.arange(len(x)) / R.SR, s)
    sel = (t > start + V.DELAY + V.RISE + 0.1) & (t < DUR - 0.3) & np.isfinite(c)
    st, cc, ll = st[sel], c[sel] - np.mean(c[sel]), lv[sel] - np.mean(lv[sel])
    n = np.dot(st, st)
    return np.dot(cc, st) / n, np.dot(ll, st) / n


def main():
    R.load_fit()
    rec = json.load(open(os.path.join(R.OUT, "vibrato.json")))
    out = {}
    for reg, keys in KEYS.items():
        sel = S.UPPER if reg == "upper" else S.FIRST
        for d in R.DYN:
            rs = [v for k, v in rec.items() if k.endswith("_" + d) and int(k.split("_")[0]) in sel]
            want_c = float(np.median([r["depth_c"] for r in rs]))
            lag = float(np.median([r["level_lag_cycles"] for r in rs]))
            want_db = float(np.median([r["depth_db"] for r in rs])) * (1 if abs(lag) < 0.25 else -1)
            jobs = [(m, d, (0.0, B0)) for m in keys]
            with R.pool() as ex:
                xs = dict(ex.map(_render, jobs))
            lb = float(np.median([project(xs[(m, d, (0.0, B0))], m, d)[1] / B0 for m in keys]))
            b = want_db / lb
            out[f"{reg}_{d}"] = [want_c, float(b)]
            print(f"{reg} {d}: want {want_c:.1f} c, {want_db:+.2f} dB; per unit width {lb:+.1f} dB -> width {b:+.4f}",
                  flush=True)
    json.dump(out, open(os.path.join(R.OUT, "vib.json"), "w"), indent=1)


if __name__ == "__main__":
    sys.exit(main())
