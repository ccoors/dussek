"""Each key's scale (throwaway spike): the fingering's peaks scaled as a whole until the mf note plays in tune.

    python3 spikes/saxophone/tune.py     -> out/tune.json {"<midi>": scale}

Three rounds, each checked on a steady note at the key's mf pressure; a note more than 150 c off plays another
register or mode (the first chain took three such for out of tune and moved their mouthpieces 0.6 to 1.1 m): its scale
is kept.
"""
import json
import os

import numpy as np

import fit as F
import render as R


def main(keys=None):
    """The keys given tuned again (every fitted key by default), the others' scales kept."""
    fit = json.load(open(os.path.join(R.OUT, "fit.json")))
    keys = keys or [int(k) for k in fit]
    path = os.path.join(R.OUT, "tune.json")
    kept = {int(k): v for k, v in json.load(open(path)).items()} if os.path.exists(path) else {}
    tune = {m: R.note(m).scale for m in keys}
    for rnd in range(3):
        R.TUNING.clear(); R.TUNING.update(kept); R.TUNING.update(tune); R._NOTE.clear()
        with R.pool() as ex:  # a fresh fork each round: the workers see this round's scales
            res = dict(ex.map(F.steady, [(m, fit[str(m)]["mf"]) for m in keys]))
        cents = {m: res[(m, fit[str(m)]["mf"])]["cents"] if res[(m, fit[str(m)]["mf"])] else np.nan for m in keys}
        print(f"round {rnd}:", " ".join(f"{m}:{cents[m]:+.0f}" for m in keys), flush=True)
        for m in keys:
            if np.isfinite(cents[m]) and abs(cents[m]) < 150:
                tune[m] *= 2 ** (-cents[m] / 1200)
    kept.update(tune)
    json.dump({str(m): v for m, v in sorted(kept.items())}, open(path, "w"), indent=1)


def M_f(m):
    return 440 * 2 ** ((m - 69) / 12)


if __name__ == "__main__":
    import sys
    main([int(a) for a in sys.argv[1:]] or None)
