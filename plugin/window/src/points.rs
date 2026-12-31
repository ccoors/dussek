//! Points on a graph under the hand or the keyboard: what the velocity curve and the felt share.

use crate::data::Item;
use crate::widgets::{button, tip};
use crate::look;
use egui::accesskit::Role;
use egui::{Key, Pos2, Rect, Response, Sense, Ui, Vec2, vec2};

pub const HIT: f32 = 8.0;
pub const MOST: usize = 8;

pub trait Points {
    fn count(&self) -> usize;
    fn at(&self, g: Rect, i: usize) -> Pos2;
    /// a point at `p`: its index, or none added
    fn add(&mut self, g: Rect, p: Pos2) -> Option<usize>;
    /// point `i` towards `p`, as far as the rules let it
    fn put(&mut self, i: usize, g: Rect, p: Pos2);
    fn remove(&mut self, i: usize) -> bool;
    /// how far an arrow moves a point (Shift: finer)
    fn step(&self, g: Rect, fine: bool) -> Vec2;
    /// a point as a screen reader says it
    fn words(&self, i: usize) -> String;

    /// the point at `p`, the nearest
    fn near(&self, g: Rect, p: Pos2) -> Option<usize> {
        let d = |i: &usize| self.at(g, *i).distance(p);
        (0..self.count()).filter(|i| d(i) <= HIT).min_by(|a, b| d(a).total_cmp(&d(b)))
    }
}

#[derive(Default)]
pub struct Hand {
    pub drag: Option<usize>,
    /// the point pressed last, and when
    click: Option<(usize, f64)>,
    pub hot: Option<usize>,
}

#[derive(PartialEq, Debug)]
pub enum Did {
    Nothing,
    /// a point is in hand and has moved
    Moved,
    Done,
}

impl Hand {
    /// the hand on the graph `g`; drawing it is the caller's
    pub fn on(&mut self, ui: &mut Ui, g: Rect, i: &Item, points: &mut impl Points) -> (Response, Did) {
        let s = ui.interact(g.expand(HIT), ui.scope_id().with(("graph", i.id)), Sense::CLICK | Sense::DRAG);
        let mut did = Did::Nothing;
        let (pressed, up, last, now) = ui.input(|n| (button(n, true), button(n, false), n.pointer.interact_pos(), n.time));
        let (down, moved) = ui.input(|n| (n.pointer.primary_down(), n.events.iter().any(|e| matches!(e, egui::Event::PointerMoved(_)))));
        if let Some(p) = self.drag {
            // let go where the button came up
            if let Some(to) = up.or(last).filter(|_| moved) {
                let before = points.at(g, p);
                points.put(p, g, to);
                if points.at(g, p) != before {
                    did = Did::Moved;
                }
            }
            if up.is_some() || !down {
                self.drag = None;
                did = Did::Done;
            }
        } else if let Some(p) = pressed.filter(|p| (s.is_pointer_button_down_on() || s.clicked()) && s.interact_rect.contains(*p)) {
            did = self.press(g, p, now, points);
            if !down && self.drag.take().is_some() {
                did = Did::Done;
            }
        }
        for k in 0..points.count() {
            if self.keys(ui, g, k, i, points) {
                did = Did::Done;
                break;
            }
        }
        self.hot = self.drag.or_else(|| s.hover_pos().and_then(|p| points.near(g, p)));
        (if self.drag.is_none() { tip(s, i) } else { s }, did)
    }

    fn press(&mut self, g: Rect, p: Pos2, now: f64, points: &mut impl Points) -> Did {
        let at = points.near(g, p);
        let twice = at.is_some() && self.click.take().is_some_and(|(k, t)| Some(k) == at && now - t < 0.4);
        if let Some(k) = at.filter(|_| twice) {
            return if points.remove(k) { Did::Done } else { Did::Nothing };
        }
        self.drag = at.or_else(|| points.add(g, p)); // a new one is dragged from where the rules put it
        self.click = self.drag.map(|k| (k, now));
        if at.is_none() && self.drag.is_some() { Did::Moved } else { Did::Nothing }
    }

    /// a point has the keyboard: the arrows move it, Delete takes it away
    fn keys(&mut self, ui: &mut Ui, g: Rect, k: usize, i: &Item, points: &mut impl Points) -> bool {
        let at = points.at(g, k);
        let s = ui.interact(Rect::from_center_size(at, vec2(2.0 * HIT, 2.0 * HIT)), ui.scope_id().with(("point", i.id, k)), Sense::focusable_noninteractive());
        ui.ctx().accesskit_node_builder(s.id, |n| {
            n.set_role(Role::Slider);
            n.set_orientation(egui::accesskit::Orientation::Horizontal);
            n.set_label(format!("{}, point {}", i.name, k + 1));
            n.set_value(points.words(k));
        });
        if !s.has_focus() {
            return false;
        }
        ui.memory_mut(|m| m.set_focus_lock_filter(s.id, egui::EventFilter { horizontal_arrows: true, vertical_arrows: true, ..Default::default() }));
        ui.painter().circle_stroke(at, 9.0, egui::Stroke::new(1.5, look::ACCENT_TEXT));
        let (by, fine, gone) = ui.input(|n| {
            let c = |k| n.num_presses(k) as f32;
            let by = vec2(c(Key::ArrowRight) - c(Key::ArrowLeft), c(Key::ArrowDown) - c(Key::ArrowUp));
            (by, n.modifiers.shift, n.key_pressed(Key::Delete) || n.key_pressed(Key::Backspace))
        });
        if gone {
            return points.remove(k);
        }
        if by == Vec2::ZERO || self.drag.is_some() {
            return false;
        }
        points.put(k, g, at + by * points.step(g, fine));
        points.at(g, k) != at
    }
}

/// a point as drawn
pub fn dot(ui: &Ui, p: Pos2, hot: bool) {
    ui.painter().circle_filled(p, if hot { 6.0 } else { 4.5 }, look::TEXT);
}
