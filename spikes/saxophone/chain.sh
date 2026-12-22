#!/usr/bin/env bash
# The fit's chain in order (throwaway spike), each step's output in out/chain.log.
set -euo pipefail
cd "$(dirname "$0")"
run() { echo "== $* ($(date +%T))"; nice -n 19 python3 "$@"; }
{
run fit.py
run fit.py smooth
run tune.py
run fit.py seeds_rise
run render.py trims
run render.py rad
run render.py dyn_trims
run render.py breath      # after the radiation's correction (round 1 fitted it before: the correction took the
run render.py breath_dyn  # harmonics down up to 15 dB, the breath stayed, 10 to 20 dB over the recordings' re the note)
run vib_fit.py
echo "== done ($(date +%T))"
} 2>&1 | grep -v -E "warning: argument|calloc|stdlib.h|^ +[0-9]+ \||^ +\| +\^|In file included|in a call to allocation" > out/chain.log
