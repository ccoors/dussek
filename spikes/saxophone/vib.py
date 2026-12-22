"""The player's vibrato (throwaway spike): a jaw's, as the recordings measure it (vibrato.py: 4.5 to 4.8 Hz, 3.5 to
8.5 c, 0.4 to 0.7 dB, the level half a cycle behind the pitch at mf and ff: more bite, sharper and quieter).

The level through the reed's opening width (the loop takes it per sample; about 4 to 5 dB per unit share); the pitch
on the sound, a delay varying with the bite: the model's bore holds its pitch (the reed's resonance or its opening
10 % off moved it 1 c; the pressure and the width 6 to 29 c per unit share, so the fit asked for swings of 14 to 69 %).
A sine at the rate under an envelope, its depths per register and dynamics (`vib_fit.py`, out/vib.json: the cents as
recorded, the width's share for the recorded level). It starts after DELAY and rises over RISE (the recorded half depth
about 0.2 s after the note's rise): a note shorter than DELAY plays straight.
"""
import json
import os

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RATE = {"pp": 4.54, "mf": 4.64, "ff": 4.83}  # Hz, the recordings' medians (vibrato.py)
DELAY, RISE = 0.10, 0.20  # s
DEPTH = {}  # (register, dynamics) -> (cents, width share): out/vib.json


def load():
    DEPTH.clear()
    p = os.path.join(HERE, "out", "vib.json")
    if os.path.exists(p):
        for k, v in json.load(open(p)).items():
            reg, d = k.split("_")
            DEPTH[(reg, d)] = tuple(v)


def envelope(N, sr, start=0.0):
    """0 until start + DELAY, a raised cosine to 1 over RISE."""
    t = np.arange(N) / sr - start - DELAY
    return np.where(t <= 0, 0.0, np.where(t >= RISE, 1.0, 0.5 - 0.5 * np.cos(np.pi * np.clip(t, 0, RISE) / RISE)))


def swing(N, sr, rate, start=0.0, phase=0.0):
    """The bite: a sine at rate under the envelope (+1 the most bite)."""
    t = np.arange(N) / sr
    return envelope(N, sr, start) * np.sin(2 * np.pi * rate * (t - start) + phase)


def apply(pm, width, sr, reg, dyn, start=0.0, depth=None, rate=None):
    """The width with the vibrato's level on (width * (1 - b s), s the bite), and the bite in cents per sample (for
    bend()). pm passes through."""
    c, b = depth if depth is not None else DEPTH.get((reg, dyn), (0.0, 0.0))
    s = swing(len(pm), sr, rate or RATE[dyn], start)
    w = np.broadcast_to(np.asarray(width, float), (len(pm),))
    return pm, w * (1 - b * s), c * s


def bend(x, sr, cents):
    """x with its pitch moved by cents per sample: read back through a delay whose slope is the pitch's ratio."""
    if not np.any(cents):
        return x
    r = 2 ** (np.asarray(cents) / 1200)  # the instantaneous ratio
    t = np.cumsum(r) - r[0]  # where in x each output sample reads (samples)
    t -= np.mean(t - np.arange(len(x)))  # centered: the delay swings around none
    return np.interp(np.clip(t, 0, len(x) - 1), np.arange(len(x)), x)
