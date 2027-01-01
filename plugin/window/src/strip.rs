//! The window's foot: what opens the keyboard and the panels, and the keyboard with its levers.

use crate::data::{Edit, Format, PeIds, Scene, formatted};
use crate::widgets::tab;
use crate::{Shared, look};
use dussek::keys::{self, Face};
use egui::{Align2, Button, Color32, Event, FontId, Mesh, PointerButton, Pos2, Rect, RichText, Sense, Stroke, Ui, Vec2, pos2, vec2};

pub const BAR: f32 = 30.0;
/// the keys' least height, and the most of the window's they take where that is more
const LEAST: f32 = 42.0;
const SHARE: f32 = 0.16;
/// the levers' slots: soft, sostenuto, sustain
const SLOTS: [f32; 3] = [28.0, 28.0, 36.0];
const NAMES: [&str; 3] = ["soft", "sost.", "sust."];
const TABS: [&str; 3] = ["Keyboard", "Analysis", "Visualization"];
const WORKING: &str = "updating…";

/// which levers there are, as `SLOTS`
pub type Pedals = [bool; 3];

fn pedals(scene: &Scene) -> Pedals {
    [scene.has_soft, scene.has_sostenuto, scene.has_pedal]
}

/// what is open, as saved: 0 nothing, 1 the keyboard, 2 and 3 with a panel, 4 and 5 the panel alone
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Level {
    pub strip: bool,
    /// 0 none, 1 the analysis, 2 the visualization
    pub panel: u32,
}

impl Level {
    pub fn of(n: u32) -> Self {
        Self { strip: (1..=3).contains(&n), panel: match n { 2 | 4 => 1, 3 | 5 => 2, _ => 0 } }
    }
    pub fn number(self) -> u32 {
        if self.panel == 0 { self.strip as u32 } else { self.panel + if self.strip { 1 } else { 3 } }
    }
    /// 0 the keyboard, else a panel: each leaves the other as it is
    pub fn toggled(self, k: u32) -> Self {
        if k == 0 { Self { strip: !self.strip, ..self } } else { Self { panel: if self.panel == k { 0 } else { k }, ..self } }
    }
    /// with what this instrument has
    pub fn shown(scene: &Scene) -> Self {
        let l = Self::of(scene.diag);
        if l.panel == 2 && !scene.viz_offered { Self { panel: 0, ..l } } else { l }
    }
}

/// 88 keys, 0 = A0, and the levers right of them
#[derive(Clone)]
pub struct Strip {
    /// all keys
    pub room: Rect,
    /// each with whether it is a black one
    pub keys: Vec<(Rect, bool)>,
    /// one that is missing has no width
    pub pedals: [Rect; 3],
}

impl Strip {
    pub fn of(area: Rect, pedals: Pedals) -> Self {
        let mut right = area.right();
        let mut slots = [Rect::NOTHING; 3];
        for k in (0..3).rev() {
            let wide = if pedals[k] { SLOTS[k] } else { 0.0 };
            right -= wide;
            let x = if pedals[k] { right + 4.0..=right + wide - 4.0 } else { right..=right };
            slots[k] = Rect::from_x_y_ranges(x, area.top() + 2.0..=area.bottom() - 2.0);
        }
        let room = area.with_max_x(right);
        let at = keys::layout([room.left(), room.top(), room.right(), room.bottom()]);
        let keys = at.iter().enumerate().map(|(k, a)| (Rect::from_min_max(pos2(a[0], a[1]), pos2(a[2], a[3])), keys::sharp(k)));
        Self { room, keys: keys.collect(), pedals: slots }
    }
    /// how high the strip is in a window of `size`: the keys as long as they should be for their width, where there is room
    pub fn height(size: Vec2, pedals: Pedals) -> f32 {
        let wide = Self::of(Rect::from_min_size(Pos2::ZERO, size), pedals).room.width() / 52.0;
        (wide * keys::LENGTH).min(size.y * SHARE).max(LEAST).round()
    }
    /// the key at `p` and its velocity: harder further down
    pub fn hit(&self, p: Pos2) -> Option<(usize, u8)> {
        let on = |k: &usize| {
            let r = self.keys[*k].0;
            (r.left()..r.right()).contains(&p.x) && (r.top()..r.bottom()).contains(&p.y)
        };
        let k = (0..88).filter(on).max_by_key(|k| self.keys[*k].1)?; // the black ones lie on top
        let r = self.keys[k].0;
        Some((k, (20.0 + 107.0 * (p.y - r.top()) / r.height()).round().clamp(1.0, 127.0) as u8))
    }
    /// how far lever `k` is down with the pointer at `p`
    pub fn depth(&self, k: usize, p: Pos2) -> f32 {
        ((p.y - self.pedals[k].top()) / self.pedals[k].height()).clamp(0.0, 1.0)
    }
    /// `hz` on the keys' axis: at a key's middle where it is in tune, straight between two
    pub fn x(&self, hz: f32) -> f32 {
        let at = (12.0 * (hz / 27.5).log2()).clamp(0.0, 87.0);
        let k = (at as usize).min(86);
        let of = |k: usize| self.keys[k].0.center().x;
        egui::lerp(of(k)..=of(k + 1), at - k as f32)
    }
    fn lever(&self, p: Pos2) -> Option<usize> {
        (0..3).find(|k| self.pedals[*k].width() > 0.0 && self.pedals[*k].contains(p))
    }
}

/// a key's light from the engine's words, two bits a key: held, ringing
pub fn light(words: &[f32; 8], key: usize) -> (bool, bool) {
    let w = words[key / 12];
    let bits = if (0.0..16777216.0).contains(&w) { w as u32 >> (2 * (key % 12)) } else { 0 };
    (bits & 1 != 0, bits & 2 != 0)
}

/// the row above the keys
pub struct Bar {
    /// from where, how wide
    pub tabs: [(f32, f32); 3],
    pub detail: Option<(f32, f32, String)>,
    /// from where to where "updating…" fits
    pub working: Option<(f32, f32)>,
    /// the levers' names: they give way to a lowered Detail
    pub names: bool,
}

impl Bar {
    /// `detail`: a lowered Detail as its control has it ("40 % · Simple"), else empty
    pub fn of(width: f32, open: bool, strip: &Strip, detail: &str, measure: impl Fn(&str) -> f32) -> Self {
        let whole = format!("Detail {detail}");
        let brief = whole.split(" · ").next().unwrap_or_default().to_owned();
        let own = |t: &str| measure(t) + 16.0;
        // a window narrower than all of it: every part gives
        let all: f32 = TABS.iter().map(|t| measure(t) + 32.0).sum::<f32>() + if detail.is_empty() { 0.0 } else { own(&brief) };
        let room = (width - 8.0 * if detail.is_empty() { 4.0 } else { 5.0 }).max(1.0);
        let give = (room / all).min(1.0);
        let mut x = 8.0;
        let tabs = TABS.map(|t| {
            let w = (measure(t) + 32.0) * give;
            x += w + 8.0;
            (x - w - 8.0, w)
        });
        let first = strip.pedals.iter().filter(|r| r.width() > 0.0).map(|r| r.left()).fold(width, f32::min);
        let mut end = if open { first } else { width } - 8.0;
        let mut b = Self { tabs, detail: None, working: None, names: true };
        if !detail.is_empty() {
            let fits = |t: &str| x + own(t) <= end;
            let t = if fits(&whole) { whole } else { brief };
            if !fits(&t) {
                b.names = false;
                end = width - 8.0;
            }
            let w = own(&t) * give;
            b.detail = Some((x, w, t));
            x += w + 8.0;
        }
        let to = x + own(WORKING);
        b.working = (to <= end).then_some((x, to));
        b
    }
}

/// The pointer on the strip: on the keys it plays what it goes over, on a lever it holds it. What it began it ends
/// once, however the button is let go.
#[derive(Default)]
pub struct Hand {
    keys: bool,
    note: Option<u32>,
    lever: Option<(usize, f32)>,
}

impl Hand {
    pub fn down(&self) -> bool {
        self.keys || self.lever.is_some()
    }
    /// how far this hand has lever `k` down
    pub fn lever(&self, k: usize) -> Option<f32> {
        self.lever.filter(|l| l.0 == k).map(|l| l.1)
    }
    pub fn press(&mut self, g: &Strip, p: Pos2, ids: &PeIds, out: &Shared) {
        self.end(ids, out); // a release that never came
        if let Some(k) = g.lever(p) {
            out.edit(Edit::Begin(id(ids, k)));
            self.lever = Some((k, 0.0));
        } else {
            self.keys = g.hit(p).is_some();
        }
        self.to(g, p, ids, out);
    }
    pub fn to(&mut self, g: &Strip, p: Pos2, ids: &PeIds, out: &Shared) {
        if let Some((k, was)) = &mut self.lever {
            let v = if *k == 1 { 1.0 } else { g.depth(*k, p) }; // the sostenuto: up or down
            if v != *was {
                *was = v;
                out.edit(Edit::Value(id(ids, *k), v));
            }
        } else if self.keys {
            let hit = g.hit(p);
            self.play(hit.map(|(k, v)| (21 + k as u32, v)), out);
        }
    }
    fn play(&mut self, now: Option<(u32, u8)>, out: &Shared) {
        if now.map(|n| n.0) == self.note {
            return;
        }
        if let Some(n) = self.note {
            out.edit(Edit::Note(n, 0.0));
        }
        if let Some((n, v)) = now {
            out.edit(Edit::Note(n, v as f32));
        }
        self.note = now.map(|n| n.0);
    }
    /// let go: a lever springs back
    pub fn end(&mut self, ids: &PeIds, out: &Shared) {
        self.play(None, out);
        self.keys = false;
        if let Some((k, _)) = self.lever.take() {
            out.edit(Edit::Value(id(ids, k), 0.0));
            out.edit(Edit::End(id(ids, k)));
        }
    }
    /// on a strip that may lack the lever in hand
    pub fn fit(&mut self, g: &Strip, ids: &PeIds, out: &Shared) {
        if self.lever.is_some_and(|(k, _)| g.pedals[k].width() <= 0.0) {
            self.end(ids, out);
        }
    }
}

fn id(ids: &PeIds, lever: usize) -> u32 {
    [ids.soft, ids.sostenuto, ids.pedal][lever]
}

#[derive(Default)]
pub struct Foot {
    pub hand: Hand,
    /// as drawn last, where it is open
    pub keys: Option<Strip>,
    /// when the window's keyboard went elsewhere
    lost: Option<f64>,
}

impl Foot {
    /// in a window of `size`
    pub fn height(scene: &Scene, size: Vec2) -> f32 {
        BAR + if Level::shown(scene).strip { Strip::height(size, pedals(scene)) } else { 0.0 }
    }

    pub fn show(&mut self, ui: &mut Ui, ids: &PeIds, format: Format, scene: &Scene, out: &Shared) {
        let level = Level::shown(scene);
        let (all, _) = ui.allocate_exact_size(ui.available_size(), Sense::hover());
        ui.painter().rect_filled(all, 0.0, look::PANEL);
        let row = all.with_max_y(all.top() + BAR);
        let g = Strip::of(all.with_min_y(row.bottom()), pedals(scene));
        if level.strip {
            self.play(ui, &g, ids, out);
        } else {
            self.hand.end(ids, out);
        }
        self.bar(ui, row, &g, level, ids, format, scene, out);
        if level.strip {
            self.draw(ui, &g, scene);
        }
        self.keys = level.strip.then_some(g);
    }

    fn play(&mut self, ui: &mut Ui, g: &Strip, ids: &PeIds, out: &Shared) {
        let s = ui.interact(g.room.union(g.pedals[2]), ui.scope_id().with("keys"), Sense::CLICK | Sense::DRAG);
        s.widget_info(|| egui::WidgetInfo::labeled(egui::Role::Image, true, "Keyboard to play with the mouse"));
        self.hand.fit(g, ids, out);
        let (events, now, down) = ui.input(|i| (i.events.clone(), i.time, i.pointer.primary_down()));
        // every move for itself: a fast one goes over more than one key between two frames
        for e in events {
            match e {
                Event::PointerButton { pos, button: PointerButton::Primary, pressed: true, .. } => {
                    let covered = ui.ctx().layer_id_at(pos).is_some_and(|l| l != ui.layer_id());
                    self.hand.end(ids, out);
                    if s.rect.contains(pos) && !covered {
                        self.hand.press(g, pos, ids, out);
                    }
                }
                Event::PointerButton { button: PointerButton::Primary, .. } => self.hand.end(ids, out),
                Event::PointerMoved(p) => self.hand.to(g, p, ids, out),
                Event::WindowFocused(here) => self.lost = (!here).then_some(now),
                _ => {}
            }
        }
        if !self.hand.down() {
            return;
        }
        // The click that gives the window the keyboard reports it lost first: only a loss that lasts ends the note.
        let gone = self.lost.is_some_and(|t| now - t > 0.15);
        if !down || gone {
            self.hand.end(ids, out);
        } else if self.lost.is_some() {
            ui.ctx().request_repaint_after(std::time::Duration::from_millis(50));
        }
    }

    #[allow(clippy::too_many_arguments)]
    fn bar(&self, ui: &mut Ui, row: Rect, g: &Strip, level: Level, ids: &PeIds, format: Format, scene: &Scene, out: &Shared) {
        ui.spacing_mut().interact_size.y = BAR - 8.0;
        ui.spacing_mut().button_padding.y = 2.0;
        let painter = ui.painter().clone();
        let font = FontId::proportional(12.5);
        let measure = |t: &str| painter.layout_no_wrap(t.to_owned(), font.clone(), look::TEXT).size().x.ceil();
        let lowered = scene.detail.round() < 100.0;
        let detail = if lowered { formatted(format, ids.detail_param, scene.detail) } else { String::new() };
        let b = Bar::of(row.width(), level.strip, g, &detail, measure);
        let place = |x: f32, w: f32| Rect::from_min_size(pos2(row.left() + x, row.top() + 4.0), vec2(w, BAR - 8.0));
        let size = |t: &str| RichText::new(t).size(12.5);
        for (k, (x, w)) in b.tabs.into_iter().enumerate() {
            if k == 2 && !scene.viz_offered {
                continue;
            }
            let open = if k == 0 { level.strip } else { level.panel == k as u32 };
            let r = place(x, w);
            let s = ui.put(r, tab(&format!("{}   ", TABS[k]), open).truncate()); // with room for the triangle
            s.widget_info(|| egui::WidgetInfo::selected(egui::Role::Button, true, open, TABS[k]));
            let (c, d) = (pos2(r.right() - 13.0, r.center().y + 1.0), 3.5);
            let tip = if open { [vec2(-d, -d / 2.0), vec2(d, -d / 2.0), vec2(0.0, d / 1.5)] } else { [vec2(-d / 2.0, -d), vec2(d / 1.5, 0.0), vec2(-d / 2.0, d)] };
            ui.painter().add(egui::Shape::convex_polygon(tip.map(|v| c + v).to_vec(), look::DIM, Stroke::NONE));
            if s.clicked() {
                out.edit(Edit::Diag(0, level.toggled(k as u32).number() as f32));
            }
        }
        if let Some((x, w, t)) = &b.detail {
            let button = Button::new(size(t).color(look::AMBER)).fill(look::BACK);
            let s = ui.scope(|ui| {
                ui.spacing_mut().button_padding.x = 6.0;
                ui.put(place(*x, *w), button.truncate())
            });
            if s.inner.clicked() {
                out.edit(Edit::Press(ids.detail));
            }
        }
        if let Some((x, to)) = b.working.filter(|_| scene.working) {
            ui.put(place(x, to - x), egui::Label::new(size(WORKING).color(look::ACCENT_TEXT)));
        }
        if level.strip && b.names {
            for (r, name) in g.pedals.iter().zip(NAMES).filter(|(r, _)| r.width() > 0.0) {
                ui.painter().text(pos2(r.center().x, row.center().y), Align2::CENTER_CENTER, name, FontId::proportional(11.0), look::DIM);
            }
        }
    }

    fn draw(&self, ui: &Ui, g: &Strip, scene: &Scene) {
        let p = ui.painter();
        // reversed (many harpsichords): ebony naturals, bone sharps
        let (white, dark) = if scene.reversed_keys {
            (Color32::from_rgb(46, 41, 37), Color32::from_rgb(226, 218, 200))
        } else {
            (Color32::from_rgb(220, 222, 225), Color32::from_rgb(20, 21, 24))
        };
        let within = |k: usize, (lo, hi): (i32, i32)| (lo..=hi).contains(&(k as i32 + 21));
        let look = |k: usize| {
            let sharp = keys::sharp(k);
            let mut c = if sharp { dark } else { white };
            if !within(k, scene.plays) {
                c = if sharp { Color32::from_rgb(84, 86, 90) } else { Color32::from_rgb(128, 130, 134) }; // does not play
            } else if !within(k, scene.recorded) {
                c = c.lerp_to_gamma(look::PANEL, 0.17); // beyond the recorded ones: a little dimmer
            }
            let (held, rings) = light(&scene.key_words, k);
            if held || rings {
                c = c.lerp_to_gamma(look::ACCENT, if held { 0.85 } else { 0.35 });
            }
            ([c.r(), c.g(), c.b()].map(|v| v as f32 / 255.0), held)
        };
        let mut m = Mesh::default();
        let soft = 1.0 / ui.ctx().pixels_per_point();
        keys::faces([g.room.left(), g.room.top(), g.room.right(), g.room.bottom()], look, |f| add_face(&mut m, &f, soft));
        p.add(m);
        // a lever in hand where the hand has it: the engine's answer lags behind
        let heard = [scene.soft, if scene.sostenuto > 0.5 { 1.0 } else { 0.0 }, scene.pedal];
        for (k, r) in g.pedals.iter().enumerate().filter(|(_, r)| r.width() > 0.0) {
            let depth = self.hand.lever(k).unwrap_or(heard[k]).clamp(0.0, 1.0);
            p.rect_filled(Rect::from_center_size(r.center(), vec2(6.0, r.height())), 3.0, look::LINE);
            let y = r.top() + 6.0 + (r.height() - 12.0) * depth;
            let c = if depth > 0.02 { look::ACCENT } else { look::MARKER };
            p.rect_filled(Rect::from_center_size(pos2(r.center().x, y), vec2(r.width(), 12.0)), 3.0, c);
        }
    }
}

/// a face with its edges faded over `soft`, a pixel: a mesh is not smoothed by itself
fn add_face(m: &mut Mesh, f: &Face, soft: f32) {
    let [l, t, r, b] = f.area;
    let q = f.round.min((r - l) / 2.0).min(b - t);
    // the outline, each point with the way outward there: the top's corners, then around the lower ones
    let mut line = vec![(pos2(l, t), vec2(-1.0, -1.0)), (pos2(r, t), vec2(1.0, -1.0))];
    if q < soft {
        line.extend([(pos2(r, b), vec2(1.0, 1.0)), (pos2(l, b), vec2(-1.0, 1.0))]);
    } else {
        for (x, from) in [(r - q, 0.0), (l + q, 1.0)] {
            line.extend((0..=4).map(|i| {
                let way = Vec2::angled((from + i as f32 / 4.0) * std::f32::consts::FRAC_PI_2);
                (pos2(x, b - q) + q * way, way)
            }));
        }
    }
    let color = |p: Pos2| {
        let along = if f.across { (p.x - l) / (r - l) } else { (p.y - t) / (b - t) }.clamp(0.0, 1.0);
        let [r, g, b, a] = std::array::from_fn(|i| (255.0 * egui::lerp(f.from[i]..=f.to[i], along)).round() as u8);
        Color32::from_rgba_unmultiplied(r, g, b, a)
    };
    let (first, n) = (m.vertices.len() as u32, line.len() as u32);
    let half = (soft / 2.0).min((r - l) / 2.0).min((b - t) / 2.0);
    for (p, way) in line {
        m.colored_vertex(p - half * way, color(p));
        m.colored_vertex(p + half * way, Color32::TRANSPARENT);
    }
    (1..n - 1).for_each(|i| m.add_triangle(first, first + 2 * i, first + 2 * i + 2));
    for i in 0..n {
        let (a, z) = (first + 2 * i, first + 2 * ((i + 1) % n));
        m.add_triangle(a, a + 1, z);
        m.add_triangle(a + 1, z, z + 1);
    }
}
