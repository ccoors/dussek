"""An E-flat alto saxophone's bore (throwaway spike): a cone with an open-hole lattice, two octave vents and a bell.

Elements from the reed's end: ("tip", radius, length, loss radius) the mouthpiece as the cone's own missing tip
(Benade's rule: a mouthpiece holds the tip's volume; as a lumped volume the short fingerings' second peak lay 5 to 26 %
over the octave, as the tip 0.3 to 2 % under it), its walls' losses at the neck's radius (its chamber is wide);
("pipe", radius, length) and ("hole", radius, chimney, open, bore radius). The cone is cbore.py's lossy pipe slices
with growing radii (5 mm each); the holes cbore.py's T-networks, their size growing with the bore's. The holes are
placed from the bell up: opening hole k, with every one below it open, puts the first peak on the k-th semitone over
D-flat 3 (the written low B-flat). The second register fingers the note an octave below with the octave vent open and
plays the second peak. One vent serves it (`vent_place()` searched a body's and a neck's each over places and radii
above the highest tone hole: both came out at the same place), where the instrument has two: 2 cm from the neck's top,
0.6 mm.

    python3 spikes/saxophone/sbore.py   # the lattice, then every note's played peak and first modes
"""
import json
import os
from functools import lru_cache

import numpy as np

import cbore as cb

HERE, REPO = cb.HERE, cb.REPO
B = cb.B
RHO, C = cb.RHO, cb.C
pipe_matrix, hole_matrix = cb.pipe_matrix, cb.hole_matrix

R0 = 6.0e-3             # the cone's radius at the neck's top (where the mouthpiece sits)
TAN = 0.025             # the cone's growth in radius per meter (a half angle of 1.4 degrees)
X0 = R0 / TAN           # the missing tip's length
VOL = np.pi * R0 * R0 * X0 / 3   # the mouthpiece's volume: the missing tip's
BELL = (0.10, 0.060)    # the bell's length and mouth radius
SLICE = 0.005
LOW = 49                # D-flat 3
NFING = 20              # the fingerings: D-flat 3 to A-flat 4 (k = 0 every hole shut .. 19)
FIRST = range(49, 65)   # written B-flat 3 to C-sharp 5: the first peak
UPPER = range(65, 81)   # written D5 to F6: the fingering an octave below, an octave vent open, the second peak
NOTES = list(FIRST) + list(UPPER)
# the octave vent: (from the neck's top, radius, chimney), its place from vent_place()
VENTS = {"octave": [0.06, 0.6e-3, 6e-3]}  # on the lumped volume's lattice, each upper note on its nearest fingering
CACHE = os.path.join(HERE, "out", "lattice-{}.json")
TIP_LOSS = "neck"        # the mouthpiece's wall losses: at the neck's radius ("neck") or at the tip's own ("own")
HOLE = (0.65, 0.25)      # a tone hole's radius re the bore's, its chimney re its radius
CHANNEL = 2.5e-3        # the tip's radius where the reed meets it (scan_channel.py: at 1.5 mm the octaves within 16 c but the
                         # peaks rising 7 dB to the 3rd, the low notes squeaking on it; at 2.5 within 38 c, 4.6 dB, none squeaked)
TOP = 0.08               # the highest a tone hole may sit (m from the neck's top): the palm keys sit near the neck


def radius(x):
    """The cone's radius x m from the neck's top."""
    return R0 + TAN * x


def hole_size(x):
    """A tone hole x m down the cone: its radius 0.65 of the bore's (a saxophone's holes are wide), its chimney a
    quarter of its radius, at least 3 mm."""
    b = HOLE[0] * radius(x)
    return b, max(3e-3, HOLE[1] * b)


def bell_parts(length, n=30):
    a = radius(length)
    x, r = B.bessel_bell(a, BELL[1], BELL[0], 0.7, n + 1)
    return [("pipe", float(0.5 * (r[i] + r[i + 1])), float(x[i + 1] - x[i])) for i in range(n)]


def cone(x0, x1):
    """Slices of the cone from x0 to x1."""
    out, x = [], x0
    while x1 - x > 1e-9:
        L = min(SLICE, x1 - x)
        out.append(("pipe", radius(x + L / 2), L))
        x += L
    return out


THROAT_HZ = None  # the chamber and throat's resonance, Hz (None: the missing tip's first, c / 2 X0)
MOUTHPIECE = "volume"  # "tip" the missing cone; "volume" one lumped volume; "throat" a chamber and a throat


def tip(extra=0.0):
    """The mouthpiece: the missing tip's cone, stretched by extra (the mouthpiece pushed out on the cork; negative in);
    or as a lumped volume, or a chamber with a throat (its Helmholtz resonance on the missing tip's first, c / 2 X0)."""
    if MOUTHPIECE == "volume":
        return [("vol", max(0.2 * VOL, VOL + np.pi * R0 * R0 * extra))]
    if MOUTHPIECE == "throat":
        V = max(0.2 * VOL, VOL + np.pi * R0 * R0 * extra)
        rt = 0.8 * R0  # the throat's radius
        w = 2 * np.pi * (THROAT_HZ or C / (2 * X0))
        lt = np.pi * rt * rt * RHO * C * C / (V * w * w * RHO)  # M = rho lt / S, C = V / rho c^2, w^2 = 1 / M C
        return [("vol", V), ("pipe", rt, lt)]
    n = 24
    X = max(0.3 * X0, X0 + extra)
    xs = np.linspace(X * CHANNEL / R0, X, n + 1)  # from the reed's channel (the apex itself an infinite impedance)
    rs = [R0 * 0.5 * (xs[i] + xs[i + 1]) / X for i in range(n)]
    return [("tip", r, xs[i + 1] - xs[i], R0 if TIP_LOSS == "neck" else r) for i, r in enumerate(rs)]


def build(length, holes, open_from, vent=None, extra=0.0):
    """The bore's elements. length: from the neck's top to the bell's start; holes: their distances from the top
    (lowest first); open_from: the highest open hole + 1 (0: all shut); vent: None or "octave"; extra: the
    mouthpiece pushed out (m of the neck's bore added to its volume; negative pushed in)."""
    pts = [(VENTS[v][0], ("hole", VENTS[v][1], VENTS[v][2], v == vent, radius(VENTS[v][0]))) for v in VENTS]
    for i, x in enumerate(holes):
        b, t = hole_size(x)
        pts.append((x, ("hole", b, t, i < open_from, radius(x))))
    pts.sort(key=lambda p: p[0])
    elems = tip(extra)
    at = 0.0
    for x, h in pts:
        if x > at:
            elems += cone(at, x)
            at = x
        elems.append(h)
    elems += cone(at, length)
    return elems + bell_parts(length)


def tip_matrix(f, a, L, a_loss):
    """A pipe slice of radius a whose walls lose as a pipe of radius a_loss."""
    w = 2 * np.pi * f
    S = np.pi * a * a
    d = 1.0433 / (a_loss * np.sqrt(RHO * w / cb.ETA))
    k = (w / C) * (1 + d) - 1j * (w / C) * d
    Zc = RHO * C / S * (1 + d - 1j * d)
    c, s = np.cos(k * L), np.sin(k * L)
    return c, 1j * Zc * s, 1j * s / Zc, c


def matrix(f, e):
    if e[0] == "pipe":
        return pipe_matrix(f, e[1], e[2])
    if e[0] == "tip":
        return tip_matrix(f, e[1], e[2], e[3])
    if e[0] == "vol":
        one = np.ones_like(f, dtype=complex)
        return one, 0 * one, 1j * 2 * np.pi * f * e[1] / (RHO * C * C), one
    return hole_matrix(f, e[1], e[2], e[3], a=e[4])


def chain(f, elems):
    A_, B_, C_, D_ = (np.ones_like(f, dtype=complex), np.zeros_like(f, dtype=complex),
                      np.zeros_like(f, dtype=complex), np.ones_like(f, dtype=complex))
    for e in elems:
        a2, b2, c2, d2 = matrix(f, e)
        A_, B_, C_, D_ = A_ * a2 + B_ * c2, A_ * b2 + B_ * d2, C_ * a2 + D_ * c2, C_ * b2 + D_ * d2
    return A_, B_, C_, D_


def impedance(f, elems):
    """Input impedance, and the pressure at 1 m per unit mouthpiece pressure: every opening a monopole (the open
    holes, the vents and the bell)."""
    w = 2 * np.pi * f
    Zr = B.radiation(f, BELL[1])
    A_, B_, C_, D_ = chain(f, elems)
    Zin = (A_ * Zr + B_) / (C_ * Zr + D_)
    p, U = Zr * 1.0, np.ones_like(f, dtype=complex)
    radiated = U.copy()
    for e in reversed(elems):
        a2, b2, c2, d2 = matrix(f, e)
        if e[0] == "hole" and e[3]:
            radiated = radiated + p * c2  # the shunt's flow, 1/Zs = c2
        p, U = a2 * p + b2 * U, c2 * p + d2 * U
    H = 1j * RHO * w / (4 * np.pi) * radiated / p
    return Zin, H


def peaks(f, Z, n=2):
    return [m[0] for m in B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1)][:n]


def f_of(m):
    return 440 * 2 ** ((m - 69) / 12)


def first_peak(length, holes, k):
    ft = f_of(LOW + k)
    f = np.arange(0.6 * ft, 1.6 * ft, 0.25)
    Z, _ = impedance(f, build(length, holes, k))
    pk = peaks(f, Z, 1)
    return pk[0] if pk else 1e9


def solve(fun, target, a, b):
    fa = fun(a) - target
    for _ in range(36):
        m = 0.5 * (a + b)
        fm = fun(m) - target
        if np.sign(fm) == np.sign(fa):
            a, fa = m, fm
        else:
            b = m
    return 0.5 * (a + b)


def key():
    return {"R0": R0, "TAN": TAN, "BELL": list(BELL), "SLICE": SLICE, "LOW": LOW, "NFING": NFING, "hole": list(HOLE), "TOP": TOP, "mouthpiece": MOUTHPIECE, "throat_hz": THROAT_HZ, "tip_loss": TIP_LOSS, "CHANNEL": CHANNEL, "VENTS": VENTS}


@lru_cache(maxsize=None)
def lattice():
    """(length, holes): the cone's length (neck's top to the bell) for D-flat 3 with every hole shut, then each
    hole's place; kept in out/lattice.json for the same sizes."""
    try:
        d = json.load(open(CACHE.format(f"{MOUTHPIECE}{THROAT_HZ or ''}-{HOLE[0]}-{HOLE[1]}")))
        if d["key"] == key():
            return d["length"], tuple(d["holes"])
    except (OSError, ValueError, KeyError):
        pass
    holes, length = [], 1.0
    for _pass in range(3):  # each pass sees the shut holes the last one placed
        prev, was = list(holes), length
        # the last pass's holes scaled with the length tried (left in place, a shorter cone ran on to them)
        length = solve(lambda L: -first_peak(L, [x * L / was for x in prev], 0), -f_of(LOW), 0.6, 1.4)
        prev = [x * length / was for x in prev]
        holes = []
        for k in range(1, NFING):
            later = prev[k:] if len(prev) >= NFING - 1 else []
            hi = holes[-1] if holes else length
            x = solve(lambda x: -first_peak(length, holes + [x] + later, k), -f_of(LOW + k),
                      max(TOP, hi - 0.15), hi - 0.005)
            holes.append(x)
    os.makedirs(os.path.dirname(CACHE), exist_ok=True)
    json.dump({"key": key(), "length": length, "holes": holes}, open(CACHE.format(f"{MOUTHPIECE}{THROAT_HZ or ''}-{HOLE[0]}-{HOLE[1]}"), "w"))
    return length, tuple(holes)


class Note:
    """One fingering, as the brass player's Note: .modes for the reed's loop, .transfer() for the radiation."""

    def __init__(self, midi, fgrid=np.arange(50, 4500, 0.5), extra=0.0, scale=None):
        """extra: the mouthpiece pushed out (m); scale: the fingering's peaks scaled as a whole onto the note (None:
        the played peak on it). With the mouthpiece a lumped volume the short fingerings' second peak lies far over
        the octave (the mouthpiece would move 8 to 46 cm, the octave's own fingering plays up to 4.3 semitones sharp at
        A-flat 5): an upper note takes the fingering, of the octave's and the six under it, whose vented second peak
        lies nearest it (as the palm keys are fingerings of their own), and each key tunes the rest by its scale."""
        self.midi = midi
        self.f = f_of(midi)
        length, holes = lattice()
        if midi in UPPER:
            self.k, self.register, self.peak = midi - 12 - LOW, True, 2
            self.vent = "octave"
        elif midi in FIRST:
            self.k, self.register, self.peak, self.vent = midi - LOW, False, 1, None
        else:
            raise ValueError(f"no fingering for MIDI {midi}")
        self.length, self.holes = length, holes
        self.extra = extra
        self.scale = 1.0
        if self.register:
            ks = [k for k in range(self.k - 6, self.k + 1) if k >= 0]
            self.k = min(ks, key=lambda k: abs(np.log(self._peak_of(k) / self.f)))
        self.elems = build(length, holes, self.k, self.vent, self.extra)
        self.scale = self.f / self.played_peak() if scale is None else scale
        Z, _ = impedance(fgrid, self.elems)
        self.modes = [(q[0] * self.scale, q[1], q[2]) for q in B.modes(fgrid, Z, fmax=fgrid[-1] - 1, fmin=fgrid[0] + 1)
                      if q[1] > 2]
        self._tr = None

    def _peak_of(self, k):
        """Fingering k's peak nearest the note (vented as this note), unscaled."""
        f = np.arange(0.4 * self.f / self.peak, 1.4 * self.f, 0.25)
        Z, _ = impedance(f, build(self.length, self.holes, k, self.vent, self.extra))
        pk = [q[0] for q in B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1) if q[0] > 0.8 * self.f]
        return min(pk, key=lambda p: abs(np.log(p / self.f))) if pk else 1e9

    def played_peak(self):
        """The peak nearest the note, unscaled."""
        f = np.arange(0.4 * self.f / self.peak, 1.4 * self.f, 0.25)
        Z, _ = impedance(f, self.elems)
        pk = peaks(f, Z, 4)
        return min(pk, key=lambda p: abs(np.log(p / self.f)))

    def transfer(self, freqs):
        if self._tr is None:
            fg = np.concatenate([np.arange(1, 4000, 1.0), np.arange(4000, 22050, 4.0), np.arange(22050, 96001, 16.0)])
            Z, H = impedance(fg, self.elems)
            self._tr = (fg, Z, H)
        fg, Z, H = self._tr
        fs = np.asarray(freqs) / self.scale  # the scaled fingering's response at freqs: the unscaled one's at freqs / scale
        ip = lambda X: np.interp(fs, fg, X.real, left=0) + 1j * np.interp(fs, fg, X.imag, left=0)
        return ip(Z), ip(H)


def report():
    length, holes = lattice()
    print(f"cone {length:.3f} m from the neck's top, the mouthpiece {MOUTHPIECE} ({X0 * 100:.1f} cm tip, {VOL * 1e6:.1f} cm3); to the bell's"
          f" mouth {length + BELL[0]:.3f} m; holes from the top (cm, radius mm):")
    print("  " + " ".join(f"{x * 100:.1f}/{hole_size(x)[0] * 1000:.1f}" for x in holes))
    fgrid = np.arange(50, 4500, 0.5)
    for m in NOTES:
        n = Note(m)
        Z, _ = impedance(fgrid, n.elems)
        ms = n.modes[:6]
        ratio = " ".join(f"{q[0] / n.f:4.2f}" for q in ms)
        mags = " ".join(f"{abs(np.interp(q[0], fgrid, np.abs(Z))) / 1e6:5.1f}" for q in ms)
        print(m, f"fingering {LOW + n.k}", f"scale {-1200 * np.log2(n.scale):+5.0f} c", "ratios", ratio, "| |Z| MOhm", mags)


if __name__ == "__main__":
    report()


def vent_score(vent, x, b, notes):
    """How well a vent at x (radius b) plays its notes' second peak: the worst over them of the first peak's |Z|
    over the played peak's, plus the played peak's miss (per 100 c)."""
    length, holes = lattice()
    old = list(VENTS[vent])
    VENTS[vent][0], VENTS[vent][1] = x, b
    worst = 0.0
    try:
        for m in notes:
            fn = f_of(m)
            f = np.arange(0.3 * fn, 1.6 * fn, 0.5)
            Z, _ = impedance(f, build(length, holes, m - 12 - LOW, vent))
            ms = B.modes(f, Z, fmax=f[-1] - 1, fmin=f[0] + 1)
            if not ms:
                return 1e9
            p2 = min(ms, key=lambda q: abs(np.log(q[0] / fn)))
            low = [q for q in ms if q[0] < 0.8 * fn]
            r = max((q[2] for q in low), default=0.0) / p2[2]
            miss = abs(1200 * np.log2(p2[0] / fn)) / 100
            worst = max(worst, r + miss)
    finally:
        VENTS[vent][0], VENTS[vent][1] = old[0], old[1]
    return worst


def vent_place():
    """Each vent's place and radius: the best vent_score on a grid above the highest tone hole."""
    length, holes = lattice()
    out = {}
    for vent, notes in (("octave", UPPER),):
        best = None
        for x in np.arange(0.02, holes[-1] - 0.005, 0.01):
            for b in (0.8e-3, 1.0e-3, 1.3e-3, 1.6e-3, 2.0e-3, 2.5e-3):
                s = vent_score(vent, float(x), b, notes)
                if best is None or s < best[0]:
                    best = (s, float(x), b)
        out[vent] = best
        print(vent, f"at {best[1] * 100:.0f} cm, radius {best[2] * 1000:.1f} mm, score {best[0]:.2f}", flush=True)
    return out
