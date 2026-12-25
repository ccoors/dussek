//! A struck string rings along with the others while it sounds: driven by every bridge force but its
//! own, so a held key answers as a silently pressed one does, and a note alone does not drive
//! itself. Needs the exported instruments (skipped without).

use dussek::{Event, Params, Tuning};

mod common;
use common::par;

const ROOT: &str = concat!(env!("CARGO_MANIFEST_DIR"), "/../instruments/");
const SR: f64 = 32000.0;
const C2: u8 = 36;
const C3: u8 = 48;

fn render(name: &str, sympathetic: f32, events: &[(f64, Event)], seconds: f64) -> Option<Vec<f64>> {
    let mut e = common::engine(&format!("{ROOT}{name}"), SR, Tuning::default())?;
    e.set_params(Params { sympathetic, room: 0.0, ..Params::default() });
    for &(t, ev) in events {
        e.queue((t * SR) as u64, ev);
    }
    let n = (seconds * SR) as usize;
    let (mut l, mut r) = (vec![0.0f32; n], vec![0.0f32; n]);
    e.process(&mut l, &mut r);
    Some(l.iter().map(|&x| x as f64).collect())
}

/// dB of the rms over seconds a … b
fn level(x: &[f64], a: f64, b: f64) -> f64 {
    let w = &x[(a * SR) as usize..(b * SR) as usize];
    10.0 * (w.iter().map(|v| v * v).sum::<f64>() / w.len() as f64 + 1e-30).log10()
}

fn minus(a: &[f64], b: &[f64]) -> Vec<f64> {
    a.iter().zip(b).map(|(x, y)| x - y).collect()
}

fn on(t: f64, key: u8, speed: f64) -> (f64, Event) {
    (t, Event::NoteOn { key, speed })
}

/// dB of x below `top` Hz over seconds a … b (Hann-windowed, bin by bin)
fn low_level(x: &[f64], top: f64, a: f64, b: f64) -> f64 {
    let w = &x[(a * SR) as usize..(b * SR) as usize];
    let n = w.len() as f64;
    let sum: f64 = (1..(top * (b - a)) as usize)
        .map(|k| {
            let step = std::f64::consts::TAU * k as f64 / n;
            let (mut re, mut im) = (0.0, 0.0);
            for (i, v) in w.iter().enumerate() {
                let h = 0.5 - 0.5 * (std::f64::consts::TAU * i as f64 / n).cos();
                let (s, c) = (step * i as f64).sin_cos();
                re += v * h * c;
                im += v * h * s;
            }
            (re * re + im * im) / (n * n)
        })
        .sum();
    10.0 * (sum + 1e-30).log10()
}

/// what C3's strings add when C2 is struck hard and short at 2 s: the render of both less each alone
fn answer(name: &str, c3: Event) -> Option<Vec<f64>> {
    let c2 = [on(2.0, C2, 5.0), (2.3, Event::KeyUp { key: C2 })];
    let both = render(name, 3.0, &[(0.0, c3), c2[0], c2[1]], 4.0)?;
    let rest = minus(&both, &render(name, 3.0, &[(0.0, c3)], 4.0)?);
    Some(minus(&rest, &render(name, 3.0, &c2, 4.0)?))
}

#[test]
fn a_struck_key_answers_as_a_silent_one() {
    let names = ["grand_a", "grand_c", "upright_a", "harpsichord"];
    par(names.len(), |k| {
        let name = names[k];
        let Some(silent) = answer(name, Event::KeyDown { key: C3 }) else { return };
        let struck = answer(name, Event::NoteOn { key: C3, speed: 1.0 }).unwrap();
        let (s, u) = (level(&silent, 3.0, 4.0), level(&struck, 3.0, 4.0));
        assert!(s > -80.0 && (u - s).abs() < 1.0, "{name}: C3 struck answers at {u:.1} dB, silent {s:.1} dB");
    });
}

#[test]
fn a_note_alone_does_not_drive_itself() {
    // below 600 Hz, under every string without a damper: C3's own partials, as loud with the
    // resonance at 3 as without any but for the top strings' forced response (up to 0.2 dB); driven
    // by its own force too, 0.5 to 4 dB louder
    let names = ["grand_a", "grand_c", "upright_a"];
    par(names.len(), |k| {
        let name = names[k];
        let Some(without) = render(name, 0.0, &[on(0.0, C3, 2.0)], 6.0) else { return };
        let with = render(name, 3.0, &[on(0.0, C3, 2.0)], 6.0).unwrap();
        for t in [0.5, 2.0, 5.0] {
            let (w, o) = (low_level(&with, 600.0, t, t + 1.0), low_level(&without, 600.0, t, t + 1.0));
            assert!((w - o).abs() < 0.3, "{name} at {t} s: {w:.2} dB, without the resonance {o:.2} dB");
        }
    });
}
