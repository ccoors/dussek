//! The analysis: a spectrogram of the output with the engine's partials on its newest column, or the partials as bars above
//! their keys.

use crate::data::{Edit, Scene};
use crate::spectro::{Span, Spectrogram, Waterfall};
use crate::strip::Strip;
use crate::widgets::tab;
use crate::{Shared, look};
use dussek::telemetry::{Frame, KIND_COPY, KIND_HORIZ, MAX_PARTIALS, MAX_VOICES, Partial, VoiceFrame};
use egui::{Align2, Color32, ColorImage, FontId, Popup, PopupAnchor, Pos2, Rect, Response, Sense, Shape, Stroke, StrokeKind, TextureHandle, TextureOptions, Tooltip, Ui, pos2, vec2};

pub const COLUMNS: usize = 480;
pub const ROWS: usize = 180;
const RANGES: [(f32, f32); 5] = [(27.5, 16000.0), (27.5, 4000.0), (55.0, 2000.0), (200.0, 8000.0), (1000.0, 20000.0)];
const FLOORS: [f32; 5] = [-60.0, -70.0, -80.0, -90.0, -100.0];
/// how near the pointer finds a partial
const NEAR: f32 = 8.0;

/// key 0 = A0
pub fn key_hz(key: usize) -> f32 {
    27.5 * 2f32.powf(key as f32 / 12.0)
}

pub fn key_name(key: usize) -> String {
    let midi = key.min(87) + 21;
    format!("{}{}", ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"][midi % 12], midi / 12 - 1)
}

pub fn db(amp: f32, reference: f32) -> f32 {
    if amp > 0.0 && reference > 0.0 { 20.0 * (amp / reference).log10() } else { -200.0 }
}

/// a partial's bar: 1 at the reference, 0 at the floor
pub fn height(amp: f32, reference: f32, floor: f32) -> f32 {
    (1.0 + db(amp, reference) / -floor).clamp(0.0, 1.0)
}

/// How far `f` is from the nearest harmonic of what `key` sounds at by name (A4 = `pitch`), and which one. The partials
/// listed are the strongest, the first may not be among them; a 4' voice starts at the second.
pub fn cents_from_harmonic(f: f32, key: usize, pitch: f32) -> (f32, i32) {
    let first = key_hz(key.min(87)) * pitch / 440.0;
    if !(f > 0.0 && first > 0.0 && f.is_finite() && first.is_finite()) {
        return (0.0, 1);
    }
    let n = (f / first).round().max(1.0);
    (1200.0 * (f / (n * first)).log2(), n as i32)
}

pub fn hz_text(hz: f32) -> String {
    if hz >= 1000.0 { format!("{}k", hz / 1000.0) } else { hz.to_string() }
}

/// `voices`: none to count on a bell; `dropped`: what the engine could not hand over in the last seconds
pub fn status(stalled: bool, voices: Option<usize>, frozen: bool, dropped: u32) -> String {
    if stalled {
        return "stalled".into();
    }
    let mut parts = vec![];
    match voices {
        Some(n) => parts.push(format!("{n} {}{}", if n == 1 { "voice" } else { "voices" }, if frozen { " (frozen)" } else { "" })),
        None if frozen && dropped == 0 => parts.push("frozen".into()),
        None => {}
    }
    if dropped > 0 {
        parts.push(format!("{dropped} dropped"));
    }
    parts.join(", ")
}

/// the engine's counter of frames nobody took
pub struct Drops {
    last: u32,
    total: u32,
    grew: Option<f64>,
}

impl Drops {
    pub fn since(counter: u32) -> Self {
        Self { last: counter, total: 0, grew: None }
    }
    /// how many since the start, while there are new ones: 0 two seconds after the last
    pub fn recent(&mut self, counter: u32, now: f64) -> u32 {
        let new = counter.wrapping_sub(self.last);
        if new != 0 && new < 1 << 31 {
            self.total += new;
            self.grew = Some(now);
        } // else as before, or lower: the region was made anew
        self.last = counter;
        if self.grew.is_some_and(|t| now - t <= 2.0) { self.total } else { 0 }
    }
}

fn voices(f: &Frame) -> &[VoiceFrame] {
    &f.voice[..(f.voices as usize).min(MAX_VOICES)]
}

fn partials(v: &VoiceFrame) -> &[Partial] {
    &v.partials[..(v.count as usize).min(MAX_PARTIALS)]
}

/// the row of buttons' height
pub const BUTTONS: f32 = 24.0;

pub struct Analysis {
    spectro: Spectrogram,
    pub wave: Waterfall,
    texture: Option<TextureHandle>,
    /// columns the texture has not got; or it needs all
    fresh: Vec<(usize, Vec<Color32>)>,
    whole: bool,
    span: Span,
    pub frozen: bool,
    /// on screen: the newest, or as it was frozen
    shown: Box<Frame>,
    rate: f32,
    /// the loudest partial, 0 dB
    loudest: f32,
}

impl Default for Analysis {
    fn default() -> Self {
        Self {
            spectro: Spectrogram::default(),
            wave: Waterfall::new(COLUMNS, ROWS),
            texture: None,
            fresh: vec![],
            whole: true,
            span: Span { lo: 27.5, hi: 16000.0, floor: -90.0 },
            frozen: false,
            shown: Frame::boxed(),
            rate: 48000.0,
            loudest: 1.0,
        }
    }
}

impl Analysis {
    pub fn take(&mut self, f: &Frame) {
        if f.rate > 0.0 && f.rate.is_finite() {
            self.rate = f.rate;
        }
        if !self.frozen {
            *self.shown = *f;
            let l = voices(f).iter().filter_map(|v| partials(v).first()).fold(0.0, |a: f32, p| a.max(p.amp));
            self.loudest = if l > 0.0 && l.is_finite() { l } else { 1.0 };
        }
    }

    pub fn hear(&mut self, stereo: &[f32]) {
        self.spectro.push(stereo, |bins| {
            if !self.frozen {
                self.fresh.push(self.wave.add(bins, self.rate, self.span));
            }
        });
        if self.fresh.len() > COLUMNS / 4 {
            self.whole = true; // not drawn for a while
            self.fresh.clear();
        }
    }

    pub fn voices(&self) -> usize {
        voices(&self.shown).len()
    }

    /// the row of buttons in `row`, the picture in the rest of `area`
    #[allow(clippy::too_many_arguments)]
    pub fn show(&mut self, ui: &mut Ui, area: Rect, keys: &Strip, scene: &Scene, status: &str, available: bool, out: &Shared) {
        let bars = scene.view == 1 && scene.partials_offered;
        let row = Rect::from_min_max(area.min + vec2(8.0, 4.0), pos2(area.right() - 8.0, area.top() + 4.0 + BUTTONS));
        self.buttons(ui, row, bars, scene, status, out);
        let plot = if bars { keys.room.x_range() } else { (area.left() + 48.0..=area.right() - 8.0).into() };
        let plot = Rect::from_x_y_ranges(plot, area.top() + 32.0..=area.bottom() - 8.0);
        ui.painter().rect_filled(plot, 0.0, look::BACK);
        if !available {
            let t = "No analysis: no shared memory with the engine (a sandboxed host?)";
            ui.painter().text(plot.center(), Align2::CENTER_CENTER, t, FontId::proportional(12.5), look::DIM);
            return;
        }
        let span = Span { lo: scene.lo, hi: scene.hi, floor: scene.floor_db };
        if self.span != span {
            self.span = span;
            self.whole = true;
        }
        let s = ui.interact(plot.with_max_x(plot.right() + if bars { 0.0 } else { NEAR }), ui.scope_id().with("plot"), Sense::hover());
        let name = if bars { "What each key's strings sound, by loudness" } else { "What sounds, by frequency and time" };
        s.widget_info(|| egui::WidgetInfo::labeled(egui::Role::Image, true, name));
        if bars {
            self.bars(ui, plot, keys);
        } else {
            self.waterfall(ui, plot);
        }
        if let Some(p) = s.hover_pos() {
            self.reading(ui, &s, p, plot, bars.then_some(keys), scene.concert_pitch);
        }
    }

    fn buttons(&mut self, ui: &mut Ui, row: Rect, bars: bool, scene: &Scene, status: &str, out: &Shared) {
        let edits = |list: &[(u32, f32)]| list.iter().for_each(|(k, v)| out.edit(Edit::Diag(*k, *v)));
        let range = |(lo, hi): (f32, f32)| format!("{}–{} Hz", hz_text(lo), hz_text(hi));
        let floor = |db: f32| format!("floor {} dB", db.round());
        let mut inner = ui.new_child(egui::UiBuilder::new().max_rect(row).layout(egui::Layout::left_to_right(egui::Align::Center)));
        let ui = &mut inner;
        ui.set_clip_rect(row.intersect(ui.clip_rect()));
        ui.spacing_mut().item_spacing.x = 5.0;
        ui.spacing_mut().button_padding = vec2(7.0, 2.0);
        ui.spacing_mut().interact_size.y = BUTTONS;
        for (k, name) in ["Spectrogram", "Partials"].into_iter().enumerate().take(if scene.partials_offered { 2 } else { 1 }) {
            let on = bars == (k == 1);
            let s = ui.add(tab(name, on));
            s.widget_info(|| egui::WidgetInfo::selected(egui::Role::Button, true, on, name));
            if s.clicked() && !on {
                edits(&[(1, k as f32)]);
            }
        }
        let list = |b: Response, name: &str, shown: &str, choices: Vec<(String, bool, Vec<(u32, f32)>)>| {
            b.widget_info(|| egui::WidgetInfo::labeled(egui::Role::ComboBox, true, name));
            b.ctx.accesskit_node_builder(b.id, |n| n.set_value(shown));
            Popup::menu(&b).gap(4.0).show(|ui| {
                for (text, chosen, e) in &choices {
                    if ui.add(egui::Button::selectable(*chosen, text)).clicked() {
                        edits(e);
                    }
                }
            });
        };
        let now = (scene.lo, scene.hi);
        let b = ui.add(tab(&range(now), false));
        list(b, "Range", &range(now), RANGES.iter().map(|r| (range(*r), *r == now, vec![(2, r.0), (3, r.1)])).collect());
        let b = ui.add(tab(&floor(scene.floor_db), false));
        list(b, "Floor", &floor(scene.floor_db), FLOORS.iter().map(|f| (floor(*f), *f == scene.floor_db, vec![(4, *f)])).collect());
        let s = ui.add(tab(if self.frozen { "Frozen" } else { "Freeze" }, self.frozen));
        s.widget_info(|| egui::WidgetInfo::selected(egui::Role::Button, true, self.frozen, "Freeze"));
        if s.clicked() {
            self.frozen = !self.frozen; // not kept: the next panel is live
        }
        let text = ui.painter().layout_no_wrap(status.to_owned(), FontId::proportional(12.0), look::DIM);
        let at = pos2(row.right() - text.size().x, row.center().y - text.size().y / 2.0);
        if !status.is_empty() && at.x > ui.min_rect().right() + 8.0 {
            ui.put(Rect::from_min_size(at, text.size()), egui::Label::new(egui::RichText::new(status).size(12.0).color(look::DIM)));
        }
    }

    fn waterfall(&mut self, ui: &Ui, plot: Rect) {
        let nearest = TextureOptions::NEAREST;
        let image = |size, pixels| ColorImage::new(size, pixels);
        let texture = self.texture.get_or_insert_with(|| {
            self.whole = true;
            ui.ctx().load_texture("waterfall", image([1, 1], vec![Color32::BLACK]), nearest)
        });
        if std::mem::take(&mut self.whole) {
            self.fresh.clear();
            texture.set(image([COLUMNS, ROWS], self.wave.all(self.span)), nearest);
        }
        for (at, pixels) in self.fresh.drain(..) {
            texture.set_partial([at, 0], image([1, ROWS], pixels), nearest);
        }
        // the older columns from the head on, then the newer ones
        let seam = self.wave.head() as f32 / COLUMNS as f32;
        let mid = plot.right() - plot.width() * seam;
        let p = ui.painter().with_clip_rect(plot.intersect(ui.clip_rect()));
        for (x, u) in [((plot.left(), mid), (seam, 1.0)), ((mid, plot.right()), (0.0, seam))] {
            if x.1 > x.0 {
                let uv = Rect::from_min_max(pos2(u.0, 0.0), pos2(u.1, 1.0));
                p.image(texture.id(), Rect::from_x_y_ranges(x.0..=x.1, plot.y_range()), uv, Color32::WHITE);
            }
        }
        for v in voices(&self.shown) {
            for q in partials(v) {
                if let Some(at) = self.place(q, plot, None) {
                    // by how long it lasts: cool for short, warm for long
                    let t60 = if q.decay > 0.0 { 6.91 / q.decay } else { 60.0 };
                    let t = ((t60 / 0.05).log10() / (60.0f32 / 0.05).log10()).clamp(0.0, 1.0);
                    let c = Color32::from_rgb(90, 160, 235).lerp_to_gamma(Color32::from_rgb(245, 150, 60), t);
                    p.circle(at, 2.2, c, Stroke::new(0.8, Color32::from_black_alpha(150)));
                }
            }
        }
        let mut free = f32::INFINITY; // above the last label
        for (hz, name) in [(55.0, "55"), (110.0, "110"), (220.0, "220"), (440.0, "440"), (880.0, "880"), (1760.0, "1.76k"), (3520.0, "3.5k"), (7040.0, "7k"), (14080.0, "14k")] {
            if (self.span.lo..=self.span.hi).contains(&hz) {
                let y = plot.top() + self.span.row(hz, 1) * plot.height();
                if y > free {
                    continue;
                }
                free = y - 12.0;
                ui.painter().text(pos2(plot.left() - 5.0, y), Align2::RIGHT_CENTER, name, FontId::proportional(11.0), look::DIM);
                ui.painter().hline(plot.left() - 3.0..=plot.left(), y, Stroke::new(1.0, look::DIM));
            }
        }
    }

    fn bars(&self, ui: &Ui, plot: Rect, keys: &Strip) {
        const HUES: [[u8; 3]; 6] = [[91, 154, 194], [222, 152, 84], [126, 186, 112], [196, 124, 186], [214, 194, 92], [104, 196, 184]];
        let p = ui.painter().with_clip_rect(plot.intersect(ui.clip_rect()));
        for n in 0..8 {
            let x = keys.x(27.5 * 2f32.powi(n));
            p.vline(x, plot.y_range(), Stroke::new(1.0, look::LINE));
            p.text(pos2(x + 3.0, plot.top() + 2.0), Align2::LEFT_TOP, format!("A{n}"), FontId::proportional(11.0), look::DIM);
        }
        for (k, v) in voices(&self.shown).iter().enumerate() {
            let [r, g, b] = HUES[k % 6];
            let c = Color32::from_rgba_unmultiplied(r, g, b, 217);
            for q in partials(v) {
                if let Some(at) = self.place(q, plot, Some(keys)).filter(|at| at.y < plot.bottom()) {
                    let wide = if q.kind & KIND_HORIZ != 0 { 1.0 } else { 2.0 };
                    let bar = Rect::from_x_y_ranges(at.x - wide / 2.0..=at.x + wide / 2.0, at.y..=plot.bottom());
                    if q.kind & KIND_COPY != 0 {
                        p.rect_stroke(bar, 0.0, Stroke::new(1.0, c), StrokeKind::Middle); // a false beat's: hollow
                    } else {
                        p.rect_filled(bar, 0.0, c);
                    }
                }
            }
        }
    }

    /// where a partial is drawn: on the newest column, or above its key; none beyond the picture
    fn place(&self, q: &Partial, plot: Rect, keys: Option<&Strip>) -> Option<Pos2> {
        let within = if keys.is_some() { key_hz(0) * 0.97..=key_hz(87) * 1.03 } else { self.span.lo..=self.span.hi };
        if !within.contains(&q.freq) {
            return None;
        }
        Some(match keys {
            Some(g) => pos2(g.x(q.freq), plot.bottom() - plot.height() * height(q.amp, self.loudest, self.span.floor)),
            None => pos2(plot.right() - 2.0, plot.top() + self.span.row(q.freq, 1) * plot.height()),
        })
    }

    /// the partial under the pointer, in numbers
    fn reading(&self, ui: &Ui, s: &Response, p: Pos2, plot: Rect, keys: Option<&Strip>, pitch: f32) {
        let mut best = None;
        for v in voices(&self.shown) {
            for q in partials(v) {
                let Some(at) = self.place(q, plot, keys) else { continue };
                let y = if keys.is_some() { at.y.max(p.y) } else { at.y }; // all of the bar
                let d = p.distance_sq(pos2(at.x, y));
                if d <= best.map_or(NEAR * NEAR, |b: (f32, _, _, _)| b.0) {
                    best = Some((d, at, v, q));
                }
            }
        }
        let Some((_, at, v, q)) = best else { return };
        ui.painter().add(Shape::circle_stroke(at, 4.5, Stroke::new(1.5, look::TEXT)));
        let text = self.words(v, q, pitch);
        let anchor = PopupAnchor::Pointer;
        Tooltip::always_open(ui.ctx().clone(), ui.layer_id(), s.id, anchor).gap(12.0).show(|ui| ui.label(text));
    }

    fn words(&self, v: &VoiceFrame, q: &Partial, pitch: f32) -> String {
        let (cents, n) = cents_from_harmonic(q.freq, v.key as usize, pitch);
        let set = if v.reg > 0 { format!(", set {}", v.reg + 1) } else { String::new() };
        let lasts = if q.decay > 0.0 { format!("{:.1} s", 6.91 / q.decay) } else { "∞".into() };
        let way = if q.kind & KIND_HORIZ != 0 { "horizontal" } else { "vertical" };
        let copy = if q.kind & KIND_COPY != 0 { ", a false beat's copy" } else { "" };
        format!(
            "{}{set}: {:.1} Hz, {:.1} dB\n{cents:+.1} ¢ from harmonic {n}\nT60 {lasts}, {way}{copy}",
            key_name(v.key as usize), q.freq, db(q.amp, self.loudest)
        )
    }
}
