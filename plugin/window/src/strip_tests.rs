//! The keyboard strip's geometry and its hand, as `ui_tests` had them.

use crate::Shared;
use crate::data::{Edit, PeIds};
use crate::strip::*;
use egui::{Pos2, Rect, pos2, vec2};
use std::collections::BTreeSet;

const ALL: Pedals = [true; 3];
fn strip(w: f32, pedals: Pedals) -> Strip {
    Strip::of(Rect::from_min_size(pos2(0.0, 0.0), vec2(w, 44.0)), pedals)
}
fn key(g: &Strip, k: usize, down: f32) -> Pos2 {
    let r = g.keys[k].0;
    pos2(r.center().x, r.top() + r.height() * down)
}
fn text(s: &str) -> f32 {
    s.chars().count() as f32 * 6.0
}

#[test]
fn strip_has_88_keys_52_white_36_black() {
    let g = strip(900.0, ALL);
    assert_eq!((g.keys.len(), g.keys.iter().filter(|k| k.1).count()), (88, 36));
    assert!(!g.keys[0].1 && g.keys[1].1 && !g.keys[2].1 && !g.keys[87].1); // A0, A♯0, B0, C8
    assert!(g.keys[0].0.left() < g.keys[87].0.left() && g.keys[87].0.right() <= g.pedals[2].left() + 0.01);
}

#[test]
fn strip_hits_the_key_under_the_pointer_and_black_wins() {
    let g = strip(900.0, ALL);
    let hit = |p| g.hit(p).unwrap();
    assert_eq!((hit(key(&g, 48, 0.9)).0, hit(key(&g, 48, 0.1)).0), (48, 48));
    // A♯4 lies over the edge between its neighbors, and below it the white key plays
    let b = g.keys[49].0;
    assert_eq!([b.left() + 1.0, b.right() - 1.0].map(|x| hit(pos2(x, b.top() + 5.0)).0), [49, 49]);
    assert_eq!(hit(pos2(b.center().x, b.top() + b.height() * 0.3)).0, 49);
    assert_eq!(hit(pos2(b.center().x + 0.01, b.bottom() + 2.0)).0, 50);
    // harder further down
    assert!(hit(key(&g, 48, 0.95)).1 > hit(key(&g, 48, 0.15)).1);
    assert_eq!((hit(key(&g, 48, 0.0)).1, hit(key(&g, 48, 0.9999)).1), (20, 127));
    assert!(g.hit(pos2(-5.0, 10.0)).is_none() && g.hit(pos2(450.0, 500.0)).is_none());
}

#[test]
fn strip_s_white_keys_leave_no_gap() {
    for w in [900.0, 901.0, 1000.0, 1234.5, 777.0, 1920.0, 640.0] {
        let g = strip(w, ALL);
        for k in (0..87).filter(|k| !g.keys[*k].1 && !g.keys[k + 1].1) {
            let x = g.keys[k + 1].0.left();
            assert_eq!(g.hit(pos2(x, 40.0)).unwrap().0, k + 1);
            assert_eq!(g.hit(pos2(x.next_down(), 40.0)).unwrap().0, k);
        }
        let mut x = 0.0;
        while x < g.room.right() - 0.5 {
            assert!(g.hit(pos2(x, 40.0)).is_some(), "{w} {x}");
            x += 0.37;
        }
    }
}

/// in a window from narrow to wide a white key keeps its shape, until the window is too low for it
#[test]
fn the_keys_keep_their_proportions() {
    let shape = |w: f32, h: f32, pedals| {
        let size = vec2(w, h);
        let high = Strip::height(size, pedals);
        let g = Strip::of(Rect::from_min_size(Pos2::ZERO, vec2(w, high)), pedals);
        (high, high / g.keys[0].0.width())
    };
    for w in [700.0, 1024.0, 1280.0] {
        let (_, long) = shape(w, 1000.0, ALL);
        assert!((4.4..4.8).contains(&long), "{w}: {long}");
    }
    assert!(shape(1920.0, 700.0, ALL).0 <= 112.0, "a low window keeps its room");
    assert_eq!(shape(300.0, 300.0, ALL).0, 42.0, "high enough to play");
}

#[test]
fn key_words_decode_like_the_engine_packs_them() {
    let mut w = [0.0; 8];
    (w[0], w[1], w[7]) = (0b1011 as f32, 0b01 as f32, (0b10u32 << (2 * (87 % 12))) as f32);
    assert_eq!([0, 1, 12, 87, 5].map(|k| light(&w, k)), [(true, true), (false, true), (true, false), (false, true), (false, false)]);
    // out of range reads as silence
    let odd = [-1.0, f32::NAN, 1e30, 16777216.0, 3.7, 0.0, 0.0, 0.0];
    assert_eq!([0, 12, 24, 36, 48, 49].map(|k| light(&odd, k)), [(false, false), (false, false), (false, false), (false, false), (true, true), (false, false)]);
}

#[test]
fn strip_has_three_levers_in_a_row_left_to_right_soft_sostenuto_sustain() {
    let g = strip(900.0, ALL);
    let [soft, sostenuto, sustain] = g.pedals;
    assert!(g.room.right() <= soft.left() && soft.right() <= sostenuto.left() && sostenuto.right() <= sustain.left() && sustain.right() <= 900.0);
    assert!(g.pedals.iter().all(|r| r.width() > 8.0 && r.height() > 8.0));
    let depth = |y| g.depth(0, pos2(0.0, y));
    assert_eq!((depth(soft.top() - 10.0), depth(soft.bottom() + 10.0), depth(soft.center().y)), (0.0, 1.0, 0.5));
}

#[test]
fn strip_without_a_pedal_gives_its_width_to_the_keys() {
    let (all, two, none) = (strip(900.0, ALL), strip(900.0, [false, true, true]), strip(900.0, [false; 3]));
    assert!(two.pedals[0].width() == 0.0 && two.pedals[2] == all.pedals[2] && two.room.width() > all.room.width());
    assert!(two.keys[87].0.right() <= two.pedals[1].left() + 0.01);
    assert!(none.room.width() == 900.0 && none.pedals.iter().all(|r| r.width() == 0.0));
    let mut h = Rig::new(none);
    h.press(pos2(899.0, 20.0));
    assert_eq!(h.sounding, BTreeSet::from([108])); // a key where the pedal was
}

#[test]
fn diag_bar_stops_at_the_leftmost_pedal_present() {
    let at = |w: f32, pedals, detail: &str, open| Bar::of(w, open, &strip(w, pedals), detail, text);
    assert!(at(900.0, [false; 3], "", true).working.is_some());
    let end = at(2000.0, ALL, "", true).working.unwrap().1;
    // up to 8 before the first lever: 64 from the edge once the soft pedal's is gone, 92 with it
    let w = end + 8.0 + 62.0;
    assert!(at(w, [false, true, true], "", true).working.is_some());
    assert!(at(w, ALL, "", true).working.is_none() && at(w, ALL, "", false).working.is_some());
}

/// a lowered Detail always shows: with its zone, without, or in the place of the pedals' names
#[test]
fn diag_bar_always_shows_a_lowered_detail() {
    let at = |w: f32| Bar::of(w, true, &strip(w, ALL), "40 % · Simple", text);
    assert_eq!(at(900.0).detail.unwrap().2, "Detail 40 % · Simple");
    assert!(at(900.0).names);
    let mut seen = BTreeSet::new();
    for w in 420..900 {
        let b = at(w as f32);
        let (x, wide, t) = b.detail.expect("always");
        assert!(x + wide <= w as f32 && wide == text(&t) + 16.0, "{w}");
        seen.insert((t, b.names));
    }
    // narrower than all of it: each part gives, none leaves the window
    let (x, wide, _) = at(200.0).detail.unwrap();
    assert!(x + wide <= 200.0 && at(200.0).tabs[2].1 > 20.0);
    assert!(seen.contains(&("Detail 40 %".to_owned(), true)) && seen.contains(&("Detail 40 %".to_owned(), false)), "{seen:?}");
    assert!(Bar::of(900.0, true, &strip(900.0, ALL), "", text).detail.is_none());
}

#[test]
fn the_panels_open_with_or_without_the_strip() {
    // 0 shut, 1 strip, 2 and 3 with a panel, 4 and 5 the panel alone
    assert_eq!([0, 1, 2, 3, 4, 5].map(|l| Level::of(l).toggled(1).number()), [4, 2, 1, 2, 0, 4]);
    assert_eq!([0, 1, 2, 3, 4, 5].map(|l| Level::of(l).toggled(2).number()), [5, 3, 3, 1, 5, 0]);
    assert_eq!([0, 1, 2, 3, 4, 5].map(|l| Level::of(l).toggled(0).number()), [1, 0, 4, 5, 2, 3]);
    (0..6).for_each(|l| assert_eq!(Level::of(l).number(), l));
    assert_eq!(Level::of(9).number(), 0);
}

// ---- the hand

const IDS: PeIds = PeIds { pedal: 300, sostenuto: 301, soft: 302, ..unsafe { std::mem::zeroed() } };

/// the hand with what the plugin would have of it
struct Rig {
    g: Strip,
    hand: Hand,
    out: Shared,
    sounding: BTreeSet<u32>,
    held: BTreeSet<u32>,
    depth: std::collections::BTreeMap<u32, f32>,
    log: Vec<Edit>,
}

impl Rig {
    fn new(g: Strip) -> Self {
        let hand = Hand::default();
        Self { g, hand, out: Shared::default(), sounding: BTreeSet::new(), held: BTreeSet::new(), depth: Default::default(), log: vec![] }
    }
    /// no key and no pedal twice down or up
    fn take(&mut self) {
        while let Some(e) = self.out.next() {
            match e {
                Edit::Note(n, v) if v > 0.0 => assert!((1.0..=127.0).contains(&v) && self.sounding.insert(n), "{n} twice"),
                Edit::Note(n, _) => assert!(self.sounding.remove(&n), "{n} was not down"),
                Edit::Begin(i) => assert!(self.held.insert(i)),
                Edit::End(i) => assert!(self.held.remove(&i) && self.depth[&i] == 0.0),
                Edit::Value(i, v) => {
                    assert!(self.held.contains(&i));
                    self.depth.insert(i, v);
                }
                _ => panic!("{e:?}"),
            }
            self.log.push(e);
        }
        assert!(self.hand.down() || self.sounding.is_empty() && self.held.is_empty());
        assert!(self.sounding.len() + self.held.len() <= 1);
    }
    fn press(&mut self, p: Pos2) {
        self.hand.press(&self.g, p, &IDS, &self.out);
        self.take();
    }
    fn to(&mut self, p: Pos2) {
        self.hand.to(&self.g, p, &IDS, &self.out);
        self.take();
    }
    fn end(&mut self) {
        self.hand.end(&IDS, &self.out);
        self.take();
    }
    fn lever(&self, k: usize, depth: f32) -> Pos2 {
        let r = self.g.pedals[k];
        pos2(r.center().x, r.top() + depth * r.height())
    }
}

#[test]
fn strip_interaction_key_drag_plays_and_releases_every_note() {
    let mut r = Rig::new(strip(900.0, ALL));
    let (a, b) = (key(&r.g, 39, 0.9), key(&r.g, 41, 0.9));
    let now = |r: &Rig| r.sounding.iter().copied().collect::<Vec<_>>();
    r.to(a);
    assert!(now(&r).is_empty(), "hovering plays nothing");
    r.press(a);
    assert_eq!(now(&r), [60]);
    r.to(b); // glissando
    r.to(b);
    assert_eq!((now(&r), r.log.len()), (vec![62], 3));
    r.to(pos2(5.0, 500.0));
    assert!(now(&r).is_empty() && r.hand.down());
    r.to(a);
    assert_eq!(now(&r), [60]);
    r.end();
    r.end();
    r.to(a);
    assert!(now(&r).is_empty() && r.log.len() == 6);
}

#[test]
fn strip_interaction_a_pedal_follows_and_springs_back() {
    for (k, id) in [(0, 302), (2, 300)] {
        let mut r = Rig::new(strip(900.0, ALL));
        r.press(r.lever(k, 0.5));
        assert!(r.held.contains(&id) && (r.depth[&id] - 0.5).abs() < 1e-3 && r.hand.lever(k) == Some(r.depth[&id]));
        r.to(r.lever(k, 0.9));
        assert!((r.depth[&id] - 0.9).abs() < 1e-3);
        r.end();
        assert_eq!((r.depth[&id], r.hand.lever(k)), (0.0, None));
        r.end();
        assert_eq!(r.log.len(), 5);
    }
}

#[test]
fn strip_interaction_sostenuto_is_down_while_pressed_and_springs_back() {
    let mut r = Rig::new(strip(900.0, ALL));
    r.press(r.lever(1, 0.1));
    r.to(r.lever(1, 0.9));
    assert_eq!(r.log, [Edit::Begin(301), Edit::Value(301, 1.0)]);
    r.end();
    assert_eq!(r.log[2..], [Edit::Value(301, 0.0), Edit::End(301)]);
}

#[test]
fn strip_interaction_a_dragged_pedal_gone_is_released() {
    let mut r = Rig::new(strip(900.0, ALL));
    r.press(r.lever(2, 0.5));
    let less = strip(900.0, [true, false, false]);
    r.hand.fit(&less, &IDS, &r.out);
    r.take();
    assert!(!r.hand.down());
}

/// a fixed stream of events, lost releases and presses anywhere in it (`Rig::take` checks each)
#[test]
fn a_random_sequence_leaves_no_note_on() {
    let mut seed = 12345u32;
    let mut random = move || {
        seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
        (seed >> 8) as f32 / (1 << 24) as f32
    };
    let mut r = Rig::new(strip(900.0, ALL));
    for _ in 0..12000 {
        let p = pos2(random() * 960.0 - 30.0, random() * 74.0 - 15.0);
        match random() {
            a if a < 0.3 => r.press(p),
            a if a < 0.5 => r.end(),
            _ => r.to(p),
        }
    }
    r.end();
    assert!(r.sounding.is_empty() && r.held.is_empty() && r.log.len() > 1000);
}

#[test]
fn partials_line_up_above_their_keys() {
    let g = strip(900.0, ALL);
    let center = |k: usize| g.keys[k].0.center().x;
    let hz = |k: f32| 27.5 * 2f32.powf(k / 12.0);
    for (at, x) in [(440.0, center(48)), (27.5, center(0)), (5.0, center(0)), (30000.0, center(87)), (hz(1.5), (center(1) + center(2)) / 2.0), (hz(40.25), center(40) * 0.75 + center(41) * 0.25)] {
        assert!((g.x(at) - x).abs() < 0.02, "{at}: {} {x}", g.x(at));
    }
    assert!((0..8700).all(|i| (0.0..3.0).contains(&(g.x(hz((i + 1) as f32 / 100.0)) - g.x(hz(i as f32 / 100.0))))));
}
