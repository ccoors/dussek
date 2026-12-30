//! What reads the engine's telemetry: one panel at a time, and only while it is open does the engine write any.

use crate::analysis::{Analysis, Drops, status};
use crate::data::{PeReader, Scene};
use crate::strip::{Level, Strip};
use crate::viz::Viz;
use crate::{Shared, look};
use dussek::telemetry::Frame;
use egui::{Rect, Stroke, Ui};
use std::time::Duration;

pub struct Panels {
    pub reader: Option<PeReader>,
    /// which panel reads, by which token
    reads: Option<(u32, u32)>,
    /// the last token
    token: u32,
    available: bool,
    frame: Box<Frame>,
    /// when it came
    heard: f64,
    drops: Drops,
    dropped: u32,
    /// made when its panel opens: 4 MB
    pub analysis: Option<Box<Analysis>>,
    pub viz: Viz,
}

impl Default for Panels {
    fn default() -> Self {
        Self {
            reader: None,
            reads: None,
            token: 0,
            available: false,
            frame: Frame::boxed(),
            heard: 0.0,
            drops: Drops::since(0),
            dropped: 0,
            analysis: None,
            viz: Viz::default(),
        }
    }
}

impl Panels {
    /// `rest`: the height above the bar; the controls keep enough for two columns where there is that much
    pub fn height(scene: &Scene, rest: f32) -> f32 {
        if Level::shown(scene).panel == 0 { 0.0 } else { (rest - look::LOW - 1.0).max(rest * 0.5).min(300.0).floor() }
    }

    pub fn close(&mut self) {
        if let Some(r) = self.reader.filter(|_| self.reads.take().is_some()) {
            (r.open)(r.ctx, 0);
        }
        (self.analysis, self.available) = (None, false);
    }

    /// reads for the panel that is open
    pub fn follow(&mut self, ui: &Ui, scene: &Scene) {
        let Some(r) = self.reader else { return };
        let (panel, now) = (Level::shown(scene).panel, ui.input(|i| i.time));
        let wanted = (panel != 0).then_some((panel, scene.token));
        if self.reads != wanted {
            self.close();
        }
        if self.token != scene.token {
            self.token = scene.token;
            if wanted.is_none() && (r.open)(r.ctx, scene.token) {
                (r.open)(r.ctx, 0); // a window that was killed left the engine writing
            }
        }
        if wanted.is_none() {
            return;
        }
        if self.reads != wanted {
            self.reads = wanted;
            self.available = (r.open)(r.ctx, scene.token);
            self.heard = now;
            self.drops = Drops::since((r.dropped)(r.ctx));
            self.analysis = (panel == 1).then(Default::default);
            self.viz = Viz::default();
        }
        if !self.available {
            return;
        }
        self.dropped = self.drops.recent((r.dropped)(r.ctx), now);
        if (r.frame)(r.ctx, &mut *self.frame) {
            self.heard = now;
            match &mut self.analysis {
                Some(a) => a.take(&self.frame),
                None => self.viz.take(&self.frame, now),
            }
        }
        if let Some(a) = &mut self.analysis {
            let mut stereo = [0.0; 4096];
            loop {
                let n = (r.audio)(r.ctx, stereo.as_mut_ptr(), stereo.len() / 2).min(stereo.len() / 2);
                if n == 0 {
                    break;
                }
                a.hear(&stereo[..2 * n]);
            }
        }
        // the engine makes 30 frames a second; a moving string is another at every picture
        let rate = if panel == 2 && self.viz.moving(now) { 60.0 } else { 30.0 };
        ui.ctx().request_repaint_after(Duration::from_secs_f64(1.0 / rate));
    }

    pub fn show(&mut self, ui: &mut Ui, scene: &Scene, out: &Shared) {
        let area = ui.max_rect();
        ui.painter().rect_filled(area, 0.0, look::PANEL);
        let keys = Strip::of(area, [scene.has_soft, scene.has_sostenuto, scene.has_pedal]);
        let now = ui.input(|i| i.time);
        if let Some(a) = &mut self.analysis {
            let voices = scene.partials_offered.then(|| a.voices());
            let s = if self.available { status(now - self.heard > 1.0, voices, a.frozen, self.dropped) } else { String::new() };
            a.show(ui, area, &keys, scene, &s, self.available, out);
        } else {
            self.viz.show(ui, area, &keys, scene.bars, self.available, now);
        }
        ui.painter().hline(area.x_range(), area.top(), Stroke::new(1.0, look::LINE));
        ui.advance_cursor_after_rect(Rect::from_min_size(area.min, area.size()));
    }
}
