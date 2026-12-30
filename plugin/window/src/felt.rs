//! The Felt tab: per quantity up to 8 points that bend the shipped felt (the engine's `pe_felt_apply` says what they play).
//! The stiffness shows dB re the shipped felt; the others their own units.

use crate::data::{Edit, Item, PeIds, Scene, written};
use crate::points::{Did, Hand, MOST, Points, dot};
use crate::{Shared, look};
use dussek::ffi::{PeFelt, PeFeltKeys, pe_felt_apply, pe_felt_format, pe_felt_parse};
use egui::{Align2, FontId, Pos2, Rect, Sense, Shape, Stroke, Ui, Vec2, pos2, vec2};
use std::ffi::CString;

const LO: usize = 21;
const HI: usize = 108;
const NAMES: [&str; 4] = ["Stiffness", "Exponent", "Core force", "Core depth"];
const UNITS: [&str; 4] =
    ["dB re as shipped, the force at 0.5 mm", "how much brighter struck harder", "N at 0.5 mm into the core", "mm of felt before the core"];
/// a range's least top (the stiffness's half span), and its margin over the highest value
const TOP: [f32; 4] = [12.0, 4.0, 12.0, 3.0];
const MARGIN: [f32; 4] = [3.0, 0.5, 2.0, 0.5];

pub struct Felt {
    pub felt: PeFelt,
    shipped: PeFeltKeys,
    played: PeFeltKeys,
    /// the quantity whose points are edited
    pub q: usize,
    range: [(f32, f32); 4],
}

impl Default for Felt {
    fn default() -> Self {
        let mut f = Self { felt: PeFelt::default(), shipped: PeFeltKeys::default(), played: PeFeltKeys::default(), q: 0, range: [(0.0, 0.0); 4] };
        f.refit();
        f
    }
}

impl Felt {
    pub fn read(&mut self, text: &str) {
        let t = CString::new(text).unwrap_or_default();
        self.felt = PeFelt::default();
        unsafe { pe_felt_parse(t.as_ptr(), &mut self.felt) }; // unreadable: no bends
        self.play();
        self.refit();
    }
    pub fn text(&self) -> String {
        written(|b, n| unsafe { pe_felt_format(&self.felt, b, n) })
    }
    pub fn ship(&mut self, k: &PeFeltKeys) {
        self.shipped = *k;
        self.play();
        self.refit();
    }
    /// some key is struck by a hammer
    pub fn applies(&self) -> bool {
        self.shipped.hammer.iter().any(|h| *h != 0)
    }
    fn play(&mut self) {
        unsafe { pe_felt_apply(&self.shipped, &self.felt, &mut self.played) };
    }

    fn as_shipped(&self, q: usize, key: usize) -> f32 {
        let (k, i) = (&self.shipped, key.clamp(LO, HI) - LO);
        [0.0, k.p[i], k.core05[i], k.core_depth_mm[i]][q]
    }
    /// quantity `q` at `key` as it plays
    pub fn shown(&self, q: usize, key: usize) -> f32 {
        let (k, i) = (&self.played, key.clamp(LO, HI) - LO);
        let (a, b) = (self.shipped.f05[i], k.f05[i]);
        [if a > 0.0 && b > 0.0 { 20.0 * (b / a).log10() } else { 0.0 }, k.p[i], k.core05[i], k.core_depth_mm[i]][q]
    }

    /// a point stops at the felt's limits: its bend becomes the one that plays at its own key
    fn settle(&mut self, at: usize) {
        let (q, key) = (self.q, self.felt.curve[self.q].key[at] as usize);
        let i = key - LO;
        if self.shipped.hammer[i] == 0 {
            return;
        }
        let bend = match q {
            0 => self.shown(0, key) - self.felt.hardness_db,
            2 => self.played.core05[i] / 10f32.powf(self.felt.hardness_db / 20.0) - self.shipped.core05[i],
            _ => self.shown(q, key) - self.as_shipped(q, key),
        };
        if bend != self.felt.curve[q].bend[at] {
            self.felt.curve[q].bend[at] = bend;
            self.play();
        }
    }

    /// the graphs' ranges; whether one changed
    pub fn refit(&mut self) -> bool {
        let before = self.range;
        for q in 0..4 {
            let struck = (LO..=HI).filter(|k| self.shipped.hammer[k - LO] != 0);
            let top = struck.flat_map(|k| [self.as_shipped(q, k), self.shown(q, k)]).map(|v| if q == 0 { v.abs() } else { v }).fold(0.0, f32::max);
            let hi = TOP[q].max(if top > 0.0 { top + MARGIN[q] } else { 0.0 });
            self.range[q] = (if q == 0 { -hi } else { 0.0 }, hi);
        }
        self.range != before
    }

    /// A0 at the left, C8 at the right
    fn place(&self, g: Rect, q: usize, key: f32, value: f32) -> Pos2 {
        let (lo, hi) = self.range[q];
        pos2(g.left() + (key - LO as f32) / (HI - LO) as f32 * g.width(), g.bottom() - (value - lo) / (hi - lo).max(1e-6) * g.height())
    }
    fn value(&self, g: Rect, p: Pos2) -> (f32, f32) {
        let (lo, hi) = self.range[self.q];
        let key = LO as f32 + (p.x - g.left()) / g.width().max(1.0) * (HI - LO) as f32;
        (key, lo + (g.bottom() - p.y) / g.height().max(1.0) * (hi - lo))
    }
    fn bend(&mut self, i: usize, key: usize, value: f32) {
        let bend = value - self.as_shipped(self.q, key);
        let c = &mut self.felt.curve[self.q];
        (c.key[i], c.bend[i]) = (key as u8, bend);
        self.play();
        self.settle(i);
    }
}

impl Points for Felt {
    fn count(&self) -> usize {
        self.felt.curve[self.q].n as usize
    }
    fn at(&self, g: Rect, i: usize) -> Pos2 {
        let key = self.felt.curve[self.q].key[i] as usize;
        self.place(g, self.q, key as f32, self.shown(self.q, key))
    }
    fn add(&mut self, g: Rect, p: Pos2) -> Option<usize> {
        let (key, value) = self.value(g, p);
        let key = (key.round() as i32).clamp(LO as i32, HI as i32) as usize;
        let n = self.count();
        let c = &mut self.felt.curve[self.q];
        let k = c.key[..n].iter().take_while(|k| (**k as usize) < key).count();
        if n >= MOST || k < n && c.key[k] as usize == key {
            return None;
        }
        c.key.copy_within(k..n, k + 1);
        c.bend.copy_within(k..n, k + 1);
        c.n += 1;
        self.bend(k, key, value);
        Some(k)
    }
    fn put(&mut self, i: usize, g: Rect, p: Pos2) {
        let (key, value) = self.value(g, p);
        let c = &self.felt.curve[self.q];
        let lo = if i == 0 { LO } else { c.key[i - 1] as usize + 1 };
        let hi = if i + 1 == self.count() { HI } else { c.key[i + 1] as usize - 1 };
        self.bend(i, (key.round() as i32).clamp(lo as i32, hi as i32) as usize, value);
    }
    fn remove(&mut self, i: usize) -> bool {
        let n = self.count();
        if i >= n {
            return false;
        }
        let c = &mut self.felt.curve[self.q];
        c.key.copy_within(i + 1..n, i);
        c.bend.copy_within(i + 1..n, i);
        c.n -= 1;
        self.play();
        true
    }
    fn step(&self, g: Rect, fine: bool) -> Vec2 {
        vec2(g.width() / (HI - LO) as f32, g.height() / if fine { 500.0 } else { 50.0 })
    }
    fn words(&self, i: usize) -> String {
        let key = self.felt.curve[self.q].key[i] as usize;
        format!("{}, {}", note(key), label(self.q, self.shown(self.q, key)))
    }
}

fn note(key: usize) -> String {
    let name = ["C", "C sharp", "D", "D sharp", "E", "F", "F sharp", "G", "G sharp", "A", "A sharp", "B"][key % 12];
    format!("{name}{}", key / 12 - 1)
}

fn label(q: usize, v: f32) -> String {
    match q {
        0 if v.abs() < 0.5 => "0 dB".into(),
        0 => format!("{v:+.0} dB"),
        1 => format!("{v:.1}"),
        2 => format!("{v:.0} N"),
        _ => format!("{v:.1} mm"),
    }
}

#[derive(Default)]
pub struct FeltTab {
    pub edit: Felt,
    pub hand: Hand,
    read: Option<String>,
    shipped: Option<Box<PeFeltKeys>>,
    pub graph: Option<Rect>,
}

impl FeltTab {
    pub fn gone(&mut self) {
        if self.hand.drag.take().is_some() {
            self.read = None;
        }
    }

    pub fn show(&mut self, ui: &mut Ui, i: &Item, ids: &PeIds, scene: &Scene, out: &Shared) {
        if self.hand.drag.is_none() && self.read.as_ref() != Some(&scene.felt) {
            self.edit.read(&scene.felt);
            self.read = Some(scene.felt.clone());
        }
        if self.shipped != scene.felt_shipped {
            self.edit.ship(&scene.felt_shipped.as_deref().copied().unwrap_or_default());
            self.shipped.clone_from(&scene.felt_shipped);
        }
        if !self.edit.applies() {
            self.gone();
            let t = if scene.felt_unreadable { "The felt could not be read." } else { "reading the felt…" };
            ui.label(egui::RichText::new(t).color(look::DIM));
            return;
        }
        let mut did = Did::Nothing;
        let small = |t: &str| egui::RichText::new(t).size(13.0);
        ui.horizontal_wrapped(|ui| {
            ui.spacing_mut().item_spacing.x = 4.0;
            ui.spacing_mut().button_padding.x = 6.5;
            for (q, name) in NAMES.iter().enumerate() {
                if ui.add(egui::Button::new(small(name)).selected(self.edit.q == q)).clicked() && self.hand.drag.is_none() {
                    self.edit.q = q;
                    self.hand = Hand::default();
                }
            }
            ui.add_space(6.0);
            let s = ui.add(egui::Button::new(small("Original")).selected(scene.felt_original));
            if s.on_hover_text("Plays the felt as shipped, to compare").clicked() {
                out.edit(Edit::Press(ids.felt_original));
            }
            if ui.button(small("Reset")).on_hover_text("Takes every point of the four away").clicked() {
                self.edit.read("");
                self.hand = Hand::default();
                did = Did::Done;
            }
        });
        let w = ui.available_width().min(760.0);
        let (all, _) = ui.allocate_exact_size(vec2(w, (w * 0.5).clamp(110.0, 320.0) + 28.0), Sense::hover());
        let g = Rect::from_min_max(all.min + vec2(48.0, 8.0), all.max - vec2(8.0, 20.0));
        self.graph = Some(g);
        self.draw(ui, g, self.edit.q, true);
        let (_, hand) = self.hand.on(ui, g, i, &mut self.edit);
        if hand != Did::Nothing {
            did = hand;
        }
        for k in 0..self.edit.count() {
            let at = self.edit.at(g, k);
            if g.expand(6.0).contains(at) {
                dot(ui, at, self.hand.hot == Some(k));
            }
        }
        let (words, color) = if scene.building {
            ("measuring…", look::ACCENT_TEXT)
        } else {
            ("click: add a point · drag: move it · double-click: remove it", look::DIM)
        };
        ui.add(egui::Label::new(egui::RichText::new(words).small().color(color)).truncate());
        let across = if w >= 360.0 { 3 } else { 1 };
        let one = vec2((w - 8.0 * (across - 1) as f32) / across as f32, 70.0);
        let others: Vec<usize> = (0..4).filter(|q| *q != self.edit.q).collect();
        for part in others.chunks(across) {
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 8.0;
                for q in part {
                    let (r, _) = ui.allocate_exact_size(one, Sense::hover());
                    self.draw(ui, r, *q, false);
                }
            });
        }
        // measured for a few seconds: sent on the release alone
        if did == Did::Done {
            self.edit.refit();
            let text = self.edit.text();
            if self.read.as_ref() != Some(&text) {
                out.edit(Edit::State(format!("felt={text}")));
                self.read = Some(text);
            }
        }
    }

    /// quantity `q`: the shipped felt dashed (dotted where a key has no core, for its depth), the player's solid
    fn draw(&self, ui: &Ui, g: Rect, q: usize, large: bool) {
        let (e, p, small) = (&self.edit, ui.painter(), FontId::proportional(11.5));
        let line = Stroke::new(1.0, look::LINE);
        p.rect_filled(g, 0.0, look::PANEL);
        let (lo, hi) = e.range[q];
        for key in [21, 24, 36, 48, 60, 72, 84, 96, 108] {
            let x = e.place(g, q, key as f32, lo).x;
            p.vline(x, g.y_range(), line);
            if large && key != 24 {
                // C1 beside A0: one label there
                let (t, a) = match key {
                    21 => ("A0".into(), Align2::LEFT_TOP),
                    108 => ("C8".into(), Align2::RIGHT_TOP),
                    _ => (format!("C{}", key / 12 - 1), Align2::CENTER_TOP),
                };
                p.text(pos2(x, g.bottom() + 3.0), a, t, small.clone(), look::DIM);
            }
        }
        for v in [lo, 0.5 * (lo + hi), hi] {
            let y = e.place(g, q, 21.0, v).y;
            p.hline(g.x_range(), y, line);
            if large {
                p.text(pos2(g.left() - 5.0, y), Align2::RIGHT_CENTER, label(q, v), small.clone(), look::DIM);
            }
        }
        p.text(g.left_top() + vec2(7.0, 5.0), Align2::LEFT_TOP, if large { UNITS[q] } else { NAMES[q] }, small, look::DIM);
        let p = p.with_clip_rect(g.intersect(p.clip_rect()));
        let k = &e.shipped;
        for key in LO..HI {
            let dotted = q == 3 && k.core[key - LO] == 0;
            if if dotted { key % 2 } else { key / 2 % 2 } != 0 || k.hammer[key - LO] == 0 || k.hammer[key + 1 - LO] == 0 {
                continue;
            }
            let at = |key: usize| e.place(g, q, key as f32, e.as_shipped(q, key));
            p.line_segment([at(key), at(key + 1)], Stroke::new(1.5, look::DIM));
        }
        let stroke = Stroke::new(if large { 2.0 } else { 1.5 }, look::ACCENT_TEXT);
        let keys: Vec<usize> = (LO..=HI).collect();
        for part in keys.split(|key| k.hammer[key - LO] == 0) {
            p.add(Shape::line(part.iter().map(|key| e.place(g, q, *key as f32, e.shown(q, *key))).collect(), stroke));
        }
    }
}

#[cfg(test)]
pub mod tests {
    use super::*;

    /// 10 points a key
    const G: Rect = Rect { min: Pos2 { x: 100.0, y: 100.0 }, max: Pos2 { x: 970.0, y: 400.0 } };

    pub fn flat() -> PeFeltKeys {
        PeFeltKeys { hammer: [1; 88], f05: [2.0; 88], p: [2.2; 88], core_depth_mm: [1.0; 88], ..Default::default() }
    }
    fn new(q: usize) -> Felt {
        let mut e = Felt { q, ..Default::default() };
        e.ship(&flat());
        e
    }
    fn near(a: f32, b: f32, by: f32) {
        assert!((a - b).abs() < by, "{a} {b}");
    }

    #[test]
    fn felt_editor_adds_moves_and_removes_points() {
        let mut e = new(1);
        let at = |e: &Felt, k: f32, v: f32| e.place(G, 1, k, v);
        let p = at(&e, 60.3, 2.7);
        assert_eq!(e.add(G, p), Some(0));
        assert_eq!((e.count(), e.felt.curve[1].key[0]), (1, 60)); // a whole key
        near(e.felt.curve[1].bend[0], 0.5, 0.02);
        near(e.shown(1, 60), 2.7, 0.02);
        assert_eq!((e.as_shipped(1, 60), e.add(G, p)), (2.2, None)); // on a point's key
        let (a, b) = (at(&e, 40.0, 2.2), at(&e, 80.0, 2.2));
        assert_eq!((e.add(G, a), e.add(G, b)), (Some(0), Some(2)));
        let p = at(&e, 100.0, 3.0); // held between its neighbors' keys
        e.put(1, G, p);
        assert_eq!((e.felt.curve[1].key[1], e.near(G, p)), (79, None));
        assert_eq!(e.near(G, at(&e, 79.0, e.shown(1, 79))), Some(1));
        for k in 0..5 {
            let p = at(&e, 21.0 + k as f32, 2.2);
            e.add(G, p);
        }
        assert_eq!((e.count(), e.add(G, at(&new(1), 100.0, 2.2))), (8, None)); // a 9th
        assert!(e.remove(0) && e.count() == 7 && !e.remove(7));
        assert!([0, 2, 3].iter().all(|q| e.felt.curve[*q].n == 0));
    }

    #[test]
    fn felt_editor_ranges_refit_on_drop_only() {
        let mut e = new(2);
        assert_eq!(e.range[2], (0.0, 12.0));
        let p = e.place(G, 2, 50.0, 5.0);
        let i = e.add(G, p).unwrap();
        let p = e.place(G, 2, 50.0, 30.0); // above the graph
        e.put(i, G, p);
        near(e.shown(2, 50), 30.0, 0.05);
        assert_eq!(e.range[2].1, 12.0); // not while dragging
        assert!(e.refit());
        near(e.range[2].1, 32.0, 0.05);
        assert!(!e.refit());
        assert_eq!([e.range[0], e.range[1], e.range[3]], [(-12.0, 12.0), (0.0, 4.0), (0.0, 3.0)]);
    }

    #[test]
    fn felt_editor_stiffness_is_db_re_shipped() {
        let mut e = Felt::default();
        let mut k = flat();
        k.f05[30] = 7.0; // the detail from key to key stays under a bend
        e.ship(&k);
        assert!((LO..=HI).all(|key| e.as_shipped(0, key) == 0.0 && e.shown(0, key) == 0.0));
        let p = e.place(G, 0, 21.0, 6.0);
        e.add(G, p);
        near(e.shown(0, 51), 6.0, 0.05); // held beyond the point
        near(e.shown(0, 108), 6.0, 0.05);
    }

    #[test]
    fn felt_editor_reset_and_text() {
        let mut e = new(0);
        e.read("s:21=6,48=0;p:;c:60=3;d:");
        assert_eq!(e.text(), "s:21=6,48=0;p:;c:60=3;d:");
        e.read("");
        assert!(e.felt == PeFelt::default() && e.shown(2, 60) == 0.0);
    }

    #[test]
    fn felt_editor_a_point_stops_at_the_felt_s_limits() {
        let mut e = new(1);
        let p = e.place(G, 1, 60.0, 2.7);
        let i = e.add(G, p).unwrap();
        let p = e.place(G, 1, 60.0, 9.0);
        e.put(i, G, p);
        near(e.felt.curve[1].bend[0], 5.0 - 2.2, 1e-4);
        let p = e.place(G, 1, 40.0, -3.0);
        assert_eq!(e.add(G, p), Some(0));
        near(e.felt.curve[1].bend[0], 1.0 - 2.2, 1e-4);
        e.q = 0;
        let p = e.place(G, 0, 70.0, 40.0);
        e.add(G, p);
        near(e.felt.curve[0].bend[0], 24.0, 1e-3);
    }

    #[test]
    fn felt_editor_text_has_room_for_every_point() {
        let mut e = new(0);
        for c in &mut e.felt.curve {
            c.n = 8;
            c.key = std::array::from_fn(|i| 21 + 10 * i as u8);
            c.bend = std::array::from_fn(|i| -0.000123456789 * (i + 1) as f32);
        }
        let (t, before) = (e.text(), e.felt);
        assert!(t.len() > 512);
        e.read(&t);
        assert_eq!(e.felt, before);
    }

    #[test]
    fn felt_editor_applies_only_with_hammers() {
        let mut e = Felt::default();
        assert!(!e.applies());
        e.ship(&flat());
        assert!(e.applies());
        e.ship(&PeFeltKeys::default());
        assert!(!e.applies());
    }
}
