"""The air per key and dynamics, from the recordings' brightness, then the barrel per key from the played pitch
(throwaway spike).

    python3 spikes/saxophone/fit.py     -> out/fit.json {"<midi>": {"threshold", "pp", "mf", "ff", "barrel", …}}

Steady notes (2.5 s, judged over 1.8–2.3 s): a crescendo lags its own threshold (an oscillation near it grows slowly)
and jumps, where the steady notes grow smoothly out of a near-sine. Per key the steady threshold (mouth pressure re
the reed's closing pressure) by bisection, then a grid above it; each dynamics takes the point whose 3rd, 5th and 7th
harmonics (re the fundamental) lie closest to its recording's (the 2nd counts a little less). A point that leaves
its register (more than 60 c off) is out. Then the barrel tunes the mf note.
"""
import json
import os

import numpy as np

import measure as M
import render as R

DUR = 2.5
ABOVE = (0.002, 0.005, 0.01, 0.015, 0.02, 0.03, 0.04, 0.06, 0.08, 0.11, 0.16, 0.22, 0.3, 0.38, 0.46, 0.55)
WEIGHT = {1: 1.0, 2: 1.0, 3: 0.8, 4: 0.7, 5: 0.5}  # harmonic index (0 the fundamental) -> weight: on a cone every one counts
KEYS = list(R.NOTES)
# the least pressure over threshold per dynamics: at their thresholds (the darkest they play) the low keys grew for 0.7
# to 1 s (E3 slow to speak, D-flat 3 barely sounding); 0.04 to 0.1 over it cost 1 to 2 dB of brightness error and
# took them under 0.25 to 0.45 s, the tongue's push (seeds_rise) the rest
MIN_ABOVE = {"pp": 0.04, "mf": 0.08, "ff": 0.12}


def brightness_error(h, rh):
    e, w = 0.0, 0.0
    for i, wt in WEIGHT.items():
        if i < len(h) and h[i] is not None and rh[i] is not None:
            a = max(h[i] - h[0], -70.0)
            b = max(rh[i] - rh[0], -70.0)
            e += wt * (a - b) ** 2
            w += wt
    return np.sqrt(e / w) if w else np.inf


def steady(a):
    m, g = a[:2]
    reed = a[2] if len(a) > 2 else None
    x = R.blow(m, g, dur=DUR, reed=reed, breath=0.0)  # the tone without the breath's noise: noise alone passed as a note
    s = x[int(1.8 * R.SR):int(2.3 * R.SR)]
    lv = 10 * np.log10(np.mean(s ** 2) + 1e-30)
    if lv < -60:
        return a[:2], None
    f0 = R.period_f0(s, R.SR)
    if not np.isfinite(f0):
        return a[:2], None
    return a[:2], {"level_db": float(lv), "cents": float(1200 * np.log2(f0 / M.f_of(m))), "harm_db": M.harmonics(s, R.SR, f0)}


def thresholds(ex, keys, lo=0.30, hi=0.75, levels=3, per=8):
    """The lowest steady pressure that sounds, per key: each level splits the bracket into per + 1."""
    br = {m: (lo, hi) for m in keys}
    for _ in range(levels):
        jobs = [(m, g) for m in keys for g in np.linspace(*br[m], per + 2)[1:-1]]
        res = dict(ex.map(steady, jobs))
        for m in keys:
            gs = np.linspace(*br[m], per + 2)
            sounds = [i for i in range(1, per + 1) if res[(m, gs[i])] is not None and abs(res[(m, gs[i])]["cents"]) < 60]
            i = sounds[0] if sounds else per + 1
            br[m] = (gs[i - 1], gs[min(i, per + 1)])
    return {m: br[m][1] for m in keys}


def main(keys=KEYS):
    """The keys given fitted again, the others kept."""
    rec = json.load(open(os.path.join(R.OUT, "recorded.json")))
    with R.pool() as ex:
        thr = thresholds(ex, keys)
        print("thresholds:", " ".join(f"{m}:{thr[m]:.3f}" for m in keys), flush=True)
        res = dict(ex.map(steady, [(m, thr[m] + d) for m in keys for d in ABOVE]))
    path = os.path.join(R.OUT, "fit.json")
    fit = json.load(open(path)) if os.path.exists(path) and keys != KEYS else {}
    for m in keys:
        ok = [(thr[m] + d, res[(m, thr[m] + d)]) for d in ABOVE if res[(m, thr[m] + d)] is not None
              and abs(res[(m, thr[m] + d)]["cents"]) < 60]
        if not ok:
            print(m, "nothing plays")
            continue
        row = {"threshold": float(thr[m]), "grid": [(float(g), r) for g, r in ok]}
        for d in R.DYN:
            r = rec.get(f"{m}_{d}")
            if r is None:
                continue
            allowed = [q for q in ok if q[0] - thr[m] >= MIN_ABOVE[d] - 1e-9] or ok[-1:]
            g, best = min(allowed, key=lambda q: brightness_error(q[1]["harm_db"], r["harm_db"]))
            row[d] = float(g)
            row[d + "_err"] = float(brightness_error(best["harm_db"], r["harm_db"]))
            row[d + "_level"] = best["level_db"]
            row[d + "_cents"] = best["cents"]
        fit[str(m)] = row
        lv = [row.get(d + "_level", np.nan) for d in R.DYN]
        rl = [rec[f"{m}_{d}"]["level_db"] if f"{m}_{d}" in rec else np.nan for d in R.DYN]
        print(m, f"thr {row['threshold']:.3f}", " ".join(f"{d} +{row.get(d, np.nan) - thr[m]:.3f} ({row.get(d + '_err', np.nan):4.1f} dB)" for d in R.DYN),
              f"| model pp→mf {lv[1] - lv[0]:+5.1f} mf→ff {lv[2] - lv[1]:+5.1f} dB, rec {rl[1] - rl[0]:+5.1f} {rl[2] - rl[1]:+5.1f}",
              f"| cents pp/mf/ff {row.get('pp_cents', np.nan):+4.0f}/{row.get('mf_cents', np.nan):+4.0f}/{row.get('ff_cents', np.nan):+4.0f}", flush=True)
    json.dump(fit, open(os.path.join(R.OUT, "fit.json"), "w"))


def reselect(keys=None, level_weight=0.7, cap=15.0):
    """pp and ff again from the kept grid, with their level against mf: brightness alone took A4's pp 19 dB too loud."""
    rec = json.load(open(os.path.join(R.OUT, "recorded.json")))
    fit = json.load(open(os.path.join(R.OUT, "fit.json")))
    for k, row in fit.items():
        if keys and int(k) not in keys:
            continue
        grid = row["grid"]
        mf = next(r for g, r in grid if abs(g - row["mf"]) < 1e-9)
        for d in ("pp", "ff"):
            r = rec.get(f"{k}_{d}")
            if r is None:
                continue
            want = r["level_db"] - rec[f"{k}_mf"]["level_db"]
            cost = lambda q: brightness_error(q[1]["harm_db"], r["harm_db"]) + level_weight * min(cap, abs(q[1]["level_db"] - mf["level_db"] - want))
            g, best = min(grid, key=cost)
            row[d], row[d + "_level"], row[d + "_cents"] = float(g), best["level_db"], best["cents"]
            row[d + "_err"] = float(brightness_error(best["harm_db"], r["harm_db"]))
        lv = [row[d + "_level"] for d in R.DYN]
        rl = [rec[f"{k}_{d}"]["level_db"] for d in R.DYN]
        print(k, " ".join(f"{d} +{row[d] - row['threshold']:.3f} ({row[d + '_err']:4.1f} dB)" for d in R.DYN),
              f"| model pp→mf {lv[1] - lv[0]:+5.1f} mf→ff {lv[2] - lv[1]:+5.1f} dB, rec {rl[1] - rl[0]:+5.1f} {rl[2] - rl[1]:+5.1f}")
    json.dump(fit, open(os.path.join(R.OUT, "fit.json"), "w"))


def smooth(keys=None, step=1.0, level_weight=0.7, cap=15.0):
    """Each dynamics' pressure over threshold again, per register as one path over the keys: the brightness error
    (pp and ff also their level against mf, as reselect) plus `step` dB per 0.05 of change between neighbors (the fit
    key by key put B-flat 3 at 0.97 and D4 at 0.49: a line went bright, dark, bright)."""
    rec = json.load(open(os.path.join(R.OUT, "recorded.json")))
    path = os.path.join(R.OUT, "fit.json")
    fit = json.load(open(path))
    for reg in (lambda m: m < 65, lambda m: m >= 65):
        ks = sorted((k for k in fit if reg(int(k))), key=int)
        for d in ("mf", "pp", "ff"):
            cost, offs = [], []
            for k in ks:
                row = fit[k]
                g = row["grid"]
                o = [gg - row["threshold"] for gg, _ in g]
                r = rec[f"{k}_{d}"]
                c = [brightness_error(q["harm_db"], r["harm_db"]) for _, q in g]
                if d != "mf":
                    mf = next(q for gg, q in g if abs(gg - row["mf"]) < 1e-9)
                    want = r["level_db"] - rec[f"{k}_mf"]["level_db"]
                    c = [ci + level_weight * min(cap, abs(q["level_db"] - mf["level_db"] - want)) for ci, (_, q) in zip(c, g)]
                c = [ci + (1e3 if oi < MIN_ABOVE[d] - 1e-9 else 0.0) for ci, oi in zip(c, o)]
                cost.append(np.array(c))
                offs.append(np.array(o))
            # the shortest path over the keys (Viterbi)
            acc, back = cost[0], []
            for i in range(1, len(ks)):
                jump = step * np.abs(offs[i][:, None] - offs[i - 1][None, :]) / 0.05
                tot = acc[None, :] + jump
                back.append(tot.argmin(axis=1))
                acc = cost[i] + tot.min(axis=1)
            pick = [int(acc.argmin())]
            for b in reversed(back):
                pick.append(int(b[pick[-1]]))
            pick.reverse()
            for k, j in zip(ks, pick):
                row = fit[k]
                g, q = row["grid"][j]
                row[d], row[d + "_level"], row[d + "_cents"] = float(g), q["level_db"], q["cents"]
                row[d + "_err"] = float(brightness_error(q["harm_db"], rec[f"{k}_{d}"]["harm_db"]))
            print(d, " ".join(f"{k}:+{fit[k][d] - fit[k]['threshold']:.2f}" for k in ks))
    json.dump(fit, open(path, "w"))


def start(a):
    """A note's start: the breath up behind the tongue, then the tongue lets go with a push of `amp`; the peak in the
    60 ms after, dB re the note's sine peak."""
    m, d, amp = a
    x = R.blow(m, R.FIT[m][d], dur=1.0, tongue=amp, ramp=R.RAMP, breath=0.0, hold=R.HOLD, first=1.0)
    steady = np.sqrt(np.mean(x[int(0.6 * R.SR):int(0.9 * R.SR)] ** 2))
    k = int(R.HOLD * R.SR)
    return a, float(20 * np.log10(np.abs(x[k:k + int(0.06 * R.SR)]).max() / (steady * np.sqrt(2)) + 1e-12))


def seeds(keys=None, target=-2.0, lo=0.3, hi=60.0, rounds=7):
    """Per key and dynamics the tongue's strength whose start peaks `target` dB under the note (bisection in log)."""
    R.load_fit()
    keys = sorted(keys or R.FIT)
    br = {(m, d): (np.log(lo), np.log(hi)) for m in keys for d in R.DYN}
    for _ in range(rounds):
        with R.pool() as ex:
            res = dict(ex.map(start, [(m, d, float(np.exp(sum(br[(m, d)]) / 2))) for m, d in br]))
        for (m, d, a), pk in res.items():
            l, h = br[(m, d)]
            br[(m, d)] = (np.log(a), h) if pk < target else (l, np.log(a))
    fit = json.load(open(os.path.join(R.OUT, "fit.json")))
    for (m, d), (l, h) in br.items():
        fit[str(m)]["seed_" + d] = float(np.exp((l + h) / 2))
    json.dump(fit, open(os.path.join(R.OUT, "fit.json"), "w"))
    for m in keys:
        print(m, " ".join(f"{d} {fit[str(m)]['seed_' + d]:5.2f}" for d in R.DYN))


def start_rise(a):
    """A note's start as `start`, its rise (ms to 3 dB under the note)."""
    import check as C
    m, d, amp = a
    x = R.blow(m, R.FIT[m][d], dur=1.0, tongue=amp, ramp=R.RAMP, breath=0.0, hold=R.HOLD, first=1.0)
    return a, C.rise(x, R.SR, R.HOLD)


def seeds_rise(keys=None, lo=0.05, hi=60.0, rounds=8, clamp=(25.0, 250.0)):
    """Per key and dynamics the tongue's push whose note speaks as fast as its recording (the rise to 3 dB under the
    note; Iowa's notes start tongued): one peak target for all made pp speak in 15-40 ms, the recordings in 70-300."""
    import soundfile as sf
    import check as C
    R.load_fit()
    keys = sorted(keys or R.FIT)
    want = {}
    for m in keys:
        for d in R.DYN:
            y, sr = sf.read(R.rec_path(d, m), always_2d=True)
            y = y.mean(axis=1)
            t0 = np.argmax(np.abs(y) > 0.1 * np.abs(y).max()) / sr - 0.01
            want[(m, d)] = float(np.clip(C.rise(y, sr, max(0.0, t0)), *clamp))
    br = {k: (np.log(lo), np.log(hi)) for k in want}
    for _ in range(rounds):
        with R.pool() as ex:
            res = dict(ex.map(start_rise, [(m, d, float(np.exp(sum(br[(m, d)]) / 2))) for m, d in br]))
        for (m, d, a), ms in res.items():
            l, h = br[(m, d)]
            slow = not np.isfinite(ms) or ms > want[(m, d)]
            br[(m, d)] = (np.log(a), h) if slow else (l, np.log(a))
    fit = json.load(open(os.path.join(R.OUT, "fit.json")))
    for (m, d), (l, h) in br.items():
        fit[str(m)]["seed_" + d] = float(np.exp((l + h) / 2))
        fit[str(m)]["rise_" + d] = want[(m, d)]
    json.dump(fit, open(os.path.join(R.OUT, "fit.json"), "w"))
    for m in keys:
        print(m, " ".join(f"{d} {fit[str(m)]['seed_' + d]:5.2f} ({want[(m, d)]:.0f} ms)" for d in R.DYN))


if __name__ == "__main__":
    import sys
    what = sys.argv[1] if sys.argv[1:] else ""
    keys = [int(a) for a in sys.argv[2:]] or None
    fn = {"reselect": reselect, "smooth": smooth, "seeds": seeds, "seeds_rise": seeds_rise, "main": main}.get(what, main)
    fn(keys) if keys else fn()
