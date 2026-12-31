#!/usr/bin/env python3
"""A released version's sessions in today's plugins: each loads, and comes out again as it went in.

    python3 plugin/tests/sessions/check.py [<folder of the plugins, default plugin/build/bin>] [--formats clap,lv2,vst3,au]

By key: every state and every parameter of the session is unchanged; a parameter the release did not know is at
its default. The IDs hosts store (CLAP and VST3 IDs, LV2 symbols and port numbers) are unchanged.
Then what a session may meet: an instrument that is not installed, a newer release's keys, a locale with
decimal commas; a careless host and one with a window; the VST3 plays the CLAP's samples; the standalone on a
pretended JACK server. The AudioUnits
(on a Mac by default) are the installed ones. A format whose test host was not built is skipped, and says so. Exit 1 on any difference.
The sessions: tools/sessions.py, README.md.
"""
import argparse
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor, wait
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import sessions as s  # noqa: E402

HERE = Path(__file__).resolve().parent
COMMA = "de_DE.UTF-8"
SETTLES = ("1", "4", "16", "40")  # seconds an instrument gets to load: the next where the machine is too busy


def compare(fmt: str, before: tuple, after: tuple, lock: list[dict], first: str) -> list[str]:
    """what differs, one line each; `first`: the menu's first instrument"""
    out = []
    (states, params), (states2, params2) = before, after
    for k, v in states.items():
        got = states2.get(k)
        # an LV2 session names no file by leaving it out (0.6.0 wrote an empty path, which is read as the session's own file)
        own = fmt == "lv2" and k == "scale_file" and v == "" and got is None
        # no instrument chosen yet: the plugin writes the menu's first into the state once it loads it
        chosen = k == "instrument" and v == "" and got == first
        if got != v and not own and not chosen:
            out.append(f"{k}: {v!r} became {got!r}")
    for k, v in params.items():
        got = params2.get(k)
        if got is None or not math.isclose(v, got, rel_tol=1e-6, abs_tol=1e-6):
            out.append(f"{k}: {v} became {got}")
    for p in lock:
        if p["symbol"] not in params and not math.isclose(params2.get(p["symbol"], math.nan), p["default"], rel_tol=1e-6, abs_tol=1e-6):
            out.append(f"{p['symbol']}: new since, {params2.get(p['symbol'])} and not its default {p['default']}")
    return out


def same_parameter(a: str, b: str) -> bool:
    """two VST3 parameters' lines as hosts keep them: ID, title, the default within 0..1, steps, flags. The plain range
    is each build's own: DPF's had the units', the wrapper's is 0..1"""
    def default(f):
        low, high, value = map(float, f[2:5])
        return (value - low) / (high - low)
    a, b = a.split("\t"), b.split("\t")
    return a[:2] + a[5:7] == b[:2] + b[5:7] and math.isclose(default(a), default(b), abs_tol=1e-5)


def texts(ids: str) -> list[str]:
    """parameters of a VST3 whose text does not lead back to their value (a step's to the nearest)"""
    out = []
    for line in ids.splitlines():
        f = line.split("\t")
        if not f[0].isdigit():
            continue
        (low, high, default), steps = map(float, f[2:5]), int(f[5])
        for value, said in zip((0, (default - low) / (high - low), 0.4, 1), f[7:]):
            text, back = said.rsplit("=", 1)
            if not text or abs(float(back) - value) > (0.51 / steps if steps else 1e-5):
                out.append(f"{f[1]}: {value:g} is {text!r}, read back as {back}")
    return out


def check_ids(fmt: str, before: str, after: str, old_symbols: set[str], count: int) -> list[str]:
    """the user parameters' lines, unchanged (the diagnostics after them move when the table grows)"""
    if fmt == "lv2":
        now = {l.split("\t")[1]: l for l in after.splitlines()}
        return [f"port {l!r} became {now.get(l.split(chr(9))[1])!r}" for l in before.splitlines()
                if l.split("\t")[1] in old_symbols and now.get(l.split("\t")[1]) != l]
    a, b = before.splitlines(), after.splitlines()
    out = []
    if fmt == "vst3":  # the component's class a project names, then our parameters without DPF's own
        out = [f"{l!r} is gone" for l in a if l.startswith("class") and "Audio Module Class" in l and l not in b]
        # what a host lists beside them: no controller to be seen (hidden 16, automatable 1), nothing invented
        out += [f"{l!r} is not there" for l in ("midi\t2080", "midi flags\t17", "program lists\t0") if l not in b]
        a, b = ([l for l in x if l[0].isdigit() and int(l.split("\t")[0]) >= s.VST3_FIRST] for x in (a, b))
    if fmt == "au":  # the flags are each wrapper's own
        a, b = (["\t".join(l.split("\t")[:6]) for l in x] for x in (a, b))
    return out + [f"ID {x!r} became {y!r}" for x, y in zip(a[:count], b[:count] + [""] * count) if x != y and not (fmt == "vst3" and y and same_parameter(x, y))]


def peak(wav: Path) -> float:
    data = wav.read_bytes()[44:]
    return max((abs(v) for (v,) in struct.iter_unpack("<f", data)), default=0.0)


# the window as it opens and at 150 %; a slider in it, and its parameter's ID and symbol
SIZE, LARGE = "1024x700", "1536x1050"
VALUE = {"dussek": "985,142", "weidinger": "520,23"}  # its value as text, there
SLIDER = {"dussek": ("800,142", 8, "hammer_hardness"), "weidinger": ("450,23", 0, "volume")}


def said_in_a_window(b, plugin: str, fmt: str, *more: str) -> dict[str, str]:
    """what the test host prints of the plugin's window, on a display of its own"""
    host = {"clap": [b.host("clap"), b.folder / f"{plugin}.clap", s.PLUGINS[plugin]["clap"]], "lv2": [s.BUILD / "lv2host", s.uri(plugin)],
            "vst3": [b.host("vst3"), b.folder / f"{plugin}.vst3", "-"]}[fmt]
    shown = subprocess.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", "2400x1700x24"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    try:
        env = {**b.env, "LV2_PATH": b.folder, "DISPLAY": ":" + shown.stdout.readline().strip(), "LC_ALL": "C", "WAYLAND_DISPLAY": ""}
        said = subprocess.run([*host, "--window", b.work / "".join(("w", fmt, *more)), "--click", SLIDER[plugin][0], *more],
                              env={**os.environ, **{k: str(v) for k, v in env.items()}}, capture_output=True, text=True, timeout=120)
    finally:
        shown.kill()
        shown.wait()
    if said.returncode != 0:
        return {"exit": f"{said.returncode}: {said.stderr[-300:]}"}
    return dict(l.split(": ", 1) for l in said.stdout.splitlines() if ": " in l)


def window(b, plugin: str, fmt: str) -> list[str]:
    """the window in a host of its own: what the host sees of it, and that it looks the same opened again"""
    _, slider, symbol = SLIDER[plugin]
    got = said_in_a_window(b, plugin, fmt)
    if "exit" in got:
        return [f"exit {got['exit']}"]
    if fmt == "clap":
        edit = rf" begin {slider} set {slider}=\S+ end {slider}"
        want = {"opened": f"{SIZE}, inside {SIZE}, timers 1", "a click, not active": edit, "a click before the host comes": "saved",
                "a click, playing": edit, "resized": "1100x800", "timers hidden, shown twice": "0, 1", "timers closed": "0", "timers, destroyed with its window open": "0", "again": "1100x800",
                "a host's late echo": "the hand's value stays", "at the size its host knows": "900x640, inside 900x640",
                "a size, then the scale": "1000x700, 1500x1050, 1536x1050",
                "a session's size": "1050x720, 2100x1440",
                "at 150 %": f"{LARGE}, inside {LARGE}", "back at 100 %": SIZE, "at 200 % without room": SIZE, "on its own": "above the host's", "renamed": "above the host's"}
    elif fmt == "vst3":
        edit = rf" begin {slider + s.VST3_FIRST} set {slider + s.VST3_FIRST}=\S+ end {slider + s.VST3_FIRST}"
        want = {"opened": f"{SIZE}, inside {SIZE}, timers 16", "a click, not active": edit, "a click, playing": edit, "resized": "1100x800",
                "timers, out of its window": "none", "in another window": "there", "timers there": "16", "a click there": edit, "timers closed": "none", "again": "1100x800", "timers again": "16"}
    else:
        want = {"opened": f"{SIZE}, the widget it names", "a click": rf" begin {symbol} set {symbol}=\S+ end {symbol}", "resized": "1100x800", "closed": "none",
                "on its own": "shown", "closed by the player": "the host is told", "shown again": "yes"}
    if plugin == "weidinger":  # CC 21 moves the growl there
        want["a MIDI knob"] = "seen in the window"
    wrong = [f"{k}: {got.get(k)!r}" for k, v in want.items() if not re.fullmatch(v, got.get(k, ""))]
    picture = (b.work / f"w{fmt}-1.ppm").read_bytes()
    if len(set(picture[20:])) < 20:
        wrong.append("the window is empty")
    return wrong


def mac_window(b, plugin: str) -> list[str]:
    """macOS: the CLAP's window in a host's and on its own; its edits reach the host, closed and opened again too"""
    at, slider, _ = SLIDER[plugin]
    said = subprocess.run([b.host("clap"), b.folder / f"{plugin}.clap", s.PLUGINS[plugin]["clap"], "--window", b.work / "w", "--click", at, "--value", VALUE[plugin]],
                          env={**os.environ, **b.env}, capture_output=True, text=True, timeout=120)
    got = dict(l.split(": ", 1) for l in said.stdout.splitlines() if ": " in l)
    edit = rf" begin {slider} set {slider}=\S+ end {slider}"
    want = {"opened": f"{SIZE}, inside {SIZE}", "a click, not active": edit, "a click, playing": edit, "resized": "1100x800", "again": "1100x800", "a click there": edit,
            "typed": rf" begin {slider} set {slider}=-5(\.0+)? end {slider}",
            "an accent and a space": "é , the host took 0", "after Escape": "none, the host took 0", "a space with nothing open": "the host took 1",
            "pictures a second with a panel open": r"[1-9]|[12]\d|3[0-5]", "drawn after one move": r"([2-9]|\d\d+), \d+ before it", "on its own": "1, closed 0", "closed by the player": "0, closed 1", "shown again": "1", "destroyed": "0"}
    wrong = [f"{k}: {got.get(k)!r}" for k, v in want.items() if not re.fullmatch(v, got.get(k, ""))]
    return wrong + ([f"exit {said.returncode}: {said.stderr[-600:]}"] if said.returncode != 0 or wrong else [])


def au_window(b, plugin: str) -> list[str]:
    """the installed AudioUnit's view: a click moves its parameter, in the views opened after it too: the first still kept by its host, the second taken away"""
    at, slider, _ = SLIDER[plugin]
    said = subprocess.run([b.host("au"), "aumu", s.PLUGINS[plugin]["au"], "Ccrs", "--window", at, "--moves", str(slider)],
                          env={**os.environ, **b.env}, capture_output=True, text=True, timeout=120)
    got = re.findall(r"^(opened|again|removed): (\S+), (\S+) to (\S+), the session (.+)$", said.stdout, re.M)
    if said.returncode != 0 or [g[0] for g in got] != ["opened", "again", "removed"]:
        return [f"exit {said.returncode}: {said.stdout[-300:]} {said.stderr[-600:]}"]
    small = re.search(r"^smaller: (\d+)x(\d+)$", said.stdout, re.M)
    wrong = [] if small and small.groups() == ("700", "524") else [f"in a smaller window the view is {small and small.group(0)}"]
    alone = re.search(r"^smaller, left alone: (\S+)$", said.stdout, re.M)
    if not alone or alone.group(1) != "700x500":
        wrong.append(f"in a host that leaves it alone the view is {alone and alone.group(1)}")
    wrong += re.findall(r"^its window: .+$", said.stdout, re.M) if wrong else []
    return wrong + [f"{what}: the view is {size}, the parameter went from {a} to {z}, the session is {kept}" for what, size, a, z, kept in got
            if size != "1024x724" or a == z or kept != "changed"]  # 24 below the page: GarageBand's resize target covers them


def zoomed(b, plugin: str, vst3: bool) -> list[str]:
    """opened at a saved zoom the window fills the host's, and no more"""
    (b.work / "config" / "dussek").mkdir(parents=True)  # both plugins'
    (b.work / "config" / "dussek" / "window.txt").write_text("zoom=150\n")
    b.env = {**b.env, "XDG_CONFIG_HOME": b.work / "config"}
    want = {"opened": f"{LARGE}, inside {LARGE}", "again": "1100x800", "back at 100 %": LARGE}
    hosts = [("clap",), ("clap", "--tells-size")] + [("vst3",)] * vst3  # the second as REAPER: the size it was told, told back
    with ThreadPoolExecutor(3) as three:
        said = list(three.map(lambda h: said_in_a_window(b, plugin, *h), hosts))
    wrong = []
    for (fmt, *more), got in zip(hosts, said):
        wrong += [f"{fmt} {' '.join(more)} {k}: {got.get(k)!r}" for k, v in want.items() if not got.get(k, "" if fmt == "clap" else v).startswith(v)]
        wrong += [v for k, v in got.items() if k == "exit"]
    return wrong


def same_samples(b, plugin: str) -> list[str]:
    """the VST3 plays what the CLAP plays: a pedal lifted and pressed again within a block, a host without an input bus"""
    def play(fmt: str, settle: str, *more) -> bytes:
        wav = b.work / f"{fmt}{len(more)}.wav"
        s.run([b.host(fmt), b.folder / f"{plugin}.{fmt}", s.PLUGINS[plugin]["clap"] if fmt == "clap" else "-",
               "--settle", settle, "--render", HERE / "pedal.txt", wav, "3", *more], **b.env)
        return wav.read_bytes()
    for settle in SETTLES:
        with ThreadPoolExecutor(3) as three:
            want, *got = three.map(lambda a: play(a[0], settle, *a[1:]), [("clap",), ("vst3",), ("vst3", "--no-input")])
        if peak(b.work / "clap0.wav") > 0 and all(g == want for g in got):
            return []  # else the instrument may not have been there in time
    return [f"{name} differs" for name, g in zip(("the VST3", "the VST3 without an input bus"), got) if g != want] or ["silent"]


def standalone(b, plugin: str, case: str) -> list[str]:
    """the program on a JACK server that is only pretended (tools/fakejack.cpp): what it plays and what it asks of the server"""
    name = plugin.capitalize()
    shown = subprocess.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", "2400x1700x24"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)

    def play(run: str, settle: str, events: str, **more) -> tuple[str, bytes, str]:
        """how it ended, the samples, the server's log"""
        d = b.work / run
        d.mkdir(exist_ok=True)
        (d / "events.txt").write_text(events)
        env = {**os.environ, **b.env, "DISPLAY": display, "WAYLAND_DISPLAY": "", "LD_LIBRARY_PATH": str(s.BUILD / "fakejack"),
               "FAKEJACK_EVENTS": str(d / "events.txt"), "FAKEJACK_OUT": str(d / "o.wav"), "FAKEJACK_LOG": str(d / "log"),
               "FAKEJACK_SETTLE": settle, "FAKEJACK_SECONDS": "3", **more}
        try:
            p = subprocess.run([b.folder / plugin], env=env, capture_output=True, text=True, timeout=60)
            end = "" if p.returncode == 0 else f"exit {p.returncode}: {p.stderr[-300:]}"
        except subprocess.TimeoutExpired:
            end = "it does not end"
        return end, (d / "o.wav").read_bytes()[44:], (d / "log").read_text()

    def loudest(samples: bytes) -> float:
        return max((abs(v) for (v,) in struct.iter_unpack("<f", samples)), default=0.0)

    notes = "0.10 144 60 90\n{}1.0 144 64 90\n"
    try:
        display = ":" + shown.stdout.readline().strip()
        for settle in SETTLES:
            if case == "plays":  # a bank select, which many keyboards send, is no parameter's
                with ThreadPoolExecutor(2) as two:
                    (end, plain, log), (_, bank, _) = two.map(lambda a: play(a[0], settle, notes.format(a[1])), [("plain", ""), ("bank", "0.5 176 0 0\n")])
                wrong = [end] if end else []
                wrong += [] if plain == bank else [f"a bank select changes the sound (peak {loudest(plain):.3f}, then {loudest(bank):.3f})"]
                wrong += [f"{l!r} is not in the server's log" for l in
                          [f"connect {name}:audio_out_{i} to speakers:playback_{i}" for i in (1, 2)] + ["close"] if l not in log.splitlines()]
            else:
                end, plain, _ = play(case, settle, notes.format(""), FAKEJACK_THEN=case)
                bank = plain
                wrong = [end] if end else []
            half = len(plain) // 8 * 4
            if min(loudest(plain[:half]), loudest(bank)) > 0:  # else the instrument may not have been there in time, in either run
                return wrong + ([] if loudest(plain[half:]) > 0 else ["silent in the end"])
        return wrong or ["silent"]
    finally:
        shown.kill()
        shown.wait()


def factory_presets(b, plugin: str) -> list[str]:
    """the shipped presets, by the numbers a project keeps, and the last one chosen comes with a session"""
    want = [f"{i}\t{n}" for i, n in enumerate(s.run([s.BUILD / f"{plugin}-presets"], **b.env).splitlines())]
    host = [b.host("au"), "aumu", s.PLUGINS[plugin]["au"], "Ccrs"]
    s.run([*host, "--presets", b.work / "list", "--preset", len(want) - 1, "--save", b.work / "chosen.aupreset"], **b.env)
    got = (b.work / "list").read_text().splitlines()
    program = s.program(b.work / "chosen.aupreset")
    return ([f"the factory presets are {got}"] if got != want else []) + ([f"preset {program} was chosen"] if program != len(want) - 1 else [])


def windowed(fmt: str) -> bool:
    """the test host was built with a window (X11), and there is a display to be had"""
    host = s.BUILD / {"clap": "claphost", "vst3": "vst3host", "lv2": "lv2host"}[fmt]
    return shutil.which("Xvfb") is not None and host.exists() and b"XOpenDisplay" in host.read_bytes()


# their samples depend on when the instrument arrives: run after the others, two at a time, on a machine that has quieted down
ALONE = ("the CLAP's samples", "plays, linked", "clap an instrument that is not installed")


def jobs(folder: Path, formats: list[str], work: Path, locales: list[str]):
    """(name, function returning what is wrong)"""
    n = 0

    def bundle(**env):
        nonlocal n
        n += 1
        return s.Bundle(folder, work / str(n), **env)

    if "vst3" in formats:
        def beside(b=bundle()):
            s.run([b.host("vst3"), b.folder / "dussek.vst3", "-", "--beside", b.folder / "weidinger.vst3"], **b.env)
            return []
        yield "both VST3s in one process", beside
    for plugin, c in s.PLUGINS.items():
        lock = s.read_lock((HERE.parent / c["lock"]).read_text())
        for release in sorted(p for p in HERE.iterdir() if p.is_dir() and re.match(r"\d", p.name)):
            for fmt in formats:
                ext = s.EXT[fmt]
                for kind in ("default", "changed"):
                    fixture = release / plugin / f"{kind}.{ext}"
                    for locale in [""] + (locales if kind == "changed" else []):
                        b = bundle(**({"LC_ALL": locale} if locale else {}))

                        def session(b=b, fmt=fmt, plugin=plugin, fixture=fixture, lock=lock, first=c["first"]):
                            out = b.work / f"out.{s.EXT[fmt]}"
                            b.session(fmt, plugin, fixture, out)
                            return compare(fmt, s.read_session(fmt, fixture), s.read_session(fmt, out), lock, first)
                        yield f"{release.name} {plugin} {fmt} {kind}{' ' + locale if locale else ''}", session

                def ids(b=bundle(), fmt=fmt, plugin=plugin, release=release):
                    b.session(fmt, plugin, None, b.work / f"new.{s.EXT[fmt]}", b.work / "ids")
                    text = (release / plugin / f"changed.{s.EXT[fmt]}")
                    known = set(s.read_session(fmt, text)[1])
                    old = {p["symbol"] for p in lock} & known
                    now = (b.work / "ids").read_text()
                    return check_ids(fmt, (release / plugin / f"ids-{fmt}.txt").read_text(), now, old, len(old)) + (texts(now) if fmt == "vst3" else [])
                yield f"{release.name} {plugin} {fmt} IDs", ids

        if "clap" in formats:
            def careless(b=bundle(), plugin=plugin):
                s.run([b.host("clap"), b.folder / f"{plugin}.clap", s.PLUGINS[plugin]["clap"], "--hostile",
                       max(HERE.glob(f"*/{plugin}/changed.clap-state"))], **b.env)
                return []
            yield f"{plugin} clap a careless host", careless

            def reset(b=bundle(), plugin=plugin):
                s.run([b.host("clap"), b.folder / f"{plugin}.clap", s.PLUGINS[plugin]["clap"], "--reset"], **b.env)
                return []
            yield f"{plugin} clap a reset", reset
        if "lv2" in formats:
            def careless_lv2(b=bundle(), plugin=plugin):
                s.run([s.BUILD / "lv2host", s.uri(plugin), "--hostile"], **{**b.env, "LV2_PATH": b.folder})
                return []
            yield f"{plugin} lv2 a careless host", careless_lv2
        if "vst3" in formats:
            def careless_vst3(b=bundle(), plugin=plugin):
                s.run([b.host("vst3"), b.folder / f"{plugin}.vst3", "-", "--hostile"], **b.env)
                s.run([b.host("vst3"), b.folder / f"{plugin}.vst3", "-", "--leave"], **b.env)
                return []
            yield f"{plugin} vst3 a careless host", careless_vst3

            def restarts(b=bundle(), plugin=plugin):
                s.run([b.host("vst3"), b.folder / f"{plugin}.vst3", "-", "--obey"], **b.env)
                return []
            yield f"{plugin} vst3 its restarts end", restarts
        if "vst3" in formats and "clap" in formats:
            yield f"{plugin} vst3 the CLAP's samples", lambda b=bundle(), plugin=plugin: same_samples(b, plugin)
        # what the AudioUnit offers a host, asked of the same code without its wrapper
        yield f"{plugin} the shipped presets for a host", lambda b=bundle(), plugin=plugin: [] if s.run([s.BUILD / f"{plugin}-presets"], **b.env) else ["none"]
        if "au" in formats:
            yield f"{plugin} au factory presets", lambda b=bundle(), plugin=plugin: factory_presets(b, plugin)
        if (s.BUILD / "fakejack" / "libjack.so.0").exists() and shutil.which("Xvfb"):
            for case, says in (("plays", "plays, linked to the speakers"), ("shutdown", "ends with its server"), ("resize", "another block size while it plays")):
                yield f"{plugin} standalone {says}", lambda b=bundle(), plugin=plugin, case=case: standalone(b, plugin, case)
        if sys.platform == "darwin" and "clap" in formats:
            yield f"{plugin} clap its window", lambda b=bundle(), plugin=plugin: mac_window(b, plugin)
        if "au" in formats:
            yield f"{plugin} au its window", lambda b=bundle(), plugin=plugin: au_window(b, plugin)
        for fmt in (f for f in ("clap", "lv2", "vst3") if f in formats and windowed(f)):
            yield f"{plugin} {fmt} its window", lambda b=bundle(), plugin=plugin, fmt=fmt: window(b, plugin, fmt)
        if "clap" in formats and windowed("clap"):
            yield f"{plugin} its window at a saved zoom", lambda b=bundle(), plugin=plugin: zoomed(b, plugin, "vst3" in formats and windowed("vst3"))

        for fmt in formats:
            newest = max((p for p in HERE.iterdir() if re.match(r"\d", p.name)), key=lambda p: [int(x) for x in p.name.split(".")])
            fixture = newest / plugin / f"changed.{s.EXT[fmt]}"

            def missing(b=bundle(), fmt=fmt, plugin=plugin, fixture=fixture, lock=lock, first=c["first"]):
                given, out = b.work / f"given.{s.EXT[fmt]}", b.work / f"out.{s.EXT[fmt]}"
                s.edited(fmt, fixture, given, {"instrument": "no_such_piano", "morph": ""}, {})
                b.session(fmt, plugin, given, out)
                wrong = compare(fmt, s.read_session(fmt, given), s.read_session(fmt, out), lock, first)
                if fmt == "clap":
                    there, wav = b.work / f"there.{s.EXT[fmt]}", b.work / "out.wav"
                    s.edited(fmt, fixture, there, {"morph": ""}, {})

                    def loudest(session, settle):
                        s.run([b.host(fmt), b.folder / f"{plugin}.clap", s.PLUGINS[plugin]["clap"], "--load", session, "--settle", settle,
                               "--render", HERE / "phrase.txt", wav, "4"], **b.env)
                        return peak(wav)
                    # the same session with its instrument sounds, so there was time to load one
                    settle = next((t for t in SETTLES if loudest(there, t) > 0), None)
                    if settle is None:
                        wrong.append(f"the installed instrument is silent too, after {SETTLES[-1]} s")
                    elif loudest(given, settle) != 0:
                        wrong.append("an instrument that is not installed sounds")
                return wrong
            yield f"{plugin} {fmt} an instrument that is not installed", missing

            if fmt not in ("lv2", "au"):  # a turtle state names its ports: lilv drops an unknown one before the plugin sees it
                def newer(b=bundle(), fmt=fmt, plugin=plugin, fixture=fixture, lock=lock, first=c["first"]):
                    states, params = s.read_session(fmt, fixture)
                    given, out = b.work / f"given.{s.EXT[fmt]}", b.work / f"out.{s.EXT[fmt]}"
                    text = {k: s.number(v) for k, v in params.items()}
                    given.write_bytes(s.format_text("0", {**states, "_state_version": "99", "future": "1"}, {**text, "future_knob": "1"}))
                    b.session(fmt, plugin, given, out)
                    after = s.read_session(fmt, out)
                    after[0]["_state_version"] = states["_state_version"]  # today's plugin writes its own
                    return compare(fmt, (states, params), after, lock, first)
                yield f"{plugin} {fmt} a newer release's session", newer


def main() -> int:
    a = argparse.ArgumentParser()
    a.add_argument("folder", nargs="?", type=Path, default=s.BUILD / "bin")
    a.add_argument("--formats", default="clap,lv2,vst3" + (",au" if sys.platform == "darwin" else ""))
    o = a.parse_args()
    formats = []
    for f in o.formats.split(","):
        if any(s.BUILD.joinpath(h + e).exists() for h in [{"clap": "claphost", "vst3": "vst3host", "lv2": "lv2render", "au": "austate"}[f]] for e in ("", ".exe")):
            formats.append(f)
        else:
            print(f"skip {f}: its test host is not built")
    if "clap" in o.formats.split(",") and "clap" not in formats:
        print("the CLAP host is missing: `just test-plugin` fetches what it needs and builds it")
        return 1
    if "vst3" in formats and not (o.folder / "dussek.vst3").exists():
        print(f"the VST3s are missing in {o.folder}")
        return 1
    known = subprocess.run(["locale", "-a"], capture_output=True, text=True).stdout.lower().replace("-", "")
    locales = [COMMA] if COMMA.lower().replace("-", "") in known else []
    if not locales:
        print(f"skip the comma locale: {COMMA} is not installed")
    if "clap" in formats and sys.platform.startswith("linux") and not windowed("clap"):
        why = "the test hosts were built without X11 (libx11-dev)" if shutil.which("Xvfb") else "Xvfb is not installed"
        print(f"skip the plugins' windows: {why}")
        if os.environ.get("CI"):
            return 1  # there nobody reads a skip
    failed = total = 0
    with tempfile.TemporaryDirectory() as w, ThreadPoolExecutor() as pool, ThreadPoolExecutor(2) as few:
        todo = list(jobs(o.folder, formats, Path(w), locales))
        alone = [j for j in todo if any(a in j[0] for a in ALONE)]
        running = [(n, pool.submit(f)) for n, f in todo if (n, f) not in alone]
        wait(f for _, f in running)
        for name, future in running + [(n, few.submit(f)) for n, f in alone]:
            total += 1
            try:
                wrong = future.result()
            except Exception as e:  # a host that failed: its message is the finding
                wrong = [str(e)]
            failed += bool(wrong)
            print(f"{'FAIL' if wrong else 'ok  '} {name}" + "".join(f"\n       {x}" for x in wrong))
    print(f"{total} session checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
