//! A hammer piano's voicing along the keys as live controls (`Params::treble_knock_db`, `knock_tone`,
//! `bass_level_db`, `treble_level_db`): the hammer's impact on the board tilted towards the top and
//! its lowpass moved, each key's level tilted towards the bass and towards the top. At their
//! defaults and beyond each line's end the render is the shipped one, sample for sample; other
//! instruments ignore them. Skipped without the exports.

use dussek::engine::{key_tilt, BASS_LEVEL_END, TREBLE_KNOCK_START, TREBLE_LEVEL_START};
use dussek::{Engine, Event, Instrument, Params, Tuning};

mod common;

const SR: f64 = 48000.0;

fn load(name: &str) -> Option<Instrument> {
    common::load(&format!("{}/../instruments/{name}", env!("CARGO_MANIFEST_DIR")))
}

/// 0.25 s of `key` at velocity 90, the room off (left channel)
fn render(inst: &Instrument, key: u8, p: Params) -> Vec<f32> {
    let mut e = Engine::with_tuning(inst.clone(), SR, Tuning::default()).unwrap();
    e.set_params(Params { room: 0.0, ..p });
    let speed = e.hammer_speed(key, 90.0);
    e.queue(0, Event::NoteOn { key, speed });
    let n = (0.25 * SR) as usize;
    let (mut l, mut r) = (vec![0.0f32; n], vec![0.0f32; n]);
    for (cl, cr) in l.chunks_mut(256).zip(r.chunks_mut(256)) {
        e.process(cl, cr);
    }
    l
}

fn energy_db(x: &[f64]) -> f64 {
    10.0 * x.iter().map(|v| v * v).sum::<f64>().max(1e-300).log10()
}

fn level_db(x: &[f32]) -> f64 {
    energy_db(&x.iter().map(|&v| v as f64).collect::<Vec<_>>())
}

/// the impact alone: the render with the Action knock at 1 minus at 0, the other controls as `p`
fn impact(inst: &Instrument, key: u8, p: Params) -> Vec<f64> {
    let on = render(inst, key, Params { knock: 1.0, ..p });
    let off = render(inst, key, Params { knock: 0.0, ..p });
    on.iter().zip(&off).map(|(a, b)| (a - b) as f64).collect()
}

/// energy (dB) of `x` in [lo, hi) Hz
fn band_db(x: &[f64], lo: f64, hi: f64) -> f64 {
    let n = x.len().next_power_of_two();
    let mut planner = realfft::RealFftPlanner::<f64>::new();
    let fft = planner.plan_fft_forward(n);
    let mut buf = x.to_vec();
    buf.resize(n, 0.0);
    let mut spec = fft.make_output_vec();
    fft.process(&mut buf, &mut spec).unwrap();
    let e: f64 = spec.iter().enumerate().filter(|(k, _)| (lo..hi).contains(&(*k as f64 * SR / n as f64))).map(|(_, c)| c.norm_sqr()).sum();
    10.0 * e.max(1e-300).log10()
}

#[test]
fn the_tilts_are_lines_over_the_keys() {
    assert_eq!(key_tilt(21, 21, BASS_LEVEL_END), 1.0);
    assert_eq!(key_tilt(BASS_LEVEL_END, 21, BASS_LEVEL_END), 0.0);
    assert_eq!(key_tilt(108, 21, BASS_LEVEL_END), 0.0);
    assert_eq!(key_tilt(108, 108, TREBLE_LEVEL_START), 1.0);
    assert_eq!(key_tilt(TREBLE_LEVEL_START, 108, TREBLE_LEVEL_START), 0.0);
    assert_eq!(key_tilt(21, 108, TREBLE_KNOCK_START), 0.0);
    assert!((key_tilt(78, 108, TREBLE_KNOCK_START) - 0.5).abs() < 1e-12);
}

#[test]
fn bass_level_moves_the_low_keys_and_leaves_the_rest() {
    let Some(inst) = load("grand_a") else { return };
    let p = Params { bass_level_db: -6.0, ..Params::default() };
    for key in [21u8, 36, 48] {
        let want = -6.0 * key_tilt(key, 21, BASS_LEVEL_END);
        let d = level_db(&render(&inst, key, p)) - level_db(&render(&inst, key, Params::default()));
        assert!((d - want).abs() < 0.3, "key {key}: {d:.2} dB for {want:.2}");
    }
    // the hammer's impact moves with its note
    let d = energy_db(&impact(&inst, 21, p)) - energy_db(&impact(&inst, 21, Params::default()));
    assert!((d + 6.0).abs() < 0.3, "A0's impact moved {d:.2} dB");
    for key in [BASS_LEVEL_END, 72, 108] {
        assert!(render(&inst, key, p) == render(&inst, key, Params::default()), "key {key} changed");
    }
}

#[test]
fn treble_level_moves_the_high_keys_and_leaves_the_rest() {
    let Some(inst) = load("grand_a") else { return };
    let p = Params { treble_level_db: 6.0, ..Params::default() };
    for key in [96u8, 108] {
        let want = 6.0 * key_tilt(key, 108, TREBLE_LEVEL_START);
        let d = level_db(&render(&inst, key, p)) - level_db(&render(&inst, key, Params::default()));
        assert!((d - want).abs() < 0.3, "key {key}: {d:.2} dB for {want:.2}");
    }
    for key in [21u8, 60, TREBLE_LEVEL_START] {
        assert!(render(&inst, key, p) == render(&inst, key, Params::default()), "key {key} changed");
    }
}

#[test]
fn treble_knock_moves_the_impact_alone_towards_the_top() {
    let Some(inst) = load("grand_a").filter(|i| i.impact.is_some()) else { return };
    for db in [12.0f32, -12.0] {
        let p = Params { treble_knock_db: db, ..Params::default() };
        for key in [72u8, 96, 108] {
            let want = db as f64 * key_tilt(key, 108, TREBLE_KNOCK_START);
            let d = energy_db(&impact(&inst, key, p)) - energy_db(&impact(&inst, key, Params::default()));
            assert!((d - want).abs() < 0.2, "key {key} at {db} dB: the impact moved {d:.2} dB for {want:.2}");
        }
        // the strings as they were: without the knock nothing changes, nor at the line's end and below it
        let silent = Params { knock: 0.0, ..p };
        assert!(render(&inst, 108, silent) == render(&inst, 108, Params { knock: 0.0, ..Params::default() }));
        for key in [21u8, TREBLE_KNOCK_START] {
            assert!(render(&inst, key, p) == render(&inst, key, Params::default()), "key {key} changed");
        }
    }
}

#[test]
fn knock_tone_moves_the_impact_s_lowpass() {
    let Some(inst) = load("grand_a").filter(|i| i.impact.is_some_and(|m| m.cutoff_hz.is_some())) else { return };
    let tilt = |x: &[f64]| band_db(x, 2000.0, 8000.0) - band_db(x, 20.0, 500.0);
    let key = 96;
    let plain = tilt(&impact(&inst, key, Params::default()));
    let dull = tilt(&impact(&inst, key, Params { knock_tone: 0.5, ..Params::default() }));
    let bright = tilt(&impact(&inst, key, Params { knock_tone: 2.0, ..Params::default() }));
    assert!(dull < plain - 3.0 && bright > plain + 1.0, "2–8 kHz re below 500 Hz: {dull:.1}, {plain:.1}, {bright:.1} dB");
    // the strings as they were
    let silent = |tone: f32| render(&inst, key, Params { knock: 0.0, knock_tone: tone, ..Params::default() });
    assert!(silent(0.5) == silent(1.0) && silent(2.0) == silent(1.0));
}

#[test]
fn other_instruments_ignore_them() {
    let all = Params { treble_knock_db: 12.0, knock_tone: 2.0, bass_level_db: 6.0, treble_level_db: -6.0, ..Params::default() };
    for name in ["harpsichord", "clavichord", "marimba", "harp"] {
        let Some(inst) = load(name) else { continue };
        assert!(!inst.is_hammer_piano(), "{name}");
        let (lo, hi) = (inst.notes.first().unwrap().note, inst.notes.last().unwrap().note);
        for key in [lo, hi] {
            assert!(render(&inst, key, all) == render(&inst, key, Params::default()), "{name}: key {key} changed");
        }
    }
}

#[test]
fn the_extremes_stay_finite_on_every_hammer_piano() {
    let names = ["grand_a", "grand_b", "grand_c", "grand_d", "grand_e", "grand_f", "grand_g", "grand_h", "grand_i", "upright_a", "upright_b", "upright_c", "upright_d"];
    let rows: Vec<(usize, f32)> = (0..names.len()).flat_map(|i| [(i, 1.0f32), (i, -1.0)]).collect();
    let worst = common::par(rows.len(), |r| {
        let (i, sign) = rows[r];
        let Some(inst) = load(names[i]) else { return 0.0f32 };
        assert!(inst.is_hammer_piano(), "{}", names[i]);
        let p = Params {
            treble_knock_db: 24.0 * sign,
            knock_tone: if sign > 0.0 { 4.0 } else { 0.25 },
            bass_level_db: 12.0 * sign,
            treble_level_db: 12.0 * sign,
            knock: 4.0,
            ..Params::default()
        };
        let mut peak = 0.0f32;
        for key in [21u8, 60, 96, 108] {
            let x = render(&inst, key, p);
            assert!(x.iter().all(|v| v.is_finite()), "{}: key {key}", names[i]);
            peak = x.iter().fold(peak, |m, v| m.max(v.abs()));
        }
        peak
    });
    let peak = worst.iter().fold(0.0f32, |m, &v| m.max(v));
    println!("the loudest peak at the extremes: {:.1} dBFS", 20.0 * (peak.max(1e-9) as f64).log10());
}
