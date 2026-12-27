//! The detail (`Params::detail`): how early the quiet partials are left out and dropped. Full is
//! the default; the light end runs fewer without an audible change. Needs the exported instruments
//! (skipped without).

use dussek::{Engine, Event, Params, Tuning};

mod common;

const ROOT: &str = concat!(env!("CARGO_MANIFEST_DIR"), "/../instruments/");
const SR: f64 = 32000.0;
const BLOCK: usize = 512;

fn params(detail: f32) -> Params {
    Params { detail, room: 0.0, ..Params::default() }
}

fn engine(name: &str, detail: f32) -> Option<Engine> {
    let mut e = common::engine(&format!("{ROOT}{name}"), SR, Tuning::default())?;
    e.set_params(params(detail));
    Some(e)
}

/// The left channel over `seconds`, the detail set to `then` at the first block from its time on.
fn play(e: &mut Engine, events: &[(f64, Event)], seconds: f64, then: Option<(f64, f32)>) -> Vec<f32> {
    for &(t, ev) in events {
        e.queue((t * SR) as u64, ev);
    }
    let mut out = Vec::new();
    let (mut l, mut r) = ([0.0f32; BLOCK], [0.0f32; BLOCK]);
    let mut then = then;
    while out.len() < (seconds * SR) as usize {
        if let Some((_, d)) = then.filter(|&(t, _)| out.len() as f64 >= t * SR) {
            e.set_params(params(d));
            then = None;
        }
        e.process(&mut l, &mut r);
        out.extend_from_slice(&l);
    }
    out
}

fn db(x: impl Iterator<Item = f64>) -> f64 {
    10.0 * (x.map(|v| v * v).sum::<f64>() + 1e-30).log10()
}

/// `b`'s difference from `a` re `a` over a time span, dB
fn difference(a: &[f32], b: &[f32], from: f64, to: f64) -> f64 {
    let w = (from * SR) as usize..(to * SR) as usize;
    db(w.clone().map(|i| b[i] as f64 - a[i] as f64)) - db(w.map(|i| a[i] as f64))
}

#[test]
fn less_detail_runs_fewer_modes() {
    for name in ["grand_a", "harpsichord", "vibraphone"] {
        let modes = |detail| {
            let mut e = engine(name, detail)?;
            let speed = e.hammer_speed(60, 110.0);
            play(&mut e, &[(0.0, Event::NoteOn { key: 60, speed })], 2.0, None);
            Some(e.stats().modes)
        };
        let Some(full) = modes(1.0) else { continue };
        let light = modes(0.5).unwrap();
        // (the vibraphone's few bars' modes all still sound)
        assert!(light > 0 && if name == "vibraphone" { light <= full } else { light < full }, "{name}: {light} modes, {full} at full detail");
        // below the light end nothing more is dropped yet
        assert_eq!(modes(0.0).unwrap(), light, "{name}");
    }
}

#[test]
fn a_soft_strike_on_a_ringing_string_keeps_its_partials() {
    // what a pp strike adds to a ringing ff, at the light end as at full detail
    let added = |detail| {
        let render = |again: bool| {
            let mut e = engine("grand_a", detail)?;
            let (ff, pp) = (e.hammer_speed(48, 120.0), e.hammer_speed(48, 20.0));
            let mut ev = vec![(0.0, Event::PedalDown), (0.0, Event::NoteOn { key: 48, speed: ff })];
            if again {
                ev.push((0.3, Event::NoteOn { key: 48, speed: pp }));
            }
            Some(play(&mut e, &ev, 0.9, None))
        };
        let (with, without) = (render(true)?, render(false)?);
        Some(with.iter().zip(&without).map(|(a, b)| a - b).collect::<Vec<f32>>())
    };
    let Some(full) = added(1.0) else { return };
    let light = added(0.5).unwrap();
    let d = difference(&full, &light, 0.3, 0.8);
    assert!(d < -30.0, "the soft strike's own sound differs by {d:.1} dB");
}

#[test]
fn moving_it_while_notes_ring_is_quiet() {
    let render = |then| {
        let mut e = engine("grand_a", 1.0)?;
        let ev: Vec<(f64, Event)> = [36, 48, 55, 64, 72].map(|key| (0.0, Event::NoteOn { key, speed: e.hammer_speed(key, 100.0) })).into();
        Some(play(&mut e, &ev, 1.5, then))
    };
    let Some(still) = render(None) else { return };
    let moved = render(Some((0.75, 0.5))).unwrap();
    let peak = |x: &mut dyn Iterator<Item = f32>| x.fold(0.0f32, |m, v| m.max(v.abs()));
    let step = peak(&mut still.iter().zip(&moved).map(|(a, b)| a - b));
    let whole = peak(&mut still[(0.75 * SR) as usize..].iter().copied());
    assert!(step.is_finite() && step > 0.0, "it moved: {step:e}");
    assert!(20.0 * (step / whole).log10() < -50.0, "{:.1} dB re the peak", 20.0 * (step / whole).log10());
}
