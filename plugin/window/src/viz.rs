//! The visualization: the instrument as the engine plays it. Each key's strings from above, a sounding one a band as wide as
//! its partials move it (exaggerated), the dampers on them, the hammers from the front; or bars on their frame.

use crate::look;
use crate::strip::Strip;
use dussek::telemetry::{Frame, KEY_DAMPER, KEY_HAMMER, KeyFrame, VIZ_PARTIALS};
use egui::epaint::{Mesh, RectShape};
use egui::{Align2, Color32, FontId, Painter, Pos2, Rect, Shape, Stroke, Ui, pos2, vec2};
use std::f32::consts::{PI, TAU};

/// a hammer is shown at the string this long (s): a strike lasts a few milliseconds
pub const CONTACT: f32 = 0.03;
/// where the backcheck catches a held key's hammer (0 at rest, 1 at the string)
pub const CHECK: f32 = 0.45;
/// from rest to the string (m), and the fall after a release (that way per second)
const BLOW: f32 = 0.047;
const DROP: f32 = 6.0;
/// the widest a string is drawn, in key widths
pub const WIDEST: f32 = 0.75;
/// points along a string
const POINTS: usize = 24;
/// the strings ringing along, larger than they move
const RING: f32 = 2.5;
/// how long a strike flashes (s)
const FLASH: f32 = 0.12;
/// the level from which a string is drawn (m)
const SOUNDS: f32 = 3e-8;

/// one key's: its last strike (the engine's samples, 0: none), the speed (m/s), the release after it (0: held)
#[derive(Clone, Copy, Default, Debug)]
pub struct Hammer {
    pub struck: u64,
    pub speed: f32,
    pub up: u64,
}

impl Hammer {
    /// 0 at rest … 1 at the string: there from the strike on, back at half its speed, caught while the key is held. No rise
    /// before the strike: a note comes when the hammer arrives.
    pub fn height(&self, now: u64, rate: f32) -> f32 {
        if self.struck == 0 || !(rate > 0.0) {
            return 0.0;
        }
        if now <= self.struck {
            return 1.0;
        }
        let t = (now - self.struck) as f32 / rate;
        let back = 0.5 * self.speed.max(0.3) / BLOW; // the softest does not hang at the string
        let rebound = |s: f32| (1.0 - back * (s - CONTACT)).min(1.0);
        let up = if self.up > self.struck { (self.up - self.struck) as f32 / rate } else { f32::INFINITY };
        if t <= up {
            return rebound(t).max(CHECK);
        }
        // let go on its way back it goes on, else it falls from the check
        let y = if rebound(up) > CHECK { rebound(t) } else { CHECK - DROP * (t - up) };
        y.clamp(0.0, 1.0)
    }
}

/// a string's length as drawn: a treble string of 5 cm stays visible beside 2 m
pub fn string_px(length: f32, longest: f32, px: f32) -> f32 {
    if length > 0.0 && longest > 0.0 { px * (length / longest).min(1.0).powf(0.6) } else { 0.0 }
}

/// each partial's shape at `u` (0 … 1 along a string)
pub fn sines(u: f32) -> [f32; VIZ_PARTIALS] {
    std::array::from_fn(|k| (PI * (k + 1) as f32 * u).sin())
}

/// how wide a string moves there with its partials' displacements
pub fn envelope(amp: &[f32], sines: &[f32]) -> f32 {
    amp.iter().zip(sines).map(|(a, s)| (a * s).powi(2)).sum::<f32>().sqrt()
}

/// where it is with these displacements now
pub fn snapshot(amp: &[f32], sines: &[f32]) -> f32 {
    amp.iter().zip(sines).map(|(a, s)| a * s).sum()
}

/// a displacement (m) as drawn, in key widths: a millimeter about half of one
pub fn pitches(metres: f32) -> f32 {
    (0.45 * (metres.abs() / 1.2e-3).sqrt()).min(WIDEST)
}

/// warm in the bass, cool in the treble
pub fn hue(key: usize) -> [f32; 3] {
    const STOPS: [[f32; 3]; 5] = [[1.0, 0.35, 0.16], [1.0, 0.75, 0.24], [0.47, 0.9, 0.55], [0.27, 0.75, 1.0], [0.67, 0.43, 1.0]];
    let x = (key as f32 / 87.0).min(1.0) * 4.0;
    let i = (x as usize).min(3);
    std::array::from_fn(|c| egui::lerp(STOPS[i][c]..=STOPS[i + 1][c], x - i as f32))
}

fn lit(key: usize, scale: f32, alpha: f32) -> Color32 {
    let part = |x: f32| (255.0 * x.clamp(0.0, 1.0)) as u8;
    let [r, g, b] = hue(key).map(|c| part(c * scale));
    Color32::from_rgba_unmultiplied(r, g, b, part(alpha))
}

/// the key's displacements with the ring added in power, and its level (m)
fn moves(k: &KeyFrame) -> ([f32; VIZ_PARTIALS], f32) {
    let amp: [f32; VIZ_PARTIALS] = std::array::from_fn(|i| k.amp[i].hypot(RING * k.ring[i]));
    (amp, (0.5 * amp.iter().map(|a| a * a).sum::<f32>()).sqrt())
}

fn brightness(level: f32) -> f32 {
    (level / 6e-4).powf(0.35).clamp(0.08, 1.0)
}

pub struct Viz {
    frame: Box<Frame>,
    /// when it came
    at: Option<f64>,
    pub hammers: [Hammer; 88],
    /// some key has a hammer
    strikes: bool,
    /// each key's displacements and level
    moves: Vec<([f32; VIZ_PARTIALS], f32)>,
    /// the partials' shapes at the points along a string
    shapes: Vec<[f32; VIZ_PARTIALS]>,
    seed: u32,
}

impl Default for Viz {
    fn default() -> Self {
        let shapes = (0..=POINTS).map(|i| sines(i as f32 / POINTS as f32)).collect();
        Self { frame: Frame::boxed(), at: None, hammers: [Hammer::default(); 88], strikes: false, moves: vec![], shapes, seed: 1 }
    }
}

impl Viz {
    pub fn take(&mut self, f: &Frame, now: f64) {
        *self.frame = *f;
        self.at = Some(now);
        if !(f.rate > 0.0 && f.rate.is_finite()) {
            self.frame.rate = 48000.0;
        }
        for (k, (key, h)) in f.key.iter().zip(&mut self.hammers).enumerate() {
            if key.struck_at != h.struck {
                *h = Hammer { struck: key.struck_at, speed: key.speed, up: 0 };
            }
            let held = f.keys[k / 12] >> (2 * (k % 12)) & 1 != 0;
            if !held && h.struck != 0 && h.up <= h.struck {
                h.up = f.position.max(h.struck + 1); // also struck and let go between two frames
            }
        }
        self.strikes = f.key.iter().any(|k| k.flags & KEY_HAMMER != 0);
        self.moves = f.key.iter().map(moves).collect();
    }

    /// the engine's position by now; where it has stopped, the picture does
    pub fn now(&self, now: f64) -> u64 {
        self.at.map_or(0, |at| self.frame.position + ((now - at).clamp(0.0, 0.2) * self.frame.rate as f64).round() as u64)
    }

    /// whether the next picture differs without a new frame
    pub fn moving(&self, now: f64) -> bool {
        let Some(since) = self.at.map(|at| now - at).filter(|s| *s < 1.0) else { return false };
        let position = self.frame.position + (since.max(0.0) * self.frame.rate as f64) as u64;
        let lately = |t: u64| t != 0 && position.saturating_sub(t) < self.frame.rate as u64;
        self.moves.iter().any(|m| m.1 > SOUNDS) || self.hammers.iter().any(|h| lately(h.struck) || lately(h.up))
    }

    pub fn show(&mut self, ui: &mut Ui, area: Rect, keys: &Strip, bars: bool, available: bool, now: f64) {
        let s = ui.interact(area, ui.scope_id().with("viz"), egui::Sense::hover());
        let what = if bars { "The bars as the engine moves them, exaggerated" } else { "The strings as the engine moves them, exaggerated" };
        s.widget_info(|| egui::WidgetInfo::labeled(egui::Role::Image, true, what));
        let p = ui.painter().with_clip_rect(area.intersect(ui.clip_rect()));
        p.rect_filled(area, 0.0, Color32::from_rgb(12, 14, 24));
        let small = FontId::proportional(11.5);
        if !available {
            let t = "No visualization: no shared memory with the engine (a sandboxed host?)";
            p.text(area.center(), Align2::CENTER_CENTER, t, small, look::DIM);
            return;
        }
        let plot = Rect::from_x_y_ranges(keys.room.x_range(), area.top() + 6.0..=area.bottom() - 6.0);
        let now = self.now(now);
        if bars {
            self.bars(&p, plot, now);
        } else {
            let row = if self.strikes { (plot.height() * 0.3).min(58.0) } else { 6.0 };
            self.strings(&p, plot, plot.bottom() - row, now);
            if self.strikes {
                self.strikers(&p, plot, plot.bottom() - row, now);
            }
        }
        p.text(area.min + vec2(8.0, 6.0), Align2::LEFT_TOP, what, small, look::DIM);
    }

    /// what the frames say of a key; before the first one nothing
    fn key(&self, k: usize) -> Option<&KeyFrame> {
        self.at.map(|_| &self.frame.key[k])
    }

    fn longest(&self) -> f32 {
        self.frame.key.iter().fold(0.0, |a, k| a.max(k.length))
    }

    /// 1 at the strike … 0 when its flash is over
    fn flash(&self, k: &KeyFrame, now: u64) -> f32 {
        if k.struck_at == 0 || now < k.struck_at {
            return 0.0;
        }
        (1.0 - (now - k.struck_at) as f32 / self.frame.rate / FLASH).max(0.0)
    }

    /// a string at some moment, `from` one end `to` the other, `gain` key widths wide at most
    fn wave(&mut self, amp: &[f32], from: Pos2, to: Pos2, gain: f32) -> Vec<Pos2> {
        let amp: [f32; VIZ_PARTIALS] = std::array::from_fn(|k| {
            self.seed = self.seed.wrapping_mul(1664525).wrapping_add(1013904223);
            amp[k] * ((self.seed >> 8) as f32 / (1 << 24) as f32 * TAU).cos()
        });
        let at = |i: usize| {
            let y = snapshot(&amp, &self.shapes[i]);
            from.lerp(to, i as f32 / POINTS as f32) + vec2(gain * pitches(y).copysign(y), 0.0)
        };
        (0..=POINTS).map(at).collect()
    }

    fn strings(&mut self, p: &Painter, plot: Rect, front: f32, now: u64) {
        let pitch = plot.width() / 88.0;
        let (room, longest) = ((front - plot.top() - 18.0).max(1.0), self.longest());
        for k in 0..88 {
            let x = plot.left() + pitch * (k as f32 + 0.5);
            let key = self.key(k).copied();
            let long = key.map_or(room * 0.5, |key| string_px(key.length, longest, room));
            let (near, far) = (pos2(x, front), pos2(x, front - long));
            p.line_segment([near, far], Stroke::new(1.0, Color32::from_rgb(70, 74, 88)));
            p.circle_filled(far, 1.6, Color32::from_rgb(110, 100, 80));
            let Some(key) = key else { continue };
            let (amp, level) = self.moves[k];
            if level > SOUNDS {
                let bright = brightness(level);
                let wide: Vec<f32> = self.shapes.iter().map(|s| pitch * pitches(envelope(&amp, s)) + 0.6).collect();
                let widest = wide.iter().fold(0.0, |a: f32, w| a.max(*w));
                glow(p, Rect::from_two_pos(near, far).expand2(vec2(widest, 0.0)), widest, 1.5 * widest + 5.0, lit(k, bright, 0.35 * bright));
                p.add(band(near, far, &wide, lit(k, bright * 0.75, 0.85)));
                let wave = self.wave(&amp, near, far, pitch);
                p.line(wave, Stroke::new(1.4, lit(k, 0.4 + 1.1 * bright, 1.0)));
            }
            let flash = self.flash(&key, now);
            if flash > 0.0 {
                let y = if key.flags & KEY_HAMMER != 0 { front } else { front - long * key.point.clamp(0.0, 1.0) };
                p.add(spark(pos2(x, y), 14.0, lit(k, 1.2, 0.9 * flash)));
            }
            if key.flags & KEY_DAMPER != 0 {
                let on = key.engage.clamp(0.0, 1.0); // lifted: fainter, and off the string a little
                let y = front - (0.16 * long).max(8.0) - (1.0 - on) * 6.0;
                p.rect_filled(Rect::from_center_size(pos2(x, y), vec2(pitch * 0.76, 10.0)), 2.0, felt(on));
            }
        }
        p.hline(plot.x_range(), front, Stroke::new(1.0, Color32::from_rgb(90, 90, 100)));
    }

    fn strikers(&self, p: &Painter, plot: Rect, front: f32, now: u64) {
        let pitch = plot.width() / 88.0;
        let (way, rate) = (plot.bottom() - front - 14.0, self.frame.rate);
        for (k, h) in self.hammers.iter().enumerate() {
            let x = plot.left() + pitch * (k as f32 + 0.5);
            let head = |height: f32| Rect::from_min_size(pos2(x - pitch * 0.4, front + 3.0 + (1.0 - height) * way), vec2(pitch * 0.8, 10.0));
            let height = h.height(now, rate);
            // where it was during the last picture, for the motion
            for s in [3u64, 2, 1] {
                let at = now.saturating_sub(s * (rate / 180.0) as u64);
                let was = if at <= h.struck { 0.0 } else { h.height(at, rate) };
                if (was - height).abs() >= 0.01 {
                    p.rect_filled(head(was), 3.0, Color32::from_rgb(225, 215, 195).gamma_multiply(0.25 + 0.15 * (3 - s) as f32));
                }
            }
            p.vline(x, head(height).bottom()..=plot.bottom(), Stroke::new(1.5, Color32::from_rgb(120, 95, 70)));
            p.rect_filled(head(height), 3.0, Color32::from_rgb(225, 215, 195));
        }
    }

    fn bars(&mut self, p: &Painter, plot: Rect, now: u64) {
        let (pitch, longest, room) = (plot.width() / 88.0, self.longest(), (plot.height() - 24.0).max(1.0));
        for k in 0..88 {
            let center = pos2(plot.left() + pitch * (k as f32 + 0.5), plot.center().y + 5.0);
            let key = self.key(k).copied();
            let long = key.map_or(room * 0.5, |key| string_px(key.length, longest, room));
            let bar = Rect::from_center_size(center, vec2(pitch * 0.72, long));
            let (amp, level) = self.moves.get(k).copied().unwrap_or(([0.0; VIZ_PARTIALS], 0.0));
            let bright = if level > SOUNDS { brightness(level) } else { 0.0 };
            if bright > 0.0 {
                glow(p, bar, 3.0, 10.0 + 14.0 * bright, lit(k, bright, 0.4 * bright));
            }
            p.rect_filled(bar, 2.0, Color32::from_rgb(58, 56, 60).lerp_to_gamma(lit(k, 0.9, 1.0), 0.85 * bright));
            if bright > 0.0 {
                let wave = self.wave(&amp, bar.center_top(), bar.center_bottom(), pitch * 0.5);
                p.line(wave, Stroke::new(1.2, lit(k, 0.5 + bright, 1.0)));
            }
            let Some(key) = key else { continue };
            let flash = self.flash(&key, now);
            if flash > 0.0 {
                p.add(spark(center, 16.0, lit(k, 1.2, 0.9 * flash)));
            }
            if key.flags & KEY_DAMPER != 0 {
                let on = key.engage.clamp(0.0, 1.0); // the felt under the bar's end
                p.rect_filled(Rect::from_min_size(pos2(bar.left(), bar.bottom() - 6.0 + (1.0 - on) * 5.0), vec2(bar.width(), 4.0)), 0.0, felt(on));
            }
        }
    }
}

/// a damper's color, 1 on the strings
fn felt(on: f32) -> Color32 {
    let shade = 40.0 + 50.0 * on;
    let [r, g, b] = [0.0, 8.0, 16.0].map(|d| (shade - d) as u8);
    Color32::from_rgba_unmultiplied(r, g, b, (255.0 * (0.45 + 0.55 * on)) as u8)
}

fn glow(p: &Painter, r: Rect, round: f32, blur: f32, c: Color32) {
    p.add(RectShape::filled(r, round.min(200.0), c).with_blur_width(blur));
}

/// bright in the middle, nothing at its edge
fn spark(at: Pos2, radius: f32, c: Color32) -> Shape {
    let mut m = Mesh::default();
    m.colored_vertex(at, c);
    for i in 0..=20 {
        m.colored_vertex(at + radius * egui::Vec2::angled(TAU * i as f32 / 20.0), Color32::TRANSPARENT);
    }
    (1..=20).for_each(|i| m.add_triangle(0, i, i + 1));
    Shape::mesh(m)
}

/// along `from` … `to`, as wide to each side as `wide` says, its edges soft over a point
fn band(from: Pos2, to: Pos2, wide: &[f32], c: Color32) -> Shape {
    let mut m = Mesh::default();
    for (i, w) in wide.iter().enumerate() {
        let at = from.lerp(to, i as f32 / (wide.len() - 1) as f32);
        for (x, c) in [(-w - 0.5, Color32::TRANSPARENT), (0.5 - w, c), (w - 0.5, c), (w + 0.5, Color32::TRANSPARENT)] {
            m.colored_vertex(at + vec2(x, 0.0), c);
        }
    }
    for i in 0..wide.len() as u32 - 1 {
        for q in 0..3 {
            let a = 4 * i + q;
            m.add_triangle(a, a + 1, a + 4);
            m.add_triangle(a + 1, a + 4, a + 5);
        }
    }
    Shape::mesh(m)
}
