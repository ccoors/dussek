//! Silent keys (`Params::silent_below`): a key played more softly than the threshold lifts its damper
//! and strikes nothing, on the instruments with dampers whose hammers or mallets a slow key does
//! not throw. Needs the exported instruments (skipped without).

use dussek::velocity::VelocityCurve;
use dussek::{Engine, Event, Params, Tuning};

mod common;

const ROOT: &str = concat!(env!("CARGO_MANIFEST_DIR"), "/../instruments/");
const SR: f64 = 32000.0;

/// (without the pedal ring: the strings' faint stir as any damper leaves them)
fn engine(name: &str, below: u32) -> Option<Engine> {
    let mut e = common::engine(&format!("{ROOT}{name}"), SR, Tuning::default())?;
    e.set_params(Params { silent_below: below, room: 0.0, pedal_ring: 0.0, ..Params::default() });
    Some(e)
}

fn silent(e: &Engine, velocity: u8) -> bool {
    matches!(e.key_event(48, velocity, &VelocityCurve::STRAIGHT), Event::KeyDown { key: 48 })
}

#[test]
fn the_threshold_is_the_softest_strike() {
    let Some(e) = engine("grand_a", 10) else { return };
    assert!((1..10).all(|v| silent(&e, v)) && (10..=127).all(|v| !silent(&e, v)));
    // off by default: every velocity strikes, at its speed
    let e = engine("grand_a", Params::default().silent_below).unwrap();
    for v in 1..=127u8 {
        let Event::NoteOn { key: 48, speed } = e.key_event(48, v, &VelocityCurve::STRAIGHT) else { panic!("velocity {v} is silent") };
        assert!((speed / e.hammer_speed(48, v as f64) - 1.0).abs() < 1e-9);
    }
}

#[test]
fn it_reads_the_velocity_as_played_before_the_curve() {
    let Some(e) = engine("grand_a", 10) else { return };
    let raised = VelocityCurve::from_points(&[(1, 40), (127, 127)]).unwrap();
    let lowered = VelocityCurve::from_points(&[(1, 1), (60, 2), (127, 127)]).unwrap();
    assert!(matches!(e.key_event(48, 9, &raised), Event::KeyDown { .. }));
    assert!(matches!(e.key_event(48, 10, &lowered), Event::NoteOn { .. }));
}

#[test]
fn it_acts_on_hammers_and_mallets_with_dampers() {
    for (name, acts) in [("upright_a", true), ("vibraphone", true), ("harpsichord", false), ("clavichord", false), ("harp", false), ("marimba", false)] {
        let Some(e) = engine(name, 30) else { continue };
        assert_eq!(silent(&e, 5), acts, "{name}");
        assert_eq!(dussek::info::info(format!("{ROOT}{name}")).unwrap().silent_keys, acts, "{name}'s report");
    }
}

#[test]
fn a_silent_key_rings_along_and_ends_without_a_noise() {
    let render = |events: &[(f64, u8, u8)]| {
        let mut e = engine("grand_a", 10)?;
        for &(t, key, v) in events {
            let ev = if v == 0 { Event::KeyUp { key } } else { e.key_event(key, v, &VelocityCurve::STRAIGHT) };
            e.queue((t * SR) as u64, ev);
        }
        let n = (3.0 * SR) as usize;
        let (mut l, mut r) = (vec![0.0f32; n], vec![0.0f32; n]);
        e.process(&mut l, &mut r);
        Some(l)
    };
    let level = |x: &[f32], a: f64, b: f64| {
        let w = &x[(a * SR) as usize..(b * SR) as usize];
        10.0 * (w.iter().map(|v| (*v as f64).powi(2)).sum::<f64>() / w.len() as f64 + 1e-30).log10()
    };
    // pressed and let go: nothing, no knock and no release noise
    let Some(alone) = render(&[(0.1, 48, 5), (1.0, 48, 0)]) else { return };
    assert!(alone.iter().all(|&x| x.abs() < 1e-9), "{:.1} dB", level(&alone, 0.0, 3.0));
    // held under a hard, short C2, its strings answer
    let c2 = [(0.5, 36, 110), (0.8, 36, 0)];
    let without = render(&c2).unwrap();
    let with = render(&[(0.1, 48, 5), c2[0], c2[1]]).unwrap();
    assert!(level(&with, 1.8, 2.8) > level(&without, 1.8, 2.8) + 15.0, "C3 held {:.1}, not {:.1} dB", level(&with, 1.8, 2.8), level(&without, 1.8, 2.8));
}
