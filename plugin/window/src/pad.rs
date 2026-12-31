//! The morph's pad: every instrument a corner, the point the mix.

use crate::data::{Edit, Item, PeIds, Scene};
use crate::widgets::{button, tip};
use crate::{Shared, look};
use egui::accesskit::Role;
use egui::{Align2, FontId, Key, Pos2, Rect, Sense, Stroke, Ui, Vec2, pos2, vec2};

/// corner `i` of `n` in the plane, y up: the main instrument at the top, the others clockwise
fn corner(n: usize, i: usize) -> Vec2 {
    if n == 2 {
        return vec2(0.0, if i == 0 { 1.0 } else { -1.0 });
    }
    let a = std::f64::consts::FRAC_PI_2 - std::f64::consts::TAU * i as f64 / n.max(1) as f64;
    vec2(a.cos() as f32, a.sin() as f32)
}

/// the point nearest to `p` in the shape (`Morph.cpp`'s `morphClamp`)
fn held(n: usize, p: Vec2) -> Vec2 {
    if !p.is_finite() {
        return corner(n.max(1), 0);
    }
    if n < 2 {
        return p;
    }
    let side = |i: usize| (corner(n, i), corner(n, (i + 1) % n));
    let turn = |(a, b): (Vec2, Vec2)| (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    if n > 2 && (0..n).all(|i| turn(side(i)) <= 0.0) {
        return p;
    }
    let on = |(a, b): (Vec2, Vec2)| a + (b - a) * ((p - a).dot(b - a) / (b - a).length_sq()).clamp(0.0, 1.0);
    (0..n).map(|i| on(side(i))).min_by(|a, b| (*a - p).length_sq().total_cmp(&(*b - p).length_sq())).unwrap()
}

/// at most 14 characters
fn short(name: &str) -> String {
    if name.chars().count() <= 14 { name.into() } else { name.chars().take(13).chain(['…']).collect() }
}

pub struct Pad {
    drag: bool,
    shown: bool,
    pub rect: Rect,
}

impl Default for Pad {
    fn default() -> Self {
        Self { drag: false, shown: false, rect: Rect::NOTHING }
    }
}

fn each(ids: &PeIds, out: &Shared, e: fn(u32) -> Edit) {
    [ids.morph_x, ids.morph_y].into_iter().for_each(|i| out.edit(e(i)));
}

impl Pad {
    /// after the page: a drag whose pad is gone ends
    pub fn done(&mut self, ids: &PeIds, out: &Shared) {
        if !std::mem::take(&mut self.shown) {
            self.end(ids, out);
        }
    }

    pub fn end(&mut self, ids: &PeIds, out: &Shared) {
        if std::mem::take(&mut self.drag) {
            each(ids, out, Edit::End);
        }
    }

    /// the pad's response, for its menu
    pub fn show(&mut self, ui: &mut Ui, i: &Item, ids: &PeIds, scene: &Scene, out: &Shared) -> egui::Response {
        ui.add_space(8.0);
        self.shown = true;
        let side = ui.available_width().min(320.0);
        let (r, s) = ui.allocate_exact_size(vec2(side, side), Sense::CLICK | Sense::DRAG | Sense::FOCUSABLE);
        self.rect = r;
        let n = scene.morph.len();
        let radius = (side / 2.0 - 34.0).max(1.0);
        let place = |v: Vec2| r.center() + radius * vec2(v.x, -v.y);
        let plane = |p: Pos2| vec2(p.x - r.center().x, r.center().y - p.y) / radius;
        let now = Vec2::from(scene.morph_at);
        let mut at = held(n, now);
        let mut put = |p: Vec2| {
            let q = held(n, p);
            if q != now {
                // y last: the plugin moves the point once it has both
                out.edit(Edit::Value(ids.morph_x, q.x));
                out.edit(Edit::Value(ids.morph_y, q.y));
            }
            at = q;
        };

        let (pressed, up, last, down) = ui.input(|n| (button(n, true), button(n, false), n.pointer.interact_pos(), n.pointer.primary_down()));
        let moved = ui.input(|n| n.events.iter().any(|e| matches!(e, egui::Event::PointerMoved(_))));
        if self.drag {
            if let Some(p) = up.or(last).filter(|_| moved) {
                put(plane(p));
            }
        } else if let Some(p) = pressed.filter(|p| n > 1 && (s.is_pointer_button_down_on() || s.clicked()) && r.contains(*p)) {
            self.drag = true;
            each(ids, out, Edit::Begin);
            put(plane(p));
        }
        if self.drag && (up.is_some() || !down) {
            self.drag = false;
            each(ids, out, Edit::End);
        }
        if s.has_focus() && n > 1 {
            ui.memory_mut(|m| m.set_focus_lock_filter(s.id, egui::EventFilter { horizontal_arrows: true, vertical_arrows: true, ..Default::default() }));
            let (by, fine) = ui.input(|n| {
                let c = |k| n.num_presses(k) as f32;
                (vec2(c(Key::ArrowRight) - c(Key::ArrowLeft), c(Key::ArrowUp) - c(Key::ArrowDown)), n.modifiers.shift)
            });
            if by != Vec2::ZERO && !self.drag {
                each(ids, out, Edit::Begin);
                put(held(n, now) + by * if fine { 0.01 } else { 0.05 });
                each(ids, out, Edit::End);
            }
        }

        let words: Vec<String> = scene.morph.iter().map(|(name, w)| format!("{name} {:.0} %", w * 100.0)).collect();
        ui.ctx().accesskit_node_builder(s.id, |b| {
            b.set_role(Role::Slider);
            b.set_orientation(egui::accesskit::Orientation::Horizontal);
            b.set_label(i.name.as_str());
            b.set_value(words.join(", "));
            b.set_description(i.tip.as_str());
        });
        let (p, small) = (ui.painter(), FontId::proportional(12.0));
        let frame = if i.waiting || s.has_focus() { look::ACCENT_TEXT } else if self.drag || s.hovered() { look::LINE } else { look::PANEL };
        p.rect(r, 5.0, look::PANEL, Stroke::new(1.0, frame), egui::StrokeKind::Inside);
        if n < 2 {
            let t = ui.put(r, egui::Label::new(egui::RichText::new("Add an instrument to morph").color(look::DIM)));
            return s | t;
        }
        for k in 0..if n == 2 { 1 } else { n } {
            p.line_segment([place(corner(n, k)), place(corner(n, (k + 1) % n))], Stroke::new(1.5, look::MARKER));
        }
        for (k, (name, _)) in scene.morph.iter().enumerate() {
            let u = corner(n, k);
            let c = place(u);
            p.circle_filled(c, 3.0, look::MARKER);
            // over its corner, under it for the lower ones, inside the pad
            let text = p.layout_no_wrap(short(name), small.clone(), if k == 0 { look::TEXT } else { look::DIM });
            let half = text.size() / 2.0;
            let room = r.shrink(4.0);
            let x = c.x.max(room.left() + half.x).min(room.right() - half.x);
            let y = (c.y + if u.y >= -0.3 { -14.0 } else { 14.0 }).max(room.top() + half.y).min(room.bottom() - half.y);
            p.galley(pos2(x, y) - half, text, look::TEXT);
        }
        p.circle_filled(place(at), if self.drag { 7.0 } else { 6.0 }, if self.drag { look::ACCENT_TEXT } else { look::ACCENT });
        let below = if i.waiting { Some("waiting for MIDI…") } else { scene.building.then_some("building…") };
        if let Some(t) = below {
            p.text(r.left_top() + vec2(8.0, 6.0), Align2::LEFT_TOP, t, small, look::ACCENT_TEXT);
        }
        if self.drag { s } else { tip(s, i) }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_point_is_held_as_the_plugin_holds_it() {
        for n in 2..=5 {
            let inside = |v: Vec2| (0..n).all(|i| {
                let (a, b) = (corner(n, i), corner(n, (i + 1) % n));
                (b.x - a.x) * (v.y - a.y) - (b.y - a.y) * (v.x - a.x) < 1e-4
            });
            for (x, y) in (-15..=15).flat_map(|x| (-15..=15).map(move |y| (x as f32 / 10.0, y as f32 / 10.0))) {
                let q = held(n, vec2(x, y));
                assert!(inside(q) && (held(n, q) - q).length() < 1e-5, "{n} {q}");
                assert!(n == 2 || !inside(vec2(x, y)) || (q - vec2(x, y)).length() < 1e-4);
                // none of the corners is nearer
                assert!((0..n).all(|i| (corner(n, i) - vec2(x, y)).length() >= (q - vec2(x, y)).length() - 1e-5));
            }
            for p in [vec2(f32::NAN, 0.0), vec2(0.0, f32::NAN), vec2(f32::INFINITY, f32::NEG_INFINITY)] {
                assert_eq!(held(n, p), corner(n, 0));
            }
        }
        assert_eq!(held(2, vec2(0.7, 0.25)), vec2(0.0, 0.25));
        assert!(corner(4, 1).x > 0.5); // clockwise: the second to the right
        assert!((corner(3, 0) - vec2(0.0, 1.0)).length() < 1e-6);
    }

    #[test]
    fn a_corner_label_is_cut_between_characters() {
        assert_eq!(short("Fourteen chars"), "Fourteen chars");
        assert_eq!(short("Fifteen chars!!"), "Fifteen chars…");
        assert_eq!(short("Đàn tranh très longue"), "Đàn tranh trè…");
    }
}
