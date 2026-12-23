//! A lip trill: slurs in quick turns flip on the lips, the air barely dipping; an unhurried slur stays as fitted.
use dussek::{Engine, Event, Instrument, Mix};
use std::path::PathBuf;

const SR: f64 = 44100.0;

fn load(name: &str) -> Option<Instrument> {
    let p = PathBuf::from(concat!(env!("CARGO_MANIFEST_DIR"), "/../instruments/")).join(name);
    let mut inst = Instrument::load(p).ok()?;
    inst.output_gain_db = 0.0;
    Some(inst)
}

fn at(s: f64) -> u64 {
    (s * SR) as u64
}

/// The lowest level (dB against `reference`) of 10 ms windows over `from..to` seconds.
fn lowest(x: &[f32], from: f64, to: f64, reference: f64) -> f64 {
    let w = (0.01 * SR) as usize;
    let rms = |s: &[f32]| (s.iter().map(|v| f64::from(*v).powi(2)).sum::<f64>() / s.len() as f64).sqrt();
    let mut low = f64::INFINITY;
    let mut i = at(from) as usize;
    while i + w <= at(to) as usize {
        low = low.min(20.0 * (rms(&x[i..i + w]) / reference).log10());
        i += w / 2;
    }
    low
}

/// C5 held, D5 tapped, Solo on so every tap slurs: once unhurried (a slur up at 1.0 s, back at 1.6 s), then eight turns of
/// 80 ms from 2.6 s. Without Solo a tap held past 70 ms is a second player, and the turns would not be slurs at all.
fn trill(name: &str, low: u8, high: u8) -> Option<(f64, f64)> {
    let inst = load(name)?;
    let mut e = Engine::new(inst, SR).ok()?;
    e.set_mix(Mix { room: false, ..Mix::ALL });
    let mut p = e.params();
    p.brass.solo = true; // one player: the tapped key slurs over the held one
    e.set_params(p);
    let v = e.hammer_speed(low, 90.0);
    e.queue(at(0.2), Event::NoteOn { key: low, speed: v });
    e.queue(at(1.0), Event::NoteOn { key: high, speed: v });
    e.queue(at(1.6), Event::KeyUp { key: high });
    for i in 0..8 {
        let t = 2.6 + 0.16 * f64::from(i);
        e.queue(at(t), Event::NoteOn { key: high, speed: v });
        e.queue(at(t + 0.08), Event::KeyUp { key: high });
    }
    let n = at(4.4) as usize;
    let (mut l, mut r) = (vec![0.0f32; n], vec![0.0f32; n]);
    let mut done = 0;
    while done < n {
        let m = (n - done).min(512);
        e.process(&mut l[done..done + m], &mut r[done..done + m]);
        done += m;
    }
    let held = {
        let s = &l[at(0.6) as usize..at(0.95) as usize];
        (s.iter().map(|x| f64::from(*x).powi(2)).sum::<f64>() / s.len() as f64).sqrt()
    };
    // the unhurried slur's hole, and the trill's typical one from its second turn on (the first is a slur as any): the
    // median of each turn's lowest, as a horn's or a trombone's lips flip some turns rougher than others
    let mut turns: Vec<f64> = (1..16).map(|i| lowest(&l, 2.6 + 0.08 * f64::from(i), 2.6 + 0.08 * f64::from(i + 1), held)).collect();
    turns.sort_by(f64::total_cmp);
    Some((lowest(&l, 1.0, 1.2, held), turns[turns.len() / 2]))
}

#[test]
fn a_trill_keeps_its_air() {
    for (name, low, high) in [("trumpet", 72u8, 74u8), ("horn", 60, 62), ("tenor_trombone", 58, 60)] {
        let Some((slur, turns)) = trill(name, low, high) else { return };
        eprintln!("{name}: slur {slur:.1} dB, a typical turn {turns:.1} dB");
        assert!(slur < -8.0, "{name}: an unhurried slur dips {slur:.1} dB, as fitted");
        assert!(turns > -8.0 && turns > slur + 1.5, "{name}: a typical turn of the trill dips {turns:.1} dB, a slur {slur:.1} dB");
    }
}

/// Render `events` (seconds, key down?, key) on one player at a velocity; the left channel.
fn render(name: &str, events: &[(f64, bool, u8)], velocity: f64, length: f64) -> Option<Vec<f32>> {
    let inst = load(name)?;
    let mut e = Engine::new(inst, SR).ok()?;
    e.set_mix(Mix { room: false, ..Mix::ALL });
    let mut p = e.params();
    p.brass.solo = true;
    e.set_params(p);
    for &(t, down, key) in events {
        let speed = e.hammer_speed(key, velocity);
        e.queue(at(t), if down { Event::NoteOn { key, speed } } else { Event::KeyUp { key } });
    }
    let n = at(length) as usize;
    let (mut l, mut r) = (vec![0.0f32; n], vec![0.0f32; n]);
    let mut done = 0;
    while done < n {
        let m = (n - done).min(512);
        e.process(&mut l[done..done + m], &mut r[done..done + m]);
        done += m;
    }
    Some(l)
}

/// The median pitch over `from..to` seconds in cents re `key`: autocorrelation over frames of 40 ms, 10 ms apart, the lag
/// searched within a fifth either way (slur_fix.median_cents' way).
fn cents(x: &[f32], key: u8, from: f64, to: f64) -> f64 {
    let f = 440.0 * 2f64.powf((f64::from(key) - 69.0) / 12.0);
    let n = (0.04 * SR) as usize;
    let (lo, hi) = ((SR / (f * 1.5)) as usize, (SR / (f / 1.5)) as usize);
    let mut cs = Vec::new();
    let mut a = at(from) as usize;
    while a + n + hi <= at(to) as usize + hi && a + n <= x.len() {
        let s = &x[a..a + n];
        let c = |k: usize| -> f64 { (0..n - k).map(|i| f64::from(s[i]) * f64::from(s[i + k])).sum() };
        let k = (lo..hi).max_by(|&i, &j| c(i).total_cmp(&c(j))).unwrap_or(lo);
        let (c0, c1, c2) = (c(k - 1), c(k), c(k + 1));
        let d = c0 - 2.0 * c1 + c2;
        let k = k as f64 + if d < 0.0 { 0.5 * (c0 - c2) / d } else { 0.0 };
        cs.push(1200.0 * (SR / k / f).log2());
        a += (0.01 * SR) as usize;
    }
    cs.sort_by(f64::total_cmp);
    cs[cs.len() / 2]
}

/// A loud slur down a step 0.25 s after a tongued note is a slur as fitted, not a trill's light turn: with the lips' slack
/// dropped it stayed on the old note's mode (trumpet C5 to B-flat 4 about 200 c sharp, horn E-flat 4 to D-flat 4 about 165).
#[test]
fn a_quick_slur_lands() {
    for (name, from, to) in [("trumpet", 72u8, 70u8), ("horn", 63, 61)] {
        let Some(x) = render(name, &[(0.1, true, from), (0.35, true, to), (0.38, false, from), (0.85, false, to)], 127.0, 1.0)
        else {
            return;
        };
        let c = cents(&x, to, 0.41, 0.62);
        eprintln!("{name}: {from} to {to} at 127 sits {c:+.0} c");
        assert!(c.abs() < 30.0, "{name}: a loud slur from {from} to {to} 0.25 s after the tongued note sits {c:+.0} c");
    }
}

/// A loud trill whose turns go down a step lands on the lower note at each: the lips' slack drops them into it (trumpet
/// B-flat 4 and C5, either held; without the slack the turns down stayed on C5).
#[test]
fn a_loud_trill_turns_down_onto_its_note() {
    for (held, tap) in [(70u8, 72u8), (72, 70)] {
        let mut ev = vec![(0.2, true, held), (1.0, true, tap), (1.6, false, tap), (4.6, false, held)];
        for i in 0..8 {
            let t = 2.6 + 0.16 * f64::from(i);
            ev.push((t, true, tap));
            ev.push((t + 0.08, false, tap));
        }
        let Some(x) = render("trumpet", &ev, 127.0, 4.4) else { return };
        // the lower note's stretches from the second turn on: the gaps between taps over a held B-flat, the taps over a held C5
        let mut lows: Vec<f64> = (1..8)
            .map(|i| {
                let t = 2.6 + 0.16 * f64::from(i) + if held < tap { 0.08 } else { 0.0 };
                cents(&x, held.min(tap), t + 0.02, t + 0.075)
            })
            .collect();
        lows.sort_by(f64::total_cmp);
        let (median, worst) = (lows[lows.len() / 2], lows[lows.len() - 1]);
        eprintln!("trumpet held {held}, tapped {tap}: the lower note's turns {median:+.0} c typical, {worst:+.0} c sharpest");
        assert!(median.abs() < 50.0 && worst < 100.0, "trumpet held {held}, tapped {tap}: turns down sit {lows:?} c");
    }
}
