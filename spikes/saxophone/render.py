"""The clarinet blown through the brass player's loop (throwaway spike): proto/brass/sim.py's lip valve as a reed
(one mode at the reed's frequency, closing with the pressure across it), on cbore.py's notes.

The player picks the register: on a clarion fingering the reed's loop leaves out the bore's first mode (the register
hole detunes it, but from D5 up it stays stronger than the second; a player's embouchure and voicing keep the reed
off it). The radiated sound goes through the whole impedance.

    python3 spikes/saxophone/render.py sweep          # pitch and level per note and pressure
    python3 spikes/saxophone/render.py notes          # out/notes_<dyn>.wav: recording, then the model, per note
"""
import json
import multiprocessing
import os
import sys
from concurrent.futures import ProcessPoolExecutor

import numpy as np
import soundfile as sf

import sbore as cb
import loop
import measure as M
import sim  # noqa: E402 (cbore put proto/brass on the path)
import vib as V

SR = sim.SR
HERE = cb.HERE
OUT = os.path.join(HERE, "out")
REED = dict(fr=2500.0, Q=1.5, K=1.2e7, H0=4.5e-4, W=0.012)
# the reed closes softly over a tenth of its travel (it rolls onto the lay): closing in a corner, the beating
# chalumeau put harmonics 14-22 dB over the recordings' at 4-8 kHz; a fifth of the travel dulls it
loop.SOFT = 0.1 * REED["H0"]
# the reed's second mode, tried for the clarion's 4-8 kHz lines (13 dB under the recordings'): at 4.5 kHz, a tenth of
# the compliance, it brightened every harmonic and the refit took it back with less pressure (the lines no stronger);
# off (loop.REED2 = (1.8, 5.0, 0.1) tries it)
loop.REED2 = None
# the embouchure: the reed's opening width per register (12 mm put the chalumeau's 2nd harmonic at -19 to -27 dB at
# every pressure, the recordings' -26 to -52: the flow's even part; a narrower opening plays its brightness beating,
# its 2nd near the recordings'. The clarion's 2nd at 12 mm lies near its recordings', at 7.2 mm 6 dB under them)
# the saxophone: one width to start with (the clarinet's clarion's), per register only if the fit asks for it
W_FIRST, W_UPPER = 0.012, 0.012


def width(m):
    return W_UPPER if note(m).register else W_FIRST


DYN = {"pp": 0.45, "mf": 0.6, "ff": 0.8}  # mouth pressure re the reed's closing pressure
NOTES = list(cb.NOTES)
_NOTE = {}


def on_harmonic(fq, f, tol=0.06):
    """Whether a mode lies within tol (relative) of a harmonic of f: D5's peaks at 1.70 and 2.36 times the note took
    the slurred notes over (a squeak, a warble)."""
    k = max(1, round(fq / f))
    return abs(fq / (k * f) - 1) < tol


def note(m):
    if m not in _NOTE:
        n = cb.Note(m, scale=TUNING.get(m))
        if n.register:  # the player keeps the reed to the note: off the first mode and the peaks between harmonics
            n.modes = [q for q in n.modes if q[0] > 0.7 * n.f and on_harmonic(q[0], n.f)]
        _NOTE[m] = n
    return _NOTE[m]


# the breath's turbulence: a noise flow of this fraction of the flow, per dynamics (the recordings' 4-16 kHz re the
# note, the median over the keys: ff breathes twice the fraction of pp and mf; with the reed at 12 mm in both
# registers pp wanted half of mf's)
BREATH = {"pp": 0.0023, "mf": 0.0023, "ff": 0.0049}


TONGUE_LET = 0.004  # s: the tongue leaves the reed over this long
HOLD = 0.05  # s: a start's breath rises behind the reed the tongue holds shut, then the tongue lets go


def tongue_curve(N, hold, let=TONGUE_LET):
    """The tongue on the reed: 1 (holding it shut) until `hold` s, then off over `let` s."""
    tg = np.zeros(N)
    a, b = int(hold * SR), int((hold + let) * SR)
    tg[:a] = 1.0
    tg[a:b] = np.linspace(1.0, 0.0, b - a)
    return tg


def blow(m, gamma, dur=1.2, reed=None, tongue=0.0, ramp=0.015, first=0.85, lean=0.05, breath=None, hold=None,
         vib=None):
    """A note at mouth pressure gamma (re the closing pressure). tongue: the reed's speed toward closing (m/s) where
    the tongue lets it go: the bore gets a push to grow from. hold: the tongue holds the reed shut this long while the
    breath rises (None: no tongue, the reed let go at the end of the breath's ramp). vib: (register or None, dynamics,
    depth or None): the player's vibrato (vib.py), from the reed's letting go."""
    r = {**REED, "W": width(m), **(reed or {})}
    n = note(m)
    N = int(dur * SR)
    mu = r["K"] / (2 * np.pi * r["fr"]) ** 2
    pm = gamma * r["K"] * r["H0"] * sim.blow(N, release=0.08, ramp=ramp, first=first, lean=lean)
    kick = seed(N, n.f, ramp if hold is None else hold, tongue)
    W, cents = r["W"], None
    if vib is not None:
        reg, d, depth = vib
        reg = reg or ("upper" if n.register else "first")
        pm, W, cents = V.apply(pm, W, SR, reg, d, start=ramp if hold is None else hold, depth=depth)
    x = loop.play([n], np.zeros(N, np.int32), pm, r["fr"], mu, W, r["H0"], r["Q"], kick=kick,
                  tongue=None if hold is None else tongue_curve(N, hold),
                  breath=BREATH["mf"] if breath is None else breath)
    return x if cents is None else V.bend(x, SR, cents)


SEED = 0.02  # s: the tongue's push lasts this long


def seed(N, f, at, amp):
    """The tongue's start: the reed pushed at the note's frequency for SEED s (amp m/s at its peak, under a Hann), not
    an impulse (that clicked): the bore's mode grows from a seed close under the note instead of from noise."""
    if not amp:
        return None
    k = np.zeros(N)
    a, n = int(at * SR), int(SEED * SR)
    t = np.arange(n) / SR
    k[a:a + n] = -amp * np.hanning(n) * np.sin(2 * np.pi * f * t) / SR * 2 * np.pi * f
    return k


TUNING = {}  # midi -> the fingering's scale (sbore.Note), from tune.json when there


def load_tuning():
    path = os.path.join(OUT, "tune.json")
    if os.path.exists(path):
        for k, v in json.load(open(path)).items():
            TUNING[int(k)] = v
            _NOTE.pop(int(k), None)


def period_f0(s, sr, lo=60.0, hi=2000.0):
    """The pitch as the first strong autocorrelation peak (the period, not the loudest harmonic)."""
    s = s - s.mean()
    ac = np.fft.irfft(np.abs(np.fft.rfft(s, 2 * len(s))) ** 2)[: len(s)]
    ac /= ac[0] + 1e-30
    a, b = int(sr / hi), int(sr / lo)
    seg = ac[a:b]
    top = seg.max()
    for i in range(1, len(seg) - 1):
        if seg[i] > 0.85 * top and seg[i] >= seg[i - 1] and seg[i] >= seg[i + 1]:
            j = a + i
            y0, y1, y2 = ac[j - 1:j + 2]
            return sr / (j + 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2))
    return np.nan


def judge(x, m):
    s = x[int(0.5 * SR):int(1.0 * SR)]
    if np.std(s) < 1e-7:
        return None
    f0 = period_f0(s, SR)
    h = M.harmonics(s, SR, f0 if np.isfinite(f0) else M.f_of(m))
    return {"level_db": float(10 * np.log10(np.mean(s ** 2))), "cents": float(1200 * np.log2(f0 / M.f_of(m))), "harm_db": h}


def _one(a):
    m, g, reed = a
    return a[:2], judge(blow(m, g, reed=reed), m)


def pool():
    return ProcessPoolExecutor(8, mp_context=multiprocessing.get_context("fork"))


def sweep(reed=None, notes=NOTES, gammas=tuple(DYN.values())):
    with pool() as ex:
        res = dict(ex.map(_one, [(m, g, reed) for m in notes for g in gammas]))
    return res


def show(res, notes=NOTES, gammas=tuple(DYN.values())):
    rec = json.load(open(os.path.join(OUT, "recorded.json")))
    for m in notes:
        cells = []
        for g, d in zip(gammas, DYN):
            r = res[(m, g)]
            if r is None:
                cells.append(f"{'silent':>22s}")
                continue
            h = r["harm_db"]
            cells.append(f"{r['cents']:+5.0f}c {r['level_db']:5.1f}dB h2 {h[1] - h[0]:+4.0f} h3 {h[2] - h[0]:+4.0f}")
        rr = rec.get(f"{m}_mf")
        rh = rr["harm_db"] if rr else None
        print(m, " | ".join(cells), f" || rec mf h2 {rh[1] - rh[0]:+4.0f} h3 {rh[2] - rh[0]:+4.0f}" if rh else "")


FIT = {}
TONGUE = 6.0  # m/s: the reed's push toward closing where the tongue lets it go


def load_fit():
    path = os.path.join(OUT, "fit.json")
    if os.path.exists(path):
        FIT.update({int(k): v for k, v in json.load(open(path)).items()})
    path = os.path.join(OUT, "noise.json")
    if os.path.exists(path):
        nj = json.load(open(path))
        BREATH.update(nj["level"])
        # by ear over the fit (noise.json's trim_db): -8 dB, the measured floor between the harmonics heard as too
        # much breath (it holds the harmonics' own unsteadiness too); WW_BREATH_DB tries another
        trim = float(os.environ.get("WW_BREATH_DB", nj.get("trim_db", 0.0)))
        for d in BREATH:
            BREATH[d] *= 10 ** (trim / 20)
        loop.NOISE_EQ[:] = [tuple(e) for e in nj["eq"]]
    path = os.path.join(OUT, "rad_eq.json")
    if os.path.exists(path) and os.environ.get("WW_RAD_EQ") != "0":
        loop.RAD_EQ.update({int(k): [tuple(e) for e in v] for k, v in json.load(open(path)).items()})
    path = os.path.join(OUT, "breath_dyn.json")
    if os.path.exists(path):
        BREATH_DYN.update({int(k): v for k, v in json.load(open(path)).items()})
    path = os.path.join(OUT, "dyn_trim.json")
    if os.path.exists(path):
        DTRIM.update({int(k): v for k, v in json.load(open(path)).items()})
    for name, d in (("trim.json", TRIM), ("breath.json", BREATH_KEY)):
        path = os.path.join(OUT, name)
        if os.path.exists(path):
            d.update({int(k): v for k, v in json.load(open(path)).items()})
    load_tuning()
    V.load()


RAMP = 0.04  # s: the breath's rise before the tongue lets the reed go (15 ms clicked at pp)


TRIM = {}  # midi -> dB: the key's level after the physics (trim.json, trims())
DTRIM = {}  # midi -> {dynamics: dB}: pp's and ff's level re mf's trim (dyn_trim.json, dyn_trims())


def trim_db(m, d):
    return TRIM.get(m, 0.0) + DTRIM.get(m, {}).get(d, 0.0)
BREATH_KEY = {}  # midi -> dB: the key's breath re BREATH (breath.json, trims())


BREATH_DYN = {}  # midi -> {dynamics: dB}: pp's and ff's breath re mf's per key (breath_dyn.json, breath_dyn())


def breath_of(m, d):
    return BREATH[d] * 10 ** ((BREATH_KEY.get(m, 0.0) + BREATH_DYN.get(m, {}).get(d, 0.0)) / 20)


VIBRATO = True  # the player's vibrato on the fitted notes (off while the chain fits them: vib_fit fits it after)


def fitted(a, trimmed=True, vib=None, dur=1.4):
    """A fitted key at a dynamics. vib: as blow's; None: the player's own when VIBRATO and out/vib.json are there."""
    m, d = a
    if vib is None and VIBRATO and V.DEPTH:
        vib = (None, d, None)
    x = blow(m, FIT[m][d], dur=dur, tongue=FIT[m].get("seed_" + d, TONGUE), ramp=RAMP, breath=breath_of(m, d),
             hold=HOLD, first=1.0, vib=vib)
    return x * 10 ** (trim_db(m, d) / 20) if trimmed else x


def _untrimmed(a):
    return fitted(a, trimmed=False)


def rad_fit(cap=15.0, dyns=("mf",)):
    """The radiation's correction per fingering (rad_eq.json): over 2 kHz the harmonics' peaks per octave band
    (2-4, 4-8 kHz; flat beyond), the model's against the recordings' at mf on a line over the
    keys per register. The bore radiates every opening as a monopole: the holes' and the bell's beaming of the highs
    (the microphone in front) left out, the clarion's 4-8 kHz lines 10-16 dB under the recordings', the chalumeau's
    2-8 over. mf only: the chalumeau's pp lacks 12 dB at 2-4 kHz where mf lacks 4 (its timbre over the dynamics, not
    the radiation's); the median over the dynamics put the chalumeau's 2-4 kHz 3 dB over the recordings' at mf."""
    import bands as B
    load_fit()
    keys = sorted(FIT)
    jobs = [(m, d) for d in dyns for m in keys]
    with pool() as ex:
        mod = dict(zip(jobs, ex.map(_bands, jobs)))
    diff = []
    for m in keys:
        per = []
        for d in dyns:
            y, sr = sf.read(rec_path(d, m), always_2d=True)
            r = B.bands(M.sustained(y.mean(axis=1), sr), sr, m)
            per.append([r[i][0] - mod[(m, d)][i][0] for i in (1, 2)])
        diff.append(np.nanmedian(per, axis=0))
    diff = np.array(diff)
    ks = np.array(keys)
    eq = {}
    for sel in (ks < cb.UPPER.start, ks >= cb.UPPER.start):
        lines = [line_fit(ks[sel], diff[sel, i]) for i in range(2)]
        for j, m in enumerate(ks[sel]):
            old = dict(loop.RAD_EQ.get(int(m), []))
            g = [float(np.clip(old.get(f, 0.0) + lines[i][j], -cap, cap)) for i, f in enumerate((2828.0, 5657.0))]
            eq[str(m)] = [(1414.0, 0.0), (2828.0, g[0]), (5657.0, g[1])]
    json.dump(eq, open(os.path.join(OUT, "rad_eq.json"), "w"), indent=1)
    print(" ".join(f"{m}:{v[1][1]:+.0f}/{v[2][1]:+.0f}" for m, v in eq.items()))


def breath_dyn():
    """Per key pp's and ff's breath re mf's (breath_dyn.json): the floor between the harmonics re the note on a line
    through the recordings' per dynamics, each dynamics' median kept (its amount is BREATH's). With mf's per key on
    all three, pp's floor ran from 5 dB over the recordings' (D3) to 14 under (G4), the clarion's 5-30 under."""
    import even as E
    load_fit()
    keys = sorted(FIT)
    jobs = [(m, d) for d in ("pp", "ff") for m in keys]
    with pool() as ex:
        xs = dict(zip(jobs, ex.map(fitted, jobs)))
    out = {str(m): dict(BREATH_DYN.get(m, {})) for m in keys}
    for d in ("pp", "ff"):
        rec, mod = [], []
        for m in keys:
            y, sr = sf.read(rec_path(d, m), always_2d=True)
            rec.append(E.breath(M.sustained(y.mean(axis=1), sr), sr, m))
            mod.append(E.breath(xs[(m, d)][int(0.4 * SR):int(1.3 * SR)], SR, m))
        t = line_fit(keys, rec) - np.array(mod)
        t -= np.median(t)
        for m, v in zip(keys, t):
            out[str(m)][d] = out[str(m)].get(d, 0.0) + float(v)
    json.dump(out, open(os.path.join(OUT, "breath_dyn.json"), "w"), indent=1)
    print(" ".join(f"{m}:{v['pp']:+.0f}/{v['ff']:+.0f}" for m, v in out.items()))


def dyn_trims():
    """Per key pp's and ff's level re mf's: the recordings' A-weighted levels per dynamics on straight lines over the
    keys, the model's own less mf's trim put on them. The physics gave pp 4 dB loud (re mf) and ff no louder than mf
    on the low keys (they take ff's pressure at mf): a level per dynamics is the closing pressure, which scaled with
    the reed's opening leaves the timbre. The takes' own steps jumped (pp 6 to 30 dB under mf between neighbors)."""
    import even as E
    load_fit()
    keys = sorted(FIT)
    jobs = [(m, d) for d in DYN for m in keys]
    with pool() as ex:
        xs = dict(zip(jobs, ex.map(_untrimmed, jobs)))
    rec, mod = {}, {}
    for d in DYN:
        rec[d], mod[d] = [], []
        for m in keys:
            y, sr = sf.read(rec_path(d, m), always_2d=True)
            rec[d].append(E.level(M.sustained(y.mean(axis=1), sr), sr))
            mod[d].append(E.level(xs[(m, d)][int(0.4 * SR):int(1.0 * SR)], SR))
    # the line goes through the recordings' steps (lines through each dynamics' levels missed the typical step by
    # 3 dB), less the model's own step
    tl = {d: line_fit(keys, np.subtract(rec[d], rec["mf"])) - np.subtract(mod[d], mod["mf"]) for d in DYN}
    tl["mf"] = np.zeros(len(keys))
    out = {str(m): {d: float(tl[d][i] - tl["mf"][i]) for d in ("pp", "ff")} for i, m in enumerate(keys)}
    json.dump(out, open(os.path.join(OUT, "dyn_trim.json"), "w"), indent=1)
    print(" ".join(f"{m}:{v['pp']:+.1f}/{v['ff']:+.1f}" for m, v in out.items()))


def line_fit(keys, v, cut=4.0):
    """A straight line over the keys through v, the points more than `cut` dB off it left out of a second fit."""
    k, v = np.asarray(keys, float), np.asarray(v, float)
    c = np.polyfit(k, v, 1)
    ok = np.abs(v - np.polyval(c, k)) < cut
    return np.polyval(np.polyfit(k[ok], v[ok], 1), k)


def trims(tilt=1.0):
    """Per key the level and the breath after the physics, from its mf note against the recordings'. The level: the
    recordings' A-weighted levels on a straight line over the keys (each take's own level jumped 4-8 dB between
    neighbors: a phrase went loud and soft by key), the model's own less the median put on it. The breath: the floor
    between the harmonics re the note on the recordings' line, the model's median kept (each fingering's holes
    radiate the noise differently: 12 dB between neighbors). tilt: the share of the recordings' rise over the keys kept
    in the level (0: one A-weighted level over all the keys)."""
    import even as E
    load_fit()
    keys = sorted(FIT)
    TRIM.clear()
    BREATH_KEY.clear()
    with pool() as ex:
        xs = list(ex.map(_untrimmed, [(m, "mf") for m in keys]))
    rec_l, rec_b, mod_l, mod_b = [], [], [], []
    for m, x in zip(keys, xs):
        y, sr = sf.read(rec_path("mf", m), always_2d=True)
        y = M.sustained(y.mean(axis=1), sr)
        s = x[int(0.4 * SR):int(1.0 * SR)]
        rec_l.append(E.level(y, sr)); rec_b.append(E.breath(y, sr, m))
        mod_l.append(E.level(s, SR)); mod_b.append(E.breath(s, SR, m))
    ln = line_fit(keys, rec_l)
    tl = np.median(ln) + tilt * (ln - np.median(ln)) - np.array(mod_l)
    tb = line_fit(keys, rec_b) - np.array(mod_b)
    tl -= np.median(tl)
    tb -= np.median(tb)
    json.dump({str(m): float(v) for m, v in zip(keys, tl)}, open(os.path.join(OUT, "trim.json"), "w"), indent=1)
    json.dump({str(m): float(v) for m, v in zip(keys, tb)}, open(os.path.join(OUT, "breath.json"), "w"), indent=1)
    print("level:", " ".join(f"{m}:{v:+.1f}" for m, v in zip(keys, tl)))
    print("breath:", " ".join(f"{m}:{v:+.1f}" for m, v in zip(keys, tb)))


def _bands(a):
    import bands as B
    m, d = a
    return B.bands(fitted(a)[int(0.4 * SR):int(1.3 * SR)], SR, m)


def breath_fit(rounds=2, cap=12.0):
    """The breath's level per dynamics and its shape over the octave bands (1-16 kHz) from the floor between the
    harmonics, the recordings' median over the keys (noise.json). Fitted on the whole band with the harmonics in it,
    the chalumeau's harmonics had taken the noise's place: the floor 10-20 dB under the recordings'."""
    import bands as B
    load_fit()
    trim_db = float(json.load(open(os.path.join(OUT, "noise.json"))).get("trim_db", 0.0)) if os.path.exists(os.path.join(OUT, "noise.json")) else 0.0
    for d in BREATH:  # the fit matches the recordings' floor: the ear's trim off while it runs
        BREATH[d] *= 10 ** (-trim_db / 20)
    keys = sorted(FIT)
    rec = {}
    for d in DYN:
        for m in keys:
            y, sr = sf.read(rec_path(d, m), always_2d=True)
            rec[(m, d)] = [b[1] for b in B.bands(M.sustained(y.mean(axis=1), sr), sr, m)]
    centers = [np.sqrt(lo * hi) for lo, hi in B.BANDS]
    eq = dict(loop.NOISE_EQ) if loop.NOISE_EQ else {c: 0.0 for c in centers}
    for r in range(rounds):
        jobs = [(m, d) for d in DYN for m in keys]
        with pool() as ex:
            mod = dict(zip(jobs, ex.map(_bands, jobs)))
        diff = {d: np.array([[mod[(m, d)][i][1] - rec[(m, d)][i] for i in range(len(B.BANDS))] for m in keys]) for d in DYN}
        med = {d: np.nanmedian(diff[d], axis=0) for d in DYN}  # per band, model - recording
        lvl = {d: float(np.mean(med[d][1:])) for d in DYN}      # 2-16 kHz carries the level
        shape = np.mean([med[d] - lvl[d] for d in DYN], axis=0)
        for d in DYN:
            BREATH[d] *= 10 ** (-lvl[d] / 20)
        eq = {c: float(np.clip(eq.get(c, 0.0) - sh, -cap, cap)) for c, sh in zip(centers, shape)}
        loop.NOISE_EQ[:] = sorted(eq.items())
        print(f"round {r}: model - recording per band (1-2, 2-4, 4-8, 8-16 kHz):",
              "; ".join(f"{d} " + " ".join(f"{v:+.1f}" for v in med[d]) for d in DYN))
        print("   level", {d: round(BREATH[d], 5) for d in DYN}, "eq", {round(c): round(g, 1) for c, g in eq.items()})
        json.dump({"level": dict(BREATH), "eq": loop.NOISE_EQ, "trim_db": trim_db}, open(os.path.join(OUT, "noise.json"), "w"), indent=1)


def model_gain(keys, rec_root):
    """One gain for the model: its mf notes' median level on the recordings'."""
    with pool() as ex:
        xs = list(ex.map(fitted, [(m, "mf") for m in keys]))
    rec_lv, mod_lv = [], []
    for m, x in zip(keys, xs):
        y, sr = sf.read(os.path.join(rec_root, "mf", f"{m}.wav"), always_2d=True)
        rec_lv.append(10 * np.log10(np.mean(M.sustained(y.mean(axis=1), sr) ** 2)))
        mod_lv.append(10 * np.log10(np.mean(x[int(0.4 * SR):int(1.0 * SR)] ** 2)))
    return 10 ** ((np.median(rec_lv) - np.median(mod_lv)) / 20)


REC_ROOT = os.path.join(cb.REPO, "data", "iowa-mis-woodwinds", "notes", "AltoSax.NoVib")
KEYS = (49, 52, 55, 58, 61, 64, 67, 70, 73, 76, 80)


def rec_path(d, m):
    """A recorded note's file; a key the recording lacks (pp 56, 57 and 79: the player's notes barely spoke) takes its
    nearest neighbor's at that dynamics in the same register."""
    p = os.path.join(REC_ROOT, d, f"{m}.wav")
    if os.path.exists(p):
        return p
    reg = cb.UPPER if m in cb.UPPER else cb.FIRST
    for k in sorted(reg, key=lambda k: (abs(k - m), k)):
        q = os.path.join(REC_ROOT, d, f"{k}.wav")
        if os.path.exists(q):
            return q
    raise FileNotFoundError(p)


def notes_files(keys=KEYS):
    """Per dynamics a file: each key's recording (1.4 s), a gap, the model, a longer gap."""
    from scipy.signal import resample_poly
    load_fit()
    gain = model_gain(keys, REC_ROOT)
    with pool() as ex:
        model = dict(zip([(m, d) for d in DYN for m in keys], ex.map(fitted, [(m, d) for d in DYN for m in keys])))
    for d in DYN:
        out = []
        for m in keys:
            x, sr = sf.read(rec_path(d, m), always_2d=True)
            x = x.mean(axis=1)
            if sr != SR:
                x = resample_poly(x, SR, sr)
            n = min(len(x), int(1.4 * SR))
            x = x[:n] * np.minimum(1, np.linspace(14, 0, n))
            out += [x, np.zeros(int(0.3 * SR)), model[(m, d)] * gain, np.zeros(int(0.8 * SR))]
        y = np.concatenate(out)
        path = os.path.join(OUT, f"notes_{d}.wav")
        sf.write(path, y / max(1.0, np.abs(y).max() / 0.9), SR, subtype="PCM_24")
        print(path)
    return gain


GLIDE = 0.1  # s: the breath's pressure moving from one key's to the next (20 ms: a slur from B-flat 3 at 0.67 to D4 at 0.55 ticked, 23 dB over 6 kHz; 100 ms: 9)


def phrase(events, dyn="mf", gap=0.035, vib=True):
    """A line: events (midi, seconds, tongued). A slur changes the fingering under a steady breath; a tongued note
    stops the reed with the tongue for `gap` before it, the breath held up behind it, and the tongue lets go with its
    push. The first note's breath rises behind the tongue (HOLD). vib: the player's vibrato, starting again on each
    note (from its tongue's letting go, a slurred one from the change): a note shorter than its delay plays straight."""
    load_fit()
    keys = sorted({m for m, _, _ in events})
    notes = [note(m) for m in keys]
    total = sum(d for _, d, _ in events) + 0.4
    N = int(total * SR)
    seg = np.zeros(N, np.int32)
    gam = np.zeros(N)
    tg = np.zeros(N)
    kick = np.zeros(N)
    L = int(TONGUE_LET * SR)
    t = 0
    r = REED
    bite_c, bite_w = np.zeros(N), np.zeros(N)  # the vibrato's cents and its share of the width, per sample
    starts = []
    for i, (m, d, tongued) in enumerate(events):
        a = int(t * SR)
        starts.append(a + int(HOLD * SR) if i == 0 else a)
        seg[a:] = keys.index(m)
        gam[a:] = FIT[m][dyn]
        if i == 0 or tongued:
            at = a + int(HOLD * SR) if i == 0 else a  # the tongue lets go here
            on = 0 if i == 0 else a - int(gap * SR)   # and was put on the reed here
            tg[on:on + L] = np.linspace(0.0, 1.0, L) if i else 1.0
            tg[on + L:at] = 1.0
            tg[at:at + L] = np.linspace(1.0, 0.0, L)
            kick[at:] += seed(N - at, M.f_of(m), 0.0, FIT[m].get("seed_" + dyn, TONGUE))
        t += d
    if vib and V.DEPTH:
        ends = starts[1:] + [N]
        for (m, _, _), st, en in zip(events, starts, ends):
            c, wb = V.DEPTH.get(("upper" if note(m).register else "first", dyn), (0.0, 0.0))
            sw = V.swing(en - st, SR, V.RATE[dyn])
            bite_c[st:en], bite_w[st:en] = c * sw, wb * sw
    b = int(t * SR)
    env = sim.blow(b, release=0.08, ramp=RAMP, first=1.0, lean=0.05)
    env = np.concatenate([env, np.zeros(N - b)])
    # the breath between slurred notes moves smoothly from one key's pressure to the next (GLIDE)
    w = int(GLIDE * SR)
    gam = np.convolve(np.pad(gam, (w, w), mode="edge"), np.ones(w) / w, "same")[w:-w]
    pm = gam * r["K"] * r["H0"] * env
    mu = r["K"] / (2 * np.pi * r["fr"]) ** 2
    wts = loop.weights(seg, len(keys), int(loop.FADE * SR))
    W = (wts @ np.array([width(m) for m in keys])) * (1 - bite_w)
    x = loop.play(notes, seg, pm, r["fr"], mu, W, r["H0"], r["Q"], kick=kick,
                  tongue=tg, breath=wts @ np.array([breath_of(m, dyn) for m in keys]))
    g = wts @ np.array([10 ** (trim_db(m, dyn) / 20) for m in keys])
    return V.bend(x * g, SR, bite_c)


LINE = [52, 56, 59, 63, 65, 68, 71, 75, 78, 80, 78, 75, 71, 68, 65, 63, 59, 56, 52]


def lines():
    """The phrase's two lines: slurred, then tongued."""
    slurred = [(m, 0.32, i == 0) for i, m in enumerate(LINE)]
    slurred[-1] = (LINE[-1], 1.0, False)
    tongued = [(m, 0.32, True) for m in LINE]
    tongued[-1] = (LINE[-1], 1.0, True)
    return slurred, tongued


HELD = [52, 56, 61, 64, 68, 73, 77]


def held_file(gain, dyn="mf", name="held_mf.wav"):
    """Held notes for the vibrato: 1.6 s each, tongued, then the same without the vibrato."""
    events = [(m, 1.6, True) for m in HELD]
    with pool() as ex:
        xs = list(ex.map(_held, [(events, dyn, True), (events, dyn, False)]))
    y = np.concatenate([xs[0] * gain, np.zeros(int(0.6 * SR)), xs[1] * gain])
    path = os.path.join(OUT, name)
    sf.write(path, y / max(1.0, np.abs(y).max() / 0.9), SR, subtype="PCM_24")
    print(path)


def _held(a):
    events, dyn, v = a
    return phrase(events, dyn, vib=v)


def phrase_file(gain, name="phrase_mf.wav"):
    slurred, tongued = lines()
    with pool() as ex:
        xs = list(ex.map(phrase, [slurred, tongued]))
    y = np.concatenate([xs[0] * gain, np.zeros(int(0.6 * SR)), xs[1] * gain])
    path = os.path.join(OUT, name)
    sf.write(path, y / max(1.0, np.abs(y).max() / 0.9), SR, subtype="PCM_24")
    print(path)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    what = sys.argv[1] if len(sys.argv) > 1 else "sweep"
    if what == "sweep":
        show(sweep())
    elif what == "breath":
        breath_fit()
    elif what == "rad":
        rad_fit()
    elif what == "breath_dyn":
        breath_dyn()
    elif what == "dyn_trims":
        dyn_trims()
    elif what == "trims":
        trims(float(sys.argv[2]) if len(sys.argv) > 2 else 1.0)
    elif what == "breaths":  # the held notes at three breath trims (dB re the fit), one file each, then joined
        load_fit()
        gain = model_gain(KEYS, REC_ROOT)
        parts = []
        for t in (0.0, -8.0, -16.0):
            os.environ["WW_BREATH_DB"] = str(t)
            BREATH.clear(); BREATH.update({"pp": 0.0023, "mf": 0.0023, "ff": 0.0049}); load_fit()
            held_file(gain, "mf", f"held_breath{int(t)}.wav")
            y, _ = sf.read(os.path.join(OUT, f"held_breath{int(t)}.wav"))
            parts += [y[: len(y) // 2], np.zeros(int(1.0 * SR))]  # the half with the vibrato
        sf.write(os.path.join(OUT, "breath_ladder.wav"), np.concatenate(parts), SR, subtype="PCM_24")
        print(os.path.join(OUT, "breath_ladder.wav"))
    elif what == "held":
        load_fit()
        held_file(model_gain(KEYS, REC_ROOT), *(sys.argv[2:3] or ["mf"]))
    elif what == "phrase":
        load_fit()
        phrase_file(model_gain(KEYS, REC_ROOT), sys.argv[2] if len(sys.argv) > 2 else "phrase_mf.wav")
    elif what == "notes":
        phrase_file(notes_files())
