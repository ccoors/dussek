"""The recorded notes cut again at their rise (throwaway spike): analysis/split_brass.py's stretches began 0.2 to 0.86 s
before the saxophone's notes, on the player's breath and keys before them (-55 to -60 dB, 35 dB under the note), so
the comparisons started late and measure.py's sustain (from 0.25 s after the start) took in the attack or the
lead-in. Each note now starts LEAD before its first 5 ms within 20 dB of its sustain (the 90th percentile); its json's
start moves with it. Once per cut (a second run finds the rise at LEAD and leaves the note).

    python3 spikes/saxophone/recut.py
"""
import glob
import json
import os

import numpy as np
import soundfile as sf

import measure as M

LEAD = 0.03  # s


def rise(x, sr):
    h = int(0.005 * sr)
    e = np.sqrt(np.mean(x[: len(x) // h * h].reshape(-1, h) ** 2, axis=1))
    db = 20 * np.log10(e + 1e-12)
    return int(np.argmax(db > np.percentile(db, 90) - 20)) * h


def main():
    root = os.path.join(M.REPO, "data", "iowa-mis-woodwinds", "notes")
    for path in sorted(glob.glob(os.path.join(root, "AltoSax.*", "*", "*.wav"))):
        x, sr = sf.read(path, always_2d=True)
        a = max(0, rise(x.mean(axis=1), sr) - int(LEAD * sr))
        if a == 0:
            continue
        sf.write(path, x[a:], sr, subtype="FLOAT")
        meta = path[:-4] + ".json"
        cut = json.load(open(meta))
        cut["start"] += a / sr
        json.dump(cut, open(meta, "w"))
        print(os.path.relpath(path, root), f"{a / sr:.2f} s off the front", flush=True)


if __name__ == "__main__":
    main()
