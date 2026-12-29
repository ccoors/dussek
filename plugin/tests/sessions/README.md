# Sessions of released versions

What a release's plugins saved, for `check.py` (part of `just test-plugin`): today's plugins load each
session and save the same values, and hosts find the parameters under the same IDs.

`<version>/<plugin>/`: `default` (a new instance) and `changed` (every parameter away from its default, every
state set; Weidinger has no partner to morph with), as a CLAP session (`.clap-state`), an LV2 state (`.ttl`) and a VST3 component state
(`.vst3-state`); `ids-<format>.txt`, the parameters as a host sees them.
The AudioUnit's (`.aupreset`, `ids-au.txt`) were saved on a Mac by `plugin/tools/austate.cpp`; there `check.py`
reads them, with the installed AudioUnits. No file is edited by hand:

    python3 plugin/tools/sessions.py make <the unpacked release> <version>

`phrase.txt` is the short phrase the offline hosts render, `pedal.txt` one whose pedal is lifted and pressed again
within a block. A line that fails is a session of a player's that
would no longer open as it was saved (`docs/compatibility.md`); the files here stay as they are.
