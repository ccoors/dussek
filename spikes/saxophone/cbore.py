"""A B-flat clarinet's bore (throwaway spike): a cylinder with an open-hole lattice, a register hole and a small bell.

Elements from the reed's end: ("pipe", radius, length) and ("hole", radius, chimney, open). The pipes use the
brass bore's lossy slices (proto/brass/bore.py), the holes a T-network of a shunt and two series halves (Dalmont,
Kergomard: the open hole's inertance with its radiation, the closed one's chimney volume). The holes are placed
from the bell up: opening hole k, with every one below it open, puts the bore's first peak on the k-th semitone over
D3 (the written low E). The clarion fingers the note a twelfth below with the register hole open and plays the
second peak.
"""
import os
import sys
from functools import lru_cache

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
os.environ.setdefault("BRASS_PROJECT", "trumpet")  # bore.py imports spec, which names an instrument
sys.path.insert(0, os.path.join(REPO, "proto", "brass"))
import bore as B  # noqa: E402

RHO, C, ETA = B.RHO, B.C, B.ETA
A = 7.3e-3              # the bore's radius
MOUTH = 0.075           # the mouthpiece and barrel, as bore (the mouthpiece's volume as a length of cylinder)
BELL = (0.11, 0.030)    # the bell's length and mouth radius
REG = (0.150, 1.5e-3, 13e-3)   # the register hole: from the reed, radius, chimney (narrow and long)
LOW, NCHAL = 50, 19     # D3, and the lattice's notes: D3 to G#4 (the written E3 to A4); B-flat 4 the register hole's
CLARION = range(69, 83)  # A4 to B-flat 5: the chalumeau's E3 to F4 (written) a twelfth up


def hole_size(k):
    """Radius and chimney of hole k (1 the lowest): wide low, narrower up the joint."""
    t = (k - 1) / max(1, NCHAL - 2)
    return 5.0e-3 - 2.0e-3 * t, 4.5e-3


def pipe_matrix(f, a, L):
    w = 2 * np.pi * f
    S = np.pi * a * a
    rv = a * np.sqrt(RHO * w / ETA)
    d = 1.0433 / rv
    k = (w / C) * (1 + d) - 1j * (w / C) * d
    Zc = RHO * C / S * (1 + d - 1j * d)
    c, s = np.cos(k * L), np.sin(k * L)
    return c, 1j * Zc * s, 1j * s / Zc, c


def hole_matrix(f, b, t, is_open, a=A):
    """A tone hole on a pipe of radius a: shunt Zs, series Za split in two halves."""
    k = 2 * np.pi * f / C
    Zh = RHO * C / (np.pi * b * b)
    d = b / a
    rv = b * np.sqrt(RHO * 2 * np.pi * f / ETA)
    loss = 1.0433 / rv  # the chimney's wall losses, as a pipe's
    if is_open:
        ti = b * (0.82 - 0.193 * d - 1.09 * d**2 + 1.27 * d**3 - 0.71 * d**4)  # the inner end
        to = 0.6133 * b  # the outer end, unflanged-ish
        te = t + ti + to
        Zs = Zh * (1j * k * te * (1 + loss) + k * te * loss + 0.25 * (k * b) ** 2)
        ta = -0.28 * b * d**2
    else:
        ti = b * (0.82 - 0.193 * d - 1.09 * d**2 + 1.27 * d**3 - 0.71 * d**4)
        Zs = -1j * Zh / np.tan(k * (t + ti))
        ta = -0.12 * b * d**2
    Za = 1j * Zh * k * ta
    # T: series Za/2, shunt Zs, series Za/2
    h = Za / 2
    return 1 + h / Zs, h + h * (1 + h / Zs), 1 / Zs, 1 + h / Zs


def chain(f, elems):
    A_, B_, C_, D_ = (np.ones_like(f, dtype=complex), np.zeros_like(f, dtype=complex),
                      np.zeros_like(f, dtype=complex), np.ones_like(f, dtype=complex))
    for e in elems:
        a2, b2, c2, d2 = pipe_matrix(f, e[1], e[2]) if e[0] == "pipe" else hole_matrix(f, *e[1:])
        A_, B_, C_, D_ = A_ * a2 + B_ * c2, A_ * b2 + B_ * d2, C_ * a2 + D_ * c2, C_ * b2 + D_ * d2
    return A_, B_, C_, D_


def bell_parts(n=40):
    x, r = B.bessel_bell(A, BELL[1], BELL[0], 0.7, n + 1)
    return [("pipe", float(0.5 * (r[i] + r[i + 1])), float(x[i + 1] - x[i])) for i in range(n)]


def build(length, holes, open_from, register=False, extra=0.0):
    """The bore's elements. length: from the reed to the bell's start; holes: their distances from the reed
    (lowest first); open_from: the index of the highest open hole + 1 (0: all closed), every hole below it open;
    extra: added before the first hole (the barrel pulled out)."""
    pts = [(REG[0], ("hole", REG[1], REG[2], register))]
    for i, x in enumerate(holes):
        b, t = hole_size(i + 1)
        pts.append((x, ("hole", b, t, i < open_from)))
    pts.sort(key=lambda p: p[0])
    elems, at = [("pipe", A, MOUTH + extra)], MOUTH
    for x, h in pts:
        if x > at:
            elems.append(("pipe", A, x - at))
            at = x
        elems.append(h)
    elems.append(("pipe", A, length - at))
    return elems + bell_parts()


def impedance(f, elems):
    """Input impedance, and the pressure at 1 m per unit mouthpiece pressure: every opening a monopole (the open
    holes and the bell, their path differences left out)."""
    w = 2 * np.pi * f
    Zr = B.radiation(f, BELL[1])
    A_, B_, C_, D_ = chain(f, elems)
    Zin = (A_ * Zr + B_) / (C_ * Zr + D_)
    # march from the bell to the reed with unit flow out of the bell: every hole's flow, then scale by p_in
    p, U = Zr * 1.0, np.ones_like(f, dtype=complex)
    radiated = U.copy()  # the bell's flow
    for e in reversed(elems):
        if e[0] == "pipe":
            a2, b2, c2, d2 = pipe_matrix(f, e[1], e[2])
            p, U = a2 * p + b2 * U, c2 * p + d2 * U
        else:
            b, t, is_open = e[1:]
            a2, b2, c2, d2 = hole_matrix(f, b, t, is_open)
            ph = p  # the pressure at the hole, before its downstream half: near enough for the hole's flow
            Uh = p / (np.inf if not is_open else 1) if False else None
            Zs = 1 / c2
            if is_open:
                radiated = radiated + ph / Zs
            p, U = a2 * p + b2 * U, c2 * p + d2 * U
    H = 1j * RHO * w / (4 * np.pi) * radiated / p
    return Zin, H


def peaks(f, Z, n=2):
    return [m[0] for m in B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1)][:n]


@lru_cache(maxsize=None)
def lattice():
    """(length, holes): the bore's length (reed to bell) for D3 with every hole shut, then each hole's place."""
    def first_peak(length, holes, k):
        ft = 440 * 2 ** ((LOW + k - 69) / 12)
        f = np.arange(0.55 * ft, 1.8 * ft, 0.25)
        Z, _ = impedance(f, build(length, holes, k))
        pk = peaks(f, Z, 1)
        return pk[0] if pk else 1e9  # none on the grid: the peak lies above it

    def solve(fun, target, a, b):
        fa = fun(a) - target
        for _ in range(40):
            m = 0.5 * (a + b)
            fm = fun(m) - target
            if np.sign(fm) == np.sign(fa):
                a, fa = m, fm
            else:
                b = m
        return 0.5 * (a + b)

    f_of = lambda m: 440 * 2 ** ((m - 69) / 12)
    holes = []
    length = 0.55
    for _pass in range(3):  # each pass sees the closed holes the last one placed
        prev = list(holes)
        length = solve(lambda L: -first_peak(L, prev, 0), -f_of(LOW), 0.40, 0.70)
        holes = []
        for k in range(1, NCHAL):
            later = prev[k:] if len(prev) >= NCHAL - 1 else []
            hi = holes[-1] if holes else length
            x = solve(lambda x: -first_peak(length, holes + [x] + later, k), -f_of(LOW + k), max(REG[0] + 0.02, hi - 0.09), hi - 0.004)
            holes.append(x)
    return length, tuple(holes)


class Note:
    """One fingering, as the brass player's Note: .modes for the reed's loop, .transfer() for the radiation."""

    def __init__(self, midi, fgrid=np.arange(50, 4500, 0.5), extra=None):
        self.midi = midi
        self.f = 440 * 2 ** ((midi - 69) / 12)
        length, holes = lattice()
        if midi in CLARION:
            self.k, self.register, self.peak = midi - 19 - LOW, True, 2
        elif LOW <= midi < LOW + NCHAL:
            self.k, self.register, self.peak = midi - LOW, False, 1
        elif midi == LOW + NCHAL:  # B-flat 4 (written C5... sounding A-sharp 4 is written B-natural: the clarion's first)
            raise ValueError("not fingered")
        else:
            raise ValueError(f"no fingering for MIDI {midi}")
        self.length, self.holes = length, holes
        self.extra = 0.0
        if extra is None:  # the barrel tunes the played peak onto the note (the clarion's twelfths come out wide)
            for _ in range(3):
                fp = self.played_peak()
                self.extra += (MOUTH + length) * (fp / self.f - 1) * (0.5 if self.register else 1.0)
        else:
            self.extra = extra
        self.elems = build(length, holes, self.k, self.register, self.extra)
        Z, _ = impedance(fgrid, self.elems)
        self.modes = [m for m in B.modes(fgrid, Z, fmax=fgrid[-1] - 1, fmin=fgrid[0] + 1) if m[1] > 2]
        self._tr = None

    def played_peak(self):
        f = np.arange(0.4 * self.f / self.peak, 1.4 * self.f, 0.25)
        Z, _ = impedance(f, build(self.length, self.holes, self.k, self.register, self.extra))
        pk = peaks(f, Z, 3)
        near = min(pk, key=lambda p: abs(np.log(p / self.f)))
        return near

    def transfer(self, freqs):
        if self._tr is None:
            fg = np.concatenate([np.arange(1, 4000, 1.0), np.arange(4000, 22050, 4.0), np.arange(22050, 96001, 16.0)])
            fg = fg[fg >= 1]
            Z, H = impedance(fg, self.elems)
            self._tr = (fg, Z, H)
        fg, Z, H = self._tr
        ip = lambda X: np.interp(freqs, fg, X.real, left=0) + 1j * np.interp(freqs, fg, X.imag, left=0)
        return ip(Z), ip(H)


if __name__ == "__main__":
    length, holes = lattice()
    print(f"bore {MOUTH + length + BELL[0]:.3f} m (reed to bell's mouth); holes from the reed:",
          " ".join(f"{x * 100:.1f}" for x in holes), "cm")
    for m in list(range(LOW, LOW + NCHAL)) + list(CLARION):
        n = Note(m)
        ms = n.modes[:5]
        print(m, f"barrel {n.extra * 1000:+5.1f} mm", " ".join(f"{p[0]:7.1f}/{p[1]:4.0f}/{p[2] / 1e6:4.1f}" for p in ms))
