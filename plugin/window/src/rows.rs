//! What the window shows: the header (the instrument, the switches, the volume), the tabs' bar and the Sound tab's rows.

use crate::{Edit, Format, Kind, Row, Shared, formatted, look};
use egui::{Align, Layout, RichText, Sense, Ui, vec2};

pub struct Page {
    format: Format,
    /// the value being typed: the row's id, the text, whether it was just opened
    typing: Option<(u32, String, bool)>,
    /// the slider in hand
    held: Option<u32>,
    /// the row whose value was typed: the keyboard goes back to it
    typed: Option<u32>,
}

impl Page {
    pub fn new(format: Format) -> Self {
        Self { format, typing: None, held: None, typed: None }
    }

    pub fn show(&mut self, ui: &mut Ui, rows: &[Row], out: &Shared) {
        let pad = egui::Margin::symmetric(18, 12);
        egui::Panel::top("header").frame(egui::Frame::new().fill(look::PANEL).inner_margin(pad)).show(ui, |ui| {
            ui.horizontal_wrapped(|ui| {
                for r in rows.iter().filter(|r| r.header) {
                    match r.kind {
                        Kind::Menu => self.menu(ui, r, 250.0, out),
                        Kind::Switch => self.switch(ui, r, &r.name, out),
                        Kind::Slider => {
                            ui.allocate_ui_with_layout(vec2(330.0, 26.0), Layout::left_to_right(Align::Center), |ui| {
                                ui.label(RichText::new(&r.name).color(look::DIM));
                                self.slider(ui, r, 150.0, out);
                            });
                        }
                    }
                }
            });
        });
        egui::Panel::top("tabs").frame(egui::Frame::new().fill(look::BACK).inner_margin(egui::Margin::symmetric(18, 8))).show(ui, |ui| {
            ui.horizontal(|ui| {
                let _ = ui.selectable_label(true, "Sound");
                ui.label(RichText::new("a trial of one tab: the others are not built").small().color(look::DIM));
            });
        });
        egui::CentralPanel::default().frame(egui::Frame::new().fill(look::BACK).inner_margin(pad)).show(ui, |ui| {
            egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
                let shown: Vec<&Row> = rows.iter().filter(|r| !r.header).collect();
                let columns = if ui.available_width() >= 2.0 * look::COLUMN + 30.0 { 2 } else { 1 };
                let each = shown.len().div_ceil(columns).max(1);
                ui.spacing_mut().item_spacing.x = if columns == 2 { 30.0 } else { 10.0 };
                ui.columns(columns, |ui| {
                    for (ui, part) in ui.iter_mut().zip(shown.chunks(each)) {
                        ui.spacing_mut().item_spacing.x = 10.0;
                        for r in part {
                            self.row(ui, r, out);
                        }
                    }
                });
            });
        });
    }

    fn row(&mut self, ui: &mut Ui, r: &Row, out: &Shared) {
        ui.allocate_ui_with_layout(vec2(ui.available_width(), look::ROW), Layout::left_to_right(Align::Center), |ui| {
            ui.set_min_height(look::ROW);
            let name = ui
                .allocate_ui_with_layout(vec2(look::NAME, look::ROW), Layout::left_to_right(Align::Center), |ui| {
                    ui.set_min_width(look::NAME);
                    ui.add(egui::Label::new(&r.name).truncate())
                })
                .inner;
            if !r.tip.is_empty() {
                name.on_hover_text(&r.tip);
            }
            let room = ui.available_width();
            match r.kind {
                Kind::Slider => self.slider(ui, r, (room - look::VALUE - 10.0).max(60.0), out),
                Kind::Switch => self.switch(ui, r, "", out),
                Kind::Menu => self.menu(ui, r, room, out),
            }
        });
    }

    fn set(&self, r: &Row, value: f32, out: &Shared) {
        out.edit(Edit::Begin(r.id));
        out.edit(Edit::Value(r.id, value));
        out.edit(Edit::End(r.id));
    }

    fn slider(&mut self, ui: &mut Ui, r: &Row, width: f32, out: &Shared) {
        let mut v = r.value;
        ui.spacing_mut().slider_width = width;
        let step = if r.integer { 1.0 } else { 0.0 };
        let s = ui.push_id(r.id, |ui| ui.add(egui::Slider::new(&mut v, r.min..=r.max).step_by(step).show_value(false))).inner;
        let shown = formatted(self.format, r.id, v);
        ui.ctx().accesskit_node_builder(s.id, |n| {
            n.set_label(r.name.as_str());
            n.set_value(shown.as_str());
            n.set_description(r.tip.as_str());
        });
        if s.drag_started() {
            self.held = Some(r.id);
            out.edit(Edit::Begin(r.id));
        }
        // the slider itself senses drags alone
        if s.contains_pointer() && ui.input(|i| i.pointer.button_double_clicked(egui::PointerButton::Primary)) {
            v = r.def;
        }
        if v != r.value {
            if self.held == Some(r.id) { out.edit(Edit::Value(r.id, v)) } else { self.set(r, v, out) }
        }
        if s.drag_stopped() && self.held.take().is_some() {
            out.edit(Edit::End(r.id));
        }
        if !r.tip.is_empty() {
            s.on_hover_text(&r.tip);
        }
        self.value(ui, r, &shown, out);
    }

    /// the value as text: a click opens it for typing
    fn value(&mut self, ui: &mut Ui, r: &Row, shown: &str, out: &Shared) {
        let size = vec2(look::VALUE, 24.0);
        if let Some((id, text, fresh)) = &mut self.typing
            && *id == r.id
        {
            let e = ui.add_sized(size, egui::TextEdit::singleline(text).id_salt(("value", r.id)));
            if *fresh {
                e.request_focus();
                if let Some(mut s) = egui::TextEdit::load_state(ui.ctx(), e.id) {
                    let all = egui::text::CCursorRange::two(egui::text::CCursor::default(), egui::text::CCursor::new(text.chars().count()));
                    s.cursor.set_char_range(Some(all));
                    s.store(ui.ctx(), e.id);
                }
                *fresh = false;
            } else if e.lost_focus() {
                if !ui.input(|i| i.key_pressed(egui::Key::Escape)) {
                    out.edit(Edit::Text(r.id, std::mem::take(text)));
                }
                // Tab has moved on already; after Enter and Escape the value keeps the keyboard
                self.typed = ui.input(|i| i.key_pressed(egui::Key::Enter) || i.key_pressed(egui::Key::Escape)).then_some(r.id);
                self.typing = None;
            }
            return;
        }
        let b = ui
            .allocate_ui_with_layout(size, Layout::right_to_left(Align::Center), |ui| {
                ui.set_min_width(look::VALUE);
                ui.spacing_mut().button_padding.x = 4.0;
                ui.add(egui::Button::new(RichText::new(shown).color(look::DIM)).frame_when_inactive(false).truncate())
            })
            .inner;
        ui.ctx().accesskit_node_builder(b.id, |n| n.set_label(format!("{}: {shown}, type a value", r.name)));
        if self.typed == Some(r.id) {
            self.typed = None;
            b.request_focus();
        }
        if b.clicked() {
            self.typing = Some((r.id, shown.to_owned(), true));
        }
    }

    fn switch(&mut self, ui: &mut Ui, r: &Row, label: &str, out: &Shared) {
        let on = r.value >= 0.5;
        let s = if label.is_empty() {
            let (rect, mut s) = ui.allocate_exact_size(vec2(40.0, 22.0), Sense::click());
            s.widget_info(|| egui::WidgetInfo::selected(egui::Role::Switch, true, on, &r.name));
            let t = ui.ctx().animate_bool_responsive(s.id, on);
            let p = ui.painter();
            p.rect_filled(rect, 11.0, egui::lerp(egui::Rgba::from(look::LINE)..=egui::Rgba::from(look::ACCENT), t));
            p.circle_filled(egui::pos2(egui::lerp(rect.left() + 11.0..=rect.right() - 11.0, t), rect.center().y), 8.0, look::TEXT);
            if s.has_focus() {
                p.rect_stroke(rect.expand(2.0), 13.0, egui::Stroke::new(1.5, look::ACCENT), egui::StrokeKind::Outside);
            }
            if s.clicked() {
                s.mark_changed();
            }
            s
        } else {
            ui.add(egui::Button::new(label).selected(on))
        };
        if s.clicked() {
            self.set(r, if on { 0.0 } else { 1.0 }, out);
        }
        if !r.tip.is_empty() {
            s.on_hover_text(&r.tip);
        }
    }

    fn menu(&mut self, ui: &mut Ui, r: &Row, width: f32, out: &Shared) {
        let now = (r.value - r.min).max(0.0) as usize;
        let shown = r.labels.get(now).map_or("", String::as_str);
        let c = egui::ComboBox::from_id_salt(("menu", r.id)).width(width - 20.0).selected_text(shown).show_ui(ui, |ui| {
            let mut group = "";
            for (i, l) in r.labels.iter().enumerate() {
                if let Some(g) = r.groups.get(i)
                    && g != group
                {
                    group = g;
                    ui.add_space(6.0);
                    ui.label(RichText::new(g).small().color(look::DIM));
                }
                let s = ui.selectable_label(i == now, l);
                if i == now && ui.is_sizing_pass() {
                    s.scroll_to_me(Some(Align::Center));
                }
                if s.clicked() && i != now {
                    self.set(r, r.min + i as f32, out);
                }
            }
        });
        ui.ctx().accesskit_node_builder(c.response.id, |n| n.set_label(format!("{}: {shown}", r.name)));
        if !r.tip.is_empty() {
            c.response.on_hover_text(&r.tip);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use egui_kittest::{Harness, kittest::{NodeT, Queryable}};

    extern "C" fn db(_: u32, value: f32, out: *mut std::ffi::c_char, size: usize) {
        for (i, b) in format!("{value:.1} dB\0").bytes().enumerate().take(size) {
            unsafe { *out.add(i) = b as _ };
        }
    }

    #[test]
    fn a_reader_hears_a_slider_s_name_and_value() {
        let row = Row {
            id: 7,
            kind: Kind::Slider,
            header: false,
            name: "Bass level".into(),
            tip: String::new(),
            value: 1.5,
            min: -12.0,
            max: 12.0,
            def: 0.0,
            integer: false,
            labels: vec![],
            groups: vec![],
        };
        let (mut page, out) = (Page::new(db), Shared::default());
        let h = Harness::new_ui(|ui| page.show(ui, std::slice::from_ref(&row), &out));
        let s = h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass level");
        assert_eq!(s.accesskit_node().value().as_deref(), Some("1.5 dB"));
    }
}
