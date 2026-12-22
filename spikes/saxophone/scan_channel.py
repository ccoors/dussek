"""The cone-tip mouthpiece's cut scanned (where the reed meets it), the cone as sbore.py has it (throwaway spike): per
cut the lattice, the octave vent, the first register's octaves, the peaks' rise and the upper register's moves.

    python3 spikes/saxophone/scan_channel.py [mm …]
"""
import sys
from concurrent.futures import ProcessPoolExecutor

import numpy as np

import sbore as S


def one(ch):
    S.CHANNEL, S.MOUTHPIECE = ch, "tip"
    S.lattice.cache_clear()
    L, H = S.lattice()
    oct_, rise = [], []
    for m in range(49, 65, 3):
        f = np.arange(0.5 * S.f_of(m), 6.5 * S.f_of(m), 0.5)
        Z, _ = S.impedance(f, S.build(L, H, m - S.LOW))
        ms = S.B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1)
        p1 = min(ms, key=lambda q: abs(np.log(q[0] / S.f_of(m))))
        hi = [q for q in ms if q[0] > 1.5 * p1[0]]
        oct_.append(1200 * np.log2(hi[0][0] / (2 * p1[0])) if hi else np.nan)
        z3 = [q for q in ms if abs(q[0] / p1[0] - 3) < 0.4]
        rise.append(20 * np.log10(z3[0][2] / p1[2]) if z3 else np.nan)
    best = None
    for x in np.arange(0.02, H[-1] - 0.005, 0.01):
        for b in (0.6e-3, 0.8e-3, 1.0e-3, 1.3e-3):
            s = S.vent_score("octave", float(x), b, S.UPPER)
            if best is None or s < best[0]:
                best = (s, float(x), b)
    S.VENTS["octave"][0], S.VENTS["octave"][1] = best[1], best[2]
    S.lattice.cache_clear()
    moves = [S.Note(m).extra * 1000 for m in (65, 68, 72, 76, 80)]
    return ch, np.nanmedian(np.abs(oct_)), np.nanmax(np.abs(oct_)), np.nanmedian(rise), best, moves


if __name__ == "__main__":
    chs = [float(a) * 1e-3 for a in sys.argv[1:]] or [1.5e-3, 2.5e-3, 3.5e-3, 4.5e-3]
    with ProcessPoolExecutor(len(chs)) as ex:
        for ch, med, worst, rise, best, moves in ex.map(one, chs):
            print(f"cut at {ch * 1000:.1f} mm: octave median {med:3.0f} c worst {worst:4.0f} c; 3rd re 1st {rise:+5.1f} dB;"
                  f" vent {best[1] * 100:.0f} cm {best[2] * 1000:.1f} mm score {best[0]:.2f}; mouthpiece at 65 68 72 76 80:"
                  f" {' '.join(f'{v:+.0f}' for v in moves)} mm", flush=True)
