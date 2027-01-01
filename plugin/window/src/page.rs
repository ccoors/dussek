//! What the window shows and where: the header, the drawing with its rows at the left, the tabs at the right; in one column
//! where there is no room for two.

use crate::curve::Touch;
use crate::data::{Ask, Edit, Format, Item, Kind, Note, PeIds, Place, Scene};
use crate::felt::FeltTab;
use crate::mics::Mics;
use crate::pad::Pad;
use crate::panel::Panels;
use crate::strip::Foot;
use crate::widgets::{Hold, Typing, elsewhere};
use crate::{Shared, look};
use egui::{Align, Key, Label, Layout, Margin, Panel, Rect, RichText, Ui, vec2};
use std::collections::HashMap;

pub struct Page {
    pub format: Format,
    pub ids: PeIds,
    pub hold: Option<Hold>,
    /// the fader pressed last, and when
    pub pressed: Option<(u32, f64)>,
    pub typing: Option<Typing>,
    /// the item whose text was typed: the keyboard goes back to it
    pub typed: Option<u32>,
    /// the keyboard moved last, not the mouse: a control it stands on takes the keys
    pub by_keys: bool,
    /// a menu the keyboard opened: its chosen entry takes the focus
    pub entered: Option<u32>,
    /// the control whose menu was open at the last frame
    pub opened: Option<egui::Id>,
    /// a Tab closed it: from there on, back if so
    onward: Option<bool>,
    /// the buttons of an item that waits for MIDI, as drawn last
    pub waits: Vec<Rect>,
    note: Option<(Note, f64)>,
    /// a file's path, typed: where the system has no dialog
    pub ask: Option<Ask>,
    /// kept free at the bottom
    pub bottom: f32,
    /// the standalone's: no host wants the keys
    pub alone: bool,
    /// in a host's window that Tab leads into and out of
    pub edges: bool,
    /// the control that had the keys in the last frame
    followed: Option<egui::Id>,
    /// the keyboard comes in, at the end if back
    pub go: Option<bool>,
    /// it went past the last control, or back past the first
    pub leaves: Option<bool>,
    coming: bool,
    /// keys in the frame of the click that opened a text: the text's, in the next
    late: Vec<egui::Event>,
    /// the value typed last and what shows it: a Tab goes on from there
    pub back: Option<(u32, Option<egui::Id>)>,
    /// the names' column
    names: f32,
    pub rects: HashMap<u32, Rect>,
    pub touch: Touch,
    pub felt: FeltTab,
    pub mics: Mics,
    pub pad: Pad,
    pub foot: Foot,
    pub panels: Panels,
}

fn bar(name: &str, fill: egui::Color32, y: i8) -> Panel {
    Panel::top(name.to_owned()).show_separator_line(false).frame(egui::Frame::new().fill(fill).inner_margin(Margin::symmetric(look::PAD, y)))
}

fn name_width(ui: &Ui, i: &Item) -> f32 {
    let font = egui::TextStyle::Body.resolve(ui.style());
    let tag = if i.tag.is_some() { 60.0 } else { 0.0 };
    ui.painter().layout_no_wrap(i.name.clone(), font, look::TEXT).size().x.ceil() + 2.0 + tag
}

impl Page {
    pub fn new(format: Format, ids: PeIds) -> Self {
        Self {
            format,
            ids,
            hold: None,
            pressed: None,
            typing: None,
            typed: None,
            by_keys: false,
            opened: None,
            onward: None,
            entered: None,
            waits: Vec::new(),
            note: None,
            ask: None,
            bottom: 0.0,
            alone: false,
            edges: false,
            followed: None,
            go: None,
            leaves: None,
            coming: false,
            late: Vec::new(),
            back: None,
            names: look::NAME,
            rects: HashMap::new(),
            touch: Touch::default(),
            felt: FeltTab::default(),
            mics: Mics::default(),
            pad: Pad::default(),
            foot: Foot::default(),
            panels: Panels::default(),
        }
    }

    pub fn note(&mut self, ctx: &egui::Context, n: Note) {
        let end = ctx.input(|i| i.time) + n.seconds;
        self.note = Some((n, end));
    }

    pub fn show(&mut self, ui: &mut Ui, items: &[Item], scene: &Scene, out: &Shared) {
        ui.painter().rect_filled(ui.max_rect(), 0.0, look::BACK); // the parts leave some of it free
        self.come(ui);
        self.follow(ui, out);
        self.wait(ui, items, out);
        if self.bottom > 0.0 {
            Panel::bottom("free").exact_size(self.bottom).resizable(false).show_separator_line(false).frame(egui::Frame::NONE).show(ui, |_| {});
        }
        self.rects.clear();
        if self.typing.as_ref().is_some_and(|t| !items.iter().any(|i| i.id == t.id)) {
            self.typing = None; // its row is gone
        }
        let foot = Panel::bottom("foot").exact_size(Foot::height(scene, ui.available_size())).resizable(false).show_separator_line(false).frame(egui::Frame::NONE);
        foot.show(ui, |ui| self.foot.show(ui, &self.ids, self.format, scene, out));
        self.hands(ui);
        self.panels.follow(ui, scene);
        let high = Panels::height(scene, ui.available_height());
        if high > 0.0 {
            let panel = Panel::bottom("panel").exact_size(high).resizable(false).show_separator_line(false).frame(egui::Frame::NONE);
            panel.show(ui, |ui| self.panels.show(ui, scene, out));
        }
        if ui.available_height() < look::LOW {
            egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| self.low(ui, items, scene, out));
        } else {
            self.parts(ui, items, scene, out);
        }
        self.followed = ui.memory(|m| m.focused());
        // a drawing that is gone lets its point go
        let shown = |id| items.iter().any(|i| i.id == id);
        if !shown(self.ids.curve) {
            self.touch.gone();
        }
        if !shown(self.ids.felt) {
            self.felt.gone();
        }
        self.mics.done(out);
        self.pad.done(&self.ids, out);
        self.message(ui);
        self.path(ui, out);
        self.leave(ui);
        self.keep_late(ui);
    }

    fn edge(ui: &Ui, end: bool) -> egui::Id {
        let id = egui::Id::unique(("edge", end));
        // nowhere: the arrow keys do not come to it
        ui.interact(Rect::from_min_size(egui::Pos2::new(f32::INFINITY, f32::INFINITY), egui::Vec2::ZERO), id, egui::Sense::focusable_noninteractive());
        ui.ctx().accesskit_node_builder(id, |n| n.set_hidden());
        id
    }

    /// where the keyboard goes on from, before anything is drawn
    fn come(&mut self, ui: &Ui) {
        let late = std::mem::take(&mut self.late);
        let fresh = self.typing.as_ref().is_some_and(|t| t.fresh);
        ui.input_mut(|i| {
            i.events.splice(0..0, late).for_each(drop);
            // a text can only be left a frame after it has got the keyboard: what ends it waits
            let ends = |e: &egui::Event| matches!(e, egui::Event::Key { key: Key::Enter, pressed: true, .. });
            if let Some(at) = i.events.iter().position(ends).filter(|_| fresh) {
                self.late = i.events.split_off(at);
            }
        });
        if !self.late.is_empty() {
            ui.ctx().request_repaint();
        }
        let tab = ui.input(|i| {
            i.events.iter().find_map(|e| match e {
                egui::Event::Key { key: Key::Tab, pressed: true, modifiers, .. } => Some(modifiers.shift),
                _ => None,
            })
        });
        let none = ui.memory(|m| m.focused().is_none());
        let (start, end) = (egui::Id::unique(("edge", false)), egui::Id::unique(("edge", true)));
        let way = |back| if back { egui::FocusDirection::Previous } else { egui::FocusDirection::Next };
        let opened = self.opened.take();
        if let (Some(back), Some(id)) = (tab, opened) {
            // the list closes; on from its control in the next frame
            egui::Popup::close_all(ui.ctx());
            ui.memory_mut(|m| {
                m.move_focus(egui::FocusDirection::None);
                m.request_focus(id);
            });
            self.onward = Some(back);
            ui.ctx().request_repaint();
        } else if let Some(back) = self.onward.take() {
            ui.memory_mut(|m| m.move_focus(way(back)));
        } else if let Some(back) = self.go.take() {
            (self.by_keys, self.coming) = (true, back);
            ui.memory_mut(|m| {
                m.request_focus(if back { end } else { start });
                m.move_focus(way(back));
            });
        } else if let Some(back) = tab.filter(|_| none) {
            if let Some((_, Some(id))) = self.back.take() {
                ui.memory_mut(|m| m.request_focus(id));
            } else if self.edges {
                self.coming = back;
                ui.memory_mut(|m| m.request_focus(if back { end } else { start }));
            }
        }
        if self.edges {
            Self::edge(ui, false);
        }
    }

    fn leave(&mut self, ui: &Ui) {
        if !self.edges {
            return;
        }
        let end = Self::edge(ui, true);
        let start = egui::Id::unique(("edge", false));
        let at = ui.memory(|m| m.focused());
        // backward on its way in it stands there for a frame
        if !std::mem::take(&mut self.coming) && (at == Some(end) || at == Some(start)) {
            ui.memory_mut(|m| m.stop_text_input());
            self.leaves = Some(at == Some(start));
            self.by_keys = false;
        }
    }

    fn keep_late(&mut self, ui: &Ui) {
        if !self.typing.as_ref().is_some_and(|t| t.fresh) {
            return;
        }
        // Escape: at once
        if ui.input(|i| i.key_pressed(Key::Escape)) {
            self.typing = None;
            return;
        }
        ui.input(|i| {
            let release = i.events.iter().rposition(|e| matches!(e, egui::Event::PointerButton { pressed: false, .. }));
            let key = || i.events.iter().position(|e| matches!(e, egui::Event::Key { key: Key::Enter | Key::Space, pressed: true, .. }));
            if let Some(at) = release.or_else(key) {
                let keys = i.events[at + 1..].iter().filter(|e| matches!(e, egui::Event::Text(_) | egui::Event::Key { .. }));
                self.late = keys.cloned().collect();
            }
        });
        if !self.late.is_empty() {
            ui.ctx().request_repaint();
        }
    }

    fn path(&mut self, ui: &Ui, out: &Shared) {
        let Some(a) = &mut self.ask else { return };
        let mut done = None;
        let m = egui::Modal::new(egui::Id::unique("path")).show(ui.ctx(), |ui| {
            ui.set_width((ui.ctx().content_rect().width() - 60.0).clamp(80.0, 420.0));
            ui.label(RichText::new(&a.title).color(look::TEXT));
            ui.label(RichText::new("No file dialog on this system: type the path").size(12.0).color(look::DIM));
            let e = ui.add(egui::TextEdit::singleline(&mut a.path).desired_width(f32::INFINITY));
            ui.ctx().accesskit_node_builder(e.id, |n| n.set_label("Path"));
            if std::mem::take(&mut a.fresh) {
                e.request_focus();
            }
            let enter = e.lost_focus() && ui.input(|i| i.key_pressed(Key::Enter));
            ui.horizontal(|ui| {
                if ui.button("Open").clicked() || enter {
                    done = Some(crate::files::home(a.path.trim()));
                } else if ui.button("Cancel").clicked() {
                    done = Some(String::new());
                }
            });
        });
        if m.should_close() {
            done.get_or_insert_default();
        }
        if let Some(path) = done {
            out.edit(Edit::File(a.id, path));
            self.ask = None;
        }
    }

    /// the keys are this window's: a text, a menu, or a control the keyboard went to; else the host's (its Space plays)
    pub fn wants_keys(&self, ctx: &egui::Context) -> bool {
        self.typing.is_some() || self.ask.is_some() || egui::Popup::is_any_open(ctx) || self.by_keys && ctx.egui_wants_keyboard_input()
    }

    fn hands(&mut self, ui: &Ui) {
        ui.input(|i| {
            for e in &i.events {
                match e {
                    egui::Event::PointerButton { pressed: true, .. } => (self.by_keys, self.back) = (false, None),
                    egui::Event::Key { key: Key::Tab | Key::ArrowUp | Key::ArrowDown | Key::ArrowLeft | Key::ArrowRight, pressed: true, .. }
                    | egui::Event::AccessKitActionRequest(_) => self.by_keys = true,
                    _ => (),
                }
            }
        });
    }

    /// the window goes: what the hand holds and a wait for MIDI end with it
    pub fn end(&mut self, out: &Shared) {
        if let Some(h) = self.hold.take() {
            out.edit(Edit::End(h.id));
        }
        self.mics.end(out);
        self.pad.end(&self.ids, out);
        self.foot.hand.end(&self.ids, out); // no note stays on
        let waiting = crate::lock(&out.items).iter().find(|i| i.waiting).map(|i| i.id);
        if let Some(id) = waiting {
            out.edit(Edit::Learn(id, -1));
        }
    }

    /// notes the engine heard, each with the time since
    pub fn played(&mut self, now: f64, notes: impl Iterator<Item = (u8, f64)>) {
        notes.for_each(|(v, ago)| self.touch.notes.add(v, now - ago));
    }

    fn parts(&mut self, ui: &mut Ui, items: &[Item], scene: &Scene, out: &Shared) {
        let wide = ui.available_width() >= look::WIDE;
        bar("header", look::PANEL, 10).show(ui, |ui| self.header(ui, items, out));
        if wide {
            let w = ((ui.available_width() - 3.0 * look::PAD as f32) * look::SHARE).floor() + 2.0 * look::PAD as f32;
            let frame = egui::Frame::new().fill(look::BACK).inner_margin(Margin { left: look::PAD, right: look::PAD - 10, top: 14, bottom: 8 });
            Panel::left("drawing").exact_size(w).resizable(false).show_separator_line(false).frame(frame).show(ui, |ui| {
                egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
                    ui.set_max_width((ui.available_width() - 10.0).max(1.0)); // beside the scroll bar
                    self.side(ui, items, scene, true, out);
                    self.into_view(ui);
                });
            });
        }
        bar("tabs", look::BACK, 8).show(ui, |ui| self.tabs(ui, scene, out));
        let frame = egui::Frame::new().fill(look::BACK).inner_margin(Margin { left: look::PAD, right: 6, top: 2, bottom: 8 });
        egui::CentralPanel::default().frame(frame).show(ui, |ui| {
            egui::ScrollArea::vertical().id_salt(scene.tab).auto_shrink(false).show(ui, |ui| {
                ui.set_max_width((ui.available_width() - 10.0).max(1.0)); // beside the scroll bar
                self.tab(ui, items, scene, wide, out);
                self.into_view(ui);
            });
        });
    }

    /// in a scroll area, after its content: a control the keys have just gone to is not left out of sight
    fn into_view(&self, ui: &Ui) {
        let at = ui.memory(|m| m.focused()).filter(|at| self.by_keys && self.followed != Some(*at));
        let Some(r) = at.and_then(|at| ui.ctx().read_response(at)) else { return };
        let mine = r.layer_id == ui.layer_id() && ui.clip_rect().x_range().contains(r.rect.center().x);
        if mine && !r.interact_rect.contains_rect(r.rect) {
            ui.scroll_to_rect(r.rect.expand2(vec2(0.0, 8.0)), None);
        }
    }

    /// hardly any height: all of it under one scroll bar
    fn low(&mut self, ui: &mut Ui, items: &[Item], scene: &Scene, out: &Shared) {
        egui::Frame::new().fill(look::PANEL).inner_margin(Margin::symmetric(look::PAD, 10)).show(ui, |ui| self.header(ui, items, out));
        egui::Frame::new().inner_margin(Margin::symmetric(look::PAD, 8)).show(ui, |ui| {
            self.tabs(ui, scene, out);
            self.tab(ui, items, scene, false, out);
        });
        self.into_view(ui);
    }

    fn tab(&mut self, ui: &mut Ui, items: &[Item], scene: &Scene, wide: bool, out: &Shared) {
        if !wide && scene.tab == self.ids.tab_mics {
            self.side(ui, items, scene, false, out);
            ui.add_space(10.0);
        }
        let rows: Vec<&Item> = items.iter().filter(|i| i.place == Place::Tab).collect();
        let (drawings, rows): (Vec<&Item>, Vec<&Item>) = rows.into_iter().partition(|i| i.kind == Kind::Drawing);
        self.rows(ui, &rows, out);
        for i in drawings {
            if i.id == self.ids.curve {
                self.touch.show(ui, i, scene, out);
            } else if i.id == self.ids.felt {
                self.felt.show(ui, i, &self.ids, scene, out);
            } else if i.id == self.ids.morph_pad {
                let s = self.pad.show(ui, i, &self.ids, scene, out);
                self.learn(&s, i, out);
            }
        }
    }

    /// a wait for MIDI ends with Escape or a click elsewhere, which goes on as a click
    fn wait(&mut self, ui: &Ui, items: &[Item], out: &Shared) {
        let own = std::mem::take(&mut self.waits);
        let Some(i) = items.iter().find(|i| i.waiting) else { return };
        let ends = ui.input(|n| {
            n.key_pressed(Key::Escape) || n.pointer.any_pressed() && n.pointer.interact_pos().is_some_and(|p| elsewhere(p, &own))
        });
        if ends {
            out.edit(Edit::Learn(i.id, -1));
        }
    }

    fn header(&mut self, ui: &mut Ui, items: &[Item], out: &Shared) {
        let at_end = |i: &Item| i.id == self.ids.menu || i.id == self.ids.panic;
        let (end, rest): (Vec<&Item>, Vec<&Item>) = items.iter().filter(|i| i.place == Place::Header).partition(|i| at_end(i));
        if ui.available_width() < 300.0 {
            ui.horizontal_wrapped(|ui| rest.iter().chain(&end).for_each(|i| self.head(ui, i, out)));
            return;
        }
        ui.allocate_ui_with_layout(vec2(ui.available_width(), 0.0), Layout::right_to_left(Align::Min), |ui| {
            end.iter().rev().for_each(|i| self.head(ui, i, out));
            ui.with_layout(Layout::left_to_right(Align::Min).with_main_wrap(true), |ui| rest.iter().for_each(|i| self.head(ui, i, out)));
        });
    }

    fn head(&mut self, ui: &mut Ui, i: &Item, out: &Shared) {
        let room = ui.max_rect().width();
        match i.kind {
            Kind::Menu => self.menu(ui, i, if i.id == self.ids.menu { 34.0 } else { room.min(230.0) }, out),
            Kind::Switch => self.switch(ui, i, true, out),
            Kind::Button => self.press(ui, i, out),
            _ => {
                const VALUE: f32 = 72.0; // “-60.0 dB”
                let fixed = 52.0 + VALUE + 16.0;
                let track = (room - fixed).clamp(40.0, 150.0);
                ui.allocate_ui_with_layout(vec2(fixed + track, 26.0), Layout::left_to_right(Align::Center), |ui| {
                    ui.set_max_height(26.0);
                    self.slider(ui, i, 52.0, track, VALUE, out);
                });
            }
        }
    }

    fn slider(&mut self, ui: &mut Ui, i: &Item, name: f32, width: f32, value: f32, out: &Shared) {
        ui.spacing_mut().item_spacing.x = 8.0;
        let start = ui.cursor().min + vec2(name + 8.0, 0.0);
        self.name(ui, i, name, Some(Rect::from_min_size(start, vec2(width, 26.0))), out);
        self.fader(ui, i, width, value, out);
    }

    fn tabs(&mut self, ui: &mut Ui, scene: &Scene, out: &Shared) {
        ui.horizontal_wrapped(|ui| {
            ui.spacing_mut().item_spacing = vec2(0.0, 2.0);
            ui.spacing_mut().button_padding = vec2(4.0, 4.0);
            for (id, name) in &scene.tabs {
                let now = *id == scene.tab;
                let t = RichText::new(name).size(13.0).color(if now { look::TEXT } else { look::DIM });
                let s = ui.add(egui::Button::new(t).fill(egui::Color32::TRANSPARENT).frame_when_inactive(false));
                if now {
                    ui.painter().hline(s.rect.shrink(4.0).x_range(), s.rect.bottom(), egui::Stroke::new(2.0, look::ACCENT));
                }
                s.widget_info(|| egui::WidgetInfo::labeled(egui::Role::Tab, true, name));
                ui.ctx().accesskit_node_builder(s.id, |n| n.set_selected(now));
                self.from_here(&s);
                if s.clicked() && *id != scene.tab {
                    out.edit(Edit::Tab(*id));
                }
            }
        });
    }

    /// the drawing and its rows
    fn side(&mut self, ui: &mut Ui, items: &[Item], scene: &Scene, two: bool, out: &Shared) {
        self.mics.show(ui, two, &self.ids, scene, out);
        let mine = || items.iter().filter(|i| i.place == Place::Drawing);
        self.measure(ui, mine());
        for i in mine() {
            self.row(ui, i, out);
        }
    }

    fn rows(&mut self, ui: &mut Ui, items: &[&Item], out: &Shared) {
        self.measure(ui, items.iter().copied());
        let texts = items.iter().any(|i| matches!(i.kind, Kind::Text | Kind::Button));
        if texts || ui.available_width() < 2.0 * look::COLUMN + 30.0 {
            for i in items {
                self.row(ui, i, out);
            }
            return;
        }
        // two columns: cut in the middle, before a heading where one is near
        let half = items.len().div_ceil(2);
        let near = |k: &usize| k.abs_diff(half);
        let cut = (1..items.len()).filter(|&k| items[k].kind == Kind::Heading).min_by_key(near).filter(|k| near(k) <= items.len() / 5).unwrap_or(half);
        ui.spacing_mut().item_spacing.x = 30.0;
        ui.columns(2, |ui| {
            for (ui, part) in ui.iter_mut().zip([&items[..cut], &items[cut..]]) {
                ui.spacing_mut().item_spacing.x = 8.0;
                for i in part {
                    self.row(ui, i, out);
                }
            }
        });
    }

    /// the rows' names all in full, where half the width does for them
    fn measure<'a>(&mut self, ui: &Ui, items: impl Iterator<Item = &'a Item>) {
        let least = (ui.available_width() * 0.34).min(look::NAME);
        self.names = items.filter(|i| matches!(i.kind, Kind::Slider | Kind::Menu | Kind::Chips)).map(|i| name_width(ui, i)).fold(least, f32::max);
    }

    fn row(&mut self, ui: &mut Ui, i: &Item, out: &Shared) {
        match i.kind {
            Kind::Heading => {
                ui.add_space(8.0);
                ui.label(RichText::new(&i.name).strong().color(look::DIM));
                return;
            }
            Kind::Text if i.text.is_none() => {
                let t = RichText::new(&i.name);
                ui.add(Label::new(if i.value == 1.0 { t.size(17.0) } else if i.value == 2.0 { t.color(look::DIM) } else { t }).wrap());
                return;
            }
            _ => {}
        }
        let width = ui.available_width();
        let name = if i.kind == Kind::Switch { (width - 48.0).min(self.names.max(name_width(ui, i))) } else { self.names.min(width * 0.45) };
        self.mark(ui, i, |p, ui| {
            ui.allocate_ui_with_layout(vec2(width, look::ROW), Layout::left_to_right(Align::Center), |ui| {
                ui.set_min_height(look::ROW);
                ui.spacing_mut().item_spacing.x = 8.0;
                let room = (width - name - 8.0).max(1.0);
                match i.kind {
                    Kind::Slider => {
                        let value = look::value(ui.ctx());
                        p.slider(ui, i, name, (room - value - 8.0).max(40.0), value, out);
                    }
                    Kind::Button if i.choices.is_empty() => {
                        p.press(ui, i, out);
                        ui.add(Label::new(RichText::new(i.text.as_deref().unwrap_or("")).color(look::ACCENT_TEXT)).truncate());
                    }
                    Kind::Button | Kind::Text => {
                        p.name(ui, i, (width * 0.45).max(name), None, out);
                        p.buttons(ui, i, out);
                    }
                    _ => {
                        p.name(ui, i, name, None, out);
                        match i.kind {
                            Kind::Switch => p.switch(ui, i, false, out),
                            Kind::Menu => p.menu(ui, i, room.min(340.0), out),
                            _ => p.chips(ui, i, out),
                        }
                    }
                }
            });
        });
    }

    /// draws an item and keeps where
    fn mark(&mut self, ui: &mut Ui, i: &Item, draw: impl FnOnce(&mut Self, &mut Ui)) {
        let r = ui.scope(|ui| draw(self, ui)).response.rect;
        self.rects.insert(i.id, r);
    }

    fn message(&mut self, ui: &Ui) {
        let Some((n, end)) = &self.note else { return };
        let left = end - ui.input(|i| i.time);
        if left <= 0.0 {
            self.note = None;
            return;
        }
        ui.ctx().request_repaint_after(std::time::Duration::from_secs_f64(left));
        let all = ui.ctx().content_rect();
        let at = self.rects.get(&n.item).map_or(all.center_top() + vec2(-150.0, 60.0), |r| r.left_bottom() + vec2(0.0, 4.0));
        let area = egui::Area::new(egui::Id::unique("note")).order(egui::Order::Tooltip).interactable(false).fixed_pos(at).constrain_to(all.shrink(6.0));
        area.show(ui.ctx(), |ui| {
            egui::Frame::popup(ui.style()).stroke(egui::Stroke::new(1.0, look::ACCENT)).show(ui, |ui| {
                ui.set_max_width(320.0_f32.min(all.width() - 40.0));
                ui.strong(&n.title);
                ui.label(&n.body);
            });
        });
    }
}
