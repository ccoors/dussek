//! The panels' arithmetic, as `ui_tests` had it, and the panels on a pretend engine.

use crate::analysis::*;
use crate::spectro::*;
use crate::viz::*;
use dussek::telemetry::KEY_HAMMER;

fn sine(hz: f64, amp: f64, rate: f64) -> Vec<f32> {
    (0..8192).flat_map(|i| [(amp * (std::f64::consts::TAU * hz * i as f64 / rate).sin()) as f32; 2]).collect()
}
fn noise(frames: usize) -> Vec<f32> {
    let mut x = 12345u32;
    std::iter::repeat_with(|| {
        x = x.wrapping_mul(1664525).wrapping_add(1013904223);
        (x >> 8 & 0xffff) as f32 / 32768.0 - 1.0
    })
    .take(2 * frames)
    .collect()
}
fn column(of: &[f32]) -> Vec<f32> {
    let mut s = Spectrogram::default();
    s.push(of, |_| {});
    s.column.clone()
}
fn near(a: f32, b: f32, by: f32) {
    assert!((a - b).abs() <= by, "{a} is not {b}");
}

// ---- the transform

/// one bin of eight of a fixed signal, from the C++ class this one replaced
#[test]
fn spectrogram_is_the_one_before_within_0_01_db() {
    let mut s = noise(6000);
    for (i, f) in s.chunks_mut(2).enumerate() {
        let tone = 0.5 * (80.0 * std::f64::consts::TAU / 4096.0 * i as f64).sin() as f32;
        (f[0], f[1]) = (0.01 * f[0] + tone, 0.01 * f[1]);
    }
    let c = column(&s);
    let before: Vec<f32> = include_str!("spectro_reference.txt").lines().map(|l| l.parse().unwrap()).collect();
    assert_eq!((c.len(), before.len()), (2049, 257));
    c.iter().step_by(8).zip(&before).for_each(|(a, b)| near(*a, *b, 0.01));
}

#[test]
fn fft_finds_a_sine_and_reads_dbfs() {
    let c = column(&sine(1000.0, 0.5, 48000.0));
    let peak = (1..c.len()).max_by(|a, b| c[*a].total_cmp(&c[*b])).unwrap();
    near(peak as f32 * 48000.0 / 4096.0, 1000.0, 12.0);
    near(c[peak], -6.0, 1.5);
    assert!(c[peak + 40] < c[peak] - 40.0);
}

#[test]
fn silence_is_the_floor_and_nothing_is_not_finite() {
    assert!(column(&[0.0; 16384]).iter().all(|v| *v == -120.0));
    let mut bad = vec![0.1; 16384];
    (bad[10000], bad[12001]) = (f32::INFINITY, f32::NAN);
    assert!(column(&bad).iter().all(|v| (-120.0..=120.0).contains(v)));
    let huge = column(&[1e30; 16384]);
    assert!(huge.iter().all(|v| v.is_finite()) && huge.iter().any(|v| *v > 500.0));
}

#[test]
fn spectrogram_is_independent_of_the_chunking() {
    let s = noise(60000);
    let (mut whole, mut parts) = (vec![], vec![]);
    Spectrogram::default().push(&s, |c| whole.push(c.to_vec()));
    let mut b = Spectrogram::default();
    let (mut rest, mut sizes) = (&s[..], [1, 7, 1000, 4097].iter().cycle());
    while !rest.is_empty() {
        let (now, then) = rest.split_at((2 * sizes.next().unwrap()).min(rest.len()));
        b.push(now, |c| parts.push(c.to_vec()));
        rest = then;
    }
    assert!(whole.len() == (60000 - 4096) / 1024 + 1 && whole == parts);
    // aligned to the end: the last column is that of its last 4096 frames alone
    let end = 4096 + 1024 * (whole.len() - 1);
    assert_eq!(column(&s[2 * (end - 4096)..2 * end]), *whole.last().unwrap());
}

// ---- rows and the waterfall

const WIDE: Span = Span { lo: 27.5, hi: 16000.0, floor: -90.0 };

#[test]
fn rows_map_log_frequency_and_the_ridge_lands_on_its_row() {
    let s = Span { lo: 20.0, hi: 20000.0, floor: -90.0 };
    near(s.row(20000.0, 100), 0.0, 1e-3);
    near(s.row(20.0, 100), 100.0, 1e-3);
    near(s.row(632.4555, 100), 50.0, 0.1);
    near(WIDE.hz(WIDE.row(440.0, 200), 200), 440.0, 0.5);
    let rows = WIDE.rows(&column(&sine(1000.0, 0.5, 48000.0)), 48000.0, 200);
    let best = (0..200).max_by(|a, b| rows[*a].total_cmp(&rows[*b])).unwrap();
    assert!((best as f32 - WIDE.row(1000.0, 200)).abs() < 3.0 && rows[best] > 0.8);
    assert!(rows.iter().all(|v| (0.0..=1.0).contains(v)));
}

#[test]
fn rows_above_nyquist_are_blank() {
    for (rate, hi) in [(44100.0, 48000.0), (48000.0, 48000.0), (96000.0, 60000.0), (22050.0, 16000.0)] {
        let s = Span { hi, ..WIDE };
        let rows = s.rows(&[0.0; 2049], rate, 150); // every bin loud
        for (i, v) in rows.iter().enumerate() {
            assert_eq!(*v, if s.hz(i as f32 + 1.0, 150) < rate / 2.0 { 1.0 } else { 0.0 }, "{rate} {i}");
        }
        assert!(rows[149] == 1.0 && (rows[0] == 0.0) == (hi > rate / 2.0));
    }
}

#[test]
fn rows_survive_degenerate_input() {
    let c = column(&sine(1000.0, 0.5, 48000.0));
    assert!(WIDE.rows(&[-10.0], 48000.0, 50).iter().all(|v| (0.0..=1.0).contains(v)));
    assert_eq!(WIDE.rows(&[], 48000.0, 50), [0.0; 50]);
    assert_eq!(WIDE.rows(&c, 0.0, 50), [0.0; 50]);
    assert_eq!(WIDE.rows(&c, f32::NAN, 50), [0.0; 50]);
    assert!(Span { lo: 16000.0, hi: 27.5, ..WIDE }.rows(&c, 48000.0, 50).iter().all(|v| (0.0..=1.0).contains(v)));
    for (hz, lo, hi) in [(0.0, 27.5, 16000.0), (f32::NAN, 27.5, 16000.0), (440.0, 100.0, 100.0), (440.0, 200.0, 100.0)] {
        assert!((0.0..=100.0).contains(&Span { lo, hi, floor: -90.0 }.row(hz, 100)));
    }
    // a floor that is none is the usual one
    for floor in [0.0, 5.0, f32::INFINITY, f32::NAN] {
        assert_eq!(Span { floor, ..WIDE }.rows(&c, 48000.0, 80), WIDE.rows(&c, 48000.0, 80));
    }
    assert_ne!(Span { floor: -60.0, ..WIDE }.rows(&c, 48000.0, 80), WIDE.rows(&c, 48000.0, 80));
}

#[test]
fn waterfall_overwrites_its_oldest_and_draws_again_on_another_span() {
    let col = |n: usize| -> Vec<f32> { noise(70 * (n + 1))[140 * n..][..129].iter().map(|v| v * 60.0 - 50.0).collect() };
    let mut w = Waterfall::new(24, 16);
    let mut last = vec![];
    for n in 0..40 {
        assert_eq!(w.add(&col(n), if n % 7 == 0 { 44100.0 } else { 48000.0 }, WIDE).0, n % 24);
    }
    assert_eq!((w.head(), w.kept()), (40 % 24, 24));
    let other = Span { lo: 55.0, hi: 2000.0, floor: -60.0 };
    let all = w.all(other);
    for n in 16..40 {
        let mut one = Waterfall::new(1, 16);
        last = one.add(&col(n), if n % 7 == 0 { 44100.0 } else { 48000.0 }, other).1;
        assert!((0..16).all(|y| all[y * 24 + n % 24] == last[y]), "{n}");
    }
    assert!(last.iter().any(|c| *c != ramp(0.0)));
    // with room left the rest stays background; cleared, all of it and nothing kept
    let mut few = Waterfall::new(24, 16);
    few.add(&col(0), 48000.0, WIDE);
    assert!((0..16).all(|y| (1..24).all(|x| few.all(other)[y * 24 + x] == ramp(0.0))));
    w.clear();
    assert!(w.kept() == 0 && w.head() == 0 && w.all(WIDE).iter().all(|c| *c == ramp(0.0)));
}

// ---- partials

#[test]
fn amplitudes_in_db_are_always_finite() {
    near(db(0.1, 1.0), -20.0, 1e-4);
    assert_eq!((db(1.0, 1.0), db(0.0, 1.0), db(1.0, 0.0)), (0.0, -200.0, -200.0));
    assert_eq!([1.0, 0.001, 0.0].map(|a| height(a, 1.0, -60.0)), [1.0, 0.0, 0.0]);
}

#[test]
fn key_names_at_the_edges() {
    assert_eq!([0, 87, 39, 12, 200].map(key_name), ["A0", "C8", "C4", "A1", "C8"]);
}

#[test]
fn cents_from_the_nominal_harmonic() {
    let is = |f: f32, key, pitch, cents: f32, n| {
        let (c, m) = cents_from_harmonic(f, key, pitch);
        assert!((c - cents).abs() < 0.02 && m == n, "{f} {key} {pitch}: {c} of {m}");
    };
    is(440.0, 48, 440.0, 0.0, 1);
    is(440.0, 48, 415.0, 1200.0 * (440.0f32 / 415.0).log2(), 1);
    is(110.3, 12, 440.0, 1200.0 * (110.3f32 / 110.0).log2(), 2);
    is(2.0 * key_hz(30), 30, 440.0, 0.0, 2); // a harpsichord's 4'
    for h in 1..=20 {
        is(55.0 * h as f32 * 1.002, 12, 440.0, 3.459, h);
    }
    assert!(cents_from_harmonic(20.0, 12, 440.0).0 < 0.0);
    for (f, pitch) in [(0.0, 440.0), (f32::NAN, 440.0), (440.0, 0.0), (440.0, f32::NAN), (440.0, f32::INFINITY)] {
        assert_eq!(cents_from_harmonic(f, 30, pitch), (0.0, 1));
    }
    assert_eq!(cents_from_harmonic(4000.0, 200, 440.0), cents_from_harmonic(4000.0, 87, 440.0));
}

#[test]
fn frequencies_as_the_panel_writes_them() {
    assert_eq!([27.5, 16000.0, 1500.0, 200.0].map(hz_text), ["27.5", "16k", "1.5k", "200"]);
}

#[test]
fn status_shows_drops_only_while_recent_and_keeps_the_voices() {
    let s = |stalled, voices, frozen, dropped| status(stalled, voices, frozen, dropped);
    assert_eq!(s(true, Some(3), false, 7), "stalled");
    assert_eq!((s(false, Some(1), false, 0), s(false, Some(0), false, 0)), ("1 voice".into(), "0 voices".into()));
    assert_eq!((s(false, Some(24), true, 0), s(false, Some(1), true, 5)), ("24 voices (frozen)".into(), "1 voice (frozen), 5 dropped".into()));
    // a bell's players are no voices
    assert_eq!((s(false, None, false, 0), s(false, None, true, 0), s(false, None, false, 7)), ("".into(), "frozen".into(), "7 dropped".into()));
}

#[test]
fn drop_watch_rebases_on_a_lower_counter_and_survives_wraparound() {
    let mut w = Drops::since(0);
    assert_eq!([w.recent(0, 1.0), w.recent(3, 2.0), w.recent(3, 4.0), w.recent(3, 4.01), w.recent(4, 9.0)], [0, 3, 3, 0, 4]);
    assert_eq!([w.recent(1, 20.0), w.recent(3, 20.1)], [0, 6]); // the region was made anew
    let mut w = Drops::since(u32::MAX - 1);
    assert_eq!(w.recent(2, 0.5), 4);
    assert_eq!(Drops::since(1234).recent(1234, 0.1), 0);
}

// ---- the visualization

#[test]
fn viz_hammer_strikes_rebounds_is_caught_and_falls() {
    let at = |s: f32| (1000.0 + s * 48000.0) as u64;
    let y = |h: Hammer, s: f32| h.height(at(s), 48000.0);
    let h = Hammer { struck: 1000, speed: 2.0, up: 0 };
    assert_eq!((y(Hammer::default(), 1.0), h.height(500, 48000.0), y(h, 0.0), y(h, CONTACT * 0.9)), (0.0, 1.0, 1.0, 1.0));
    assert!((CHECK..1.0).contains(&y(h, CONTACT + 0.01)) && y(h, CONTACT + 0.01) > CHECK);
    assert_eq!(y(h, 2.0), CHECK); // held: caught
    let r = Hammer { up: at(1.0), ..h };
    assert!(y(r, 1.0) == CHECK && y(r, 1.03) < CHECK && y(r, 1.03) > 0.0 && y(r, 2.0) == 0.0);
    // staccato: on its way back it goes on, never up to the check again
    let s = Hammer { up: at(CONTACT + 0.005), ..h };
    let all: Vec<f32> = (0..=400).map(|i| y(s, 0.001 * i as f32)).collect();
    assert!(all.windows(2).all(|w| w[1] <= w[0] + 1e-6) && all[400] == 0.0);
    assert_eq!(y(Hammer { up: 900, ..h }, 2.0), CHECK, "a release before the strike");
    let [soft, hard] = [0.05, 5.0].map(|speed| Hammer { speed, ..h });
    assert!(y(soft, 0.05) > y(hard, 0.05) && y(soft, 1.0) == CHECK);
}

#[test]
fn viz_strings_and_shapes() {
    assert_eq!((string_px(2.0, 2.0, 200.0), string_px(0.0, 2.0, 200.0), string_px(1.0, 0.0, 200.0)), (200.0, 0.0, 0.0));
    assert!(string_px(0.05, 2.0, 200.0) > 20.0 && string_px(0.5, 2.0, 200.0) < string_px(1.0, 2.0, 200.0));
    let first = [1e-3, 0.0, 0.0, 0.0];
    near(envelope(&first, &sines(0.5)), 1e-3, 1e-8);
    near(snapshot(&[-1e-3, 0.0, 1e-3], &sines(0.5)), -2e-3, 1e-8);
    assert!(envelope(&first, &sines(0.0)) < 1e-9 && envelope(&first, &sines(1.0)) < 1e-9);
    let second = [0.0, 1e-3, 0.0, 0.0];
    assert!(envelope(&second, &sines(0.5)) < 1e-9 && envelope(&second, &sines(0.25)) > 0.9e-3);
    assert_eq!((pitches(0.0), pitches(1.0), pitches(-1e-4)), (0.0, WIDEST, pitches(1e-4)));
    assert!(pitches(1.2e-3) < 0.5); // a millimeter: no wider than the strings' spacing
    let [lo, hi] = [0, 87].map(hue);
    assert!(lo[0] > lo[2] && hi[2] > hi[1]);
}

#[test]
fn viz_follows_strikes_and_releases_from_the_frames() {
    let mut v = Viz::default();
    let mut f = dussek::telemetry::Frame::boxed();
    (f.rate, f.position) = (48000.0, 10_000);
    f.key[39] = dussek::telemetry::KeyFrame { struck_at: 9000, speed: 1.0, flags: KEY_HAMMER, ..f.key[39] };
    f.keys[39 / 12] = 1 << (2 * (39 % 12));
    v.take(&f, 1.0);
    assert_eq!((v.hammers[39].struck, v.hammers[39].up), (9000, 0));
    assert!(v.moving(1.0) && !v.moving(3.0) && v.now(1.1) == 14_800);
    assert_eq!(v.now(9.0), v.now(1.2), "an engine that has stopped: the picture stops");
    f.position = 100_000;
    f.keys = [0; 8];
    v.take(&f, 5.0);
    assert_eq!(v.hammers[39].up, 100_000);
    // struck and let go between two frames
    f.key[39].struck_at = 150_000;
    f.position = 150_000;
    v.take(&f, 6.0);
    assert_eq!((v.hammers[39].struck, v.hammers[39].up), (150_000, 150_001));
}

#[test]
fn the_analysis_buttons_are_whole() {
    use egui_kittest::{Harness, kittest::Queryable};
    let scene = crate::data::Scene { partials_offered: true, lo: 1000.0, hi: 20000.0, floor_db: -100.0, ..Default::default() };
    let out = crate::Shared::default();
    let mut drawn = Default::default();
    let mut h = Harness::builder().with_size(egui::vec2(900.0, 300.0)).build_ui(move |ui| {
        crate::look::apply(ui.ctx());
        let area = ui.max_rect();
        let a: &mut crate::analysis::Analysis = &mut drawn;
        a.show(ui, area, &crate::strip::Strip::of(area, [false; 3]), &scene, "2 voices", true, &out);
    });
    h.run();
    let top = h.get_by_label("What sounds, by frequency and time").rect();
    for name in ["Spectrogram", "Partials", "Range", "Floor", "Freeze"] {
        let r = h.get_by_label(name).rect();
        assert!(r.height() <= crate::analysis::BUTTONS && r.bottom() + 2.0 <= top.top(), "{name}: {r:?}, the picture {top:?}");
    }
}
