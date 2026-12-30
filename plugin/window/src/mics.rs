//! The microphones around the instrument, from above and from the front: where they stand and point, and the hand that
//! moves them. The geometry is the engine's.

use crate::data::{Edit, PeIds, Scene};
use crate::widgets::button;
use crate::{Shared, look};
use dussek::ffi::{PeBellPose, PeMicGeometry, PeMicSetup, PeMuteOutline, pe_mic_clamp, pe_mic_geometry, pe_mute_outline};
use egui::epaint::{Mesh, PathStroke};
use egui::{Align2, Color32, FontId, Pos2, Rect, Sense, Shape, Stroke, Ui, Vec2, pos2, vec2};

/// the band at a view's foot its caption stands in, kept clear of the drawing
pub const CAPTION: f32 = 18.0;
/// an aim arrow's length
pub const AIM: f32 = 18.0;
/// `mic_position` of the free pair
pub const CUSTOM: u32 = 5;

/// what the microphone parameters say
#[derive(Clone, PartialEq, Debug, Default)]
pub struct Pair {
    pub position: u32,
    pub distance: f32,
    pub spacing_cm: f32,
    pub setup: PeMicSetup,
}

impl Pair {
    /// parameter `id` set; false where it is another's
    pub fn put(&mut self, ids: &PeIds, id: u32, v: f32) -> bool {
        let part = |first: u32| id.checked_sub(first).filter(|k| *k < 6).map(|k| ((k / 3) as usize, (k % 3) as usize));
        if id == ids.mic_position {
            self.position = v.round() as u32;
        } else if id == ids.mic_distance {
            self.distance = v;
        } else if id == ids.mic_spacing {
            self.spacing_cm = v;
        } else if id == ids.mic_wall {
            self.setup.wall = v as f64;
        } else if let Some((i, k)) = part(ids.mic_lx) {
            self.setup.pos[i][k] = v as f64;
        } else if let Some((i, k)) = part(ids.mic_l_pattern) {
            match k {
                0 => self.setup.pattern[i] = v as f64 / 100.0,
                1 => self.setup.yaw[i] = v as f64,
                _ => self.setup.pitch[i] = v as f64,
            }
        } else {
            return false;
        }
        true
    }
}

pub fn geometry(body: u32, bell: &PeBellPose, lid: f32, p: &Pair) -> Option<Box<PeMicGeometry>> {
    // SAFETY: numbers alone, and only read where the engine has filled it
    let mut g: Box<PeMicGeometry> = Box::new(unsafe { std::mem::zeroed() });
    let (spacing, distance) = (p.spacing_cm as f64 / 100.0, p.distance as f64);
    unsafe { pe_mic_geometry(body, bell, p.position, spacing, distance, lid as f64, &p.setup, &mut *g) }.then_some(g)
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum View {
    Top,
    /// from the front; the harps' from the side
    Front,
}
use View::*;

const VIEWS: [View; 2] = [Top, Front];

fn across(g: &PeMicGeometry) -> usize {
    (g.front_axis == 1) as usize
}

/// a point's place in a view: from above (x, y), from the front (x, z), from the side (y, z)
pub fn ab(g: &PeMicGeometry, v: View, p: &[f64; 3]) -> [f64; 2] {
    if v == Top { [p[0], p[1]] } else { [p[across(g)], p[2]] }
}

fn top_outline(g: &PeMicGeometry) -> &[[f64; 2]] {
    &g.case_top[..g.case_top_count as usize]
}
fn front_outline(g: &PeMicGeometry) -> &[[f64; 2]] {
    &g.outline_front[..g.outline_front_count as usize]
}

/// meters to points; both views have up as up (from above: the keys at the foot)
#[derive(Clone, Copy)]
pub struct Fit {
    pub scale: f64,
    pub at: Pos2,
    pub bounds: Rect,
}

impl Fit {
    /// the whole drawing in `r`, above the caption's band
    pub fn of(g: &PeMicGeometry, v: View, r: Rect) -> Self {
        let mut c = [[f64::MAX, f64::MIN]; 2];
        let add = |c: &mut [[f64; 2]; 2], p: [f64; 2]| {
            if p[0].is_finite() && p[1].is_finite() {
                (0..2).for_each(|k| c[k] = [c[k][0].min(p[k]), c[k][1].max(p[k])]);
            }
        };
        let middle = |c: &[[f64; 2]; 2]| [(c[0][0] + c[0][1]) / 2.0, (c[1][0] + c[1][1]) / 2.0];
        if v == Top {
            top_outline(g).iter().for_each(|p| add(&mut c, *p));
            add(&mut c, [g.keys_top[0], g.keys_top[1]]);
            add(&mut c, [0.0, g.wall_y]);
        } else {
            if g.outline_front_count > 0 {
                front_outline(g).iter().for_each(|p| add(&mut c, *p));
            } else {
                add(&mut c, [g.case_front[0], g.case_front[1]]);
                add(&mut c, [g.case_front[2], g.case_front[3]]);
            }
            add(&mut c, g.lid_front[1]);
            add(&mut c, [0.0, g.floor_z]);
        }
        if g.has_pair != 0 {
            g.mics.iter().for_each(|m| add(&mut c, ab(g, v, m)));
        }
        if v == Top {
            // the other positions within 5 m; one farther off (a bell's Audience, 6 m) would shrink the rest to a few
            // pixels: it waits at the edge (`marker`)
            let m = middle(&c);
            for p in g.markers[1..].iter().filter(|p| (p[0] - m[0]).hypot(p[1] - m[1]) <= 5.0) {
                add(&mut c, *p);
            }
        }
        let size = c.map(|c| (c[1] - c[0]).max(0.1));
        let h = (r.height() - CAPTION).max(1.0);
        let scale = ((r.width() as f64 / size[0]).min(h as f64 / size[1]) * 0.84).max(1e-3);
        let m = middle(&c);
        let at = pos2((r.center().x as f64 - m[0] * scale) as f32, (r.top() as f64 + h as f64 / 2.0 + m[1] * scale) as f32);
        Self { scale, at, bounds: r }
    }
    pub fn screen(&self, p: [f64; 2]) -> Pos2 {
        pos2((self.at.x as f64 + p[0] * self.scale) as f32, (self.at.y as f64 - p[1] * self.scale) as f32)
    }
    pub fn world(&self, p: Pos2) -> [f64; 2] {
        [(p.x - self.at.x) as f64 / self.scale, (self.at.y - p.y) as f64 / self.scale]
    }
    /// the same picture where the view is now
    fn moved(mut self, r: Rect) -> Self {
        self.at += r.min - self.bounds.min;
        self.bounds = r;
        self
    }
}

/// the nearest; of two in one place the one drawn on top
fn nearest(p: Pos2, radius: f32, points: impl Iterator<Item = (usize, Pos2)>) -> Option<usize> {
    points.map(|(i, q)| (i, q.distance(p))).filter(|(_, d)| *d <= radius).reduce(|a, b| if b.1 <= a.1 { b } else { a }).map(|(i, _)| i)
}

fn microphones(g: &PeMicGeometry) -> std::ops::Range<usize> {
    if g.has_pair != 0 { 0..2 } else { 0..0 }
}

pub fn mic_at(g: &PeMicGeometry, t: &Fit, v: View, p: Pos2, radius: f32) -> Option<usize> {
    nearest(p, radius, microphones(g).map(|i| (i, t.screen(ab(g, v, &g.mics[i])))))
}

/// the arrow whose tip is at `p`; an omni has none
pub fn aim_at(g: &PeMicGeometry, t: &Fit, v: View, p: Pos2, radius: f32) -> Option<usize> {
    nearest(p, radius, microphones(g).filter(|i| g.pattern[*i] > 0.0).map(|i| (i, aim_tip(g, t, v, i))))
}

/// another position's marker at `p` (from above; the current one is not drawn)
pub fn marker_at(g: &PeMicGeometry, t: &Fit, p: Pos2, radius: f32, current: u32) -> Option<u32> {
    nearest(p, radius, (1..5).filter(|i| *i as u32 != current).map(|i| (i, marker(g, t, i)))).map(|i| i as u32)
}

/// position `i`'s marker from above: at its place, or at the view's edge toward it where the framing left it out
pub fn marker(g: &PeMicGeometry, t: &Fit, i: usize) -> Pos2 {
    const INSET: f32 = 10.0;
    let (s, r) = (t.screen(g.markers[i]), t.bounds);
    let room = r.with_max_y(r.bottom() - CAPTION);
    if r.width() <= 2.0 * INSET || room.contains(s) {
        return s;
    }
    let inner = r.with_max_y(r.top() + (r.height() - CAPTION).max(2.0 * INSET)).shrink(INSET);
    let (c, d) = (inner.center(), s - inner.center());
    let k = |d: f32, half: f32| if d.abs() > 1e-6 { half / d.abs() } else { 1.0 };
    c + d * k(d.x, inner.width() / 2.0).min(k(d.y, inner.height() / 2.0)).min(1.0)
}

/// where a microphone's letter goes: L left of its dot (−1), R right of it (1), under it (0) where that leaves the view
pub fn letter(dot: Pos2, which: usize, view: Rect) -> (Pos2, i32) {
    const GAP: f32 = 10.0;
    const LETTER: f32 = 8.0;
    let side = if which == 0 { -1 } else { 1 };
    let x = dot.x + side as f32 * GAP;
    if view.x_range().contains(x + side as f32 * LETTER) {
        return (pos2(x, dot.y), side);
    }
    (pos2(dot.x.max(view.left() + LETTER / 2.0).min(view.right() - LETTER / 2.0), dot.y + GAP + 2.0), 0)
}

/// Where a microphone's arrow ends: from above along its yaw, from the front its tilt to the side it faces. Always of
/// one length, so its tip follows the pointer.
pub fn aim_tip(g: &PeMicGeometry, t: &Fit, v: View, i: usize) -> Pos2 {
    let (yaw, pitch) = (g.yaw[i].to_radians(), g.pitch[i].to_radians());
    let d = if v == Top {
        [yaw.sin(), yaw.cos()]
    } else {
        let away = if across(g) == 1 { yaw.cos() < 0.0 } else { g.yaw[i] < 0.0 };
        [if away { -pitch.cos() } else { pitch.cos() }, pitch.sin()]
    };
    t.screen(ab(g, v, &g.mics[i])) + AIM * vec2(d[0] as f32, -d[1] as f32)
}

/// the angle of an arrow towards `d` from its microphone: the yaw from above, else the pitch
pub fn aim_towards(v: View, d: [f64; 2]) -> Option<f64> {
    if d == [0.0; 2] {
        return None;
    }
    Some(if v == Top { d[0].atan2(d[1]).to_degrees() } else { d[1].atan2(d[0].abs()).to_degrees() })
}

/// both microphones by one: the distance along its axis, the spacing along the spread, within the engine's limits; from
/// what they were at the press
pub struct PairDrag {
    /// how far a step in the view's plane goes along each
    distance: [f64; 2],
    spacing: [f64; 2],
    from: [f64; 2],
    was: (f64, f64),
    limits: [f64; 3],
}

impl PairDrag {
    /// none where the view does not show what would move
    pub fn begin(g: &PeMicGeometry, v: View, which: usize, from: [f64; 2]) -> Option<Self> {
        let height = g.height_drag != 0;
        if g.has_pair == 0 || !(v == Top || height || across(g) == 1) {
            return None;
        }
        let side = if which == 1 { 2.0 } else { -2.0 };
        let distance = match (v, height) {
            (Top, true) => [0.0, 0.0],
            (Front, true) => [0.0, 1.0],
            _ => ab(g, v, &g.axis),
        };
        Some(Self {
            distance,
            spacing: ab(g, v, &g.spread).map(|k| k * side),
            from,
            was: (g.distance, g.spacing),
            limits: [g.distance_min, g.distance_max, g.spacing_max],
        })
    }
    /// distance and spacing, m
    pub fn to(&self, p: [f64; 2]) -> (f64, f64) {
        let along = |k: [f64; 2]| (p[0] - self.from[0]) * k[0] + (p[1] - self.from[1]) * k[1];
        let [least, most, widest] = self.limits;
        ((self.was.0 + along(self.distance)).min(most).max(least), (self.was.1 + along(self.spacing)).max(0.0).min(widest))
    }
}

/// one microphone in the view's plane, its third coordinate as it was
pub struct FreeDrag {
    was: [f64; 3],
    axes: [usize; 2],
    from: [f64; 2],
}

impl FreeDrag {
    pub fn begin(g: &PeMicGeometry, v: View, which: usize, from: [f64; 2]) -> Option<Self> {
        let axes = if v == Top { [0, 1] } else { [across(g), 2] };
        (g.has_pair != 0).then(|| Self { was: g.mics[which], axes, from })
    }
    pub fn to(&self, p: [f64; 2]) -> [f64; 3] {
        let mut m = self.was;
        (0..2).for_each(|k| m[self.axes[k]] += p[k] - self.from[k]);
        m
    }
}

/// an outline's closed polygons, split at its NaN points
pub fn polygons(outline: &[[f64; 2]], t: &Fit) -> Vec<Vec<Pos2>> {
    let cut = |p: &[f64; 2]| !p[0].is_finite();
    outline.split(cut).filter(|p| p.len() > 2).map(|p| p.iter().map(|q| t.screen(*q)).collect()).collect()
}

/// a polygon in triangles, ear by ear: egui fills only what bends one way
pub fn triangles(p: &[Pos2]) -> Vec<[usize; 3]> {
    let turn = |a: Pos2, b: Pos2, c: Pos2| (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    let whole: f32 = (1..p.len().max(1) - 1).map(|i| turn(p[0], p[i], p[i + 1])).sum();
    let way = whole.signum();
    let mut left: Vec<usize> = (0..p.len()).collect();
    let mut out = Vec::new();
    while left.len() > 3 {
        let n = left.len();
        let corner = |k: usize| [left[(k + n - 1) % n], left[k], left[(k + 1) % n]];
        let ear = |k: &usize| {
            let c = corner(*k);
            let [a, b, d] = c.map(|i| p[i]);
            let inside = |q: Pos2| [turn(a, b, q), turn(b, d, q), turn(d, a, q)].iter().all(|t| t * way > 0.0);
            turn(a, b, d) * way > 0.0 && !left.iter().any(|i| !c.contains(i) && inside(p[*i]))
        };
        let Some(k) = (0..n).find(ear) else {
            // flat corners alone, or an outline that crosses itself
            left.remove((0..n).min_by(|a, b| {
                let size = |k: &usize| { let [a, b, c] = corner(*k).map(|i| p[i]); turn(a, b, c).abs() };
                size(a).total_cmp(&size(b))
            }).unwrap());
            continue;
        };
        out.push(corner(k));
        left.remove(k);
    }
    out.extend(<[usize; 3]>::try_from(left));
    out
}

fn filled(p: Vec<Pos2>, fill: Color32) -> [Shape; 2] {
    let mut m = Mesh::default();
    p.iter().for_each(|q| m.colored_vertex(*q, fill));
    triangles(&p).iter().for_each(|t| m.add_triangle(t[0] as u32, t[1] as u32, t[2] as u32));
    [Shape::mesh(m), Shape::closed_line(p, PathStroke::new(1.0, look::EDGE))]
}

enum Grab {
    Pair(PairDrag),
    Free(usize, FreeDrag),
    Aim(usize),
}

struct Drag {
    view: View,
    /// off the place of the press: until then nothing is set
    away: bool,
    from: [f64; 2],
    which: usize,
    grab: Grab,
    /// the parameters held open
    held: std::ops::RangeInclusive<u32>,
}

pub struct Mics {
    drag: Option<Drag>,
    fits: Option<[Fit; 2]>,
    shown: bool,
    /// as drawn last, from above and from the front: the microphones, their arrows' tips; and the other positions
    pub dots: [[Pos2; 2]; 2],
    pub tips: [[Option<Pos2>; 2]; 2],
    pub markers: [Option<Pos2>; 5],
}

impl Default for Mics {
    fn default() -> Self {
        Self { drag: None, fits: None, shown: false, dots: [[Pos2::ZERO; 2]; 2], tips: [[None; 2]; 2], markers: [None; 5] }
    }
}

/// the parameters, and where an edit of them goes
struct Desk<'a> {
    pair: Pair,
    ids: &'a PeIds,
    out: &'a Shared,
}

impl Desk<'_> {
    fn set(&mut self, id: u32, v: f64) {
        let was = self.pair.clone();
        self.pair.put(self.ids, id, v as f32);
        if self.pair != was {
            self.out.edit(Edit::Value(id, v as f32));
        }
    }
    fn begin(&self, ids: std::ops::RangeInclusive<u32>) {
        ids.for_each(|i| self.out.edit(Edit::Begin(i)));
    }
    /// a preset's microphones as the free pair: omni and aimed as the preset reports, so the sound stays
    fn free(&mut self, g: &PeMicGeometry) {
        for i in 0..2 {
            let (at, turn) = (self.ids.mic_lx + 3 * i as u32, self.ids.mic_l_pattern + 3 * i as u32);
            (0..3).for_each(|k| self.set(at + k as u32, g.mics[i][k]));
            [0.0, g.yaw[i], g.pitch[i]].iter().zip(turn..).for_each(|(v, id)| self.set(id, *v));
        }
        if g.wall_y.is_finite() {
            self.set(self.ids.mic_wall, g.wall_y);
        }
        self.set(self.ids.mic_position, CUSTOM as f64);
    }
}

fn end(d: Drag, out: &Shared) {
    d.held.for_each(|i| out.edit(Edit::End(i)));
}

impl Mics {
    /// after the page: a drag whose drawing is gone ends
    pub fn done(&mut self, out: &Shared) {
        if !std::mem::take(&mut self.shown) {
            self.end(out);
        }
    }

    pub fn end(&mut self, out: &Shared) {
        if let Some(d) = self.drag.take() {
            end(d, out);
        }
    }

    pub fn show(&mut self, ui: &mut Ui, two: bool, ids: &PeIds, scene: &Scene, out: &Shared) {
        let mut desk = Desk { pair: scene.mics.clone(), ids, out };
        let find = |p: &Pair| geometry(scene.body, &scene.bell, scene.lid, p);
        let Some(mut g) = find(&desk.pair) else { return };
        self.shown = true;
        let w = ui.available_width();
        const GAP: f32 = 6.0;
        let rects = if two {
            let (all, _) = ui.allocate_exact_size(vec2(w, (w * 0.45).min(260.0)), Sense::hover());
            let (a, b) = all.split_left_right_at_fraction(0.58);
            [a.with_max_x(a.right() - GAP / 2.0), b.with_min_x(b.left() + GAP / 2.0)]
        } else {
            let mut one = |h: f32| ui.allocate_exact_size(vec2(w, h), Sense::hover()).0;
            [one((w * 0.6).min(280.0)), one((w * 0.35).min(160.0))]
        };
        ui.add_space(GAP);
        // under the hand the picture stands still: the microphone moves, not the view
        let fits = match (&self.drag, self.fits) {
            (Some(_), Some(f)) => [f[0].moved(rects[0]), f[1].moved(rects[1])],
            _ => [Fit::of(&g, Top, rects[0]), Fit::of(&g, Front, rects[1])],
        };
        self.fits = Some(fits);

        let (pressed, up, last, down, moved, alt) = ui.input(|n| {
            let moved = n.events.iter().any(|e| matches!(e, egui::Event::PointerMoved(_)));
            (button(n, true), button(n, false), n.pointer.interact_pos(), n.pointer.primary_down(), moved, n.modifiers.alt)
        });
        let mut hover = None;
        for (k, v) in VIEWS.into_iter().enumerate() {
            let s = ui.interact(rects[k], ui.scope_id().with(("microphones", k)), Sense::CLICK | Sense::DRAG);
            let words = format!("Microphones {}", caption(&g, v));
            s.widget_info(|| egui::WidgetInfo::labeled(egui::Role::Image, true, &words));
            hover = hover.or(s.hover_pos().map(|p| (v, p)));
            if self.drag.is_none()
                && let Some(p) = pressed.filter(|p| (s.is_pointer_button_down_on() || s.clicked()) && rects[k].contains(*p))
            {
                self.press(v, &g, &fits[k], p, alt, &mut desk);
                g = find(&desk.pair).unwrap_or(g);
            }
        }
        if let Some(d) = &mut self.drag {
            if let Some(p) = up.or(last).filter(|_| moved) {
                d.follow(&g, fits[d.view as usize].world(p), scene, &mut desk);
                g = find(&desk.pair).unwrap_or(g);
            }
            if up.is_some() || !down {
                end(self.drag.take().unwrap(), out);
            }
        }

        let mute = (scene.mute != 0).then(|| mute(&scene.bell, scene.mute)).flatten();
        for (k, v) in VIEWS.into_iter().enumerate() {
            let t = &fits[k];
            let at = hover.filter(|h| h.0 == v && self.drag.is_none()).map(|h| h.1);
            let held = self.drag.as_ref().filter(|d| d.view == v).map(|d| d.which);
            let hot = held.or_else(|| at.and_then(|p| mic_at(&g, t, v, p, 10.0)));
            self.dots[k] = [0, 1].map(|i| t.screen(ab(&g, v, &g.mics[i])));
            self.tips[k] = [0, 1].map(|i| (g.has_pair != 0 && g.pattern[i] > 0.0).then(|| aim_tip(&g, t, v, i)));
            let p = ui.painter().with_clip_rect(ui.clip_rect().intersect(rects[k]));
            p.rect_filled(rects[k], 5.0, look::PANEL);
            instrument(&p, &g, v, t, mute.as_ref());
            if v == Top {
                let near = at.filter(|_| hot.is_none()).and_then(|p| marker_at(&g, t, p, 9.0, desk.pair.position));
                self.markers = std::array::from_fn(|i| (i > 0 && i as u32 != desk.pair.position && g.markers[i][0].is_finite()).then(|| marker(&g, t, i)));
                for (i, m) in self.markers.iter().enumerate().filter_map(|(i, m)| Some((i as u32, (*m)?))) {
                    let hot = near == Some(i);
                    p.circle_filled(m, if hot { 6.0 } else { 4.0 }, if hot { look::DIM } else { look::MARKER });
                }
            }
            self.pair(&p, &g, v, t, hot);
            p.text(rects[k].left_bottom() + vec2(6.0, -4.0), Align2::LEFT_BOTTOM, caption(&g, v), small(), look::DIM);
        }
    }

    fn press(&mut self, view: View, g: &PeMicGeometry, t: &Fit, p: Pos2, alt: bool, desk: &mut Desk) {
        let ids = desk.ids;
        let (every, at) = (ids.mic_first..=ids.mic_last, t.world(p));
        let custom = desk.pair.position == CUSTOM;
        if let Some(i) = aim_at(g, t, view, p, 8.0).filter(|_| custom) {
            desk.begin(every.clone());
            self.drag = Some(Drag { view, away: false, from: at, which: i, grab: Grab::Aim(i), held: every });
        } else if let Some(i) = mic_at(g, t, view, p, 10.0) {
            if custom || alt {
                let Some(f) = FreeDrag::begin(g, view, i, at) else { return };
                desk.begin(every.clone());
                if !custom {
                    desk.free(g);
                }
                self.drag = Some(Drag { view, away: false, from: at, which: i, grab: Grab::Free(i, f), held: every });
            } else if let Some(d) = PairDrag::begin(g, view, i, at) {
                let held = ids.mic_distance..=ids.mic_spacing;
                desk.begin(held.clone());
                self.drag = Some(Drag { view, away: false, from: at, which: i, grab: Grab::Pair(d), held });
            }
        } else if view == Top
            && let Some(m) = marker_at(g, t, p, 9.0, desk.pair.position)
        {
            // there at its default distance: the old one may mean nothing
            for (id, v) in [(ids.mic_position, m as f64), (ids.mic_distance, 0.0)] {
                desk.begin(id..=id);
                desk.set(id, v);
                desk.out.edit(Edit::End(id));
            }
        }
    }

    fn pair(&self, p: &egui::Painter, g: &PeMicGeometry, v: View, t: &Fit, hot: Option<usize>) {
        let (m, line) = (self.dots[v as usize], Stroke::new(1.0, look::ACCENT));
        if g.has_pair == 0 {
            if v == Top {
                p.text(t.bounds.center_top() + vec2(0.0, 6.0), Align2::CENTER_TOP, "Recording: the fitted sound as recorded", small(), look::DIM);
            }
            return;
        }
        p.line_segment(m, line);
        if v == Front && g.height_drag != 0 {
            let foot = t.screen([0.0, g.origin[2]]).y; // the height above the board
            m.iter().for_each(|m| _ = p.line_segment([*m, pos2(m.x, foot)], line));
        }
        for i in 0..2 {
            if let Some(tip) = self.tips[v as usize][i] {
                arrow(p, m[i], tip, g.pattern[i] as f32);
            }
        }
        for i in 0..2 {
            let hot = hot == Some(i);
            p.circle_filled(m[i], if hot { 7.0 } else { 5.5 }, if hot { look::ACCENT_TEXT } else { look::ACCENT });
            let (at, side) = letter(m[i], i, t.bounds);
            let align = [Align2::RIGHT_CENTER, Align2::CENTER_TOP, Align2::LEFT_CENTER][(side + 1) as usize];
            p.text(at, align, ["L", "R"][i], small(), if hot { look::ACCENT_TEXT } else { look::DIM });
        }
    }
}

impl Drag {
    fn follow(&mut self, g: &PeMicGeometry, p: [f64; 2], scene: &Scene, desk: &mut Desk) {
        self.away |= p != self.from;
        if !self.away {
            return;
        }
        let ids = desk.ids;
        match &self.grab {
            Grab::Pair(d) => {
                let (distance, spacing) = d.to(p);
                desk.set(ids.mic_distance, distance);
                desk.set(ids.mic_spacing, spacing * 100.0);
            }
            Grab::Free(i, d) => {
                let mut s = desk.pair.setup;
                s.pos[*i] = d.to(p);
                unsafe { pe_mic_clamp(scene.body, &scene.bell, scene.lid as f64, &mut s) };
                (0..3).for_each(|k| desk.set(ids.mic_lx + 3 * *i as u32 + k as u32, s.pos[*i][k]));
            }
            Grab::Aim(i) => {
                let m = ab(g, self.view, &g.mics[*i]);
                if let Some(a) = aim_towards(self.view, [p[0] - m[0], p[1] - m[1]]) {
                    desk.set(ids.mic_l_pattern + 3 * *i as u32 + if self.view == Top { 1 } else { 2 }, a);
                }
            }
        }
    }
}

fn small() -> FontId {
    FontId::proportional(11.5)
}

fn caption(g: &PeMicGeometry, v: View) -> &'static str {
    match v {
        Top => "from above",
        Front if across(g) == 1 => "from the side",
        Front => "from the front",
    }
}

fn mute(bell: &PeBellPose, kind: u32) -> Option<PeMuteOutline> {
    let mut o = PeMuteOutline { top_count: 0, top: [[0.0; 2]; 24], front_count: 0, front: [[0.0; 2]; 32] };
    unsafe { pe_mute_outline(bell, kind, &mut o) }.then_some(o)
}

/// a microphone's arrow and its pattern around it, r = |(1 − p) + p·cos θ|
fn arrow(p: &egui::Painter, m: Pos2, tip: Pos2, pattern: f32) {
    let u = (tip - m).normalized();
    let polar = |k: i32| {
        let a = k as f32 * std::f32::consts::TAU / 64.0;
        m + 12.0 * ((1.0 - pattern) + pattern * a.cos()).abs() * (egui::emath::Rot2::from_angle(a) * u)
    };
    p.add(Shape::closed_line((0..64).map(polar).collect(), Stroke::new(1.0, look::ACCENT)));
    p.line_segment([m, tip], Stroke::new(1.5, look::ACCENT));
    let side: Vec2 = 3.5 * u.rot90();
    p.add(Shape::convex_polygon(vec![tip + 3.0 * u, tip - 4.0 * u + side, tip - 4.0 * u - side], look::ACCENT, Stroke::NONE));
}

fn instrument(p: &egui::Painter, g: &PeMicGeometry, v: View, t: &Fit, mute: Option<&PeMuteOutline>) {
    let area = |q: &[f64; 4]| Rect::from_two_pos(t.screen([q[0], q[1]]), t.screen([q[2], q[3]]));
    let level = |z: f64, s: Stroke| _ = z.is_finite().then(|| p.hline(t.bounds.x_range(), t.screen([0.0, z]).y, s));
    let outline = |o: &[[f64; 2]], c| polygons(o, t).into_iter().for_each(|q| p.extend(filled(q, c)));
    let keys = |k: &[f64; 4]| _ = k[0].is_finite().then(|| p.rect_filled(area(k), 0.0, look::KEYS));
    let edge = Stroke::new(1.0, look::EDGE);
    if v == Top {
        level(g.wall_y, Stroke::new(3.0, look::EDGE));
        outline(top_outline(g), look::WOOD);
        keys(&g.keys_top);
    } else {
        level(g.floor_z, Stroke::new(1.0, look::LINE));
        if g.outline_front_count > 0 {
            outline(front_outline(g), look::WOOD);
        } else {
            p.rect(area(&g.case_front), 0.0, look::WOOD, edge, egui::StrokeKind::Middle);
        }
        keys(&g.keys_front);
    }
    if let Some(m) = mute {
        outline(if v == Top { &m.top[..m.top_count as usize] } else { &m.front[..m.front_count as usize] }, look::KEYS);
    }
    let lid = g.lid_front;
    if v == Front && lid[0][0].is_finite() {
        if g.body == 1 {
            // the upright's open top, face on
            p.rect_stroke(area(&[lid[0][0], lid[0][1], lid[1][0], lid[1][1]]), 0.0, edge, egui::StrokeKind::Middle);
        } else {
            p.line_segment(lid.map(|q| t.screen(q)), Stroke::new(2.0, look::DIM));
        }
    }
}
