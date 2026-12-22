"""The cone's neck radius and angle scanned, the mouthpiece a chamber and throat (throwaway spike): per geometry the
lattice, the octave vent, then the first register's octaves, the peaks' fall and the upper register's mouthpiece
moves.

    python3 spikes/saxophone/scan_cone.py
"""
from concurrent.futures import ProcessPoolExecutor

import numpy as np

import sbore as S

GEOMS = [(6.0e-3, 0.025), (5.0e-3, 0.033), (4.5e-3, 0.040), (4.0e-3, 0.045)]


def one(g):
    r0, tan = g
    S.R0, S.TAN = r0, tan
    S.X0 = r0 / tan
    S.VOL = np.pi * r0 * r0 * S.X0 / 3
    S.MOUTHPIECE, S.THROAT_HZ = "throat", None
    S.lattice.cache_clear()
    L, H = S.lattice()
    oct_, fall = [], []
    for m in range(49, 65, 3):
        f = np.arange(0.5 * S.f_of(m), 6.5 * S.f_of(m), 0.5)
        Z, _ = S.impedance(f, S.build(L, H, m - S.LOW))
        ms = S.B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1)
        p1 = min(ms, key=lambda q: abs(np.log(q[0] / S.f_of(m))))
        hi = [q for q in ms if q[0] > 1.5 * p1[0]]
        oct_.append(1200 * np.log2(hi[0][0] / (2 * p1[0])) if hi else np.nan)
        z3 = [q for q in ms if abs(q[0] / p1[0] - 3) < 0.4]
        fall.append(20 * np.log10(z3[0][2] / p1[2]) if z3 else np.nan)
    best = None
    for x in np.arange(0.02, H[-1] - 0.005, 0.01):
        for b in (0.6e-3, 0.8e-3, 1.0e-3, 1.3e-3):
            s = S.vent_score("octave", float(x), b, S.UPPER)
            if best is None or s < best[0]:
                best = (s, float(x), b)
    S.VENTS["octave"][0], S.VENTS["octave"][1] = best[1], best[2]
    S.lattice.cache_clear()
    moves = []
    for m in (65, 68, 72, 76, 80):
        moves.append(S.Note(m).extra * 1000)
    return g, S.X0, L, np.nanmedian(np.abs(oct_)), np.nanmax(np.abs(oct_)), np.nanmedian(fall), best, moves


if __name__ == "__main__":
    with ProcessPoolExecutor(len(GEOMS)) as ex:
        for g, x0, L, med, worst, fall, best, moves in ex.map(one, GEOMS):
            print(f"neck {g[0] * 1000:.1f} mm, cone {np.degrees(np.arctan(g[1])):.1f} deg (tip {x0 * 100:.1f} cm, cone"
                  f" {L:.3f} m): octave median {med:3.0f} c worst {worst:4.0f} c; 3rd re 1st {fall:+5.1f} dB;"
                  f" vent {best[1] * 100:.0f} cm {best[2] * 1000:.1f} mm score {best[0]:.2f}; mouthpiece at 65 68 72 76 80:"
                  f" {' '.join(f'{v:+.0f}' for v in moves)} mm", flush=True)
