"""The fit's harmonics against the recordings', median per register and dynamics (throwaway spike).

    python3 spikes/saxophone/compare_fit.py [fit.json ...]
"""
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
rec = json.load(open(os.path.join(HERE, "out", "recorded.json")))
for name in sys.argv[1:] or [os.path.join(HERE, "out", "fit.json")]:
    fit = json.load(open(name))
    rows = []
    for k, row in fit.items():
        for d in ("pp", "mf", "ff"):
            r = next(r for g, r in row["grid"] if abs(g - row[d]) < 1e-9)
            h, q = r["harm_db"], rec[f"{k}_{d}"]["harm_db"]
            rows.append((int(k), d, row[d + "_err"], *[(h[i] - h[0]) - (q[i] - q[0]) for i in (1, 2, 4)],
                         row[d] - row["threshold"], r["level_db"]))
    for reg, sel in (("first", lambda m: m < 65), ("upper", lambda m: m >= 65)):
        for d in ("pp", "mf", "ff"):
            R = [r for r in rows if sel(r[0]) and r[1] == d]
            med = lambda i: np.median([r[i] for r in R])
            edge = sum(r[6] > 0.5 for r in R)
            print(f"{os.path.relpath(name, HERE):14s} {reg:9s} {d}: err {med(2):4.1f} dB | model-rec h2 {med(3):+5.1f}"
                  f" h3 {med(4):+5.1f} h5 {med(5):+5.1f} | at the grid's top {edge}/{len(R)}")
    lv = {(r[0], r[1]): r[7] for r in rows}
    st = [lv[(m, "ff")] - lv[(m, "mf")] for m in sorted({r[0] for r in rows})]
    print(f"{'':14s} mf→ff median {np.median(st):+.1f} dB, keys with none {sum(abs(s) < 0.3 for s in st)}/{len(st)}")
