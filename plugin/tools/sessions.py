#!/usr/bin/env python3
"""The sessions a release saves, as test data (plugin/tests/sessions/<version>/, check.py reads them).

    python3 plugin/tools/sessions.py make <the release's folder> <its version, e.g. 0.6.0> [--formats clap,lv2]
    ... --formats au: on a Mac, with the release's AudioUnits installed (<folder> is not read)

Every format and both plugins: `default` (a new instance, saved) and `changed` (every parameter away from its
default, every state set (Weidinger has no partner to morph with), given to the release's plugin and saved by it again), and the parameters as a host
sees them. The parameters' names and ranges come from the locks at the tag v<version>. Python's
standard library only; the hosts are plugin/build's.
"""
import os
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SESSIONS = ROOT / "plugin/tests/sessions"
BUILD = ROOT / "plugin/build"
# other: an instrument that is not the first, morph: a partner that may join it (the plugin drops another)
PLUGINS = {
    "dussek": dict(clap="de.ccoors.dussek", au="Dsek", lock="params.lock", first="grand_a", other="grand_c", morph="grand_b"),
    "weidinger": dict(clap="de.ccoors.weidinger", au="Wdgr", lock="params-weidinger.lock", first="trumpet", other="horn", morph=""),
}
EXT = {"clap": "clap-state", "vst3": "vst3-state", "lv2": "ttl", "au": "aupreset"}
DPF_URN = "urn:distrho:"
VST3_FIRST = 2084  # the first parameter's VST3 ID: DPF's own four and 2080 MIDI controllers come before it


def uri(plugin: str) -> str:
    text = (ROOT / f"plugin/src/plugins/{plugin}/DistrhoPluginInfo.h").read_text()
    return re.search(r'DISTRHO_PLUGIN_URI\s+"([^"]+)"', text).group(1)


def read_lock(text: str) -> list[dict]:
    """[{index, symbol, min, max, default, flags}] of a params lock."""
    out = []
    for line in text.splitlines():
        if line and not line.startswith("#"):
            i, symbol, lo, hi, default, _unit, *flags = line.split()
            out.append(dict(index=int(i), symbol=symbol, min=float(lo), max=float(hi), default=float(default),
                            flags=flags[0] if flags else ""))
    return out


def changed_value(p: dict) -> float:
    v = (p["min"] + p["max"]) / 2
    if "i" in p["flags"]:
        v = float(int(v))
    if v == p["default"] or "b" in p["flags"]:
        v = p["max"] if p["max"] != p["default"] else p["min"]
    return v


def changed_states(plugin: str) -> dict[str, str]:
    c = PLUGINS[plugin]
    return {"instrument": c["other"], "morph": c["morph"], "velocity_curve": "1:1,64:90,127:127",
            "felt": "s:21=6,48=0;p:;c:;d:", "scale_file": "/scales/example.scl",
            "ui": "tab=2;zoom=125;diag=1;view=1;lo=55;hi=8000;floor=-60"}


def number(v: float) -> str:
    return str(int(v)) if v == int(v) else repr(v)


def format_text(program: str, states: dict[str, str], params: dict[str, str]) -> bytes:
    """a CLAP or VST3 session as DPF writes it (tools/hostcommon.hpp reads the same)"""
    t = ["__dpf_program__", program, "__dpf_state_begin__"]
    for k, v in sorted(states.items()):
        t += [k, v]
    t += ["__dpf_state_end__", "__dpf_parameters_begin__"]
    for k, v in params.items():
        t += [k, v]
    t.append("__dpf_parameters_end__")
    return b"".join(s.encode() + b"\0" for s in t) + b"\xfe\0"


def parse_text(data: bytes) -> tuple[dict[str, str], dict[str, float]]:
    if not data.endswith(b"\0\xfe\0"):
        raise ValueError("cut off")
    t = [s.decode() for s in data[:-3].split(b"\0")]

    def block(name: str) -> dict[str, str]:
        a, b = t.index(f"__dpf_{name}_begin__") + 1, t.index(f"__dpf_{name}_end__")
        return dict(zip(t[a:b:2], t[a + 1:b:2], strict=True))
    return block("state"), {k: float(v) for k, v in block("parameters").items()}


def parse_turtle(text: str) -> tuple[dict[str, str], dict[str, float]]:
    """a state lilv wrote (its own regular form, no general turtle)"""
    # lilv writes "0.5"^^xsd:float or 0.5 or 5
    params = {m[1]: float(m[2]) for m in re.finditer(
        r'lv2:symbol "([^"]+)"\s*;\s*pset:value "?([-+0-9.eE]+)"?', text)}
    states = {}
    for m in re.finditer(r'<([^>]+)>\s+(?:"""(.*?)"""|"((?:[^"\\]|\\.)*)"|<([^>]*)>)(\^\^\S+)?\s*[;\]]', text, re.S):
        key = m[1].removeprefix(DPF_URN).rsplit("#", 1)[-1]
        if m[1].startswith(DPF_URN) or "#" in m[1]:
            states[key] = m[2] or m[3] or m[4] or ""
    return states, params


def run(cmd: list, **env) -> str:
    r = subprocess.run([str(c) for c in cmd], env={**os.environ, **env}, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"{Path(str(cmd[0])).name} {cmd[1:]}: exit {r.returncode}\n{r.stderr[-2000:]}")
    return r.stdout


class Bundle:
    """The plugins of one folder, driven in every format; each run in a home of its own."""

    def __init__(self, folder: Path, work: Path, **env: str):
        self.folder, self.work = folder.resolve(), work
        home = work / "home"
        home.mkdir(parents=True, exist_ok=True)
        self.env = {"HOME": str(home), "XDG_DATA_HOME": str(home / "data"), "XDG_CONFIG_HOME": str(home / "config"),
                    "DUSSEK_INSTRUMENTS": str(ROOT / "instruments"), **env}

    def host(self, fmt: str) -> Path:
        return BUILD / {"clap": "claphost", "vst3": "vst3host", "lv2": "lv2render", "au": "austate"}[fmt]

    def session(self, fmt: str, plugin: str, load: Path | None, save: Path, ids: Path | None = None) -> None:
        """a new instance, `load` given to it, saved to `save`"""
        if fmt == "lv2":
            with tempfile.TemporaryDirectory(dir=self.work) as d:
                empty = Path(d) / "none.txt"
                empty.write_text("")
                env = {"LV2_PATH": str(self.folder), "LV2RENDER_SAVE": f"{d}/s", **self.env}
                if load:
                    env["LV2RENDER_LOAD"] = str(load)
                if ids:
                    env["LV2RENDER_PORTS"] = str(ids)
                run([self.host(fmt), uri(plugin), empty, "/dev/null", "0"], **env)
                shutil.copy(f"{d}/s/state.ttl", save)
            return
        if fmt == "au":  # the installed AudioUnit: `folder` says nothing here
            run([self.host(fmt), "aumu", PLUGINS[plugin]["au"], "Ccrs", "--save", save]
                + (["--load", load] if load else []) + (["--ids", ids] if ids else []), **self.env)
            return
        cmd = [self.host(fmt), self.folder / f"{plugin}.{fmt}", PLUGINS[plugin]["clap"] if fmt == "clap" else "-", "--save", save]
        if load:
            cmd += ["--load", load]
        if ids:
            cmd += ["--ids", ids]
        run(cmd, **self.env)


def read_session(fmt: str, path: Path) -> tuple[dict[str, str], dict[str, float]]:
    if fmt == "au":  # DPF's: arrays of dictionaries with one entry each; ours: the CLAP's text
        data = plistlib.loads(path.read_bytes())["data"]
        if isinstance(data, bytes):
            return parse_text(data)
        return tuple({k: v for d in data[name] for k, v in d.items()} for name in ("states", "params"))
    return parse_turtle(path.read_text()) if fmt == "lv2" else parse_text(path.read_bytes())


def program(aupreset: Path) -> int:
    """the shipped preset one of our AudioUnit's sessions names"""
    return int(plistlib.loads(aupreset.read_bytes())["data"].split(b"\0")[1])


def edited(fmt: str, default: Path, out: Path, states: dict[str, str], params: dict[str, float]) -> None:
    """the session `default` with these states and parameters in it"""
    if fmt == "au":
        whole = plistlib.loads(default.read_bytes())
        for name, new in (("states", states), ("params", params)):
            whole["data"][name] = [{k: new.get(k, v)} for d in whole["data"][name] for k, v in d.items()]
        # as a host keeps them: 32-bit floats (DPF 0.6.0's restore stops at a value that is not one)
        whole["data"]["params"] = [{k: struct.unpack("f", struct.pack("f", v))[0]} for d in whole["data"]["params"] for k, v in d.items()]
        out.write_bytes(plistlib.dumps(whole, fmt=plistlib.FMT_BINARY))
    elif fmt == "lv2":
        text = default.read_text()
        for k, v in params.items():
            text, n = re.subn(rf'(lv2:symbol "{re.escape(k)}"\s*;\s*pset:value )[^\s;\]]+', rf"\g<1>{float(v)!r}", text)
            assert n == 1, k
        for k, v in states.items():
            new = f"<file://{v}>" if k == "scale_file" else f'"{v}"' # a path (atom:Path), as lilv writes one
            text, n = re.subn(rf'(<[^>]*[:#]{re.escape(k)}>\s+)(?:"[^"]*"|<[^>]*>)', lambda m: m[1] + new, text)
            assert n == 1, k
        out.write_text(text)
    else:
        s, p = parse_text(default.read_bytes())
        s.update(states)
        text = {k: number(v) for k, v in p.items()}
        text.update({k: number(v) for k, v in params.items()})
        out.write_bytes(format_text("0", s, text))


def make(folder: Path, version: str, formats: list[str]) -> None:
    def one(job: tuple[str, str]) -> None:
        plugin, fmt = job
        out = SESSIONS / version / plugin
        out.mkdir(parents=True, exist_ok=True)
        lock = read_lock(subprocess.run(["git", "show", f"v{version}:plugin/tests/{PLUGINS[plugin]['lock']}"], cwd=ROOT,
                                        check=True, capture_output=True, text=True).stdout)
        with tempfile.TemporaryDirectory() as w:
            b = Bundle(folder, Path(w))
            default, given = out / f"default.{EXT[fmt]}", Path(w) / "given"
            b.session(fmt, plugin, None, default, out / f"ids-{fmt}.txt")
            edited(fmt, default, given, changed_states(plugin), {p["symbol"]: changed_value(p) for p in lock})
            b.session(fmt, plugin, given, out / f"changed.{EXT[fmt]}")
    with ThreadPoolExecutor() as pool:
        list(pool.map(one, [(p, f) for p in PLUGINS for f in formats]))


if __name__ == "__main__":
    if len(sys.argv) not in (4, 6) or sys.argv[1] != "make":
        raise SystemExit(__doc__)
    make(Path(sys.argv[2]), sys.argv[3], sys.argv[5].split(",") if len(sys.argv) == 6 else ["clap", "lv2", "vst3"])
