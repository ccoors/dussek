"""The chamber and throat's resonance scanned: the first register's octaves and the peaks' fall (throwaway spike)."""
import sys
from concurrent.futures import ProcessPoolExecutor

import numpy as np

import sbore as S


def one(hz):
    S.MOUTHPIECE, S.THROAT_HZ = "throat", hz
    S.lattice.cache_clear()
    L, H = S.lattice()
    oct_, fall = [], []
    for m in range(49, 65, 3):
        k = m - S.LOW
        f = np.arange(0.5 * S.f_of(m), 6.5 * S.f_of(m), 0.5)
        Z, _ = S.impedance(f, S.build(L, H, k))
        ms = S.B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1)
        p1 = min(ms, key=lambda q: abs(np.log(q[0] / S.f_of(m))))
        hi = [q for q in ms if q[0] > 1.5 * p1[0]]
        if hi:
            oct_.append(1200 * np.log2(hi[0][0] / (2 * p1[0])))
        z3 = [q for q in ms if abs(q[0] / p1[0] - 3) < 0.4]
        if z3:
            fall.append(20 * np.log10(z3[0][2] / p1[2]))
    return hz, np.median(np.abs(oct_)), max(np.abs(oct_)), np.median(fall)


if __name__ == "__main__":
    hzs = [float(a) for a in sys.argv[1:]] or [700.0, 900.0, 1100.0, 1400.0, 1800.0]
    with ProcessPoolExecutor() as ex:
        for hz, med, worst, fall in ex.map(one, hzs):
            print(f"{hz:6.0f} Hz: the 2nd peak off the octave median {med:4.0f} c, worst {worst:4.0f} c;"
                  f" |Z| at the 3rd re the 1st {fall:+5.1f} dB", flush=True)
