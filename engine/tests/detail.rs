//! The detail (`Params::detail`): how early the quiet partials are left out and dropped. Full is
//! the default; the light end (0.5) runs fewer with hardly a change, below it the sound gets simpler. Needs the exported instruments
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
        assert!(modes(0.0).unwrap() <= light, "{name}: the simple end");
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
    // (what the loud notes mask goes at once, once; that it does not click: the test below)
    assert!(20.0 * (step / whole).log10() < -40.0, "{:.1} dB re the peak", 20.0 * (step / whole).log10());
}

/// Loud notes all over the keyboard with the pedal down, one every 50 ms
fn pedaled(e: &Engine) -> Vec<(f64, Event)> {
    let mut ev = vec![(0.0, Event::PedalDown)];
    ev.extend((0..20).map(|i| {
        let key = (30 + (i * 17) % 60) as u8;
        (i as f64 * 0.05, Event::NoteOn { key, speed: e.hammer_speed(key, 110.0) })
    }));
    ev
}

#[test]
fn a_simpler_sound_runs_less_and_comes_back() {
    let run = |detail: f32, then| {
        let mut e = engine("grand_a", detail)?;
        let ev = pedaled(&e);
        play(&mut e, &ev, 1.5, then);
        let s = e.stats();
        Some((s.modes, s.sympathetic))
    };
    let Some(full) = run(1.0, None) else { return };
    let [light, simple, bottom] = [0.5, 0.3, 0.0].map(|d| run(d, None).unwrap());
    assert_eq!(light.1, full.1, "at the light end every string still rings along");
    assert!(light.0 < full.0 && simple.0 < light.0 && bottom.0 < simple.0, "partials {full:?} {light:?} {simple:?} {bottom:?}");
    assert!(simple.1 < light.1 && bottom.1 * 2 < light.1, "ringing along {light:?} {simple:?} {bottom:?}");
    // raised again under the pedal: the strings ring along as if it had never moved
    assert_eq!(run(0.0, Some((0.5, 1.0))).unwrap().1, full.1);
}

#[test]
fn a_soft_note_over_a_loud_one_keeps_its_main_partials() {
    // what a soft C6 adds to a ringing ff bass chord
    let added = |detail| {
        let render = |melody: bool| {
            let mut e = engine("grand_a", detail)?;
            let mut ev: Vec<(f64, Event)> = [29, 36, 41].map(|key| (0.0, Event::NoteOn { key, speed: e.hammer_speed(key, 127.0) })).into();
            if melody {
                ev.push((0.2, Event::NoteOn { key: 84, speed: e.hammer_speed(84, 15.0) }));
            }
            Some(play(&mut e, &ev, 0.8, None))
        };
        let (with, without) = (render(true)?, render(false)?);
        Some(with.iter().zip(&without).map(|(a, b)| a - b).collect::<Vec<f32>>())
    };
    let Some(light) = added(0.5) else { return };
    let full = added(1.0).unwrap();
    let d = difference(&full, &light, 0.2, 0.6);
    assert!(d < -25.0, "light: the soft note differs by {d:.1} dB");
    // the simple sound changes it (one direction, less ringing along), but it is there
    let simple = added(0.0).unwrap();
    let level = |x: &[f32]| db(x[(0.2 * SR) as usize..(0.6 * SR) as usize].iter().map(|&v| v as f64));
    assert!((level(&simple) - level(&full)).abs() < 2.0, "simple: {:.1} dB, full {:.1}", level(&simple), level(&full));
}

#[test]
fn moving_it_does_not_click() {
    // held notes, the detail to 0, back, and to the light end: no step in the output, in the samples' third difference (a
    // step's spectrum is flat, the ringing notes' falls)
    let render = |from: f32, to: f32| {
        let mut e = engine("grand_a", from)?;
        let mut ev: Vec<(f64, Event)> = [36, 48, 55, 64].map(|key| (0.0, Event::NoteOn { key, speed: e.hammer_speed(key, 100.0) })).into();
        ev.insert(0, (0.0, Event::PedalDown));
        Some(play(&mut e, &ev, 1.5, Some((0.75, to))))
    };
    for (from, to) in [(1.0, 0.0), (0.0, 1.0), (1.0, 0.5)] {
        let Some(moved) = render(from, to) else { return };
        let rough = |a: f64, b: f64| {
            moved[(a * SR) as usize..(b * SR) as usize].windows(4).fold(0.0f32, |m, w| m.max((w[3] - 3.0 * w[2] + 3.0 * w[1] - w[0]).abs()))
        };
        let (before, at) = (rough(0.6, 0.74), rough(0.745, 0.85));
        assert!(at < 1.5 * before, "{from} to {to}: {at:e}, {before:e} before");
    }
}

#[test]
fn an_engine_taken_over_goes_on_as_simply() {
    // a retuned engine takes over mid-passage: as few modes and as little ringing along as one that
    // played simply from the start
    let Some(mut a) = engine("grand_a", 0.0) else { return };
    let ev = pedaled(&a);
    let sharp = Tuning { pitch_ratio: 441.0 / 440.0, ..Tuning::default() };
    let mut b = common::engine(&format!("{ROOT}grand_a"), SR, sharp).unwrap();
    play(&mut a, &ev, 0.6, None);
    let before = a.stats();
    assert!(b.adopt(&mut a));
    let (mut l, mut r) = ([0.0f32; BLOCK], [0.0f32; BLOCK]);
    b.process(&mut l, &mut r);
    assert!(b.stats().sympathetic <= before.sympathetic, "{} ringing along, {} before", b.stats().sympathetic, before.sympathetic);
    play(&mut b, &[], 0.9, None);
    let mut whole = engine("grand_a", 0.0).unwrap();
    play(&mut whole, &ev, 1.5, None);
    let (n, m) = (b.stats().modes as f64, whole.stats().modes as f64);
    assert!((n / m - 1.0).abs() < 0.1, "{n} modes, {m} without a handover");
}
