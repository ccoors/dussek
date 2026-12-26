"""A brass export: the accepted tables in 32 bits, an ordinary instrument directory (proto/export_brass.py)."""
import json
import os
import subprocess
import sys

import numpy as np
import pytest

import project as P

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(P.REPO, "proto", "export_brass.py")
BRASS = os.path.join(P.REPO, "proto", "brass")


@pytest.fixture(scope="module")
def horn(tmp_path_factory):
    if not os.path.exists(os.path.join(P.project_dir("horn"), "cache", "horn", "tables_open.pkl")):
        pytest.skip("the horn's tables are not here")
    out = str(tmp_path_factory.mktemp("export") / "horn")
    subprocess.run([sys.executable, SCRIPT, "--project", "horn", "--out", out], check=True, capture_output=True, text=True)
    return out


def read(out, ref):
    with open(os.path.join(out, "data.bin"), "rb") as f:
        f.seek(ref["o"])
        return np.fromfile(f, "<f8" if ref["t"] == "f64" else "<f4", ref["n"])


def test_an_export_holds_the_accepted_tables(horn, tmp_path):
    """Every filter and mode as rt_tables has them, within f32's rounding for the filters."""
    dump = tmp_path / "tables.npz"
    code = ("import numpy as np, rt_tables; t = rt_tables.load('open')['notes']; "
            "np.savez(%r, **{f'{k}_{d}_h': n['h'][d] for k, n in t.items() for d in n['h']}, "
            "**{f'{k}_{d}_sp': n['modes'][d][0] for k, n in t.items() for d in n['modes']}, "
            "**{f'{k}_{d}_rc': n['modes'][d][1] for k, n in t.items() for d in n['modes']}, "
            "**{f'{k}_r': n['r'] for k, n in t.items()})" % str(dump))
    subprocess.run([sys.executable, "-c", code], cwd=BRASS, env={**os.environ, "BRASS_PROJECT": "horn"}, check=True, capture_output=True)
    want = np.load(dump)
    doc = json.load(open(os.path.join(horn, "instrument.json")))
    notes = doc["brass"]["mutes"]["open"]["notes"]
    assert len(notes) == len(doc["brass"]["table"]) == 40
    for key, n in notes.items():
        assert np.allclose(read(horn, n["r"]), want[f"{key}_r"], rtol=1e-6, atol=1e-5 * np.abs(want[f"{key}_r"]).max())
        for d in ("pp", "mf", "ff"):
            h = want[f"{key}_{d}_h"]
            assert np.abs(read(horn, n["h"][d]) - h).max() <= 1e-6 * np.abs(h).max()
            m = n["modes"][d]
            assert np.array_equal(read(horn, m["sp"]["re"]) + 1j * read(horn, m["sp"]["im"]), want[f"{key}_{d}_sp"])
            assert np.array_equal(read(horn, m["rc"]["re"]) + 1j * read(horn, m["rc"]["im"]), want[f"{key}_{d}_rc"])


def test_an_export_names_no_recording(horn):
    """Its license is written, no audio goes with it."""
    names = os.listdir(horn)
    assert "LICENSE.md" in names
    assert not [n for n in names if n.lower().endswith((".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg"))]


def test_an_export_has_no_notes(horn):
    """The brass block is the sound: no silent keys (the engine reads an instrument with a brass block and no notes)."""
    doc = json.load(open(os.path.join(horn, "instrument.json")))
    assert doc["format"] == 5 and doc["body"] == "bell"
    assert "notes" not in doc
    assert doc["menu"]["group"] == "Brass" and doc["menu"]["experimental"] is True


def test_the_playable_keys_end_at_the_table_s_top():
    """From `below` under the table (6 unless the project says) to `above` over it (none unless it says): over
    the highest note the lips are at their limit, and the trumpet's two keys there barely sounded."""
    from importlib import util
    spec = util.spec_from_file_location("export_brass", SCRIPT)
    m = util.module_from_spec(spec)
    os.environ.setdefault("BRASS_PROJECT", "horn")
    spec.loader.exec_module(m)
    assert m.playable([38, 77], {}) == [32, 77]
    assert m.playable([28, 65], {"below": 0, "above": 2}) == [28, 67]


def test_an_export_carries_the_bell_as_held(horn):
    """The project's `[pose]` goes into the brass block as the engine reads it: degrees and meters."""
    doc = json.load(open(os.path.join(horn, "instrument.json")))
    want = P.config("horn")["pose"]
    assert doc["brass"]["pose"] == {"azimuth": want["azimuth"], "elevation": want["elevation"], "ears": want["ears"]}


def test_a_pose_is_checked():
    """A bell's direction in degrees and the ears' place in meters; an unknown key or a missing one is an error."""
    from importlib import util
    spec = util.spec_from_file_location("export_brass", SCRIPT)
    m = util.module_from_spec(spec)
    os.environ.setdefault("BRASS_PROJECT", "horn")
    spec.loader.exec_module(m)
    assert m.pose({}) is None
    assert m.pose({"azimuth": 60, "elevation": 75, "ears": [-0.2, 0, -0.4]}) == {"azimuth": 60.0, "elevation": 75.0, "ears": [-0.2, 0.0, -0.4]}
    held = {"azimuth": -30, "elevation": 60, "ears": [0.1, -0.3, 0.4]}
    assert m.pose({**held, "shape": "saxophone"})["shape"] == "saxophone" and "shape" not in m.pose(held)
    for bad in ({"azimuth": 60, "elevation": 75}, {"azimuth": 60, "elevation": 75, "ears": [0, 0]},
                {"azimuth": 60, "elevation": 95, "ears": [0, 0, 0]}, {"azimuth": 0, "elevation": 0, "ears": [0, 0, 0], "x": 1},
                {**held, "shape": "kazoo"}):
        with pytest.raises(ValueError):
            m.pose(bad)


REED_FIELDS = ("exciter", "reed_hz", "reed_q", "reed_k", "tongue_hold", "tongue_let", "seed_s", "glide_s", "release_s",
               "pair_max", "pair_tol", "noise_band", "noise_lp")
REED_NOTE_FIELDS = ("width", "breath", "seed", "zh")


@pytest.fixture(scope="module")
def reed_export(tmp_path_factory):
    name = "clarinet"
    if not os.path.exists(os.path.join(P.project_dir(name), "cache", P.main_part(name), "tables_open.pkl")):
        pytest.skip("the reed's tables are not here")
    out = str(tmp_path_factory.mktemp("export") / name)
    subprocess.run([sys.executable, SCRIPT, "--project", name, "--out", out], check=True, capture_output=True, text=True)
    return name, out


def test_a_reed_export_carries_its_reed(reed_export):
    """The reed's fields as the project sets them; its lips one mode closing with the pressure (sign -1); every note
    its opening's width, its breath and its push per dynamics, and its flow-to-air filter in place of h and r; one
    bell, open."""
    name, out = reed_export
    doc = json.load(open(os.path.join(out, "instrument.json")))
    b, S = doc["brass"], P.config(name)["brass"]
    assert b["exciter"] == "reed"
    for k in REED_FIELDS[1:]:
        assert b[k] == S[k], k
    assert b["lips"] == {"ratio": [1.0], "q": [S["reed_q"]], "sign": [-1.0], "comp": [1.0]}
    assert b["order"] == ["open"] and list(b["mutes"]) == ["open"] and b["makeup_db"] == {"open": 0.0}
    assert b["mu"] == pytest.approx(S["reed_k"] / (2 * np.pi * S["reed_hz"]) ** 2, rel=1e-12)
    assert b["mu_p"] == 0.0 and b["nl"] == 0.0 and b["slide"] is False and b["width"] == S["width_high"]
    assert b["y0"] == S["y0"] and b["soft"] == S["soft"]
    assert b["speak"] == {} and b["cells"] == {}
    assert b["table"] == list(range(S["low"], S["high"] + 1)) == [int(k) for k in b["mutes"]["open"]["notes"]]
    assert b["range"] == [S["low"], S["high"]]
    assert all(str(m) in b["level"]["open"] for m in b["table"])  # every key its level
    for key, n in b["mutes"]["open"]["notes"].items():
        assert n["width"] in (S["width_low"], S["width_high"]), key
        assert n["zh"]["n"] == 4096 and n["zh"]["t"] == "f32" and "h" not in n and "r" not in n, key  # its flow's own Z H
        for f in ("breath", "seed"):
            assert sorted(n[f]) == ["ff", "mf", "pp"] and all(v > 0 for v in n[f].values()), (key, f)
    assert b["mutes"]["open"]["notes"][str(S["low"])]["width"] == S["width_low"]
    assert b["mutes"]["open"]["notes"][str(S["high"])]["width"] == S["width_high"]
    assert len(b["noise"]) == 5  # the breath's shape at live.NOISE_HZ, the fit's
    assert os.path.getsize(os.path.join(out, "data.bin")) < 4e6  # a brass export's size, not the trumpet's mutes
    names = os.listdir(out)
    assert "LICENSE.md" in names
    assert not [n for n in names if n.lower().endswith((".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg"))]


def test_a_lip_export_has_no_reed_fields(horn):
    """A brass export as before: no reed field, no note's width, breath or push (the engine reads lips by default); the
    committed five too."""
    docs = [json.load(open(os.path.join(horn, "instrument.json")))]
    docs += [json.load(open(os.path.join(P.REPO, "instruments", n, "instrument.json")))
             for n in ("trumpet", "tenor_trombone", "horn", "bass_trombone", "tuba")]
    for doc in docs:
        b = doc["brass"]
        assert not set(REED_FIELDS) & set(b), doc["profile"]
        for mute in b["mutes"].values():
            for n in mute["notes"].values():
                assert not set(REED_NOTE_FIELDS) & set(n), doc["profile"]


def test_a_keys_pp_level_can_be_set_over_its_mfs():
    import importlib.util
    spec = importlib.util.spec_from_file_location("export_brass_pp", SCRIPT)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    fit = {"open": {"64": [4.5, 2.5, 2.5, 2.5], "65": [20.5, -1.5, -0.4, -0.4], "65_pp": 0.0}}
    assert m.pp_levels(fit, {}) == fit
    got = m.pp_levels(fit, {"65": 1.0})
    assert got == {"open": {**fit["open"], "65": [-0.5, -1.5, -0.4, -0.4]}}
    assert fit["open"]["65"][0] == 20.5  # the fit itself stays
    with pytest.raises(ValueError, match="80"):
        m.pp_levels(fit, {"80": 0.0})


def test_the_altos_f4_grows_from_pp_up():
    # at its reed's threshold the fit lifts F4's pp 20 dB, which the air just over it, speaking fully, kept
    level = json.load(open(os.path.join(P.REPO, "instruments", "alto_sax", "instrument.json")))["brass"]["level"]["open"]
    assert max(v[0] - v[1] for k, v in level.items() if k.isdigit()) < 6.0
