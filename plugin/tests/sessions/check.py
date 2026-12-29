#!/usr/bin/env python3
"""A released version's sessions in today's plugins: each loads, and comes out again as it went in.

    python3 plugin/tests/sessions/check.py [<folder of the plugins, default plugin/build/bin>] [--formats clap,lv2,vst3]

By key: every state and every parameter of the session is unchanged; a parameter the release did not know is at
its default. The IDs hosts store (CLAP and VST3 IDs, LV2 symbols and port numbers) are unchanged.
Then what a session may meet: an instrument that is not installed, a newer release's keys, a locale with
decimal commas; and for the CLAP a careless host and one with a window. A format whose test host was not built is skipped, and says so. Exit 1 on any difference.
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
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import sessions as s  # noqa: E402

HERE = Path(__file__).resolve().parent
COMMA = "de_DE.UTF-8"
SETTLES = ("1", "4", "16")  # seconds an instrument gets to load: the next where the machine is too busy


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


def check_ids(fmt: str, before: str, after: str, old_symbols: set[str], count: int) -> list[str]:
    """the user parameters' lines, unchanged (the diagnostics after them move when the table grows)"""
    if fmt == "lv2":
        now = {l.split("\t")[1]: l for l in after.splitlines()}
        return [f"port {l!r} became {now.get(l.split(chr(9))[1])!r}" for l in before.splitlines()
                if l.split("\t")[1] in old_symbols and now.get(l.split("\t")[1]) != l]
    a, b = before.splitlines(), after.splitlines()
    out = []
    if fmt == "vst3":  # the component's class a project names, then our parameters without the wrapper's own
        out = [f"{l!r} is gone" for l in a if l.startswith("class") and "Audio Module Class" in l and l not in b]
        a, b = ([l for l in x if l[0].isdigit() and int(l.split("\t")[0]) >= s.VST3_FIRST] for x in (a, b))
    return out + [f"ID {x!r} became {y!r}" for x, y in zip(a[:count], b[:count] + [""] * count) if x != y]


def peak(wav: Path) -> float:
    data = wav.read_bytes()[44:]
    return max((abs(v) for (v,) in struct.iter_unpack("<f", data)), default=0.0)


# a slider in the window as it opens, and its parameter's ID and symbol
SLIDER = {"dussek": ("740,122", 8, "hammer_hardness"), "weidinger": ("650,36", 0, "volume")}


def said_in_a_window(b, plugin: str, fmt: str) -> dict[str, str]:
    """what the test host prints of the plugin's window, on a display of its own"""
    host = [b.host("clap"), b.folder / f"{plugin}.clap", s.PLUGINS[plugin]["clap"]] if fmt == "clap" else [s.BUILD / "lv2host", s.uri(plugin)]
    shown = subprocess.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", "1400x1000x24"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    try:
        env = {**b.env, "LV2_PATH": b.folder, "DISPLAY": ":" + shown.stdout.readline().strip(), "LC_ALL": "C", "WAYLAND_DISPLAY": ""}
        said = subprocess.run([*host, "--window", b.work / "w", "--click", SLIDER[plugin][0]],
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
        want = {"opened": "900x624, inside 900x624, timers 1", "a click, not active": edit, "a click before the host comes": "saved",
                "a click, playing": edit, "resized": "1100x800", "timers hidden, shown twice": "0, 1", "timers closed": "0", "timers, destroyed with its window open": "0", "again": "900x624"}
    else:
        want = {"opened": "900x624, the widget it names", "a click": rf" begin {symbol} set {symbol}=\S+ end {symbol}", "resized": "1100x800", "closed": "none",
                "on its own": "shown", "closed by the player": "the host is told", "shown again": "yes"}
    if plugin == "weidinger":  # CC 21 moves the growl there
        want["a MIDI knob"] = "seen in the window"
    wrong = [f"{k}: {got.get(k)!r}" for k, v in want.items() if not re.fullmatch(v, got.get(k, ""))]
    picture = (b.work / "w-1.ppm").read_bytes()
    if len(set(picture[20:])) < 20:
        wrong.append("the window is empty")
    return wrong


def windowed(fmt: str) -> bool:
    """the test host was built with a window (X11), and there is a display to be had"""
    host = s.BUILD / ("claphost" if fmt == "clap" else "lv2host")
    return shutil.which("Xvfb") is not None and host.exists() and b"XOpenDisplay" in host.read_bytes()


def jobs(folder: Path, formats: list[str], work: Path, locales: list[str]):
    """(name, function returning what is wrong)"""
    n = 0

    def bundle(**env):
        nonlocal n
        n += 1
        return s.Bundle(folder, work / str(n), **env)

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
                    return check_ids(fmt, (release / plugin / f"ids-{fmt}.txt").read_text(), (b.work / "ids").read_text(), old, len(old))
                yield f"{release.name} {plugin} {fmt} IDs", ids

        if "clap" in formats:
            def careless(b=bundle(), plugin=plugin):
                s.run([b.host("clap"), b.folder / f"{plugin}.clap", s.PLUGINS[plugin]["clap"], "--hostile",
                       max(HERE.glob(f"*/{plugin}/changed.clap-state"))], **b.env)
                return []
            yield f"{plugin} clap a careless host", careless
        if "lv2" in formats:
            def careless_lv2(b=bundle(), plugin=plugin):
                s.run([s.BUILD / "lv2host", s.uri(plugin), "--hostile"], **{**b.env, "LV2_PATH": b.folder})
                return []
            yield f"{plugin} lv2 a careless host", careless_lv2
        for fmt in (f for f in ("clap", "lv2") if f in formats and windowed(f)):
            yield f"{plugin} {fmt} its window", lambda b=bundle(), plugin=plugin, fmt=fmt: window(b, plugin, fmt)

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

            if fmt != "lv2":  # a turtle state names its ports: lilv drops an unknown one before the plugin sees it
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
    a.add_argument("--formats", default="clap,lv2,vst3")
    o = a.parse_args()
    formats = []
    for f in o.formats.split(","):
        if any(s.BUILD.joinpath(h + e).exists() for h in [{"clap": "claphost", "vst3": "vst3host", "lv2": "lv2render"}[f]] for e in ("", ".exe")):
            formats.append(f)
        else:
            print(f"skip {f}: its test host is not built")
    if "clap" in o.formats.split(",") and "clap" not in formats:
        print("the CLAP host is missing: `just test-plugin` fetches what it needs and builds it")
        return 1
    known = subprocess.run(["locale", "-a"], capture_output=True, text=True).stdout.lower().replace("-", "")
    locales = [COMMA] if COMMA.lower().replace("-", "") in known else []
    if not locales:
        print(f"skip the comma locale: {COMMA} is not installed")
    if "clap" in formats and not shutil.which("Xvfb"):
        print("skip the CLAP's window: Xvfb is not installed")
    failed = total = 0
    with tempfile.TemporaryDirectory() as w, ThreadPoolExecutor() as pool:
        for name, future in [(n, pool.submit(f)) for n, f in jobs(o.folder, formats, Path(w), locales)]:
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
