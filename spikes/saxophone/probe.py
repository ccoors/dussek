"""Variants of the mouthpiece and the reed, by the bore's impedance peaks and the tone just above threshold
(throwaway spike).

    python3 spikes/saxophone/probe.py
"""
import json
import os
import sys

import numpy as np

import fit as F
import render as R
import sbore as S

KEYS = (49, 55, 61, 64, 68, 72, 76, 80) if len(sys.argv) < 3 or sys.argv[1] != "--keys" else ()
OFFS = (0.01, 0.04, 0.1)


def peaks_of(m):
    n = R.note(m)
    f = np.arange(0.5 * n.f, 7.5 * n.f, 0.5)
    Z, _ = S.impedance(f, n.elems)
    return [q[2] / 1e6 for q in S.B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1)][:6]


def run(name, reed=None):
    R._NOTE.clear()
    print(f"== {name}", flush=True)
    for m in KEYS:
        print(f"  {m} |Z| peaks MOhm", " ".join(f"{p:5.0f}" for p in peaks_of(m)), "| mouthpiece", f"{R.note(m).extra * 1000:+.0f} mm")
    rec = json.load(open(os.path.join(R.OUT, "recorded.json")))
    with R.pool() as ex:
        gs = np.round(np.arange(0.12, 0.95, 0.02), 3)
        res = dict(ex.map(F.steady, [(m, g, reed) for m in KEYS for g in gs]))
        for m in KEYS:
            ok = [g for g in gs if res[(m, g)] is not None and abs(res[(m, g)]["cents"]) < 120]
            if not ok:
                print(f"  {m} silent")
                continue
            thr = ok[0]
            more = dict(ex.map(F.steady, [(m, round(thr + o, 3), reed) for o in OFFS]))
            rh = rec[f"{m}_mf"]["harm_db"]
            cells = []
            for o in OFFS:
                r = more[(m, round(thr + o, 3))]
                if r is None:
                    cells.append("silent")
                    continue
                h = r["harm_db"]
                cells.append(f"+{o:.2f} {r['cents']:+5.0f}c " + " ".join(f"{h[i] - h[0]:+3.0f}" for i in (1, 2, 3)))
            print(f"  {m} thr {thr:.2f} |", " | ".join(cells), "|| rec", " ".join(f"{rh[i] - rh[0]:+3.0f}" for i in (1, 2, 3)),
                  flush=True)


VARIANTS = {
    "as is": lambda: None,
    "tip losses at its own radius": lambda: setattr(S, "TIP_LOSS", "own"),
    "reed at 1.8 kHz": lambda: R.REED.update(fr=1800.0),
    "lumped volume": lambda: setattr(S, "MOUTHPIECE", "volume"),
    "chamber and throat": lambda: setattr(S, "MOUTHPIECE", "throat"),
    "5 mm, 1.9 deg, throat on the tip": lambda: geom(5.0e-3, 0.033, None),
    "5 mm, 1.9 deg, throat at 900 Hz": lambda: geom(5.0e-3, 0.033, 900.0),
    "cut at 2.5 mm": lambda: cut(2.5e-3),
    "cut at 3.5 mm": lambda: cut(3.5e-3),
    "width 4.8 mm": lambda: setattr(R, "W_FIRST", 0.0048) or setattr(R, "W_UPPER", 0.0048),
    "width 8 mm": lambda: setattr(R, "W_FIRST", 0.008) or setattr(R, "W_UPPER", 0.008),
    "holes 0.45, chimneys 0.6": lambda: holes(0.45, 0.6),
    "holes 0.35, chimneys 1.0": lambda: holes(0.35, 1.0),
    "width 16 mm": lambda: setattr(R, "W_FIRST", 0.016) or setattr(R, "W_UPPER", 0.016),
}


def holes(r, t):
    """Smaller tone holes with taller chimneys (a lower cutoff), the octave vent searched."""
    S.HOLE = (r, t)
    S.lattice.cache_clear()
    place_vent()


def cut(ch):
    """The cone-tip mouthpiece cut at ch (where the reed meets it), its octave vent searched."""
    S.CHANNEL, S.MOUTHPIECE = ch, "tip"
    S.lattice.cache_clear()
    place_vent()


def place_vent():
    L, H = S.lattice()
    best = None
    for x in np.arange(0.02, H[-1] - 0.005, 0.01):
        for b in (0.6e-3, 0.8e-3, 1.0e-3, 1.3e-3):
            sc = S.vent_score("octave", float(x), b, S.UPPER)
            if best is None or sc < best[0]:
                best = (sc, float(x), b)
    S.VENTS["octave"][0], S.VENTS["octave"][1] = best[1], best[2]
    S.lattice.cache_clear()
    print(f"   vent at {best[1] * 100:.0f} cm, {best[2] * 1000:.1f} mm, score {best[0]:.2f}")


def geom(r0, tan, hz):
    """A cone of neck radius r0 and growth tan, the mouthpiece a chamber and throat at hz, its octave vent searched."""
    S.R0, S.TAN, S.X0 = r0, tan, r0 / tan
    S.VOL = np.pi * r0 * r0 * S.X0 / 3
    S.MOUTHPIECE, S.THROAT_HZ = "throat", hz
    S.lattice.cache_clear()
    L, H = S.lattice()
    best = None
    for x in np.arange(0.02, H[-1] - 0.005, 0.01):
        for b in (0.6e-3, 0.8e-3, 1.0e-3, 1.3e-3):
            sc = S.vent_score("octave", float(x), b, S.UPPER)
            if best is None or sc < best[0]:
                best = (sc, float(x), b)
    S.VENTS["octave"][0], S.VENTS["octave"][1] = best[1], best[2]
    S.lattice.cache_clear()
    print(f"   vent at {best[1] * 100:.0f} cm, {best[2] * 1000:.1f} mm, score {best[0]:.2f}")

if __name__ == "__main__":
    names = sys.argv[1:] or list(VARIANTS)
    base = dict(R.REED)
    for name in names:
        R.REED.clear(); R.REED.update(base)
        S.TIP_LOSS, S.MOUTHPIECE, S.CHANNEL, S.HOLE = "neck", "tip", 2.5e-3, (0.65, 0.25)
        R.W_FIRST = R.W_UPPER = 0.012
        VARIANTS[name]()
        S.lattice.cache_clear()
        run(name)
