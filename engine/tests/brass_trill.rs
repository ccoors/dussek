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
        assert!(turns > -8.0 && turns > slur + 4.0, "{name}: a typical turn of the trill dips {turns:.1} dB, a slur {slur:.1} dB");
    }
}
