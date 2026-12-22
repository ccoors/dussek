# Saxophone spike: an alto

Throwaway, and shelved: published for reference, not to be merged. Does the clarinet's reed play a cone with tone holes,
fitted to Iowa's E-flat alto saxophone? Classical, as the recordings give it; the player's own vibrato fitted from them;
no growl or flutter. The player, the fit and the tools come from an earlier, unpublished spike for the clarinet.
The last round's fitted values are in `out/*.json`; the renders and the recordings are not in git.

- `data/iowa-mis-woodwinds/`: Iowa's `AltoSax.{NoVib,Vib}.{pp,mf,ff}.*.aiff` runs (D-flat 3 to A-flat 5, sounding;
  Michael Giles, 1997, anechoic, a KM 84 at 5 ft), cut into `notes/AltoSax.{NoVib,Vib}/<dyn>/<midi>.wav` by
  `analysis/split_brass.py`'s `split()` (90 and 88 of 96). pp 55, 65 and 69 without vibrato come from the set with
  it (the cut found none; the pp vibrato is 3.5 c); pp 56, 57 and 79 are in neither (the player's notes barely spoke:
  21 to 44 dB under their neighbors), and the tools take the nearest key's in the register (`render.rec_path`,
  `stand_in` in `out/recorded.json`). `notes/AltoSax.NoVib/FILLED.txt` says so.
- `measure.py`: the notes without vibrato (as the clarinet's). `vibrato.py`: the notes with it: rate, pitch and level
  depth, the level's lag behind the pitch, the onset (`out/vibrato.json`).
- `sbore.py`: the bore (cbore.py's interface). A cone from the neck's top (6 mm, growing 25 mm per m: 1.4 degrees) to
  a Bessel bell (10 cm, to 60 mm); the mouthpiece the cone's own missing tip (24 cm), cut where the reed meets it at
  2.5 mm; 19 tone holes (0.65 of the bore's radius, chimneys a quarter of that, at least 3 mm), placed as the
  clarinet's: each opened (every one below it open) puts the first peak on the next semitone over D-flat 3; one
  octave vent (2 cm from the neck's top, 0.6 mm) for written D5 up (MIDI 65 to 80: the fingering an octave below,
  the second peak). The mouthpiece on the cork tunes each key (`extra`). `python3 sbore.py` prints every note's peaks.
- `render.py`, `fit.py`, `tune.py`, `loop.py`, `reed.c`, `check.py`, `bands.py`, `dyn.py`, `even.py`,
  `compare_fit.py`: the clarinet's, on sbore.py's notes and the saxophone's recordings. What changed: the registers
  split at MIDI 65 (first, upper); the brightness fit weighs every harmonic (a cone has them all; the clarinet's
  weighed the odd ones); `tune.py`'s step the cone's sounding length (the mouthpiece to the highest open hole).
- `vib.py`, `vib_fit.py`: the player's vibrato (below).
- `chain.sh`: the fit's steps in order (`fit.py`, `smooth`, `tune.py`, `seeds_rise`, `render.py trims`, `breath`,
  `rad`, `dyn_trims`, `breath_dyn`), the log in `out/chain.log`.
- `probe.py`, `scan_throat.py`, `scan_cone.py`, `scan_channel.py`: the bore's variants below.

## Findings so far

- **The recordings.** Without vibrato, at mf: the low notes rich (every harmonic, the 2nd 3 to 9 dB over the
  fundamental), from about B-flat 3 (58) up dark (the 2nd 7 to 17 dB under). The player sits 20 to 39 c sharp at the
  top (the model tunes to the keys).
- **The vibrato.** 4.54 / 4.64 / 4.83 Hz (pp / mf / ff, medians), 3.5 / 5.1 / 8.5 c deep (half the peak to peak),
  the level 0.4 / 0.6 / 0.7 dB; at mf and ff the level dips as the pitch rises (half a cycle behind), at pp with it;
  half its depth about 0.2 s after the note's rise. Without vibrato the same measure reads 0.7 to 0.9 c, 0.1 to
  0.25 dB: the swing is real.
- **The lattice.** Solving the cone's length with the last pass's holes left in place found none (a cone shorter than
  the lowest hole ran on to it): they scale with the length tried. The top holes need to reach the neck (the palm
  keys): a floor of 40 cm left nine holes unsolved.
- **The mouthpiece: the octaves against the brightness.** As one lumped volume (the missing tip's, as cbore.py's
  barrel stands for the clarinet's) the short fingerings' second peak lay 5 to 26 % over the octave; as the cone's own
  tip, within 0.3 to 2 %, and every key tunes with the mouthpiece moved under 0.2 mm (the upper register up to 21 mm).
  But a cone's peaks, seen from its narrow end, grow with frequency (50, 82, 138, 151 MOhm on D-flat 3's first four,
  cut at 1.5 mm): the reed played every note bright even at its threshold (the 3rd harmonic up to 32 to 48 dB over the
  fundamental on D-flat 3, which squeaked on it), where the lumped volume (peaks falling: 52, 67, 56, 31) played the
  low notes as recorded (2nd to 4th within 5 dB). A chamber with a throat (its resonance on the tip's, or 900 Hz) and
  narrower cones (tips of 15, 11 and 9 cm) traded one for the other: the throat lost the upper register (the
  mouthpiece moved 0.2 to 1 m); the shorter tips brought the brightness back. The reed's resonance (1.8 kHz) and the
  tip's wall losses changed neither. Cutting the tip where the reed meets it at 2.5 mm (`scan_channel.py`: octaves
  within 38 c, the 3rd peak 4.6 dB over the 1st, 1.5 mm: 16 c, 7.4 dB; 3.5 mm: 89 c, 2.2 dB) is the first bore that
  plays every key near its pitch without a squeak, the low register near the recordings at threshold.
- **Open: the middle and the top too bright.** From B-flat 3 up the model plays 15 to 30 dB brighter than the
  recordings (the 2nd and 3rd harmonics near the fundamental where the recordings' lie 7 to 30 dB under), at every
  pressure and reed width tried (4.8 to 16 mm). The fit's chain (`chain.sh`) ran on it: the brightness error 8 to
  33 dB, most keys taking one pressure at pp, mf and ff (the darkest the model plays); `tune.py` took 58, 73 and 74
  for out of tune where they played another register (+1090 to +1932 c) and moved their mouthpieces 0.6 to 1.1 m.
  The radiation's correction sits at its cap (-15 dB) on nearly every key.
- **What darkens it, and what it costs.** The reed plays dark at its threshold only where the bore's peaks over the
  fundamental are weaker than the fundamental's (the lumped volume: note 61 at -8, -29, -41 dB, recorded -17, -30,
  -26); where the 2nd and 3rd peaks are stronger (the cone's tip: 61 at 156, 218, 215 MOhm) it jumps straight to a
  rich tone. A lower tone-hole cutoff (holes 0.45 and 0.35 of the bore, chimneys 0.6 and 1.0 of their radius) makes
  the peaks above the 3rd fall but not the 2nd and 3rd: as bright. The lumped volume with its own vent searched still
  loses the upper register (the best vent scores 6.0, the mouthpiece moving 8 to 46 cm). No mouthpiece tried has
  both: a decision for the next round.
- **Round 1: the lumped volume, each key tuned by its scale.** The mouthpiece the lumped volume (the dark tone); each
  key tunes by scaling its fingering's peaks as a whole (sbore.Note's `scale`: the mouthpiece stays), an upper note on
  the fingering, of its octave's and the six under it, whose vented second peak lies nearest it (as the palm keys;
  the octave's own lay up to 4.3 semitones sharp at A-flat 5, now within 60 c before the scale); the octave vent at
  6 cm, 0.6 mm (its unplayed first peak the weakest at the top). `tune.py` keeps a key's scale when it plays more
  than 150 c off (another register). The chain: every key within 1 c; the brightness error at mf 2 to 8 dB over
  most of the first register (round 0: 8 to 33), the upper register's mostly 2 to 12 (72 to 75: 12 to 19).
- **The vibrato on the sound.** The model's bore holds its pitch: the reed's resonance or its opening 10 % off moved it
  about 1 c, the pressure and the width 6 to 29 c per unit share (the fit asked for swings of 14 to 69 %). So the
  level swings through the width (0.12 to 0.26 of it; -0.12 at pp, where the level goes with the pitch) and the pitch
  goes on the sound, a delay varying with the bite (`vib.bend`), at the recordings' depths. Rendered: 4.4 to 4.8 Hz,
  2 to 12.6 c (deeper with the dynamics and up the range, as recorded), the level against the pitch at mf and ff;
  the level's swing 0.6 to 1.4 dB, the recordings' 0.4 to 0.7 (deep).
- **Round 1 measured.** `check.py`: the phrase within 3 c but its first note, E3 (52), +122 c: its pressures
  sit at its threshold (0.406 to 0.434, the darkest it plays) and it grows slowly (alone +4 c, slurred into 0 c);
  the bursts over 6 kHz at most +6 dB, the tongued starts' peaks at most +5. `compare_fit.py`: the first register's
  h2, h3, h5 within 3 dB of the recordings (median) at every dynamics, the upper register's mf dark by 1 to 6 dB, its
  ff by 6 to 8. `dyn.py`: pp and ff re mf within 1 dB of the recordings (-13.1/-12.4, +5.4/+5.4 in the first
  register). `bands.py`: over 8 kHz the harmonics 20 to 40 dB under the recordings'.
  Renders: `out/notes_{pp,mf,ff}.wav` (eleven keys, D-flat 3 to A-flat 5: the recording, then the model),
  `out/phrase_mf.wav` (E3 up to A-flat 5 and down, slurred, then tongued), `out/held_mf.wav` (seven held notes with
  the vibrato, then without).
- **Round 1 by ear: "pretty far off".** A few notes started late in the comparison; far too much breath; the low
  notes barely sounding, E3 slow to speak.
- **Round 2.** The late starts were the recordings' cuts: they began 0.2 to 0.9 s before the notes, on the player's
  breath and keys (-55 to -60 dB, 35 under the note), so measure.py's sustain took in the lead-in or the attack
  (`recut.py`: each note 30 ms before its rise; a median of 0.38 s off). The low notes sat at their thresholds (the
  darkest they play) and grew for 0.7 to 1 s: the fit keeps 0.04 / 0.08 / 0.12 over the threshold (pp / mf / ff),
  for 1 to 2 dB of brightness error; at mf every key now speaks in 30 to 80 ms (the recordings' 15 to 75). The breath
  was fitted before the radiation's correction took the harmonics down up to 15 dB (now after it). Fitted on the floor
  between the harmonics it still wants more breath than the recordings seem to have (13 to 18 dB under that floor,
  then 4 to 9 over): the floor holds the harmonics' own wavering as well as the breath, as the clarinet's did. 8 dB
  under the fit to start with (`noise.json`'s `trim_db`), the floor then at or under the recordings' at 1 to 4 kHz
  (D-flat 3 16 dB over); `out/breath_ladder.wav` has the held notes at 0, -8 and -16 dB for the ear. Measured:
  the phrase within 3 c; the first register's mf h2/h3/h5 within 3 dB, pp's h5 13 dB strong, the upper register's ff
  5 to 9 dB dark; one slur (C-sharp 4 to F4, into the upper register) bursts 11 dB over 6 kHz.
- **Round 2 by ear: the breath at -16 dB** (of the ladder's 0, -8, -16) "more realistic", and the recordings' breath
  "a bit brighter". `noise.json`'s `trim_db` -16. Its shape against the recordings' floor (the level set by ear, the
  shape measured: each band's floor less the 1 to 2 kHz band's, model against recording, the median over the keys at
  mf): the 8 to 16 kHz band 20 dB short (the fit's band at its +12 dB cap, over a 500 Hz first-order low-pass). The
  shape's eq now -12 / -12 / -18 / +36 dB (1.4, 2.8, 5.7, 11.3 kHz): the bands +3.4, +7.5 (4 to 8 kHz: 6 dB off moved
  it 2, the tone's own in it) and -3.2 dB re 1 to 2 kHz.

## Shelved (2026-11-18)

After round 3 (the breath at -16 dB and brighter, not yet heard). Open: the upper register's ff 5 to 9 dB dark, pp's
5th harmonic 13 dB strong, the slur C-sharp 4 to F4 bursting 11 dB over 6 kHz, over 8 kHz the harmonics 20 to 40 dB
under the recordings', the vibrato's level swing deeper than recorded (0.6 to 1.4 dB, recorded 0.4 to 0.7) and its
pitch on the sound, not in the bore. The mouthpiece's choice stands as the main question: the lumped volume plays the
dark tone but not the octaves (each key tuned by scaling its fingering); the cone's tip keeps the octaves but plays
bright. A real mouthpiece's geometry (chamber, baffle, throat) and the neck's taper are the physical route, from
published alto measurements.
