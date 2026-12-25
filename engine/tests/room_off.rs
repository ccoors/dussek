//! The room off costs nothing: its convolutions get silence instead of the strings' force. Switched
//! back on it holds nothing from before, and it is whole again once its response has passed.
mod common;

use dussek::{Event, Params, Tuning};

const SR: f64 = 48000.0;
const DIR: &str = concat!(env!("CARGO_MANIFEST_DIR"), "/../instruments/grand_a");
const BUF: usize = 64;

/// A chord from 0 s, held to `up`, `seconds` long; the room's level by `room(t)`.
fn chord(up: f64, seconds: f64, room: impl Fn(f64) -> f32) -> Option<Vec<f32>> {
    let mut e = common::engine(DIR, SR, Tuning::default())?;
    let keys = [36u8, 60, 67];
    for key in keys {
        e.queue(0, Event::NoteOn { key, speed: 3.0 });
        e.queue((up * SR) as u64, Event::KeyUp { key });
    }
    let mut out = Vec::new();
    let (mut l, mut r) = ([0.0f32; BUF], [0.0f32; BUF]);
    while (out.len() as f64) < seconds * SR {
        e.set_params(Params { room: room(out.len() as f64 / SR), ..Params::default() });
        e.process(&mut l, &mut r);
        out.extend_from_slice(&l);
    }
    Some(out)
}

fn at(s: f64) -> usize {
    (s * SR) as usize
}

#[test]
fn a_room_switched_on_again_holds_nothing_from_before() {
    // the chord damped at 0.4 s with the room on or off, the room off from 1 to 6 s, then on: from
    // the switch on, no trace of which it was
    let play = |first: f32| chord(0.4, 8.0, |t| if t < 1.0 { first } else if t < 6.0 { 0.0 } else { 1.0 });
    let (Some(on), Some(off)) = (play(1.0), play(0.0)) else { return };
    assert!(on[..at(1.0)] != off[..at(1.0)], "the room sounds");
    assert!(on[at(6.0)..] == off[at(6.0)..], "the room's old tail came back");
}

#[test]
fn a_room_switched_on_under_a_held_chord_is_whole_again() {
    let (Some(on), Some(back)) = (chord(9.0, 6.0, |_| 1.0), chord(9.0, 6.0, |t| if t < 1.0 { 0.0 } else { 1.0 })) else { return };
    assert!(on[..at(1.0)] != back[..at(1.0)], "the room sounds");
    // its response has passed: bit for bit the room that was never off
    assert!(on[at(4.0)..] == back[at(4.0)..], "the room is not the one that was never off");
    // and no click where it comes in: the waveform bends no more than under the room always on
    let bend = |x: &[f32]| x[at(0.99)..at(1.05)].windows(3).map(|w| (w[2] - 2.0 * w[1] + w[0]).abs()).fold(0.0, f32::max);
    assert!(bend(&back) < 1.5 * bend(&on), "a click at the switch: {} against {}", bend(&back), bend(&on));
}
