# Changelog

What each release changes for a player. From 1.0 on a break needs a major version; before it, a
break is allowed but listed under "Breaking" (`docs/compatibility.md`).

## 0.7.0 — 2027-01-01

### New

- Detail (the Extras tab, under CPU load): less CPU for a slower device. Full, the default, sounds as
  before; Light, down to 50 %, leaves out the quietest partials and those louder notes cover, with hardly a
  difference to measure below 6 kHz; Simple, below, is audibly plainer. Dense playing takes a Raspberry Pi 4 33 % less at 50 %
  and 58 % less at 0 %. Presets and Reset leave it alone;
  under 100 % the bottom bar shows it. `render --param` takes it as `detail` (0 … 1).
  Suggested by [@datyoma](https://github.com/datyoma).
- A download for Linux on 64-bit ARM, such as a Raspberry Pi: `dussek-<version>-linux-arm64.tar.gz`.
- A project keeps the plugin window's size (VST3 and CLAP).
- The window works with a keyboard alone, and every control has a name and a value for screen readers (tried on Linux and,
  with NVDA, on Windows; with VoiceOver on macOS only in part). On macOS, of two of our plugin files loaded in one program
  (Dussek and Weidinger, or a CLAP and a VST3) only the first works with a screen reader.
- The portable archive's plugins find the instruments beside them: unpack its folder where your host looks for plugins, and
  nothing needs copying.

### Breaking

- In VST3 two kinds of automation in an older project are lost: that of the hidden "Current Program" parameter, which is gone,
  and that of the hidden parameters that stand for MIDI controllers; write the latter again. The pedal and controllers
  recorded as MIDI play as before, and Dussek's own controls keep their automation.

### Changed

- The window is drawn anew: the same tabs, controls and drawings with more room, in another typeface, 1024 × 700 when it opens
  (900 × 624 before). On Linux it needs OpenGL, as before; without it the plugin still plays.
- The keyboard strip's keys keep their shape at every window size, and have depth: fronts, shadows, and a held key
  goes down. `midi2wav --video` draws the same keys. Keys beyond the recorded ones are a little dimmer instead of amber.
- The plugins and the standalones are built on our own code instead of the framework's; projects open as before.
  In CLAP a control moved in the window reaches the host, and its session, also while the host is not processing
  audio, and one moved by a MIDI controller shows in the host and in the window.
  In VST3 the Analysis and Visualization panels work in every host, and automation follows its curve within an audio block.
  A second standalone started beside the first links itself to the speakers too, and a standalone that finds no audio says why.
- Smaller peaks of CPU load when chords are struck: the slowest moments take up to half as long. The sound is the
  same. Contributed by [@datyoma](https://github.com/datyoma).
- Less CPU load while dampers fall and at half pedal, most on slow machines (a Raspberry Pi). The
  sound is the same.
- On ARM ringing strings are computed one group at a time again, as before 0.6.0: taking two together,
  a gain on a PC's processor, should cost a Raspberry Pi 3 time (estimated; a Pi 4 shows no difference).
  Reported by [@datyoma](https://github.com/datyoma).

### Fixed

- A host that resets the plugin, as some do before a render, gets silence at once, and the first note after it plays in full.
- Presets whose names differ only in accented letters or signs no longer replace each other (Café, Cafü).
- A host no longer waits up to ten seconds to close Dussek right after a change to the hammers' felt (Hammer hardness).
- In the standalones a bank select on channel 1 (controller 0, which many keyboards send with a program change) moved the first
  control: it muted Weidinger, and turned a harpsichord's 8' stop off in Dussek.

## 0.6.0 — 2026-12-26

### New

- Four controls for a hammer piano's voicing along the keys, each one a host can automate or put on a
  knob. On the Sound tab, Bass level and Treble level (−12 … +12 dB): the low keys louder or quieter
  (the whole amount at the lowest key, none from C4 up) and the high keys (the whole amount at the
  highest key, none from C6 down). On the Extras tab under Action knock, Treble knock (−24 … +24 dB):
  the hammer's thump more or less towards the top (the whole amount at the highest key, none from C3
  down), and Knock tone (−2 … +2 octaves): the thump duller or clickier. All from the next note; at
  0 the pianos sound as before. `midi2wav --param` takes them as `bass_level`, `treble_level`,
  `treble_knock` and `knock_tone`. Contributed by [@dguedry](https://github.com/dguedry).
- Mid hardness (the Sound tab, the hammer pianos; −24 … +24 dB): the hammers harder or softer in the
  middle of the keyboard, the whole amount at C4 and less with every key either way, none from C2
  down and from C6 up, on top of Hammer hardness. Down, a rounder middle between a bass and a top
  left as they are. Every key keeps its loudness; a host can automate it. In `midi2wav` it is
  `--mid-hardness DB`. Contributed by [@dguedry](https://github.com/dguedry).
- Silent keys (the Touch tab, "Silent keys below", off by default; the pianos, the vibraphone and the other
  bars with dampers): keys played more softly than the velocity set there lift their dampers without
  striking, so a chord held silently rings along with what is played over it. In `midi2wav` it is
  `--param silent_below=N`.
- Lip trills on the brass (Weidinger): hold a key and tap another over it, and from the second turn
  on the notes flip on the lips alone, the air barely dipping, where every turn was a slur with its
  hole before. A turn 0.4 s or more after the last note change, and any slur that is not a turn back,
  are as they were. Best with Solo on: without
  it a tapped key held longer than a moment becomes a second player. Contributed by
  [@dguedry](https://github.com/dguedry).
- An alto saxophone in Weidinger's Woodwinds (experimental), E3 to G5, fitted from the University of
  Iowa recordings: a reed on a conical bore whose player's lip closes the reed for soft notes and opens it for
  loud ones, so pp is quieter and darker than ff, as a saxophonist plays. The microphones' views draw it as a
  saxophone. Contributed by
  [@dguedry](https://github.com/dguedry).

### Changed

- Strings that were played ring along with the others while they still sound, on every instrument whose
  strings ring along. A held C3 that has faded answers a hard C2; before, it stayed silent until its own
  sound had died away completely, a minute or so. Pedalled playing on the pianos gets a little fuller (0.5 to
  0.8 dB), more with Sympathetic resonance turned up. It costs 1 to 3 % of a processor core more in
  the densest pedalled passages.
- Less CPU load: ringing strings are computed faster, with Room off (for an external reverb) the room is
  no longer computed, and hard strikes and chords cost less at their worst moment. The sound is the
  same; Room turned up from Off under ringing notes now builds up from there, where its reverberation
  was there at once. Suggested and in part contributed by [@datyoma](https://github.com/datyoma), who
  plays Dussek on a Raspberry Pi 3B.
- Weidinger's microphone views draw the clarinet as a clarinet, to its mouthpiece, where it was a
  small bell on a tube.

## 0.5.1 — 2026-12-20

### New

- Bass hardness (the Sound tab, the hammer pianos): the hammers harder or softer towards the bass, as
  a control a host can automate. The whole amount at the lowest key, less with every key up to C6,
  none above it, on top of Hammer hardness; every key keeps its loudness. Up, the bass and the
  middle open up when struck hard while the top stays as it is. `render` takes it as
  `--bass-hardness DB`. Contributed by [@dguedry](https://github.com/dguedry).

### Fixed

- macOS: in GarageBand, the lower half of the on-screen keyboard from D4 to A5 did not respond
  (the host's resize handle covers the bottom center of a plugin's window). The AudioUnit's window
  is 24 points taller and keeps the keyboard above it. Contributed by
  [@Neon-White](https://github.com/Neon-White).

## 0.5.0 — 2026-11-28

### New

- Without a JACK server, the standalone's MIDI tab picks the audio engine (WASAPI, ASIO or
  DirectSound on Windows) and the output device, with the ASIO driver's control panel; the choice
  and the buffer size are kept for the next start. ASIO works with no extra download. The MIDI
  inputs row names the connected inputs. Contributed by [@deliosiret](https://github.com/deliosiret).
- macOS: the build runs on Intel Macs too (one universal build), and both plugins come as an
  AudioUnit as well, for Logic Pro and GarageBand (in the package, each a choice of its own).
  The macOS build is tested by hand: the standalone, LV2, CLAP, VST3 and the AudioUnit.
- Mic presets for every other body (the harps, the bars, the guitars, the zithers, the kalimba,
  the tongue drum): ORTF at the player's seat and ORTF in front at 1.5 m. Only the grand and the
  upright had them; none for a bell yet.
- Weidinger's microphone views draw the mute that plays in the bell (straight, cup, wah, bucket,
  plunger).
- The editor's wizard asks for the recordings' credit (name, author, terms, license) on its last
  page, so a new instrument's LICENSE.md credits them.

### Fixed

- macOS: the standalone could crash while opening its window (a resize arrived during its first
  MIDI scan). Contributed by [@Neon-White](https://github.com/Neon-White).
- The instrument editor builds on macOS. Contributed by [@Neon-White](https://github.com/Neon-White).
- Every download carries THIRD-PARTY-NOTICES.txt: the licenses of the libraries built into the
  plugins and standalones (DPF and what it builds in, RtAudio, RtMidi, the engine's Rust crates),
  which earlier releases left out. The About tab and the website's Credits page point to it.
- macOS: with Dussek and Weidinger loaded in one host, their windows ran one plugin's window code
  for both (DPF's window classes, of the same name in each); each plugin now has its own.

### Changed

- The standalone starts where it was left: the instrument, every parameter, the velocity curve,
  morph, felt and Scala scale, the selected tab, and the window's size and place (on first start
  the window opens centered). Contributed by [@deliosiret](https://github.com/deliosiret).

## 0.4.1 — 2026-11-17

### New

- A clarinet in Weidinger, in a new Woodwinds group (experimental): a B-flat clarinet from D3 to
  B♭5, its reed and its bore simulated as you play. Overlapping keys slur, the others are tongued;
  key-up lets the breath fade. Growl and flutter do not apply to a reed, so their rows and the
  aftertouch's choice of them are hidden; the Vibrato stays.
- Weidinger has its own icon: a trumpet on Dussek's plates, on its window (Linux, Windows), its
  Start menu entry, its desktop entry and its macOS app (it had Dussek's).

### Fixed

- A plugin in a sandboxed host (a DAW installed as a Flatpak) finds the instruments
  `install.sh` put in `~/.local/share/dussek`: it also looks where its own place implies and, in a
  Flatpak or Snap, in the real home's folder.
- Finding no instruments, the instrument row reads "No instruments found" and its tooltip lists
  the folders looked in (it read "Missing").

## 0.4.0 — 2026-11-10

### New

- Weidinger, a second plugin for the brass (trumpet, horn, tenor and bass trombone, tuba), as a
  preview in the same release files: its own standalone and LV2, CLAP and VST3 plugins. The Windows
  installer and the macOS package offer it as a component that can be left out.
- Analysis and Visualization open with or without the keyboard strip.
- An instrument folder that is no instrument, or a file that is no Scala scale, says why in the window.
- The standalone's window has Dussek's icon on Linux and Windows (it had the system's default).

### Changed

- The window shows only the tabs and pedals that act on the instrument, and the keyboard and its panels
  take the width. `midi2wav --video` draws the same pedals.

## 0.3.2 — 2026-11-02

### New

- "updating…" in the bottom bar while a change is still on its way into the sound (Hammer hardness,
  the felt, another instrument: up to about 2 s on a piano).
- The Morph tab morphs the harpsichords among themselves and the two harps with each other: the
  chosen harpsichord keeps its registers and stops, each mixed with the partners' of the same pitch.
- Dussek is on itch.io too (https://ccoors.itch.io/dussek), where the itch app keeps it up to date.

### Breaking

- Hammer hardness reaches +24 dB (was +12 dB). Its automation recorded in a VST3 or CLAP host
  before maps to other values (those hosts store it as a share of the range); LV2 sessions and
  presets keep theirs.

### Changed

- A morph plays each key at the mean of its partners' levels: halfway between Grand A and Grand B
  had a bass up to 2.6 dB louder than either.
- Release noise starts at −10 dB, as the Pedal ring does (chosen by ear); saved sessions and
  presets keep their own value.

## 0.3.1 — 2026-11-01

### New

- A tongue drum (Percussion): a steel tongue drum's 15 tongues E3–E5, from new recordings at three
  dynamics; the other tongues ring along ("Ringing tongues").

### Changed

- Upright D: its own key release noise, from new recordings of its keys released without a
  note (it borrowed Grand A's): a low thud, at about the old noise's level. Its A5 at ff from a new,
  unclipped recording.
- Harpsichord B: the lute stop plays a little under the 8′ II instead of 7 dB over it (its quill
  pulls as hard as the row's: near the nut the string gives way less).

### Fixed

- Linux: the standalone links its outputs to the default output when nothing else does, so it
  plays when started on its own under PipeWire (it was silent there); `DUSSEK_AUTOCONNECT=0` turns
  this off.
- The microphone drawings keep clear of their captions ("from above" ran into the left microphone
  with a bottom panel open; the floor line crossed "from the front").
- Grand H: no hiss in its room (its room rang 1.4 s from 1.6 kHz up: the strings in its recording's
  gaps read as a room).
- Linux: instruments installed with `install.sh --system` are found when `$XDG_DATA_DIRS`
  leaves out `/usr/local/share` (NixOS, some desktops).
- Linux: a failed `install.sh` lists what it copied, so `uninstall.sh` or the next install removes
  it; a relative `$XDG_DATA_HOME` is ignored, as the XDG spec says.
- `dussek render` and midi2wav refuse an `--input` that is no WAV file at once, not after the render.
- Windows: the installer keeps Dussek in its fixed folder (a plugin's Copy CLI looks for the
  standalone there) and removes the Start menu entry when an update leaves the standalone out.

## 0.3.0 — 2026-11-01

The first release.

### New

- Nine grands, four uprights, six harpsichords, a clavichord, harps, guitars, zithers and
  percussion, each physically modeled from freely licensed recordings, shipped as numbers.
- A standalone and LV2, CLAP and VST3 plugins for Linux, Windows and macOS (Apple silicon).
- Installers: a setup program on Windows, a package on macOS, `install.sh` on Linux; the
  instruments installed once for every plugin format.
