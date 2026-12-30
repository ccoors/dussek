//! Touch's velocity curve: its points within the engine's rules (`engine/src/velocity.rs`: 2–8 points at whole velocities
//! 1–127, the ends at in 1 and 127, in strictly rising, out not falling), and the notes that came in lately.

use crate::data::{Edit, Item, Scene, written};
use crate::points::{Did, Hand, MOST, Points, dot};
use crate::{Shared, look};
use dussek::ffi::{PeVelocityCurve, pe_velocity_curve_eval, pe_velocity_curve_format, pe_velocity_curve_parse};
use egui::{Align2, Color32, FontId, Pos2, Rect, Sense, Shape, Stroke, Ui, Vec2, pos2, vec2};
use std::collections::VecDeque;
use std::ffi::CString;

#[derive(Clone)]
pub struct Curve(pub PeVelocityCurve);

fn whole(v: f32, lo: u8, hi: u8) -> u8 {
    (v.round() as i32).clamp(lo as i32, (hi as i32).max(lo as i32)) as u8
}

impl Curve {
    pub fn read(text: &str) -> Self {
        let t = CString::new(text).unwrap_or_default();
        let mut c = PeVelocityCurve { n: 0, vin: [0; 8], vout: [0; 8] };
        unsafe { pe_velocity_curve_parse(t.as_ptr(), &mut c) }; // unreadable: straight
        Self(c)
    }
    pub fn text(&self) -> String {
        written(|b, n| unsafe { pe_velocity_curve_format(&self.0, b, n) })
    }
    fn played(&self, v: f32) -> f32 {
        unsafe { pe_velocity_curve_eval(&self.0, v) }
    }
    fn n(&self) -> usize {
        self.0.n as usize
    }
}

/// velocity (in, out) as a place in `g`: in 1 at its left, out 127 at its top
fn place(g: Rect, vin: f32, vout: f32) -> Pos2 {
    pos2(g.left() + (vin - 1.0) / 126.0 * g.width(), g.bottom() - (vout - 1.0) / 126.0 * g.height())
}

fn velocities(g: Rect, p: Pos2) -> (f32, f32) {
    (1.0 + (p.x - g.left()) / g.width().max(1.0) * 126.0, 1.0 + (g.bottom() - p.y) / g.height().max(1.0) * 126.0)
}

impl Points for Curve {
    fn count(&self) -> usize {
        self.n()
    }
    fn at(&self, g: Rect, i: usize) -> Pos2 {
        place(g, self.0.vin[i] as f32, self.0.vout[i] as f32)
    }
    fn add(&mut self, g: Rect, p: Pos2) -> Option<usize> {
        let (n, c) = (self.n(), &mut self.0);
        let (vin, vout) = velocities(g, p);
        let vin = whole(vin, 1, 127);
        let k = (1..n).find(|&k| c.vin[k] >= vin)?;
        if n >= MOST || vin <= c.vin[k - 1] || vin == c.vin[k] {
            return None;
        }
        let vout = whole(vout, c.vout[k - 1], c.vout[k]);
        c.vin.copy_within(k..n, k + 1);
        c.vout.copy_within(k..n, k + 1);
        (c.vin[k], c.vout[k]) = (vin, vout);
        c.n += 1;
        Some(k)
    }
    /// the ends up and down only
    fn put(&mut self, i: usize, g: Rect, p: Pos2) {
        let (last, c) = (self.n() - 1, &mut self.0);
        let (vin, vout) = velocities(g, p);
        if i != 0 && i != last {
            c.vin[i] = whole(vin, c.vin[i - 1] + 1, c.vin[i + 1] - 1);
        }
        let lo = if i == 0 { 1 } else { c.vout[i - 1] };
        let hi = if i == last { 127 } else { c.vout[i + 1] };
        c.vout[i] = whole(vout, lo, hi);
    }
    fn remove(&mut self, i: usize) -> bool {
        let (n, c) = (self.n(), &mut self.0);
        if i == 0 || i + 1 >= n {
            return false;
        }
        c.vin.copy_within(i + 1..n, i);
        c.vout.copy_within(i + 1..n, i);
        c.n -= 1;
        (c.vin[n - 1], c.vout[n - 1]) = (0, 0);
        true
    }
    fn step(&self, g: Rect, _: bool) -> Vec2 {
        g.size() / 126.0
    }
    fn words(&self, i: usize) -> String {
        format!("{} is played {}", self.0.vin[i], self.0.vout[i])
    }
}

/// the incoming notes: dots that fade, and bars of where the last 30 s fell
#[derive(Default)]
pub struct History(VecDeque<(u8, f64)>);

pub const FADE: f64 = 4.0;
pub const WINDOW: f64 = 30.0;
pub const BINS: usize = 32;

impl History {
    pub fn add(&mut self, velocity: u8, t: f64) {
        if velocity > 0 {
            self.0.push_back((velocity.min(127), t));
        }
        while self.0.front().is_some_and(|n| t - n.1 > WINDOW) {
            self.0.pop_front();
        }
    }
    /// oldest first: the velocity and how much is left of it, 1 → 0
    pub fn dots(&self, t: f64) -> Vec<(u8, f32)> {
        self.0.iter().filter(|n| (0.0..FADE).contains(&(t - n.1))).map(|n| (n.0, (1.0 - (t - n.1) / FADE) as f32)).collect()
    }
    /// the fullest is 1
    pub fn bars(&self, t: f64) -> [f32; BINS] {
        let mut b = [0.0; BINS];
        for n in self.0.iter().filter(|n| t - n.1 <= WINDOW) {
            b[((n.0 as usize - 1) * BINS / 127).min(BINS - 1)] += 1.0;
        }
        let top = b.iter().copied().fold(0.0, f32::max);
        if top > 0.0 { b.map(|v| v / top) } else { b }
    }
    pub fn clear(&mut self) {
        self.0.clear();
    }
    pub fn fading(&self, t: f64) -> bool {
        self.0.back().is_some_and(|n| t - n.1 < FADE)
    }
}

/// the curve as the page holds it
pub struct Touch {
    pub curve: Curve,
    pub hand: Hand,
    pub notes: History,
    /// the text the curve was read from
    read: Option<String>,
    pub graph: Rect,
}

impl Default for Touch {
    fn default() -> Self {
        Self { curve: Curve::read(""), hand: Hand::default(), notes: History::default(), read: None, graph: Rect::NOTHING }
    }
}

impl Touch {
    /// the point in hand is let go without its graph
    pub fn gone(&mut self) {
        if self.hand.drag.take().is_some() {
            self.read = None;
        }
    }

    pub fn show(&mut self, ui: &mut Ui, i: &Item, scene: &Scene, out: &Shared) {
        if self.hand.drag.is_none() && self.read.as_ref() != Some(&scene.curve) {
            self.curve = Curve::read(&scene.curve);
            self.read = Some(scene.curve.clone());
        }
        ui.add_space(6.0);
        let mut did = Did::Nothing;
        ui.horizontal(|ui| {
            ui.label(egui::RichText::new(&i.name).strong().color(look::DIM));
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                if ui.button("Reset curve").clicked() {
                    self.curve = Curve::read("");
                    self.hand.drag = None;
                    did = Did::Done;
                }
            });
        });
        let small = FontId::proportional(11.5);
        let w = ui.available_width().min(620.0);
        let h = (w * 0.6).clamp(120.0, 320.0);
        let (all, _) = ui.allocate_exact_size(vec2(w, h + 28.0), Sense::hover());
        let g = Rect::from_min_max(all.min + vec2(30.0, 8.0), all.max - vec2(8.0, 20.0));
        self.graph = g;
        let p = ui.painter().clone();
        p.rect_filled(g, 0.0, look::PANEL);
        for v in [1.0, 32.0, 64.0, 96.0, 127.0] {
            let at = place(g, v, v);
            p.vline(at.x, g.y_range(), Stroke::new(1.0, look::LINE));
            p.hline(g.x_range(), at.y, Stroke::new(1.0, look::LINE));
            p.text(pos2(at.x, g.bottom() + 3.0), Align2::CENTER_TOP, v, small.clone(), look::DIM);
            p.text(pos2(g.left() - 5.0, at.y), Align2::RIGHT_CENTER, v, small.clone(), look::DIM);
        }
        p.text(g.left_top() + vec2(7.0, 5.0), Align2::LEFT_TOP, "velocity played", small.clone(), look::DIM);
        p.text(g.right_bottom() - vec2(7.0, 5.0), Align2::RIGHT_BOTTOM, "velocity in", small.clone(), look::DIM);
        p.extend(Shape::dashed_line(&[g.left_bottom(), g.right_top()], Stroke::new(1.0, look::DIM), 5.0, 5.0));

        let (_, hand) = self.hand.on(ui, g, i, &mut self.curve);
        if hand != Did::Nothing {
            did = hand;
        }
        let line = (0..=g.width() as i32).map(|x| 1.0 + 126.0 * x as f32 / g.width()).map(|v| place(g, v, self.curve.played(v)));
        p.add(Shape::line(line.collect(), Stroke::new(2.0, look::ACCENT_TEXT)));
        let t = ui.input(|n| n.time);
        for (v, left) in self.notes.dots(t) {
            let v = v as f32;
            p.circle_filled(place(g, v, self.curve.played(v)), 4.0, look::ACCENT.gamma_multiply(left));
        }
        for k in 0..self.curve.n() {
            dot(ui, self.curve.at(g, k), self.hand.hot == Some(k));
        }
        self.bars(ui, g.x_range(), t, small);

        // sent while it is dragged: it costs the engine nothing
        if did != Did::Nothing {
            let text = self.curve.text();
            if self.read.as_ref() != Some(&text) {
                out.edit(Edit::State(format!("velocity_curve={text}")));
                self.read = Some(text);
            }
        }
        // the dots fade, the bars age
        if self.notes.fading(t) {
            ui.ctx().request_repaint_after_secs(1.0 / 30.0);
        } else if self.notes.bars(t).iter().any(|b| *b > 0.0) {
            ui.ctx().request_repaint_after_secs(1.0);
        }
    }

    fn bars(&mut self, ui: &mut Ui, x: egui::Rangef, t: f64, small: FontId) {
        let (all, s) = ui.allocate_exact_size(vec2(ui.available_width().min(620.0), 48.0), Sense::click());
        let r = Rect::from_x_y_ranges(x, all.top()..=all.top() + 30.0);
        let p = ui.painter();
        p.rect_filled(r, 0.0, look::PANEL);
        let w = r.width() / BINS as f32;
        for (k, b) in self.notes.bars(t).into_iter().enumerate().filter(|(_, b)| *b > 0.0) {
            let left = r.left() + k as f32 * w;
            let c: Color32 = look::ACCENT.gamma_multiply(0.7);
            p.rect_filled(Rect::from_min_max(pos2(left + 0.5, r.bottom() - r.height() * b), pos2(left + w - 0.5, r.bottom())), 0.0, c);
        }
        p.text(r.left_bottom() + vec2(0.0, 3.0), Align2::LEFT_TOP, "recent notes, last 30 s (double-click: clear)", small, look::DIM);
        s.widget_info(|| egui::WidgetInfo::labeled(egui::Role::Button, true, "Recent notes: clear"));
        if s.double_clicked() || s.has_focus() && s.clicked() && !ui.input(|n| n.pointer.any_released()) {
            self.notes.clear();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const G: Rect = Rect { min: Pos2::ZERO, max: Pos2 { x: 252.0, y: 252.0 } };

    #[test]
    fn graph_mapping_round_trips() {
        let g = Rect::from_min_size(pos2(10.0, 20.0), vec2(300.0, 200.0));
        for v in [1.0, 64.0, 127.0] {
            let (a, b) = velocities(g, place(g, v, v));
            assert!((a - v).abs() < 1e-3 && (b - v).abs() < 1e-3);
        }
        assert!(place(g, 127.0, 127.0).distance(pos2(310.0, 20.0)) < 1e-3);
    }

    #[test]
    fn curve_edit_adds_moves_and_removes_points() {
        let at = |a, b| place(G, a, b);
        let mut e = Curve::read("");
        assert_eq!(e.n(), 2);
        let p = at(64.0, 90.0);
        assert_eq!(e.add(G, p), Some(1));
        assert_eq!((e.n(), e.0.vin[1], e.0.vout[1]), (3, 64, 90));
        assert_eq!(e.near(G, p + vec2(3.0, -3.0)), Some(1));
        assert_eq!(e.near(G, p + vec2(20.0, 0.0)), None);
        e.put(0, G, at(30.0, 40.0)); // the bottom end: up and down only
        assert_eq!((e.0.vin[0], e.0.vout[0]), (1, 40));
        e.put(1, G, at(127.0, 100.0)); // past the top end's in: one short of it
        assert_eq!((e.0.vin[1], e.0.vout[1]), (126, 100));
        e.put(1, G, at(64.0, 10.0)); // below the bottom end's out: held at it
        assert_eq!((e.0.vin[1], e.0.vout[1]), (64, 40));
        assert!(!e.remove(0) && !e.remove(2));
        for v in [10.0, 20.0, 30.0, 40.0, 80.0] {
            assert!(e.add(G, at(v, 64.0)).is_some());
        }
        assert_eq!(e.n(), 8);
        assert_eq!(e.add(G, at(100.0, 110.0)), None); // the 9th
        assert_eq!(Curve::read(&e.text()).0, e.0);
        assert!(e.remove(3) && e.n() == 7);
        // outside the band the curve may take there: in at the band's edge
        let mut f = Curve::read("");
        assert_eq!(f.add(G, at(64.0, 120.0)), Some(1));
        assert_eq!(f.add(G, at(32.0, 1.0)), Some(1));
        assert_eq!((f.0.vin[1], f.0.vout[1]), (32, 1));
        assert_eq!(f.add(G, at(100.0, 2.0)), Some(3));
        assert_eq!((f.0.vout[3], f.near(G, at(100.0, 2.0))), (120, None));
        // on an end's in, on a point's
        assert_eq!((f.add(G, at(1.0, 60.0)), f.add(G, at(127.0, 60.0)), f.add(G, at(64.0, 60.0))), (None, None, None));
    }

    #[test]
    fn note_history_fades_dots_and_counts_bars() {
        let mut h = History::default();
        h.add(20, 0.0);
        h.add(100, 3.0);
        h.add(0, 3.0); // a release
        let d = h.dots(3.5);
        assert!(d.len() == 2 && d[0].0 == 20 && d[1].0 == 100 && d[0].1 > 0.0 && d[0].1 < d[1].1, "{d:?}");
        assert_eq!(h.dots(5.0).iter().map(|d| d.0).collect::<Vec<_>>(), [100]);
        let b = h.bars(10.0);
        assert_eq!((b.iter().filter(|v| **v == 1.0).count(), b.iter().filter(|v| **v == 0.0).count()), (2, BINS - 2));
        assert_eq!(h.bars(40.0), [0.0; BINS]);
        h.add(64, 41.0);
        h.clear();
        assert!(h.dots(41.5).is_empty() && !h.fading(41.5) && h.bars(41.5) == [0.0; BINS]);
    }
}
