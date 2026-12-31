//! The controls: a fader with its value, a switch, a menu, chips, a row with buttons. Each says what the hand did as edits.

use crate::data::{Choice, Edit, Item, formatted};
use crate::page::Page;
use crate::{Shared, look};
use egui::accesskit::{Action, ActionData, HasPopup, Role};
use egui::{Align, Button, Id, Key, Label, Layout, Popup, PopupCloseBehavior, Pos2, Rect, Response, RichText, Sense, Ui, pos2, vec2};

/// a fader in hand: its value is the hand's until it lets go
pub struct Hold {
    pub id: u32,
    pub value: f32,
    range: (f32, f32),
    integer: bool,
    track: Rect,
    /// a tenth of the way with Shift
    fine: bool,
    /// from the value where the hand took it (the label, Shift), else the value is under the pointer
    relative: bool,
    from: (f32, f32),
}

impl Hold {
    #[cfg(test)]
    pub fn on(id: u32) -> Self {
        let track = Rect::from_min_size(Pos2::ZERO, vec2(100.0, 20.0));
        Self { id, value: 0.0, range: (0.0, 1.0), integer: false, track, fine: false, relative: false, from: (0.0, 0.0) }
    }
    fn norm(&self) -> f32 {
        (self.value - self.range.0) / (self.range.1 - self.range.0).max(f32::MIN_POSITIVE)
    }
    fn at(&self, x: f32) -> f32 {
        let n = if self.relative {
            self.from.1 + (x - self.from.0) / self.track.width() * if self.fine { 0.1 } else { 1.0 }
        } else {
            (x - self.track.left()) / self.track.width()
        };
        let v = self.range.0 + n.clamp(0.0, 1.0) * (self.range.1 - self.range.0);
        if self.integer { v.round() } else { v }
    }
}

/// a text being typed: a value, or what a choice asks for
pub struct Typing {
    pub id: u32,
    code: i32,
    text: String,
    /// as it was: left so, it is no edit
    was: String,
    /// not drawn yet
    pub fresh: bool,
    /// when it was first drawn
    since: f64,
}

/// where the keyboard is in a menu: the entry that is chosen has a fill of its own
fn ring(ui: &Ui, s: &Response) {
    if s.has_focus() {
        ui.painter().rect_stroke(s.rect, 5.0, egui::Stroke::new(1.5, look::ACCENT_TEXT), egui::StrokeKind::Inside);
    }
}

/// for a reader: whether what this opens is open, and that it may ask for it
fn opens(n: &mut egui::accesskit::Node, open: bool) {
    n.set_expanded(open);
    n.add_action(if open { Action::Collapse } else { Action::Expand });
}

/// `Page::entered`: a group's own menu
const IN_GROUP: u32 = u32::MAX;

/// three lines at most: what it is, what it does, how to use it
pub fn tip(s: Response, i: &Item) -> Response {
    if i.tip.is_empty() {
        return s;
    }
    s.on_hover_ui(|ui| {
        ui.set_max_width(look::TIP);
        if !i.title.is_empty() {
            ui.strong(&i.title);
        }
        ui.label(&i.tip);
        if !i.gestures.is_empty() {
            ui.label(RichText::new(&i.gestures).small().color(look::DIM));
        }
    })
}

/// where the first button went down (or up) in this frame
pub fn button(i: &egui::InputState, down: bool) -> Option<egui::Pos2> {
    i.events.iter().find_map(|e| match e {
        egui::Event::PointerButton { pos, button: egui::PointerButton::Primary, pressed, .. } if *pressed == down => Some(*pos),
        _ => None,
    })
}

/// The keys held through a change of the window's focus: egui forgets them there, and egui-baseview tells of a change
/// alone. A click into a window that had no keyboard (a host's) is such a change, in the frame of the click.
#[derive(Default)]
pub struct Held(egui::Modifiers);

impl egui::Plugin for Held {
    fn debug_name(&self) -> &'static str {
        "held keys"
    }
    fn input_hook(&mut self, _: &egui::Context, input: &mut egui::RawInput) {
        let mut events = Vec::with_capacity(input.events.len());
        for e in input.events.drain(..) {
            let lost = matches!(e, egui::Event::WindowFocused(false));
            if let egui::Event::ModifiersChanged(m) = e {
                self.0 = m;
            }
            events.push(e);
            if lost && self.0.any() {
                events.push(egui::Event::ModifiersChanged(self.0));
            }
        }
        input.events = events;
    }
}

impl Page {
    /// the hand on its fader, before anything is drawn: the fader may be gone from the page by now
    pub fn follow(&mut self, ui: &Ui, out: &Shared) {
        let Some(h) = &mut self.hold else { return };
        // let go where the button came up: what follows in the same frame is another's
        let (up, last, shift, down) =
            ui.input(|i| (button(i, false), i.pointer.interact_pos(), i.modifiers.shift, i.pointer.primary_down()));
        let (pos, down) = (up.or(last), down && up.is_none());
        if let Some(p) = pos {
            if shift != h.fine {
                (h.fine, h.relative, h.from) = (shift, true, (p.x, h.norm())); // go on from here
            }
            let v = h.at(p.x);
            if v != h.value {
                h.value = v;
                out.edit(Edit::Value(h.id, v));
            }
        }
        if !down {
            out.edit(Edit::End(h.id));
            self.hold = None;
        }
    }

    /// a control's whole edit
    pub fn set(&self, id: u32, value: f32, out: &Shared) {
        out.edit(Edit::Begin(id));
        out.edit(Edit::Value(id, value));
        out.edit(Edit::End(id));
    }

    /// the button goes down on a fader's track or its label
    fn take(&mut self, ui: &Ui, s: &Response, i: &Item, track: Rect, label: bool, out: &Shared) {
        let (pressed, down, shift, now) = ui.input(|n| (n.pointer.primary_pressed(), n.pointer.primary_down(), n.modifiers.shift, n.time));
        // down and up within one frame is a click alone
        if !pressed || !(s.is_pointer_button_down_on() || s.clicked()) {
            return;
        }
        let Some(p) = ui.input(|n| button(n, true).or(n.pointer.interact_pos())) else { return };
        if !s.interact_rect.contains(p) {
            return; // let go and pressed elsewhere in one frame: egui still counts it as this one's
        }
        if self.pressed.is_some_and(|(id, at)| id == i.id && now - at < 0.4) {
            self.pressed = None;
            return self.set(i.id, i.def, out);
        }
        self.pressed = Some((i.id, now));
        let mut h = Hold {
            id: i.id,
            value: i.value,
            range: (i.min, i.max),
            integer: i.integer,
            track,
            fine: shift,
            relative: label || shift,
            from: (p.x, 0.0),
        };
        h.from.1 = h.norm();
        out.edit(Edit::Begin(i.id));
        let v = h.at(p.x);
        if v != h.value {
            h.value = v;
            out.edit(Edit::Value(i.id, v));
        }
        if down { self.hold = Some(h) } else { out.edit(Edit::End(i.id)) }
    }

    /// a click leaves the keyboard to the host, but the Tab key goes on from what was clicked
    pub fn from_here(&mut self, s: &Response) {
        if !self.by_keys && (s.is_pointer_button_down_on() || s.clicked()) {
            self.back = Some((u32::MAX, Some(s.id)));
        }
    }

    /// what a control's right-click offers
    pub fn learn(&self, s: &Response, i: &Item, out: &Shared) {
        if i.learn.is_empty() {
            return;
        }
        Popup::context_menu(s).id(s.id.with("learn")).show(|ui| {
            for c in &i.learn {
                if ui.button(&c.text).clicked() {
                    out.edit(Edit::Learn(i.id, c.code));
                }
            }
        });
    }

    /// a control's name, cut to its room, with its tied CC
    pub fn name(&mut self, ui: &mut Ui, i: &Item, width: f32, track: Option<Rect>, out: &Shared) {
        let (rect, _) = ui.allocate_exact_size(vec2(width, ui.available_height().min(look::ROW)), Sense::hover());
        let mut u = ui.new_child(egui::UiBuilder::new().max_rect(rect).layout(Layout::left_to_right(Align::Center)));
        u.spacing_mut().item_spacing.x = 6.0;
        let tag = if i.waiting { Some("waiting for MIDI…") } else { i.tag.as_deref() };
        if let Some(t) = tag {
            u.with_layout(Layout::right_to_left(Align::Center), |u| {
                u.add(Label::new(RichText::new(t).small().color(look::ACCENT_TEXT)).truncate());
                u.with_layout(Layout::left_to_right(Align::Center), |u| u.add(Label::new(&i.name).truncate()));
            });
        } else {
            u.add(Label::new(&i.name).truncate());
        }
        let sense = if track.is_some() { Sense::CLICK | Sense::DRAG } else { Sense::CLICK }; // no stop for the Tab key
        let s = tip(ui.interact(rect, Id::unique(("name", i.id)), sense), i);
        self.learn(&s, i, out);
        if let Some(t) = track {
            self.take(ui, &s, i, t, true, out);
        }
    }

    pub fn fader(&mut self, ui: &mut Ui, i: &Item, width: f32, value: f32, out: &Shared) {
        let (rect, _) = ui.allocate_exact_size(vec2(width, 26.0), Sense::hover());
        let track = rect.shrink2(vec2(look::KNOB, 0.0));
        let s = ui.interact(rect, Id::unique(("fader", i.id)), Sense::click_and_drag());
        self.take(ui, &s, i, track, false, out);
        self.from_here(&s);
        let shown = self.hold.as_ref().filter(|h| h.id == i.id).map_or(i.value, |h| h.value);
        let words = i.text.clone().unwrap_or_else(|| formatted(self.format, i.id, shown));

        let range = i.max - i.min;
        let focus = s.has_focus(); // not within ui.input: both lock the context
        if focus {
            ui.memory_mut(|m| m.set_focus_lock_filter(s.id, egui::EventFilter { horizontal_arrows: true, vertical_arrows: true, ..Default::default() }));
        }
        let (steps, shift, asked) = ui.input(|n| {
            let count = |k, a| n.num_accesskit_action_requests(s.id, a) + if focus { n.num_presses(k) } else { 0 };
            let asked = n.accesskit_action_requests(s.id, Action::SetValue).filter_map(|r| match r.data {
                Some(ActionData::NumericValue(v)) => Some(v as f32),
                _ => None,
            });
            let more = count(Key::ArrowRight, Action::Increment) + if focus { n.num_presses(Key::ArrowUp) } else { 0 };
            let less = count(Key::ArrowLeft, Action::Decrement) + if focus { n.num_presses(Key::ArrowDown) } else { 0 };
            (more as f32 - less as f32, n.modifiers.shift, asked.last())
        });
        let step = if i.integer { 1.0 } else { range / if shift { 1000.0 } else { 100.0 } };
        let (pages, end) = ui.input(|n| {
            let pages = n.num_presses(Key::PageUp) as f32 - n.num_presses(Key::PageDown) as f32;
            (pages, if n.key_pressed(Key::Home) { Some(i.min) } else { n.key_pressed(Key::End).then_some(i.max) })
        });
        let (pages, end) = if focus { (pages, end) } else { (0.0, None) };
        let far = if i.integer { (range / 10.0).round().max(1.0) } else { range / 10.0 };
        let v = asked.or(end).unwrap_or(shown + steps * step + pages * far).clamp(i.min, i.max);
        if (steps != 0.0 || pages != 0.0 || end.is_some() || asked.is_some()) && v != shown && self.hold.is_none() {
            self.set(i.id, if i.integer { v.round() } else { v }, out);
        }

        s.widget_info(|| egui::WidgetInfo::slider(true, shown as f64, &i.name));
        ui.ctx().accesskit_node_builder(s.id, |n| {
            n.set_value(words.as_str());
            n.set_description(i.tip.as_str());
            n.set_min_numeric_value(i.min as f64);
            n.set_max_numeric_value(i.max as f64);
            n.set_numeric_value_step(step as f64);
            n.set_orientation(egui::accesskit::Orientation::Horizontal); // else VoiceOver calls it a circular one
            for a in [Action::SetValue, Action::Increment, Action::Decrement] {
                n.add_action(a);
            }
        });
        let hot = s.contains_pointer() || s.has_focus() || self.hold.as_ref().is_some_and(|h| h.id == i.id);
        let x = egui::lerp(track.x_range(), ((shown - i.min) / range.max(f32::MIN_POSITIVE)).clamp(0.0, 1.0));
        let y = track.center().y;
        let p = ui.painter();
        let rail = Rect::from_x_y_ranges(rect.x_range(), y - 2.0..=y + 2.0);
        p.rect_filled(rail, 2.0, look::LINE);
        p.rect_filled(rail.with_max_x(x), 2.0, look::ACCENT);
        p.circle_filled(pos2(x, y), if hot { look::KNOB } else { look::KNOB - 1.0 }, if hot { look::ACCENT_TEXT } else { look::ACCENT });
        if s.has_focus() {
            p.circle_stroke(pos2(x, y), look::KNOB + 3.0, egui::Stroke::new(1.5, look::ACCENT_TEXT));
        }
        let s = tip(s, i);
        self.learn(&s, i, out);
        self.value(ui, i, &words, value, out);
    }

    /// the value as text: a click opens it for typing
    fn value(&mut self, ui: &mut Ui, i: &Item, shown: &str, width: f32, out: &Shared) {
        let size = vec2(width, 24.0);
        if self.typed_here(ui, i, size, out) {
            return;
        }
        let b = ui
            .allocate_ui_with_layout(size, Layout::right_to_left(Align::Center), |ui| {
                ui.set_min_width(size.x);
                ui.spacing_mut().button_padding = vec2(4.0, 2.0); // within the row: a higher one would sit lower
                ui.spacing_mut().interact_size.y = size.y;
                ui.add(Button::new(RichText::new(shown).color(look::DIM)).frame_when_inactive(false).truncate())
            })
            .inner;
        ui.ctx().accesskit_node_builder(b.id, |n| n.set_label(format!("{}: {shown}, type a value", i.name)));
        if self.typed == Some(i.id) {
            self.typed = None;
            b.request_focus();
        }
        if let Some((_, at)) = self.back.as_mut().filter(|(id, _)| *id == i.id) {
            *at = Some(b.id);
        }
        if b.clicked() {
            self.type_into(i.id, 0, shown.to_owned());
        }
    }

    pub fn type_into(&mut self, id: u32, code: i32, text: String) {
        self.typing = Some(Typing { id, code, was: text.clone(), text, fresh: true, since: 0.0 });
    }

    /// the item's open text field, if it has one
    fn typed_here(&mut self, ui: &mut Ui, i: &Item, size: egui::Vec2, out: &Shared) -> bool {
        let Some(t) = self.typing.as_mut().filter(|t| t.id == i.id) else { return false };
        let id = Id::unique(("typing", i.id));
        let fresh = std::mem::take(&mut t.fresh);
        let now = ui.input(|n| n.time);
        if fresh {
            t.since = now;
        }
        // a double click's second one chooses a word: here the whole text stays chosen
        let again = !fresh && now - t.since < 0.6 && t.text == t.was && ui.input(|n| n.pointer.any_pressed() || n.pointer.any_released());
        // before it is drawn: keys that came since the click are its own already, over the old text
        if fresh {
            ui.memory_mut(|m| m.request_focus(id));
        }
        let all = |ctx: &egui::Context, t: &Typing| {
            let end = egui::text::CCursor::new(t.text.chars().count());
            let mut s = egui::text_edit::TextEditState::default();
            s.cursor.set_char_range(Some(egui::text::CCursorRange::two(egui::text::CCursor::default(), end)));
            s.store(ctx, id);
        };
        if fresh {
            all(ui.ctx(), t);
        }
        let e = ui.add_sized(size, egui::TextEdit::singleline(&mut t.text).id(id));
        if again {
            all(ui.ctx(), t);
        }
        // open without the keyboard it would take no key, not even the one that ends it
        if !e.has_focus() && !e.lost_focus() {
            e.request_focus();
            ui.ctx().request_repaint();
        }
        ui.ctx().accesskit_node_builder(e.id, |n| n.set_label(i.name.as_str()));
        if e.lost_focus() {
            let (enter, escape) = ui.input(|n| (n.key_pressed(Key::Enter), n.key_pressed(Key::Escape)));
            // what a choice asked for is meant only with Enter; a value also by a click elsewhere
            if t.code != 0 && enter || t.code == 0 && !escape && t.text != t.was {
                out.edit(Edit::Text(i.id, t.code, std::mem::take(&mut t.text)));
            }
            // Tab has moved on already; after Enter and Escape the value keeps the keyboard, if that came to it: a click's
            // goes back to the host
            self.typed = (self.by_keys && (enter || escape)).then_some(i.id);
            self.back = (!self.by_keys && (enter || escape)).then_some((i.id, None));
            self.typing = None;
        }
        true
    }

    /// `label`: a button with it, else a switch beside its name
    pub fn switch(&mut self, ui: &mut Ui, i: &Item, label: bool, out: &Shared) {
        let on = i.value >= 0.5;
        let s = if label {
            let text = if i.waiting { "waiting for MIDI…".into() } else { i.tag.as_ref().map_or(i.name.clone(), |t| format!("{} · {t}", i.name)) };
            ui.add(Button::new(text).selected(on)) // no scope of its own: it could not wrap
        } else {
            let (rect, _) = ui.allocate_exact_size(vec2(40.0, 22.0), Sense::hover());
            let s = ui.interact(rect, Id::unique(("switch", i.id)), Sense::click());
            let t = ui.ctx().animate_bool_responsive(s.id, on);
            let p = ui.painter();
            p.rect_filled(rect, 11.0, egui::lerp(egui::Rgba::from(look::LINE)..=egui::Rgba::from(look::ACCENT), t));
            p.circle_filled(pos2(egui::lerp(rect.left() + 11.0..=rect.right() - 11.0, t), rect.center().y), 8.0, look::TEXT);
            if s.has_focus() {
                p.rect_stroke(rect.expand(2.0), 13.0, egui::Stroke::new(1.5, look::ACCENT_TEXT), egui::StrokeKind::Outside);
            }
            s
        };
        self.from_here(&s);
        s.widget_info(|| egui::WidgetInfo::selected(egui::Role::Switch, true, on, &i.name));
        ui.ctx().accesskit_node_builder(s.id, |n| n.set_description(i.tip.as_str()));
        if s.clicked() {
            self.set(i.id, if on { 0.0 } else { 1.0 }, out);
        }
        self.learn(&tip(s, i), i, out);
    }

    pub fn menu(&mut self, ui: &mut Ui, i: &Item, width: f32, out: &Shared) {
        if self.typed_here(ui, i, vec2(width, 26.0), out) {
            return;
        }
        let shown = i.text.as_deref().unwrap_or("");
        let b = Button::new(shown).truncate().min_size(vec2(width, 26.0));
        // the arrow at the right; the text cut before it
        let b = if width > 60.0 { b.right_text(RichText::new("▾").small().color(look::DIM)) } else { b };
        let layout = Layout::left_to_right(Align::Center);
        let b = ui.allocate_ui_with_layout(vec2(width, 26.0), layout, |ui| ui.push_id(i.id, |ui| ui.add(b)).inner).inner;
        self.rects.insert(i.id, b.rect);
        if self.typed == Some(i.id) {
            self.typed = None;
            b.request_focus();
        }
        let popup = Popup::default_response_id(&b);
        // a reader opens and closes it by what it is, too
        let asked = |a| ui.input(|n| n.has_accesskit_action_request(b.id, a));
        if asked(Action::Expand) {
            self.entered = Some(i.id);
            Popup::open_id(ui.ctx(), popup);
        } else if asked(Action::Collapse) {
            Popup::close_id(ui.ctx(), popup);
        }
        let open = Popup::is_id_open(ui.ctx(), popup);
        let orders = i.id == self.ids.menu; // nothing is chosen there
        b.widget_info(|| egui::WidgetInfo::labeled(if orders { egui::Role::Button } else { egui::Role::ComboBox }, true, &i.name));
        ui.ctx().accesskit_node_builder(b.id, |n| {
            if !orders {
                n.set_value(shown);
            }
            n.set_description(i.tip.as_str());
            n.set_has_popup(if orders { HasPopup::Menu } else { HasPopup::Listbox });
            opens(n, open);
        });
        self.arrows(ui, &b, i, out);
        if b.clicked() && !open && self.by_keys {
            self.entered = Some(i.id);
        }
        let nested = [self.ids.instrument, self.ids.morph_add, self.ids.menu].contains(&i.id);
        // what is picked closes it, unless it asks again
        Popup::menu(&b).close_behavior(PopupCloseBehavior::CloseOnClickOutside).gap(4.0).show(|ui| {
            ui.set_min_width(width.max(180.0));
            if nested { self.groups(ui, i, out) } else { self.list(ui, i, &i.choices, true, out) }
        });
        if Popup::is_id_open(ui.ctx(), popup) {
            self.opened = Some(b.id);
        }
        if open && ui.input(|n| n.key_pressed(Key::Escape)) {
            self.by_keys |= self.alone;
            if self.by_keys { b.request_focus() } else { self.back = Some((u32::MAX, Some(b.id))) }
        }
        self.from_here(&b);
        if !Popup::is_any_open(ui.ctx()) {
            self.learn(&tip(b, i), i, out);
        } else {
            self.learn(&b, i, out);
        }
    }

    /// a closed menu's arrows choose the value before or after
    fn arrows(&mut self, ui: &Ui, b: &Response, i: &Item, out: &Shared) {
        if !b.has_focus() || Popup::is_any_open(ui.ctx()) || !i.choices.iter().any(|c| c.steps) {
            return;
        }
        ui.memory_mut(|m| m.set_focus_lock_filter(b.id, egui::EventFilter { vertical_arrows: true, ..Default::default() }));
        let steps = ui.input(|n| n.num_presses(Key::ArrowDown) as isize - n.num_presses(Key::ArrowUp) as isize);
        if steps == 0 {
            return;
        }
        let values: Vec<&Choice> = i.choices.iter().filter(|c| c.steps).collect();
        let last = values.len() as isize - 1;
        let to = match values.iter().position(|c| c.chosen) {
            Some(now) => (now as isize + steps).clamp(0, last),
            None if steps > 0 => 0,
            None => last,
        };
        let c = values[to as usize];
        if !c.chosen {
            out.edit(Edit::Choice(i.id, c.code));
        }
    }

    /// a long menu: its groups first, each a menu of its own
    fn groups(&mut self, ui: &mut Ui, i: &Item, out: &Shared) {
        let mut enter = self.entered == Some(i.id) && !ui.is_sizing_pass();
        let any = i.choices.iter().any(|c| c.chosen && c.group.is_some());
        for part in i.choices.chunk_by(|a, b| a.group == b.group) {
            match &part[0].group {
                None => self.list(ui, i, part, false, out),
                Some(g) => {
                    let now = part.iter().any(|c| c.chosen);
                    let s = ui.menu_button(if now { RichText::new(g).color(look::ACCENT_TEXT) } else { RichText::new(g) }, |ui| {
                        ui.set_min_width(180.0);
                        if self.entered == Some(IN_GROUP) && !ui.is_sizing_pass() {
                            self.entered = Some(i.id); // the list's, now
                        }
                        self.list(ui, i, part, false, out);
                    });
                    ring(ui, &s.response);
                    let open = Popup::is_id_open(ui.ctx(), egui::containers::menu::SubMenu::id_from_widget_id(s.response.id));
                    ui.ctx().accesskit_node_builder(s.response.id, |n| {
                        n.set_role(Role::MenuItem);
                        n.set_has_popup(HasPopup::Menu);
                        n.set_expanded(open);
                    });
                    if enter && (now || !any) {
                        (enter, self.entered) = (false, None);
                        s.response.request_focus();
                    } else if s.response.clicked() && self.by_keys {
                        self.entered = Some(IN_GROUP);
                    }
                }
            }
        }
    }

    fn list(&mut self, ui: &mut Ui, i: &Item, choices: &[Choice], headings: bool, out: &Shared) {
        let room = (ui.ctx().content_rect().height() - 60.0).max(120.0);
        egui::ScrollArea::vertical().max_height(room).show(ui, |ui| {
            // for a reader: a list, and where in it an entry stands
            let values = choices.iter().filter(|c| c.steps).count();
            let mut at = 0;
            let (mut ends, mut inside) = (None, false); // the first and the last entry; whether the keyboard is on one
            if values > 0 {
                ui.ctx().accesskit_node_builder(ui.unique_id(), |n| {
                    n.set_role(Role::ListBox);
                    n.set_label(i.name.as_str());
                    n.set_size_of_set(values);
                });
            }
            let mut group = &None;
            for c in choices {
                if headings && c.group != *group {
                    group = &c.group;
                    ui.add_space(4.0);
                    ui.label(RichText::new(group.as_deref().unwrap_or("")).small().color(look::DIM));
                }
                let s = ui.push_id(c.code, |ui| ui.selectable_label(c.chosen, &c.text)).inner;
                ui.ctx().accesskit_node_builder(s.id, |n| {
                    n.clear_toggled();
                    if c.steps {
                        n.set_role(Role::ListBoxOption);
                        n.set_selected(c.chosen);
                        n.set_position_in_set(at);
                    } else {
                        n.set_role(Role::MenuItem);
                    }
                });
                at += c.steps as usize;
                ring(ui, &s);
                ends = Some((ends.as_ref().map_or_else(|| s.clone(), |(first, _): &(Response, Response)| first.clone()), s.clone()));
                inside |= s.has_focus();
                if c.chosen && ui.is_sizing_pass() {
                    s.scroll_to_me(Some(Align::Center));
                }
                if self.entered == Some(i.id) && (i.choices.len() == choices.len() || c.group.is_some()) && !ui.is_sizing_pass() && (c.chosen || !choices.iter().any(|c| c.chosen)) {
                    self.entered = None;
                    s.request_focus();
                }
                if s.clicked() {
                    self.pick(i, c, out);
                    if !c.stays_open {
                        // the keyboard goes back to the menu it came from
                        self.typed = (self.by_keys && c.asks.is_none()).then_some(i.id);
                        Popup::close_all(ui.ctx());
                    }
                }
            }
            if let (true, Some((first, last))) = (inside, ends) {
                for (key, to) in [(Key::Home, first), (Key::End, last)] {
                    if ui.input(|n| n.key_pressed(key)) {
                        to.request_focus();
                        to.scroll_to_me(None);
                    }
                }
            }
        });
    }

    fn pick(&mut self, i: &Item, c: &Choice, out: &Shared) {
        match &c.asks {
            Some(start) => self.type_into(i.id, c.code, start.clone()),
            None => out.edit(Edit::Choice(i.id, c.code)),
        }
    }

    pub fn chips(&mut self, ui: &mut Ui, i: &Item, out: &Shared) {
        ui.spacing_mut().item_spacing.x = 4.0;
        ui.horizontal_wrapped(|ui| {
            for c in &i.choices {
                // a scope of its own (its ID by what it means, not its place) does not wrap by itself
                let text = egui::WidgetText::from(&c.text).into_galley(ui, Some(egui::TextWrapMode::Extend), f32::INFINITY, egui::TextStyle::Button);
                if text.size().x + 2.0 * ui.spacing().button_padding.x > ui.available_size_before_wrap().x {
                    ui.end_row();
                }
                let s = ui.push_id((i.id, c.code), |ui| ui.add(Button::new(text).selected(c.chosen))).inner;
                ui.ctx().accesskit_node_builder(s.id, |n| n.set_label(format!("{}: {}", i.name, c.text)));
                self.from_here(&s);
                if s.clicked() {
                    self.pick(i, c, out);
                }
                self.learn(&tip(s, i), i, out);
            }
        });
    }

    /// a row's own small buttons, at its right end after its text
    pub fn buttons(&mut self, ui: &mut Ui, i: &Item, out: &Shared) {
        ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
            ui.spacing_mut().item_spacing.x = 4.0;
            for c in i.choices.iter().rev() {
                let mut s = ui.push_id((i.id, c.code), |ui| ui.add(Button::new(&c.text))).inner;
                ui.ctx().accesskit_node_builder(s.id, |n| {
                    // a sign alone says nothing: what its tip begins with
                    let does = c.tip.as_ref().map_or(c.text.as_str(), |t| t.split(['.', ':']).next().unwrap_or(t));
                    n.set_label(format!("{}: {does}", i.name));
                    n.set_description(i.text.as_deref().unwrap_or(""));
                });
                if i.waiting {
                    self.waits.push(s.rect);
                }
                self.from_here(&s);
                if s.clicked() {
                    self.pick(i, c, out);
                }
                if let Some(t) = &c.tip {
                    s = s.on_hover_text(t);
                }
                let _ = s;
            }
            ui.add_space(6.0);
            ui.add(Label::new(RichText::new(i.text.as_deref().unwrap_or("")).color(look::DIM)).truncate());
        });
    }

    /// a button that is pressed
    pub fn press(&mut self, ui: &mut Ui, i: &Item, out: &Shared) {
        let s = ui.button(&i.name);
        ui.ctx().accesskit_node_builder(s.id, |n| n.set_description(i.tip.as_str()));
        self.from_here(&s);
        if s.clicked() {
            out.edit(Edit::Press(i.id));
        }
        self.learn(&tip(s, i), i, out);
    }
}

/// a waiting control's own buttons were not pressed
/// a small button that shows whether it is on
pub fn tab(text: &str, on: bool) -> Button<'static> {
    let (c, fill) = if on { (look::ACCENT_TEXT, look::LINE) } else { (look::DIM, look::BACK) };
    Button::new(RichText::new(text).size(12.5).color(c)).fill(fill)
}

pub fn elsewhere(p: Pos2, own: &[Rect]) -> bool {
    !own.iter().any(|r| r.contains(p))
}
