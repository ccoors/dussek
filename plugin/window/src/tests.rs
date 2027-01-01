//! The page without a window (egui_kittest): what the hand does and which edits come of it.

use crate::Shared;
use crate::data::{Choice, Edit, Item, Kind, PeIds, Place, Scene};
use crate::page::Page;
use egui::{Event, Key, Modifiers, PointerButton, Pos2, pos2, vec2};
use egui_kittest::Harness;
use egui_kittest::kittest::{NodeT, Queryable};
use std::ffi::c_char;
use std::sync::Arc;

extern "C" fn db(_: u32, value: f32, out: *mut c_char, size: usize) {
    for (i, b) in format!("{value:.1} dB\0").bytes().enumerate().take(size) {
        unsafe { *out.add(i) = b as _ };
    }
}

fn slider(id: u32, name: &str) -> Item {
    Item { id, name: name.into(), value: 2.0, min: -10.0, max: 10.0, def: 1.0, ..Default::default() }
}

fn menu(id: u32, name: &str, choices: &[(&str, Option<&str>, i32)]) -> Item {
    let choices = choices.iter().map(|(t, g, code)| Choice { text: (*t).into(), group: g.map(Into::into), code: *code, ..Default::default() }).collect();
    Item { id, kind: Kind::Menu, name: name.into(), text: Some("now".into()), choices, ..Default::default() }
}

const IDS: PeIds = PeIds { instrument: 500, menu: 501, panic: 502, tab_mics: 4, curve: 510, felt: 511, felt_original: 512,
    mic_position: 20, mic_distance: 21, mic_spacing: 22, mic_lx: 23, mic_wall: 29, mic_l_pattern: 30, mic_first: 20, mic_last: 35,
    detail: 520, detail_param: 60, pedal: 300, sostenuto: 301, soft: 302, morph_x: 40, morph_y: 41, morph_pad: 513, morph_add: 514, ..EMPTY };
const EMPTY: PeIds = unsafe { std::mem::zeroed() };

struct Bench {
    h: Harness<'static, Page>,
    out: Arc<Shared>,
}

impl Bench {
    fn sized(items: Vec<Item>, scene: Scene, w: f32, h: f32) -> Self {
        let out = Arc::new(Shared { ids: IDS, ..Default::default() });
        out.show(items);
        let shared = out.clone();
        *crate::lock(&out.scene) = Arc::new(scene);
        let look = std::sync::Once::new();
        let harness = Harness::builder().with_size(vec2(w, h)).with_step_dt(1.0 / 60.0).build_ui_state(
            move |ui, page: &mut Page| {
                look.call_once(|| crate::look::apply(ui.ctx()));
                let (items, scene) = (crate::lock(&shared.items).clone(), crate::lock(&shared.scene).clone());
                page.show(ui, &items, &scene, &shared);
            },
            Page::new(db, IDS),
        );
        Self { h: harness, out }
    }
    fn new(items: Vec<Item>) -> Self {
        Self::sized(items, Scene::default(), 700.0, 500.0)
    }
    fn edits(&self) -> Vec<Edit> {
        std::iter::from_fn(|| self.out.next()).collect()
    }
    fn at(&self, name: &str) -> egui::Rect {
        self.h.get_by_role_and_label(egui::accesskit::Role::Slider, name).rect()
    }
    fn button(&mut self, p: Pos2, pressed: bool, modifiers: Modifiers) {
        self.h.hover_at(p);
        self.h.event(Event::ModifiersChanged(modifiers));
        self.h.event(Event::PointerButton { pos: p, button: PointerButton::Primary, pressed, modifiers });
        self.h.step();
    }
    fn slider_value(&self, name: &str) -> String {
        self.h.get_by_role_and_label(egui::accesskit::Role::Slider, name).accesskit_node().value().unwrap_or_default()
    }
}

fn values(e: &[Edit]) -> Vec<f32> {
    e.iter().filter_map(|e| if let Edit::Value(_, v) = e { Some(*v) } else { None }).collect()
}

/// begun once, ended once, in this order, with nothing outside
fn bracketed(e: &[Edit], id: u32) -> bool {
    e.first() == Some(&Edit::Begin(id))
        && e.last() == Some(&Edit::End(id))
        && e[1..e.len() - 1].iter().all(|e| matches!(e, Edit::Value(i, _) if *i == id))
}

#[test]
fn a_reader_hears_a_slider_s_name_and_value() {
    let b = Bench::new(vec![slider(7, "Bass level")]);
    assert_eq!(b.slider_value("Bass level"), "2.0 dB");
}

#[test]
fn a_click_on_the_track_sets_and_brackets() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let r = b.at("Bass");
    b.button(r.center(), true, Modifiers::NONE);
    b.button(r.center(), false, Modifiers::NONE);
    let e = b.edits();
    assert!(bracketed(&e, 7), "{e:?}");
    assert!(values(&e).last().unwrap().abs() < 0.2, "{e:?}");
    // down and up between two frames
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass").click();
    b.h.step();
    let e = b.edits();
    assert!(bracketed(&e, 7) && values(&e).len() == 1, "{e:?}");
}

#[test]
fn a_drag_reaches_the_ends_and_an_integer_is_whole() {
    let mut b = Bench::new(vec![Item { integer: true, ..slider(7, "Bass") }]);
    let r = b.at("Bass");
    b.button(r.center(), true, Modifiers::NONE);
    for x in [r.right() - 60.0, r.right() + 90.0] {
        b.h.hover_at(pos2(x, r.center().y + 200.0)); // off the row: still in hand
        b.h.step();
    }
    b.button(pos2(r.right() + 90.0, r.center().y), false, Modifiers::NONE);
    let e = b.edits();
    assert!(bracketed(&e, 7) && values(&e).iter().all(|v| v.fract() == 0.0), "{e:?}");
    assert_eq!(values(&e).last(), Some(&10.0));
}

#[test]
fn shift_moves_a_tenth() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let r = b.at("Bass");
    b.button(r.center(), true, Modifiers::SHIFT);
    let w = r.width() - 2.0 * crate::look::KNOB;
    b.h.hover_at(r.center() + vec2(w / 4.0, 0.0));
    b.h.step();
    b.button(r.center() + vec2(w / 4.0, 0.0), false, Modifiers::SHIFT);
    let v = *values(&b.edits()).last().unwrap();
    assert!((v - 2.5).abs() < 0.02, "a quarter of 20 dB, a tenth of that: {v}");
}

#[test]
fn the_label_drags_from_the_value() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let (r, name) = (b.at("Bass"), b.h.get_by_role_and_label(egui::accesskit::Role::Label, "Bass").rect().center());
    let w = r.width() - 2.0 * crate::look::KNOB;
    b.button(name, true, Modifiers::NONE);
    assert_eq!(b.edits(), [Edit::Begin(7)]); // the press alone changes nothing
    b.h.hover_at(name + vec2(w / 10.0, 0.0));
    b.h.step();
    b.button(name + vec2(w / 10.0, 0.0), false, Modifiers::NONE);
    let v = *values(&b.edits()).last().unwrap();
    assert!((v - 4.0).abs() < 0.1, "{v}");
}

#[test]
fn a_double_click_gives_the_default_once() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let p = b.at("Bass").center();
    for _ in 0..2 {
        b.button(p, true, Modifiers::NONE);
        b.button(p, false, Modifiers::NONE);
    }
    let e = b.edits();
    assert_eq!(e[e.len() - 3..], [Edit::Begin(7), Edit::Value(7, 1.0), Edit::End(7)]);
    assert_eq!(e.iter().filter(|e| matches!(e, Edit::Begin(_))).count(), 2);
    assert_eq!(e.iter().filter(|e| matches!(e, Edit::End(_))).count(), 2);
}

#[test]
fn the_wheel_never_changes_a_control() {
    let mut b = Bench::sized((0..30).map(|i| slider(i, &format!("Row {i}"))).collect(), Scene::default(), 500.0, 320.0);
    let before = b.at("Row 2");
    b.h.hover_at(before.center());
    for _ in 0..3 {
        b.h.event(Event::MouseWheel {
            unit: egui::MouseWheelUnit::Point,
            delta: vec2(0.0, -40.0),
            phase: egui::TouchPhase::Move,
            source: egui::MouseWheelSource::Wheel,
            modifiers: Modifiers::NONE,
        });
        b.h.run_steps(8);
    }
    assert!(b.edits().is_empty());
    assert!(b.at("Row 2").top() < before.top(), "it scrolls");
}

#[test]
fn enter_keeps_escape_drops_a_typed_value() {
    for (key, want) in [(Key::Enter, vec![Edit::Text(7, 0, "5".into())]), (Key::Escape, vec![])] {
        for by_mouse in [true, false] {
            let mut b = Bench::new(vec![slider(7, "Bass")]);
            let value = "Bass: 2.0 dB, type a value";
            if by_mouse {
                let p = b.h.get_by_label(value).rect().center();
                b.button(p, true, Modifiers::NONE);
                b.button(p, false, Modifiers::NONE);
            } else {
                b.h.get_by_label(value).focus();
                b.h.run_steps(3);
                b.h.key_press(Key::Enter);
            }
            b.h.run_steps(3);
            assert!(b.h.state().wants_keys(&b.h.ctx), "typing");
            b.h.event(Event::Text("5".into())); // the old one is selected
            b.h.step();
            b.h.key_press(key);
            b.h.run_steps(3);
            assert_eq!(b.edits(), want);
            // from the mouse, the keyboard is the host's again (its Space plays); else it goes on from the value
            assert_eq!(b.h.get_by_label(value).is_focused(), !by_mouse);
            assert_eq!(b.h.state().wants_keys(&b.h.ctx), !by_mouse);
        }
    }
}

#[test]
fn a_click_leaves_the_keyboard_to_the_host() {
    let mut b = Bench::new(vec![slider(7, "Bass"), menu(8, "Preset", &[("Soft", None, 1)])]);
    b.h.key_press(Key::Tab);
    b.h.run_steps(3);
    assert!(b.h.state().wants_keys(&b.h.ctx));
    let p = b.at("Bass").center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    b.h.run_steps(2);
    assert!(!b.h.state().wants_keys(&b.h.ctx));
    let p = b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").rect().center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    b.h.run_steps(2);
    assert!(b.h.state().wants_keys(&b.h.ctx), "an open menu: its Escape");
}

#[test]
fn escape_in_a_menu_goes_back_to_it() {
    let mut b = Bench::new(vec![menu(8, "Preset", &[("Soft", None, 1), ("Hard", None, 2)])]);
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").focus();
    b.h.run_steps(3);
    b.h.key_press(Key::Enter);
    b.h.run_steps(3);
    b.h.key_press(Key::ArrowDown);
    b.h.run_steps(3);
    b.h.key_press(Key::Escape);
    b.h.run_steps(3);
    assert!(b.h.query_by_label("Hard").is_none(), "closed");
    assert!(b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").is_focused());
}

#[test]
fn arrows_choose_on_a_closed_menu() {
    let choices = [("Soft", 1, true), ("Hard", 2, true), ("Open…", 3, false)];
    let row = |now: i32| {
        let choices = choices.iter().map(|(t, code, steps)| Choice { text: (*t).into(), code: *code, steps: *steps, chosen: *code == now, ..Default::default() });
        vec![Item { choices: choices.collect(), ..menu(8, "Preset", &[]) }]
    };
    let mut b = Bench::new(row(1));
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").focus();
    b.h.run_steps(3);
    let press = |b: &mut Bench, k| {
        b.h.key_press(k);
        b.h.run_steps(3);
        b.edits()
    };
    assert_eq!(press(&mut b, Key::ArrowDown), [Edit::Choice(8, 2)]);
    b.out.show(row(2));
    assert_eq!(press(&mut b, Key::ArrowDown), []); // no arrow opens a dialog
    assert_eq!(press(&mut b, Key::ArrowUp), [Edit::Choice(8, 1)]);
    b.out.show(row(0)); // none chosen: a changed preset
    assert_eq!(press(&mut b, Key::ArrowDown), [Edit::Choice(8, 1)]);
    b.out.show(row(2));
    b.h.run_steps(2);
    // open, they go through it, from what is chosen
    assert_eq!(press(&mut b, Key::Enter), []);
    assert!(b.h.get_by_label("Hard").is_focused());
    assert_eq!(press(&mut b, Key::ArrowUp), []);
    assert!(b.h.get_by_label("Soft").is_focused());
    assert_eq!(press(&mut b, Key::Enter), [Edit::Choice(8, 1)]);
}

#[test]
fn the_keyboard_goes_through_the_instruments_groups() {
    let mut i = menu(IDS.instrument, "Instrument", &[("Grand", Some("Pianos"), 1), ("Upright", Some("Pianos"), 2), ("Harp", Some("Harps"), 3), ("Open…", None, 9)]);
    i.choices[1].chosen = true;
    let mut b = Bench::new(vec![i]);
    let press = |b: &mut Bench, k| {
        b.h.key_press(k);
        b.h.run_steps(4);
    };
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Instrument").focus();
    b.h.run_steps(3);
    press(&mut b, Key::Enter);
    assert!(b.h.get_by_label_contains("Pianos").is_focused(), "the group that plays");
    press(&mut b, Key::Enter);
    assert!(b.h.get_by_label("Upright").is_focused());
    press(&mut b, Key::ArrowUp);
    press(&mut b, Key::Enter);
    assert_eq!(b.edits(), [Edit::Choice(IDS.instrument, 1)]);
}

#[test]
fn chips_wrap_and_never_break_a_word() {
    let names = ["Open", "Straight", "Cup", "Harmon", "Harmon with stem", "Plunger", "Bucket", "Practice mute"];
    let choices = names.iter().enumerate().map(|(k, t)| Choice { text: (*t).into(), code: k as i32 + 1, ..Default::default() }).collect();
    let b = Bench::sized(vec![Item { id: 9, kind: Kind::Chips, name: "Mute".into(), choices, ..Default::default() }], Scene::default(), 420.0, 500.0);
    let at = |n: &str| b.h.get_by_label(&format!("Mute: {n}")).rect();
    let high = at("Open").height();
    for n in names {
        assert!(at(n).right() <= 420.0 && at(n).height() == high, "{n}: {:?}", at(n));
    }
    assert!(at("Practice mute").top() > at("Open").top());
}

#[test]
fn arrows_move_a_focused_fader_and_bracket() {
    let mut b = Bench::new(vec![slider(7, "Bass"), slider(8, "Treble")]);
    b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass").focus();
    b.h.run_steps(3);
    b.h.key_press(Key::ArrowRight);
    b.h.run_steps(2);
    b.h.key_press(Key::ArrowLeft);
    b.h.run_steps(2);
    let e = b.edits();
    assert_eq!(e.len(), 6, "{e:?}");
    assert!(bracketed(&e[..3], 7) && bracketed(&e[3..], 7));
    assert!((values(&e)[0] - 2.2).abs() < 1e-4 && (values(&e)[1] - 2.0).abs() < 1e-4);
}

#[test]
fn up_and_down_move_a_focused_fader_too() {
    let mut b = Bench::new(vec![slider(7, "Bass"), slider(8, "Treble")]);
    b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass").focus();
    b.h.run_steps(3);
    b.h.key_press(Key::ArrowUp);
    b.h.run_steps(2);
    let v = values(&b.edits());
    assert!(v.len() == 1 && v[0] > 2.0, "{v:?}");
    b.h.key_press(Key::ArrowDown);
    b.h.run_steps(2);
    let v = values(&b.edits());
    assert!(v.len() == 1 && (v[0] - 2.0).abs() < 1e-4, "{v:?}");
}

#[test]
fn a_right_click_offers_learn() {
    let learn = vec![Choice { text: "Learn MIDI".into(), code: 28, ..Default::default() }];
    let mut b = Bench::new(vec![Item { learn, ..slider(7, "Bass") }]);
    b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass").click_secondary();
    b.h.run_steps(3);
    assert!(b.edits().is_empty(), "a right-click moves nothing");
    b.h.get_by_label("Learn MIDI").click();
    b.h.run_steps(3);
    assert_eq!(b.edits(), [Edit::Learn(7, 28)]);
    assert!(b.h.query_by_label("Learn MIDI").is_none());
}

#[test]
fn a_wait_ends_with_escape_or_a_click_elsewhere() {
    let mut b = Bench::new(vec![Item { waiting: true, ..slider(7, "Bass") }, slider(8, "Treble")]);
    b.h.get_by_label("waiting for MIDI…");
    b.h.key_press(Key::Escape);
    b.h.step();
    assert_eq!(b.edits(), [Edit::Learn(7, -1)]);
    b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Treble").click();
    b.h.step();
    let e = b.edits();
    assert!(e[0] == Edit::Learn(7, -1) && bracketed(&e[1..], 8), "{e:?}");
    // the waiting row's own button ends it by itself
    let again = Choice { text: "learning…".into(), code: 9, ..Default::default() };
    let mut b = Bench::new(vec![Item { id: 7, kind: Kind::Button, name: "Next".into(), waiting: true, choices: vec![again], ..Default::default() }]);
    b.h.get_by_label("Next: learning…").click();
    b.h.step();
    assert_eq!(b.edits(), [Edit::Choice(7, 9)]);
}

#[test]
fn an_unused_space_is_not_taken() {
    let mut b = Bench::new(vec![slider(7, "Bass"), Item { id: 8, kind: Kind::Switch, name: "Lid".into(), max: 1.0, ..Default::default() }]);
    let p = b.at("Bass").center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    b.h.get_by_role_and_label(egui::accesskit::Role::Switch, "Lid").click();
    b.h.run_steps(2);
    assert!(!b.h.ctx.egui_wants_keyboard_input()); // the host's: it starts its transport with it
}

#[test]
fn a_switch_s_two_sides() {
    let mut b = Bench::new(vec![Item { id: 8, kind: Kind::Switch, name: "Lid".into(), max: 1.0, ..Default::default() }]);
    for v in [1.0, 0.0] {
        b.h.get_by_role_and_label(egui::accesskit::Role::Switch, "Lid").click();
        b.h.run_steps(2);
        assert_eq!(b.edits(), [Edit::Begin(8), Edit::Value(8, v), Edit::End(8)]);
    }
}

#[test]
fn the_instrument_menu_opens_by_group() {
    let i = menu(500, "Instrument", &[("Grand A", Some("Grands"), 1), ("Grand B", Some("Grands"), 2), ("Harp", Some("Harps"), 3), ("Open…", None, 4)]);
    let mut b = Bench::new(vec![Item { place: Place::Header, ..i }]);
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Instrument").click();
    b.h.run_steps(4);
    assert!(b.h.query_by_label("Grand B").is_none());
    b.h.get_by_label("Open…");
    b.h.get_by_label_contains("Grands").click();
    b.h.run_steps(4);
    b.h.get_by_label("Grand B").click();
    b.h.run_steps(4);
    assert_eq!(b.edits(), [Edit::Choice(500, 2)]);
    assert!(b.h.query_by_label("Open…").is_none() && b.h.query_by_label("Grand B").is_none());
}

#[test]
fn a_choice_that_stays_open_does() {
    let mut i = menu(9, "Preset", &[("One", None, 1), ("Delete…", None, 2)]);
    i.choices[1].stays_open = true;
    let mut b = Bench::new(vec![i.clone()]);
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").click();
    b.h.run_steps(4);
    b.h.get_by_label("Delete…").click();
    b.h.run_steps(4);
    assert_eq!(b.edits(), [Edit::Choice(9, 2)]);
    // it asks again, in the open menu
    i.choices[1] = Choice { text: "Delete: click again".into(), code: 2, ..Default::default() };
    b.out.show(vec![i]);
    b.h.run_steps(2);
    b.h.get_by_label("Delete: click again").click();
    b.h.run_steps(4);
    assert_eq!(b.edits(), [Edit::Choice(9, 2)]);
    assert!(b.h.query_by_label("One").is_none());
}

#[test]
fn a_choice_that_asks_is_typed() {
    let mut i = menu(9, "Preset", &[("Save as…", None, 3)]);
    i.choices[0].asks = Some("Old".into());
    for (key, want) in [(Key::Enter, vec![Edit::Text(9, 3, "New".into())]), (Key::Escape, vec![])] {
        let mut b = Bench::new(vec![i.clone()]);
        b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").click();
        b.h.run_steps(4);
        b.h.get_by_label("Save as…").click();
        b.h.run_steps(4);
        b.h.event(Event::Text("New".into()));
        b.h.step();
        b.h.key_press(key);
        b.h.run_steps(3);
        assert_eq!(b.edits(), want);
    }
}

#[test]
fn the_hand_wins_over_the_host() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let r = b.at("Bass");
    b.button(r.center(), true, Modifiers::NONE);
    b.edits(); // the plugin has seen them
    let held = b.slider_value("Bass");
    b.out.show(vec![Item { value: 9.0, ..slider(7, "Bass") }]);
    b.h.run_steps(2);
    assert_eq!(b.slider_value("Bass"), held);
    b.button(r.center(), false, Modifiers::NONE);
    b.h.step();
    assert_eq!(b.slider_value("Bass"), "9.0 dB");
    // an edit the plugin has not seen yet is not undone by what it showed before
    b.out.edit(Edit::Value(7, -3.0));
    b.out.show(vec![slider(7, "Bass")]);
    b.h.run_steps(2);
    assert_eq!(b.slider_value("Bass"), "-3.0 dB");
}

#[test]
fn a_fader_gone_while_held_ends() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let p = b.at("Bass").center();
    b.button(p, true, Modifiers::NONE);
    b.out.show(vec![slider(8, "Treble")]);
    b.h.step();
    b.button(p, false, Modifiers::NONE);
    let e = b.edits();
    assert!(bracketed(&e, 7), "{e:?}");
}

#[test]
fn a_list_changed_while_open_sends_no_wrong_code() {
    let mut b = Bench::new(vec![menu(9, "Mallet", &[("Soft", None, 11), ("Hard", None, 12)])]);
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Mallet").click();
    b.h.run_steps(4);
    let p = b.h.get_by_label("Soft").rect().center();
    b.h.hover_at(p);
    b.h.event(Event::PointerButton { pos: p, button: PointerButton::Primary, pressed: true, modifiers: Modifiers::NONE });
    b.h.step();
    b.out.show(vec![menu(9, "Mallet", &[("Wood", None, 13), ("Soft", None, 11), ("Hard", None, 12)])]);
    b.h.step();
    b.h.event(Event::PointerButton { pos: p, button: PointerButton::Primary, pressed: false, modifiers: Modifiers::NONE });
    b.h.run_steps(3);
    let e = b.edits();
    assert!(e.is_empty() || e == [Edit::Choice(9, 11)], "{e:?}");
}

#[test]
fn a_long_name_is_cut_not_wider() {
    let long = "Đàn tranh à cordes très longues et ﷽ encore"; // the font lacks one
    let header = Item { place: Place::Header, text: Some(long.into()), ..menu(500, "Instrument", &[(long, Some(long), 1)]) };
    let mut row = menu(9, long, &[(long, None, 1)]);
    row.text = Some(long.into());
    let button = Item { id: 10, kind: Kind::Button, name: long.into(), text: Some(long.repeat(3)), choices: row.choices.clone(), ..Default::default() };
    let tagged = Item { tag: Some("CC 119".into()), ..slider(11, long) };
    let mut b = Bench::sized(vec![], Scene::default(), 460.0, 320.0);
    b.out.show(vec![header, row, button, tagged]);
    b.h.ctx.set_missing_glyph_policy(egui::MissingGlyphPolicy::Tofu); // a window's; the tests' own panics
    b.h.run_steps(3);
    let all = egui::Rect::from_min_size(Pos2::ZERO, vec2(460.0, 320.0));
    for n in b.h.query_all(egui_kittest::kittest::By::new().predicate(|_| true)) {
        let Some(r) = n.accesskit_node().bounding_box() else { continue };
        assert!(r.x1 <= all.right() as f64 + 0.5, "{r:?}");
    }
}

#[test]
fn edits_keep_their_order_without_idle() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let r = b.at("Bass");
    b.button(r.left_center() + vec2(10.0, 0.0), true, Modifiers::NONE);
    for i in 1..=200 {
        b.h.hover_at(r.left_center() + vec2(10.0 + i as f32 * (r.width() - 20.0) / 200.0, 0.0));
        b.h.step();
    }
    b.button(r.right_center() - vec2(10.0, 0.0), false, Modifiers::NONE);
    let e = b.edits();
    assert!(bracketed(&e, 7));
    let v = values(&e);
    assert!(v.len() > 150 && v.windows(2).all(|w| w[0] < w[1]));
}

fn everything() -> (Vec<Item>, Scene) {
    let mut items = vec![
        Item { place: Place::Header, ..menu(500, "Instrument", &[("Grand A", Some("Grands"), 1)]) },
        Item { id: 503, kind: Kind::Switch, place: Place::Header, name: "Sustain".into(), ..Default::default() },
        Item { place: Place::Header, ..slider(504, "Volume") },
        Item { id: 502, kind: Kind::Button, place: Place::Header, name: "Panic".into(), ..Default::default() },
        Item { place: Place::Header, ..menu(501, "Menu", &[]) },
        Item { place: Place::Drawing, ..slider(40, "Distance") },
    ];
    items.extend((0..12).map(|i| slider(i, &format!("Row {i}"))));
    let tabs = ["Sound", "Morph", "Touch", "Felt", "Mics", "Tuning", "Condition", "Extras", "MIDI", "About"];
    let tabs = tabs.iter().enumerate().map(|(i, t)| (i as u32, t.to_string())).collect();
    (items, Scene { tab: 0, tabs, ..Default::default() })
}

#[test]
fn one_column_below_760() {
    let (items, scene) = everything();
    let b = Bench::sized(items.clone(), scene.clone(), 800.0, 600.0);
    let (d, r) = (b.at("Distance"), b.at("Row 0"));
    assert!(d.right() < r.left());
    let b = Bench::sized(items.clone(), scene.clone(), 740.0, 600.0);
    assert!(b.h.query_by_role_and_label(egui::accesskit::Role::Slider, "Distance").is_none());
    let b = Bench::sized(items, Scene { tab: 4, ..scene }, 740.0, 600.0); // it heads the Mics tab
    assert!(b.at("Distance").bottom() <= b.at("Row 0").top());
}

#[test]
fn no_row_is_cut_at_460_by_320() {
    for zoom in [0.5, 1.0, 2.0] {
        let (items, scene) = everything();
        let mut b = Bench::sized(items, scene, 460.0, 320.0);
        b.h.ctx.set_zoom_factor(zoom);
        b.h.run_steps(3);
        let all = b.h.ctx.content_rect();
        for n in b.h.query_all(egui_kittest::kittest::By::new().predicate(|_| true)) {
            let Some(r) = n.accesskit_node().bounding_box() else { continue };
            assert!(r.x1 <= all.right() as f64 * zoom as f64 + 0.5, "zoom {zoom}: {:?} {r:?}", n.accesskit_node().label());
        }
        for i in 0..12 {
            let name = format!("Row {i}");
            b.h.get_by_role_and_label(egui::accesskit::Role::Slider, &name).scroll_to_me();
            b.h.run_steps(20);
            let r = b.at(&name);
            assert!(all.contains_rect(r) && r.width() >= 40.0, "zoom {zoom}, row {i}: {r:?} in {all:?}");
        }
    }
}

fn button_at(pos: Pos2, pressed: bool) -> Event {
    Event::PointerButton { pos, button: PointerButton::Primary, pressed, modifiers: Modifiers::NONE }
}

/// what comes within one frame of a slow machine
#[test]
fn a_release_counts_where_it_was() {
    let bench = || Bench::new(vec![slider(7, "Bass"), slider(8, "Treble")]);
    let mut b = bench();
    let (r, other) = (b.at("Bass"), b.at("Treble"));
    b.button(r.center(), true, Modifiers::NONE);
    b.edits();
    let up = r.center() + vec2(20.0, 0.0);
    b.h.input_mut().events.extend([Event::PointerMoved(up), button_at(up, false), Event::PointerMoved(other.right_center())]);
    b.h.step();
    let e = b.edits();
    assert!(*values(&e).last().unwrap() < 4.0 && e.last() == Some(&Edit::End(7)), "the way after it is not the hand's: {e:?}");
    // let go and pressed elsewhere in the same frame: the first fader is not reset by it
    let mut b = bench();
    b.button(r.center(), true, Modifiers::NONE);
    b.edits();
    b.h.input_mut().events.extend([button_at(r.center(), false), Event::PointerMoved(other.center()), button_at(other.center(), true)]);
    b.h.step();
    b.button(other.center(), false, Modifiers::NONE);
    let e = b.edits();
    assert!(e[0] == Edit::End(7) && !e[1..].contains(&Edit::Begin(7)), "{e:?}");
    // down, up and away
    let mut b = bench();
    b.h.input_mut().events.extend([Event::PointerMoved(r.center()), button_at(r.center(), true), button_at(r.center(), false), Event::PointerMoved(r.right_center())]);
    b.h.step();
    let e = b.edits();
    assert!(bracketed(&e, 7) && values(&e).iter().all(|v| v.abs() < 0.2), "{e:?}");
}

fn drawing(id: u32, name: &str) -> Item {
    Item { id, kind: Kind::Drawing, name: name.into(), ..Default::default() }
}

fn states(b: &Bench) -> Vec<String> {
    b.edits().into_iter().map(|e| if let Edit::State(t) = e { t } else { panic!("{e:?}") }).collect()
}

fn point(b: &Bench, name: &str, k: usize) -> Pos2 {
    b.h.get_by_label(&format!("{name}, point {k}")).rect().center()
}

fn curve() -> Bench {
    let mut b = Bench::sized(vec![drawing(510, "Velocity curve")], Scene::default(), 700.0, 560.0);
    b.h.step();
    b
}

#[test]
fn the_curve_is_sent_while_it_is_dragged() {
    let mut b = curve();
    let g = b.h.state().touch.graph;
    b.button(g.center(), true, Modifiers::NONE);
    assert_eq!(states(&b), ["velocity_curve=1:1,64:64,127:127"]);
    b.h.hover_at(g.center() - vec2(0.0, g.height() / 6.0));
    b.h.step();
    assert_eq!(states(&b), ["velocity_curve=1:1,64:85,127:127"]);
    b.button(g.center() - vec2(0.0, g.height() / 6.0), false, Modifiers::NONE);
    b.h.step();
    assert!(states(&b).is_empty(), "the release has nothing new");
    // pressed twice: gone
    b.h.run_steps(40);
    let p = point(&b, "Velocity curve", 2);
    for pressed in [true, false, true, false] {
        b.button(p, pressed, Modifiers::NONE);
    }
    assert_eq!(states(&b), ["velocity_curve=1:1,127:127"]);
}

#[test]
fn an_echo_does_not_move_the_point_in_hand() {
    let mut b = curve();
    let g = b.h.state().touch.graph;
    let say = |b: &Bench, t: &str| b.out.set(Scene { curve: t.into(), ..Default::default() });
    b.button(g.center(), true, Modifiers::NONE);
    states(&b);
    say(&b, "1:1,64:20,127:127"); // the host's word for something older
    b.h.step();
    assert_eq!(b.h.state().touch.curve.text(), "1:1,64:64,127:127");
    b.button(g.center(), false, Modifiers::NONE);
    say(&b, "1:1,64:20,127:127");
    b.h.step();
    assert_eq!(b.h.state().touch.curve.text(), "1:1,64:20,127:127", "in nobody's hand");
}

#[test]
fn an_edit_not_yet_taken_outlives_an_older_scene() {
    let out = Shared::default();
    out.edit(Edit::State("velocity_curve=1:1,127:90".into()));
    out.edit(Edit::State("felt=s:60=3;p:;c:;d:".into()));
    out.set(Scene { curve: "1:1,127:127".into(), ..Default::default() });
    let s = crate::lock(&out.scene).clone();
    assert_eq!((&s.curve[..], &s.felt[..]), ("1:1,127:90", "s:60=3;p:;c:;d:"));
    while out.next().is_some() {}
    assert!(out.set(Scene::default()));
}

#[test]
fn points_answer_to_the_keyboard() {
    let mut b = curve();
    b.out.set(Scene { curve: "1:1,64:80,127:127".into(), ..Default::default() });
    b.h.step();
    b.h.get_by_label("Velocity curve, point 2").focus();
    b.h.step();
    b.h.key_press(Key::ArrowUp);
    b.h.step();
    b.h.key_press(Key::ArrowRight);
    b.h.step();
    assert_eq!(states(&b), ["velocity_curve=1:1,64:81,127:127", "velocity_curve=1:1,65:81,127:127"]);
    assert_eq!(b.h.get_by_label("Velocity curve, point 2").accesskit_node().value().unwrap(), "65 is played 81");
    b.h.key_press(Key::Delete);
    b.h.step();
    assert_eq!(states(&b), ["velocity_curve=1:1,127:127"]);
}

#[test]
fn the_notes_are_cleared_by_a_double_click() {
    let mut b = curve();
    b.h.state_mut().played(0.1, [(60, 0.0), (90, 0.0)].into_iter());
    b.h.step();
    assert_eq!(b.h.state().touch.notes.dots(0.2).len(), 2);
    let p = b.h.get_by_label("Recent notes: clear").rect().center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    assert_eq!(b.h.state().touch.notes.dots(0.2).len(), 2, "one click keeps them");
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    assert!(b.h.state().touch.notes.dots(0.2).is_empty());
}

fn felt(scene: Scene) -> Bench {
    let mut b = Bench::sized(vec![drawing(511, "Felt")], scene, 700.0, 500.0);
    b.h.step();
    b
}

fn read_felt() -> Scene {
    Scene { felt_shipped: Some(Box::new(crate::felt::tests::flat())), ..Default::default() }
}

#[test]
fn the_felt_is_sent_on_the_release() {
    let mut b = felt(read_felt());
    let g = b.h.state().felt.graph.unwrap();
    b.button(g.center(), true, Modifiers::NONE);
    b.h.hover_at(g.center() - vec2(0.0, g.height() / 4.0));
    b.h.step();
    assert!(b.edits().is_empty(), "measured for seconds: not while it is dragged");
    b.button(g.center() - vec2(0.0, g.height() / 4.0), false, Modifiers::NONE);
    let s = states(&b);
    assert!(s.len() == 1 && s[0].starts_with("felt=s:65=") || s[0].starts_with("felt=s:64="), "{s:?}");
    // another quantity, then all gone
    b.h.get_by_label("Exponent").click();
    b.h.step();
    b.h.step();
    let g = b.h.state().felt.graph.unwrap();
    b.button(g.center(), true, Modifiers::NONE);
    b.button(g.center(), false, Modifiers::NONE);
    let s = states(&b);
    assert!(s[0].contains(";p:6"), "{s:?}");
    b.h.get_by_label("Original").click();
    b.h.step();
    b.h.step();
    assert_eq!(b.edits(), [Edit::Press(512)]);
    b.h.get_by_label("Reset").click();
    b.h.step();
    b.h.step();
    assert_eq!(states(&b), ["felt=s:;p:;c:;d:"]);
}

#[test]
fn a_felt_not_read_says_so() {
    felt(Scene::default()).h.get_by_label("reading the felt…");
    felt(Scene { felt_unreadable: true, ..Default::default() }).h.get_by_label("The felt could not be read.");
    felt(Scene { building: true, ..read_felt() }).h.get_by_label("measuring…");
}

#[test]
fn a_drawing_that_goes_lets_its_point_go() {
    let mut b = curve();
    let g = b.h.state().touch.graph;
    b.button(g.center(), true, Modifiers::NONE);
    states(&b);
    b.out.show(vec![slider(7, "Bass")]);
    b.h.step();
    assert!(b.h.state().touch.hand.drag.is_none());
}

/// what the window writes is what the plugin writes from it
#[test]
fn curve_text_equals_the_c_side_s() {
    use crate::points::Points;
    let mut seed = 1u32;
    let mut random = move || {
        seed = seed.wrapping_mul(1664525).wrapping_add(1013904223);
        (seed >> 8) as f32 / (1 << 24) as f32
    };
    let g = egui::Rect::from_min_size(Pos2::ZERO, vec2(400.0, 300.0));
    for _ in 0..200 {
        let mut c = crate::curve::Curve::read("");
        let mut f = crate::felt::Felt::default();
        f.ship(&crate::felt::tests::flat());
        for _ in 0..12 {
            f.q = (random() * 4.0) as usize;
            for p in [&mut c as &mut dyn Points, &mut f] {
                let at = pos2(random() * 400.0, random() * 300.0);
                if p.add(g, at).is_none() && p.count() > 0 {
                    p.put((random() * p.count() as f32) as usize, g, at);
                }
            }
        }
        let t = c.text();
        assert_eq!(crate::curve::Curve::read(&t).text(), t);
        assert_eq!(crate::curve::Curve::read(&t).0, c.0);
        let t = f.text();
        f.read(&t);
        assert_eq!(f.text(), t);
    }
}

#[test]
fn a_click_beside_a_point_s_middle_does_not_move_it() {
    let mut b = curve();
    b.out.set(Scene { curve: "1:1,64:80,127:127".into(), ..Default::default() });
    b.h.step();
    let p = point(&b, "Velocity curve", 2) + vec2(5.0, 4.0);
    b.button(p, true, Modifiers::NONE);
    b.h.step(); // held still
    b.h.input_mut().events.push(button_at(p, false));
    b.h.step();
    assert!(states(&b).is_empty());
    // let go, and on in the same frame: the point stays where it was let go
    b.h.run_steps(40);
    b.button(p, true, Modifiers::NONE);
    let to = p + vec2(0.0, -40.0);
    b.h.input_mut().events.extend([Event::PointerMoved(to), button_at(to, false), Event::PointerMoved(to + vec2(0.0, 90.0))]);
    b.h.step();
    b.h.step();
    let g = b.h.state().touch.graph;
    let out = 1.0 + (g.bottom() - to.y) / g.height() * 126.0;
    let s = states(&b);
    assert!(s.len() == 1 && s[0].ends_with(&format!(":{out:.0},127:127")), "{s:?} {out}");
}

fn mics(pair: crate::mics::Pair) -> Bench {
    let mut b = Bench::sized(vec![], Scene { mics: pair, lid: 1.0, tab: 4, ..Default::default() }, 1000.0, 600.0);
    b.h.step();
    b
}

const PLAYER: crate::mics::Pair = crate::mics::Pair { position: 1, distance: 0.0, spacing_cm: 50.0, setup: unsafe { std::mem::zeroed() } };

fn dragged(b: &mut Bench, from: Pos2, by: egui::Vec2, keys: Modifiers) -> Vec<Edit> {
    b.button(from, true, keys);
    b.h.hover_at(from + by / 2.0);
    b.h.step();
    b.button(from + by, false, keys);
    b.edits()
}

fn last(e: &[Edit], id: u32) -> Option<f32> {
    e.iter().rev().find_map(|e| if let Edit::Value(i, v) = e { (*i == id).then_some(*v) } else { None })
}

/// each of `ids` opened and closed once, its values between; no other touched
fn each_once(e: &[Edit], ids: std::ops::RangeInclusive<u32>) {
    for id in ids.clone() {
        let at = |x: Edit| e.iter().enumerate().filter(|(_, e)| **e == x).map(|(k, _)| k).collect::<Vec<_>>();
        let (begin, end) = (at(Edit::Begin(id)), at(Edit::End(id)));
        assert!(begin.len() == 1 && end.len() == 1, "{id}: {e:?}");
        assert!(e.iter().enumerate().all(|(k, e)| !matches!(e, Edit::Value(i, _) if *i == id) || begin[0] < k && k < end[0]));
    }
    assert!(e.iter().all(|e| matches!(e, Edit::Begin(i) | Edit::Value(i, _) | Edit::End(i) if ids.contains(i))), "{e:?}");
}

#[test]
fn a_drag_opens_and_closes_every_mic_parameter_once() {
    let mut b = mics(PLAYER);
    let m = b.h.state().mics.dots[0][1];
    let e = dragged(&mut b, m, vec2(8.0, 12.0), Modifiers::NONE); // the pair: distance and spacing
    each_once(&e, 21..=22);
    assert!(last(&e, 21).unwrap() > 1.25 && last(&e, 22).unwrap() > 50.0, "{e:?}");
    // Alt: this one alone, from where the preset had both
    let mut b = mics(PLAYER);
    let (m, other) = (b.h.state().mics.dots[0][1], b.h.state().mics.dots[0][0]);
    let e = dragged(&mut b, m, vec2(8.0, 12.0), Modifiers::ALT);
    each_once(&e, 20..=35);
    assert_eq!(last(&e, 20), Some(5.0));
    assert!((last(&e, 23).unwrap() + 0.25).abs() < 1e-3 && last(&e, 26).unwrap() > 0.26, "{e:?}");
    b.h.step();
    let now = b.h.state().mics.dots[0];
    assert!(now[0].distance(now[1]) > other.distance(m) + 4.0);
    // at Custom a plain drag does the same, and starts from no preset
    let e = dragged(&mut b, now[0], vec2(-6.0, 0.0), Modifiers::NONE);
    each_once(&e, 20..=35);
    assert!(last(&e, 20).is_none() && last(&e, 26).is_none() && last(&e, 23).unwrap() < -0.25, "{e:?}");
}

#[test]
fn a_click_on_a_microphone_changes_nothing() {
    let mut b = mics(PLAYER);
    let m = b.h.state().mics.dots[0][1] + vec2(3.0, 2.0);
    let e = dragged(&mut b, m, egui::Vec2::ZERO, Modifiers::NONE);
    assert!(values(&e).is_empty(), "{e:?}");
    // away and back is where it was
    b.button(m, true, Modifiers::NONE);
    for p in [m + vec2(20.0, 9.0), m] {
        b.h.hover_at(p);
        b.h.step();
    }
    b.button(m, false, Modifiers::NONE);
    let e = b.edits();
    assert!((last(&e, 21).unwrap() - 1.25).abs() < 1e-3 && (last(&e, 22).unwrap() - 50.0).abs() < 0.1, "{e:?}");
}

#[test]
fn an_arrow_turns_its_microphone() {
    let mut b = mics(PLAYER);
    let m = b.h.state().mics.dots[0][1];
    dragged(&mut b, m, vec2(2.0, 2.0), Modifiers::ALT);
    b.out.edit(Edit::Value(33, 50.0)); // the right one: a cardioid
    b.edits();
    b.h.step();
    let (m, tip) = (b.h.state().mics.dots[0][1], b.h.state().mics.tips[0][1].unwrap());
    let e = dragged(&mut b, tip, m + vec2(60.0, 0.0) - tip, Modifiers::NONE);
    each_once(&e, 20..=35);
    assert!((last(&e, 34).unwrap() - 90.0).abs() < 1.0 && last(&e, 35).is_none(), "{e:?}");
}

#[test]
fn a_marker_s_click_moves_there_at_its_own_distance() {
    let mut b = mics(crate::mics::Pair { distance: 2.0, ..PLAYER });
    let at = b.h.state().mics.markers[2].unwrap();
    b.button(at, true, Modifiers::NONE);
    b.button(at, false, Modifiers::NONE);
    let e = b.edits();
    assert_eq!(e, [Edit::Begin(20), Edit::Value(20, 2.0), Edit::End(20), Edit::Begin(21), Edit::Value(21, 0.0), Edit::End(21)]);
}

/// what the plugin sent before it saw the edit does not take the microphone back
#[test]
fn an_older_scene_does_not_undo_a_drag() {
    let mut b = mics(PLAYER);
    b.out.edit(Edit::Value(21, 3.0));
    b.out.set(Scene { mics: PLAYER, lid: 1.0, tab: 4, ..Default::default() });
    assert_eq!(crate::lock(&b.out.scene).mics.distance, 3.0);
    b.edits();
    b.out.set(Scene { mics: PLAYER, lid: 1.0, tab: 4, ..Default::default() });
    assert_eq!(crate::lock(&b.out.scene).mics.distance, 0.0);
    b.h.step();
}

#[test]
fn microphones_that_go_close_their_edits() {
    let mut b = Bench::sized(vec![], Scene { mics: PLAYER, lid: 1.0, tab: 4, ..Default::default() }, 600.0, 700.0); // one column
    b.h.step();
    let m = b.h.state().mics.dots[0][1];
    b.button(m, true, Modifiers::NONE);
    b.out.set(Scene { mics: PLAYER, lid: 1.0, tab: 3, ..Default::default() });
    b.h.step();
    each_once(&b.edits(), 21..=22);
}

fn pad(names: usize, at: [f32; 2]) -> Bench {
    let morph = ["Grand A", "Upright B", "Harp A"][..names].iter().map(|n| (n.to_string(), 1.0 / names as f32)).collect();
    let item = Item { learn: vec![Choice { text: "Morph X: Learn".into(), code: 9, ..Default::default() }], ..drawing(513, "Morph") };
    let mut b = Bench::sized(vec![item], Scene { morph, morph_at: at, ..Default::default() }, 700.0, 600.0);
    b.h.step();
    b
}

#[test]
fn the_pad_s_point_follows_and_stays_in_the_shape() {
    let mut b = pad(3, [0.0, 0.0]);
    let r = b.h.state().pad.rect;
    b.button(r.center(), true, Modifiers::NONE);
    b.h.hover_at(r.center() + vec2(0.0, -400.0));
    b.h.step();
    b.button(r.center() + vec2(0.0, -400.0), false, Modifiers::NONE);
    let e = b.edits();
    each_once(&e, 40..=41);
    assert!(last(&e, 40).unwrap().abs() < 1e-3 && (last(&e, 41).unwrap() - 1.0).abs() < 1e-3, "the first one's corner: {e:?}");
    // the model takes x and y as a pair, y last
    let v: Vec<u32> = e.iter().filter_map(|e| if let Edit::Value(i, _) = e { Some(*i) } else { None }).collect();
    assert!(!v.is_empty() && v.chunks(2).all(|p| p == [40, 41]), "{v:?}");
    b.h.step();
    assert_eq!(crate::lock(&b.out.scene).morph_at, [last(&e, 40).unwrap(), last(&e, 41).unwrap()]);
}

#[test]
fn a_pad_with_one_instrument_moves_nothing() {
    let mut b = pad(1, [0.0, 0.0]);
    let r = b.h.state().pad.rect;
    b.h.get_by_label("Add an instrument to morph");
    b.button(r.center(), true, Modifiers::NONE);
    b.button(r.center(), false, Modifiers::NONE);
    assert!(b.edits().is_empty());
}

#[test]
fn the_pad_learns_and_answers_to_the_keyboard() {
    let mut b = pad(2, [0.0, 0.0]);
    let r = b.h.state().pad.rect;
    b.h.get_by_label("Morph").click_secondary();
    b.h.run_steps(3);
    assert!(b.edits().is_empty());
    b.h.get_by_label("Morph X: Learn").click();
    b.h.run_steps(3);
    assert_eq!(b.edits(), [Edit::Learn(513, 9)]);
    b.h.get_by_label("Morph").focus();
    b.h.step();
    b.h.key_press(Key::ArrowUp);
    b.h.step();
    let e = b.edits();
    each_once(&e, 40..=41);
    assert!((last(&e, 41).unwrap() - 0.05).abs() < 1e-6, "{e:?}");
    assert!(b.h.get_by_label("Morph").accesskit_node().value().unwrap().contains("Grand A 50 %"));
    assert!(r.width() > 100.0);
}

/// the click that gives the window the keyboard: egui forgets the keys held at the change, the hand does not
#[test]
fn alt_and_shift_survive_the_click_into_the_window() {
    let mut b = mics(PLAYER);
    let m = b.h.state().mics.dots[0][1];
    let press = Event::PointerButton { pos: m, button: PointerButton::Primary, pressed: true, modifiers: Modifiers::ALT };
    let focus = [Event::WindowFocused(false), Event::WindowFocused(true)];
    b.h.input_mut().events.extend([Event::PointerMoved(m), Event::ModifiersChanged(Modifiers::ALT), press].into_iter().chain(focus));
    b.h.step();
    assert!(b.edits().contains(&Edit::Value(20, 5.0)));
    assert!(b.h.ctx.input(|i| i.modifiers.alt), "and in the frames after");
    // let go elsewhere: known with the next change
    b.h.input_mut().events.extend([Event::WindowFocused(false), Event::WindowFocused(true), Event::ModifiersChanged(Modifiers::NONE)]);
    b.h.step();
    assert!(!b.h.ctx.input(|i| i.modifiers.any()));
}

#[test]
fn a_microphone_stays_where_the_engine_lets_it() {
    let mut b = mics(PLAYER);
    let m = b.h.state().mics.dots[1][1];
    let e = dragged(&mut b, m, vec2(0.0, 600.0), Modifiers::ALT); // from the front, far below the floor
    let g = crate::mics::geometry(0, &Default::default(), 1.0, &PLAYER).unwrap();
    let z = last(&e, 28).unwrap() as f64;
    assert!(z >= g.floor_z && z < g.mics[1][2], "{z} {}", g.floor_z);
}

#[test]
fn a_preset_hands_over_its_sound() {
    let mut was = PLAYER;
    (was.setup.pattern, was.setup.yaw) = ([0.5; 2], [70.0; 2]);
    let mut b = mics(was.clone());
    let g = crate::mics::geometry(0, &Default::default(), 1.0, &was).unwrap();
    let m = b.h.state().mics.dots[0][1];
    let e = dragged(&mut b, m, vec2(8.0, 0.0), Modifiers::ALT);
    let near = |id, v: f64| assert!((last(&e, id).unwrap() as f64 - v).abs() < 1e-3, "{id} {v}: {e:?}");
    for i in 0..2 {
        let at = 30 + 3 * i as u32;
        near(at, 0.0); // omni
        near(at + 1, g.yaw[i]);
        near(at + 2, g.pitch[i]);
    }
}

#[test]
fn from_the_front_an_arrow_tilts() {
    let mut own = crate::mics::Pair { position: 5, ..PLAYER };
    own.setup = Default::default();
    (own.setup.pattern, own.setup.yaw, own.setup.pitch) = ([0.5; 2], [0.0; 2], [0.0; 2]);
    let mut b = mics(own);
    let (m, tip) = (b.h.state().mics.dots[1][1], b.h.state().mics.tips[1][1].unwrap());
    let e = dragged(&mut b, tip, m + vec2(30.0, -30.0) - tip, Modifiers::NONE);
    assert!((last(&e, 35).unwrap() - 45.0).abs() < 1.0 && last(&e, 34).is_none(), "{e:?}");
}

#[test]
fn a_pad_that_goes_closes_its_edits() {
    let mut b = pad(3, [0.0, 0.0]);
    let r = b.h.state().pad.rect;
    b.button(r.center() + vec2(9.0, 9.0), true, Modifiers::NONE);
    b.out.show(vec![]);
    b.h.step();
    each_once(&b.edits(), 40..=41);
}

fn open_strip() -> Scene {
    let words = std::array::from_fn(|k| if k == 0 { 1.0 } else { 0.0 });
    Scene { diag: 1, detail: 100.0, has_pedal: true, has_sostenuto: true, has_soft: true, recorded: (30, 100), plays: (21, 108), key_words: words, viz_offered: true, ..Default::default() }
}

fn keyboard() -> (Bench, Pos2) {
    let mut b = Bench::sized(vec![slider(7, "Bass")], open_strip(), 900.0, 620.0);
    b.h.step();
    let p = b.h.state().foot.keys.as_ref().unwrap().keys[39].0.center_bottom() - vec2(0.0, 3.0);
    (b, p)
}

#[test]
fn a_key_sounds_while_it_is_pressed() {
    let (mut b, p) = keyboard();
    b.button(p, true, Modifiers::NONE);
    let e = b.edits();
    assert!(matches!(e[..], [Edit::Note(60, v)] if v > 100.0), "{e:?}");
    // every key the pointer went over between two frames
    let w = b.h.state().foot.keys.as_ref().unwrap().keys[39].0.width();
    b.h.input_mut().events.extend([1.0, 2.0].map(|k| Event::PointerMoved(p + vec2(k * w, 0.0))));
    b.h.step();
    let e = b.edits();
    assert!(matches!(e[..], [Edit::Note(60, 0.0), Edit::Note(62, _), Edit::Note(62, 0.0), Edit::Note(64, _)]), "{e:?}");
    b.button(p, false, Modifiers::NONE);
    assert!(matches!(b.edits()[..], [Edit::Note(64, 0.0), Edit::Note(60, _), Edit::Note(60, 0.0)]));
    // let go, and on over the keys in the same frame
    b.button(p, true, Modifiers::NONE);
    b.h.input_mut().events.extend([button_at(p, false), Event::PointerMoved(p + vec2(3.0 * w, 0.0))]);
    b.h.step();
    assert!(matches!(b.edits()[..], [Edit::Note(60, _), Edit::Note(60, 0.0)]));
    // a press elsewhere that wanders over the keys is not theirs
    let r = b.at("Bass");
    b.button(r.center(), true, Modifiers::NONE);
    b.h.hover_at(p);
    b.h.step();
    b.button(p, false, Modifiers::NONE);
    assert!(b.edits().iter().all(|e| !matches!(e, Edit::Note(..))));
}

#[test]
fn a_key_ends_with_the_focus_but_not_with_the_click_that_gives_it() {
    let (mut b, p) = keyboard();
    b.h.input_mut().events.extend([Event::PointerMoved(p), button_at(p, true), Event::WindowFocused(false)]);
    b.h.step();
    b.h.input_mut().events.push(Event::WindowFocused(true));
    b.h.run_steps(30);
    assert!(matches!(b.edits()[..], [Edit::Note(60, _)]));
    b.h.input_mut().events.push(Event::WindowFocused(false));
    b.h.run_steps(30);
    assert_eq!(b.edits(), [Edit::Note(60, 0.0)]);
}

#[test]
fn closing_while_a_key_is_down_releases_it() {
    let (mut b, p) = keyboard();
    b.button(p, true, Modifiers::NONE);
    let page = std::mem::replace(b.h.state_mut(), Page::new(db, IDS));
    b.edits();
    drop(crate::App { ctx: None, zoom: 1.0, size: egui::Vec2::ZERO, shared: b.out.clone(), page });
    assert_eq!(b.edits(), [Edit::Note(60, 0.0)]);
}

#[test]
fn a_strip_that_is_shut_lets_its_key_go() {
    let (mut b, p) = keyboard();
    b.button(p, true, Modifiers::NONE);
    b.edits();
    b.out.set(Scene { diag: 0, ..open_strip() });
    b.h.step();
    assert_eq!(b.edits(), [Edit::Note(60, 0.0)]);
}

#[test]
fn the_bar_opens_its_parts() {
    let mut b = Bench::sized(vec![], Scene { detail: 40.0, viz_offered: true, ..Default::default() }, 900.0, 620.0);
    for (name, level) in [("Keyboard", 1.0), ("Analysis", 2.0), ("Visualization", 3.0), ("Keyboard", 5.0)] {
        b.h.get_by_label(name).click();
        b.h.run_steps(3); // the bar has moved
        assert_eq!(b.edits(), [Edit::Diag(0, level)], "{name}");
    }
    // a lowered Detail is never unnoticed, and leads to its control
    b.h.get_by_label("Detail 40.0 dB").click();
    b.h.run_steps(2);
    assert_eq!(b.edits(), [Edit::Press(520)]);
    // no visualization on a bell: neither its button nor its panel
    b.out.set(Scene { diag: 5, viz_offered: false, detail: 100.0, ..Default::default() });
    b.h.run_steps(2);
    assert!(b.h.query_by_label("Visualization").is_none() && b.h.query_by_label_contains("Detail").is_none());
    b.h.get_by_label("Analysis").click();
    b.h.run_steps(2);
    assert_eq!(b.edits(), [Edit::Diag(0, 4.0)]);
    b.out.set(Scene { diag: 5, viz_offered: false, detail: 100.0, ..Default::default() });
    b.h.get_by_label("Keyboard").click();
    b.h.run_steps(2);
    assert_eq!(b.edits(), [Edit::Diag(0, 1.0)], "the panel that was not there does not come back");
}

#[test]
fn a_lever_the_instrument_loses_is_let_go() {
    let (mut b, _) = keyboard();
    let p = b.h.state().foot.keys.as_ref().unwrap().pedals[2].center();
    b.button(p, true, Modifiers::NONE);
    assert!(matches!(b.edits()[..], [Edit::Begin(300), Edit::Value(300, _)]));
    b.out.set(Scene { has_pedal: false, ..open_strip() });
    b.h.step();
    assert_eq!(b.edits(), [Edit::Value(300, 0.0), Edit::End(300)]);
}

#[test]
fn updating_shows_beside_the_tabs() {
    let mut b = Bench::sized(vec![], Scene { working: true, detail: 100.0, ..Default::default() }, 900.0, 620.0);
    b.h.step();
    b.h.get_by_label("updating…");
}

// ---- the panels, on a pretend engine

#[derive(Default)]
pub struct Engine {
    calls: Vec<u32>,
    frame: Option<Box<dussek::telemetry::Frame>>,
    sound: Vec<f32>,
    dropped: u32,
}

pub type Pretend = &'static std::cell::RefCell<Engine>;

pub fn reader(e: Pretend) -> crate::data::PeReader {
    use std::ffi::c_void;
    fn on(e: *mut c_void) -> std::cell::RefMut<'static, Engine> {
        unsafe { &*(e as *const std::cell::RefCell<Engine>) }.borrow_mut()
    }
    extern "C" fn open(e: *mut c_void, token: u32) -> bool {
        on(e).calls.push(token);
        token != 0 && token != 13
    }
    extern "C" fn frame(e: *mut c_void, out: *mut dussek::telemetry::Frame) -> bool {
        on(e).frame.take().inspect(|f| unsafe { *out = **f }).is_some()
    }
    extern "C" fn audio(e: *mut c_void, out: *mut f32, frames: usize) -> usize {
        let mut e = on(e);
        let s = &mut e.sound;
        let n = (s.len() / 2).min(frames);
        s.drain(..2 * n).enumerate().for_each(|(i, v)| unsafe { *out.add(i) = v });
        n
    }
    extern "C" fn dropped(e: *mut c_void) -> u32 {
        on(e).dropped
    }
    crate::data::PeReader { ctx: std::ptr::from_ref(e) as *mut c_void, open, frame, audio, dropped }
}

fn panel(scene: Scene, w: f32, h: f32) -> (Bench, Pretend) {
    let e: Pretend = Box::leak(Box::default());
    let mut b = Bench::sized(vec![slider(7, "Bass")], scene, w, h);
    b.h.state_mut().panels.reader = Some(reader(e));
    b.h.step();
    (b, e)
}

fn analysis() -> Scene {
    Scene { diag: 4, token: 77, partials_offered: true, viz_offered: true, lo: 27.5, hi: 16000.0, floor_db: -90.0, concert_pitch: 440.0, detail: 100.0, ..Default::default() }
}

/// A4's first partial and a little below the second
fn a4() -> Box<dussek::telemetry::Frame> {
    let mut f = dussek::telemetry::Frame::boxed();
    (f.rate, f.voices, f.voice[0].key, f.voice[0].count) = (48000.0, 1, 48, 2);
    f.voice[0].partials[0] = dussek::telemetry::Partial { freq: 440.0, decay: 1.0, amp: 0.1, kind: 0 };
    f.voice[0].partials[1] = dussek::telemetry::Partial { freq: 879.0, decay: 2.0, amp: 0.01, kind: 1 };
    f
}

#[test]
fn the_engine_writes_only_while_a_panel_is_open() {
    let (mut b, e) = panel(Scene { diag: 1, ..analysis() }, 900.0, 620.0);
    assert_eq!(e.take().calls, [77, 0], "what a killed window left on");
    b.h.run_steps(3);
    assert!(e.borrow().calls.is_empty());
    for (diag, calls) in [(2, vec![77]), (4, vec![]), (5, vec![0, 77]), (0, vec![0]), (0, vec![])] {
        b.out.set(Scene { diag, ..analysis() });
        b.h.run_steps(3);
        assert_eq!(e.take().calls, calls, "{diag}");
    }
    // another region: the panel goes over to it
    b.out.set(analysis());
    b.h.step();
    b.out.set(Scene { token: 78, ..analysis() });
    b.h.step();
    assert_eq!(e.take().calls, [77, 0, 78]);
    let page = std::mem::replace(b.h.state_mut(), Page::new(db, IDS));
    drop(crate::App { ctx: None, zoom: 1.0, size: egui::Vec2::ZERO, shared: b.out.clone(), page });
    assert_eq!(e.borrow().calls, [0], "the window is closed");
}

#[test]
fn without_shared_memory_the_panels_say_so() {
    let (mut b, e) = panel(Scene { token: 13, ..analysis() }, 900.0, 620.0);
    e.borrow_mut().frame = Some(a4());
    b.h.run_steps(3);
    assert!(e.borrow().frame.is_some() && b.h.query_by_label_contains("voice").is_none() && b.h.query_by_label("stalled").is_none());
}

#[test]
fn the_analysis_counts_voices_and_reads_a_partial() {
    let (mut b, e) = panel(Scene { view: 1, ..analysis() }, 900.0, 620.0);
    e.borrow_mut().frame = Some(a4());
    b.h.step();
    b.h.step();
    b.h.get_by_label("1 voice");
    let r = b.h.get_by_label_contains("What each key").rect();
    let g = crate::strip::Strip::of(egui::Rect::from_min_size(Pos2::ZERO, vec2(900.0, 40.0)), [false; 3]);
    b.h.hover_at(pos2(g.x(879.0) + 3.0, r.bottom() - 4.0));
    b.h.run_steps(3);
    b.h.get_by_label("A4: 879.0 Hz, -20.0 dB\n-2.0 ¢ from harmonic 2\nT60 3.5 s, horizontal");
    b.h.hover_at(pos2(g.x(600.0), r.bottom() - 4.0));
    b.h.run_steps(3);
    assert!(b.h.query_by_label_contains("harmonic").is_none());
    // on the spectrogram: on the newest column, also a little right of it
    b.out.set(analysis());
    b.h.step();
    let r = b.h.get_by_label_contains("What sounds").rect();
    b.h.hover_at(pos2(r.right() - 3.0, r.top() + r.height() * crate::spectro::Span { lo: 27.5, hi: 16000.0, floor: -90.0 }.row(440.0, 1)));
    b.h.run_steps(3);
    b.h.get_by_label("A4: 440.0 Hz, 0.0 dB\n+0.0 ¢ from harmonic 1\nT60 6.9 s, vertical");
    // no frames for a second
    b.h.run_steps(70);
    b.h.get_by_label("stalled");
    // a bell has no voices to count, and no partials to choose
    b.out.set(Scene { view: 1, partials_offered: false, ..analysis() });
    e.borrow_mut().frame = Some(a4());
    b.h.run_steps(2);
    assert!(b.h.query_by_label("Partials").is_none() && b.h.query_by_label("1 voice").is_none());
    b.h.get_by_label_contains("What sounds");
}

#[test]
fn frozen_the_picture_stays_and_the_sound_goes_on() {
    let (mut b, e) = panel(Scene { view: 1, ..analysis() }, 900.0, 620.0);
    let feed = |b: &mut Bench, f| {
        *e.borrow_mut() = Engine { frame: Some(f), sound: vec![0.1; 2 * 8192], ..Default::default() };
        b.h.run_steps(2);
        assert!(e.borrow().frame.is_none() && e.borrow().sound.is_empty());
        let a = b.h.state().panels.analysis.as_ref().unwrap();
        (a.voices(), a.wave.head())
    };
    assert_eq!(feed(&mut b, a4()), (1, 5));
    b.h.get_by_label("Freeze").click();
    b.h.run_steps(2);
    let silent = dussek::telemetry::Frame::boxed;
    assert_eq!(feed(&mut b, silent()), (1, 5));
    b.h.get_by_label("1 voice (frozen)");
    b.h.get_by_label("Freeze").click();
    b.h.run_steps(2);
    assert_eq!(feed(&mut b, silent()), (0, 13));
}

/// the waterfall as the changes sent with each frame leave it on the graphics card
#[derive(Default)]
struct Card(Option<egui::ColorImage>);

impl egui::Plugin for Card {
    fn debug_name(&self) -> &'static str {
        "graphics card"
    }
    fn output_hook(&mut self, _: &egui::Context, output: &mut egui::FullOutput) {
        use crate::analysis::{COLUMNS, ROWS};
        for d in output.textures_delta.set.iter().flat_map(|(_, d)| d) {
            let egui::ImageData::Color(i) = &d.image;
            match (d.pos, &mut self.0) {
                (None, has) if i.size() == [COLUMNS, ROWS] => *has = Some(egui::ColorImage::clone(i)),
                (Some([x, 0]), Some(has)) if i.size() == [1, ROWS] => {
                    i.pixels().iter().enumerate().for_each(|(y, c)| has[(x, y)] = *c);
                }
                _ => {}
            }
        }
    }
}

#[test]
fn the_graphics_card_has_the_whole_waterfall() {
    let (mut b, e) = panel(analysis(), 900.0, 620.0);
    b.h.ctx.add_plugin(Card::default());
    b.out.edit(Edit::Diag(4, -75.0)); // all of it once
    let step = |b: &mut Bench, sound: usize| {
        let wave = (0..2 * sound).map(|i| (i as f32 * 0.05).sin() * 0.2).collect();
        *e.borrow_mut() = Engine { frame: Some(a4()), sound: wave, ..Default::default() };
        b.h.run_steps(3);
        let s = crate::lock(&b.out.scene).clone();
        let span = crate::spectro::Span { lo: s.lo, hi: s.hi, floor: s.floor_db };
        let wave = b.h.state().panels.analysis.as_ref().unwrap().wave.all(span);
        assert!(b.h.ctx.plugin::<Card>().lock().0.as_ref().unwrap().pixels() == wave, "{sound}");
    };
    step(&mut b, 8192);
    step(&mut b, 4096);
    step(&mut b, 48000 * 8); // more than it takes column by column
    b.out.edit(Edit::Diag(4, -60.0));
    step(&mut b, 4096);
}

#[test]
fn the_analysis_s_choices_are_kept() {
    let (mut b, _e) = panel(analysis(), 900.0, 620.0);
    let mut pick = |open: &str, choice: &str| {
        b.h.get_by_label(open).click();
        b.h.run_steps(3);
        if !choice.is_empty() {
            b.h.get_by_label(choice).click();
            b.h.run_steps(3);
        }
        b.edits()
    };
    assert_eq!(pick("Partials", ""), [Edit::Diag(1, 1.0)]);
    assert_eq!(pick("Partials", ""), []);
    assert_eq!(pick("Range", "55–2k Hz"), [Edit::Diag(2, 55.0), Edit::Diag(3, 2000.0)]);
    assert_eq!(pick("Floor", "floor -60 dB"), [Edit::Diag(4, -60.0)]);
    let s = crate::lock(&b.out.scene).clone();
    assert_eq!((s.view, s.lo, s.hi, s.floor_db), (1, 55.0, 2000.0, -60.0)); // shown at once
}

#[test]
fn a_panel_leaves_the_controls_their_room() {
    for (w, h, diag) in [(900.0, 620.0, 2), (900.0, 1000.0, 3), (460.0, 320.0, 2), (460.0, 320.0, 3), (460.0, 400.0, 4)] {
        let (mut b, e) = panel(Scene { diag, ..analysis() }, w, h);
        *e.borrow_mut() = Engine { frame: Some(a4()), sound: vec![0.1; 2 * 8192], ..Default::default() };
        b.h.run_steps(3);
        let r = b.h.get_by_label_contains(if diag == 3 { "The strings" } else { "What sounds" }).rect();
        assert!(r.height() > 50.0 && r.height() <= 300.0, "{r:?}");
        for n in b.h.query_all(egui_kittest::kittest::By::new().predicate(|_| true)) {
            let Some(r) = n.accesskit_node().bounding_box() else { continue };
            assert!(r.x1 <= w as f64 + 0.5 && r.x0 >= -0.5, "{w}: {:?} {r:?}", n.accesskit_node().label());
        }
        b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass").scroll_to_me();
        b.h.run_steps(20);
        assert!(b.at("Bass").bottom() <= r.top(), "{w} x {h}");
    }
}

// ---- the window's edges and files

fn ask() -> crate::data::Ask {
    crate::data::Ask { id: 12, title: "Choose a Scala scale (.scl)".into(), path: "/tunings/".into(), fresh: true }
}

#[test]
fn a_path_is_typed_where_there_is_no_dialog() {
    for (keys, want) in [(Key::Enter, "/tunings/x.scl"), (Key::Escape, "")] {
        let mut b = Bench::new(vec![slider(7, "Bass")]);
        b.h.state_mut().ask = Some(ask());
        b.h.run_steps(3);
        b.h.event(Event::Text("x.scl".into()));
        b.h.run_steps(2);
        assert_eq!(b.edits(), []);
        b.h.key_press(keys);
        b.h.run_steps(3);
        assert_eq!(b.edits(), [Edit::File(12, want.into())]);
        assert!(b.h.state().ask.is_none());
    }
    for (button, want) in [("Open", "/tunings/"), ("Cancel", "")] {
        let mut b = Bench::new(vec![slider(7, "Bass")]);
        b.h.state_mut().ask = Some(ask());
        b.h.run_steps(3);
        b.h.get_by_label(button).click();
        b.h.run_steps(3);
        assert_eq!(b.edits(), [Edit::File(12, want.into())]);
    }
}

#[test]
fn a_typed_path_may_begin_at_home() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    b.h.state_mut().ask = Some(crate::data::Ask { path: "~/".into(), ..ask() });
    b.h.run_steps(3);
    b.h.event(Event::Text("x.scl ".into()));
    b.h.run_steps(2);
    b.h.key_press(Key::Enter);
    b.h.run_steps(3);
    let home = std::env::var("HOME").unwrap();
    assert_eq!(b.edits(), [Edit::File(12, format!("{home}/x.scl"))]);
}

#[test]
fn a_host_s_handle_has_the_bottom_free() {
    let mut b = Bench::sized(vec![slider(7, "Bass")], analysis(), 900.0, 620.0);
    b.h.step();
    let before = b.h.get_by_label("Analysis").rect().bottom();
    b.h.state_mut().bottom = 24.0;
    b.h.run_steps(2);
    assert_eq!(b.h.get_by_label("Analysis").rect().bottom(), before - 24.0);
}

#[test]
fn the_smallest_window_at_the_largest_zoom_draws() {
    for (w, h) in [(115.0, 80.0), (40.0, 20.0)] {
        for diag in 0..5 {
            let mut b = Bench::sized(vec![slider(7, "Bass")], Scene { diag, ..analysis() }, w, h);
            b.h.state_mut().ask = Some(ask());
            b.h.run_steps(3);
        }
    }
}

#[test]
fn the_bar_s_buttons_stay_off_the_keys() {
    let mut b = Bench::sized(vec![], Scene { detail: 40.0, viz_offered: true, ..open_strip() }, 900.0, 620.0);
    b.h.step();
    let bar = 620.0 - 8.0 - crate::strip::Foot::height(&open_strip(), vec2(884.0, 604.0)); // the harness's margin
    for name in ["Keyboard", "Analysis", "Visualization", "Detail 40.0 dB"] {
        let r = b.h.get_by_label(name).rect();
        assert!(r.top() >= bar + 3.0 && r.bottom() <= bar + crate::strip::BAR - 3.0, "{name}: {r:?} from {bar}");
    }
}

#[test]
fn a_row_s_name_slider_and_value_are_level() {
    let b = Bench::new(vec![slider(7, "Bass level")]);
    let name = b.h.get_by_role_and_label(egui::accesskit::Role::Label, "Bass level").rect().center().y;
    let value = b.h.get_by(|n| n.label().is_some_and(|l| l.ends_with("type a value"))).rect().center().y;
    let track = b.at("Bass level").center().y;
    assert!((name - track).abs() <= 0.6 && (value - track).abs() <= 0.6, "name {name}, slider {track}, value {value}");
}

#[test]
fn a_value_outside_the_range_is_left_alone() {
    let mut b = Bench::new(vec![Item { value: 14.0, ..slider(7, "Bass") }]); // a host's or an older session's
    b.h.run_steps(3);
    assert!(b.edits().is_empty());
}

#[test]
fn a_closed_window_ends_every_gesture_once() {
    let mut b = Bench::new(vec![slider(7, "Bass"), Item { waiting: true, ..slider(8, "Room") }]);
    b.edits();
    b.h.state_mut().hold = Some(crate::widgets::Hold::on(7));
    let out = b.out.clone();
    b.h.state_mut().end(&out);
    assert_eq!(b.edits(), [Edit::End(7), Edit::Learn(8, -1)]);
    b.h.state_mut().end(&out);
    assert!(!b.edits().contains(&Edit::End(7)));
}

#[test]
fn chips_changed_under_the_press_pick_no_neighbor() {
    let chip = |t: &str, code| Choice { text: t.into(), code, ..Default::default() };
    let row = |choices| vec![Item { id: 9, kind: Kind::Chips, name: "Mute".into(), choices, ..Default::default() }];
    let mut b = Bench::new(row(vec![chip("Open", 1), chip("Cup", 2)]));
    let p = b.h.get_by_label("Mute: Open").rect().center();
    b.button(p, true, Modifiers::NONE);
    b.out.show(row(vec![chip("Wah!", 3), chip("Open", 1), chip("Cup", 2)])); // another stands there now
    b.h.step();
    b.button(p, false, Modifiers::NONE);
    assert!(b.edits().is_empty());
}

#[test]
fn a_window_that_never_opened_takes_every_call() {
    use crate::*;
    let none = std::ptr::null_mut();
    unsafe {
        pe_window_show(none, true);
        pe_window_note(none, c"".as_ptr(), c"".as_ptr(), 0, 0);
        pe_window_title(none, c"".as_ptr());
        pe_window_resize(none, 10, 10);
        let (mut w, mut h, mut scale) = (0, 0, 1.0);
        pe_window_size(none, &mut w, &mut h, &mut scale);
        assert!(!pe_window_is_open(none) && pe_window_handle(none) == 0 && (w, h, scale) == (0, 0, 1.0));
        let mut e = std::mem::zeroed();
        assert!(!pe_window_next(none, &mut e) && !pe_window_asks_size(none, &mut w, &mut h));
        pe_window_close(none);
    }
}

/// panics in every call and when dropped
struct Falls(std::rc::Rc<std::cell::Cell<u32>>);

impl Falls {
    fn fall<T>(&self) -> T {
        self.0.set(self.0.get() + 1);
        panic!("on purpose")
    }
}

impl baseview::WindowHandler for Falls {
    fn draw(&self) -> Result<(), baseview::HandlerError> {
        self.fall()
    }
    fn poll(&self) {
        self.fall()
    }
    fn resized(&self, _: baseview::WindowSize) -> Result<(), baseview::HandlerError> {
        self.fall()
    }
    fn on_event(&self, _: baseview::Event) -> baseview::EventStatus {
        self.fall()
    }
}

impl Drop for Falls {
    fn drop(&mut self) {
        self.fall()
    }
}

#[test]
fn a_panic_ends_the_window_and_not_the_host() {
    use baseview::{Event, EventStatus, Guarded, WindowEvent, WindowHandler};
    let (falls, frames) = (std::rc::Rc::<std::cell::Cell<u32>>::default(), std::rc::Rc::<std::cell::Cell<u32>>::default());
    let asked = frames.clone();
    let g = Guarded::new(Falls(falls.clone()), move || asked.set(asked.get() + 1));
    assert!(matches!(g.on_event(Event::Window(WindowEvent::Focused)), EventStatus::Ignored));
    assert_eq!((falls.get(), frames.get()), (1, 1), "a frame is asked for: it closes the window");
    g.poll();
    assert!(g.draw().is_err());
    assert_eq!(falls.get(), 1, "called no more");
    drop(g);
    assert_eq!(falls.get(), 2);
}

#[test]
fn what_is_chosen_by_keyboard_leaves_the_keyboard_on_the_menu() {
    for group in [None, Some("Grands")] {
        let id = if group.is_some() { IDS.instrument } else { 8 };
        let mut b = Bench::new(vec![menu(id, "Preset", &[("Soft", group, 1), ("Hard", group, 2)])]);
        b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").focus();
        b.h.run_steps(3);
        for _ in 0..if group.is_some() { 3 } else { 2 } {
            b.h.key_press(Key::Enter);
            b.h.run_steps(4);
        }
        assert_eq!(b.edits(), [Edit::Choice(id, 1)]);
        assert!(b.h.query_by_label("Hard").is_none(), "closed");
        assert!(b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").is_focused());
    }
}

#[test]
fn keys_right_after_the_click_on_a_value_are_typed() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    let p = b.h.get_by_label("Bass: 2.0 dB, type a value").rect().center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    b.h.event(Event::Text("5".into())); // before the field was drawn once
    b.h.step();
    b.h.key_press(Key::Enter);
    b.h.run_steps(3);
    assert_eq!(b.edits(), [Edit::Text(7, 0, "5".into())]);
}

#[test]
fn a_fader_goes_far_with_page_keys_and_to_its_ends() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass").focus();
    b.h.run_steps(3);
    for (key, want) in [(Key::PageUp, 4.0), (Key::PageDown, 2.0), (Key::Home, -10.0), (Key::End, 10.0)] {
        b.h.key_press(key);
        b.h.run_steps(2);
        let v = values(&b.edits());
        assert!(v.len() == 1 && (v[0] - want).abs() < 1e-4, "{key:?}: {v:?}");
    }
}

#[test]
fn a_reader_hears_a_menu_s_state_and_where_an_entry_stands() {
    use egui::accesskit::Role;
    let choices = [("Soft", 1, true), ("Hard", 2, true), ("Save as…", 3, false)];
    let choices = choices.iter().map(|(t, code, steps)| Choice { text: (*t).into(), code: *code, steps: *steps, chosen: *code == 2, ..Default::default() });
    let mut b = Bench::new(vec![Item { choices: choices.collect(), ..menu(8, "Preset", &[]) }, menu(IDS.menu, "Menu", &[("Copy", Some("More"), 4)])]);
    let state = |b: &Bench, role, name: &str| b.h.get_by_role_and_label(role, name).accesskit_node().data().is_expanded();
    assert_eq!(state(&b, Role::ComboBox, "Preset"), Some(false));
    assert_eq!(state(&b, Role::Button, "Menu"), Some(false), "not a choice of a value");
    b.h.get_by_role_and_label(Role::ComboBox, "Preset").click_accesskit();
    b.h.run_steps(3);
    assert_eq!(state(&b, Role::ComboBox, "Preset"), Some(true));
    let hard = b.h.get_by_role_and_label(Role::ListBoxOption, "Hard");
    let n = hard.accesskit_node();
    assert_eq!((n.data().is_selected(), n.data().position_in_set()), (Some(true), Some(1))); // from 0
    let list = std::iter::successors(n.parent(), |p| p.parent()).find(|p| p.role() == Role::ListBox);
    assert_eq!(list.and_then(|l| l.data().size_of_set()), Some(2));
    b.h.get_by_role_and_label(Role::MenuItem, "Save as…");
}

#[test]
fn keys_within_the_frame_of_the_click_are_typed() {
    // the click and the keys after it, all before the next frame
    for (late, want) in [("5", vec![Edit::Text(7, 0, "5".into())]), ("", vec![])] {
        let mut b = Bench::new(vec![slider(7, "Bass")]);
        let p = b.h.get_by_label("Bass: 2.0 dB, type a value").rect().center();
        b.h.hover_at(p);
        b.h.step();
        let mut events: Vec<Event> =
            [true, false].map(|pressed| Event::PointerButton { pos: p, button: PointerButton::Primary, pressed, modifiers: Modifiers::NONE }).into();
        events.extend((!late.is_empty()).then(|| Event::Text(late.into())));
        events.push(Event::Key { key: Key::Enter, physical_key: None, pressed: true, repeat: false, modifiers: Modifiers::NONE });
        b.h.input_mut().events.extend(events);
        b.h.run_steps(5);
        assert_eq!(b.edits(), want); // the shown text again is no edit: it is rounded
        assert!(b.h.state().typing.is_none());
    }
}

#[test]
fn tab_goes_on_from_a_value_typed_after_a_click() {
    let mut b = Bench::new(vec![slider(7, "Bass"), slider(8, "Treble")]);
    let p = b.h.get_by_label("Treble: 2.0 dB, type a value").rect().center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    b.h.event(Event::Text("5".into()));
    b.h.key_press(Key::Enter);
    b.h.run_steps(3);
    assert!(!b.h.state().wants_keys(&b.h.ctx), "the host's");
    b.h.key_press_modifiers(Modifiers::SHIFT, Key::Tab);
    b.h.run_steps(3);
    assert!(b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Treble").is_focused());
}

#[test]
fn tab_leaves_at_both_ends_and_comes_in_there() {
    let mut b = Bench::new(vec![slider(7, "Bass"), slider(8, "Treble")]);
    b.h.state_mut().edges = true;
    b.h.run_steps(2);
    for back in [false, true] {
        b.h.state_mut().go = Some(back); // the host's Tab came to the window
        b.h.run_steps(3);
        let first = b.h.ctx.memory(|m| m.focused()).expect("a control has it");
        assert!(b.h.state().wants_keys(&b.h.ctx));
        let mut seen = vec![first];
        for _ in 0..40 {
            b.h.key_press_modifiers(if back { Modifiers::SHIFT } else { Modifiers::NONE }, Key::Tab);
            b.h.run_steps(3);
            if b.h.state().leaves.is_some() {
                break;
            }
            seen.extend(b.h.ctx.memory(|m| m.focused()));
        }
        assert_eq!(b.h.state_mut().leaves.take(), Some(back));
        let n = seen.len();
        seen.sort_by_key(|i| i.value());
        seen.dedup();
        assert!(n >= 4 && seen.len() == n, "each once: {n}");
        assert!(!b.h.state().wants_keys(&b.h.ctx));
    }
    // the arrow keys do not come to an edge
    b.h.state_mut().go = Some(false);
    b.h.run_steps(3);
    for key in [Key::ArrowUp, Key::ArrowLeft, Key::ArrowDown, Key::ArrowRight].repeat(6) {
        b.h.key_press(key);
        b.h.run_steps(3);
        assert!(b.h.state().leaves.is_none() && b.h.ctx.memory(|m| m.focused()).is_some(), "{key:?}");
    }
    let p = b.at("Bass").center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    b.h.key_press(Key::Escape);
    b.h.run_steps(3);
    // a first Tab goes to a control, not out
    b.h.key_press(Key::Tab);
    b.h.run_steps(3);
    assert!(b.h.state().leaves.is_none() && b.h.ctx.memory(|m| m.focused()).is_some());
}

#[test]
fn home_and_end_go_through_an_open_menu() {
    use egui::accesskit::Role;
    let mut b = Bench::new(vec![menu(8, "Preset", &[("Soft", None, 1), ("Middle", None, 2), ("Hard", None, 3)])]);
    b.h.get_by_role_and_label(Role::ComboBox, "Preset").focus();
    b.h.run_steps(3);
    b.h.key_press(Key::Enter);
    b.h.run_steps(5);
    b.h.key_press(Key::ArrowDown);
    b.h.run_steps(3);
    for (key, name) in [(Key::End, "Hard"), (Key::Home, "Soft")] {
        b.h.key_press(key);
        b.h.run_steps(3);
        assert!(b.h.get_by_label(name).is_focused(), "{name}");
    }
}

#[test]
fn tab_closes_an_open_list_and_goes_on_from_it() {
    use egui::accesskit::Role;
    for group in [None, Some("Grands")] {
        let id = if group.is_some() { IDS.instrument } else { 8 };
        for (back, enters, to) in [(false, 1, "Treble"), (true, 1, "Bass"), (false, 2, "Treble")] {
            let mut b = Bench::new(vec![slider(7, "Bass"), menu(id, "Preset", &[("Soft", group, 1), ("Hard", group, 2)]), slider(9, "Treble")]);
            b.h.get_by_role_and_label(Role::ComboBox, "Preset").focus();
            b.h.run_steps(3);
            for _ in 0..if group.is_some() { enters } else { 1 } {
                b.h.key_press(Key::Enter);
                b.h.run_steps(4);
            }
            assert!(egui::Popup::is_any_open(&b.h.ctx));
            b.h.key_press_modifiers(if back { Modifiers::SHIFT } else { Modifiers::NONE }, Key::Tab);
            b.h.run_steps(4);
            assert!(!egui::Popup::is_any_open(&b.h.ctx), "closed");
            let at = b.h.ctx.memory(|m| m.focused());
            assert!(at.is_some() && !b.h.get_by_role_and_label(Role::ComboBox, "Preset").is_focused(), "{group:?} {back}: gone on");
            let r = b.h.ctx.read_response(at.unwrap()).unwrap().rect;
            assert!((r.center().y - b.at(to).center().y).abs() < 12.0, "{group:?} {back}: on {to}'s row");
            assert_eq!(b.edits(), []);
        }
    }
}

// ---- the Mac's findings

#[test]
fn a_control_the_keys_go_to_is_scrolled_into_view() {
    let rows = |place| (0..30).map(move |k| Item { place, ..slider(100 + k + if place == Place::Tab { 50 } else { 0 }, &format!("Row {k}")) });
    let mut b = Bench::sized(rows(Place::Drawing).chain(rows(Place::Tab)).collect(), Scene::default(), 1000.0, 400.0);
    b.h.run_steps(3);
    for back in [false, true] {
        for n in 0..70 {
            b.h.key_press_modifiers(if back { Modifiers::SHIFT } else { Modifiers::NONE }, Key::Tab);
            b.h.run_steps(30); // it glides
            let at = b.h.ctx.memory(|m| m.focused()).unwrap();
            let r = b.h.ctx.read_response(at).unwrap();
            assert!(r.interact_rect.height() > 0.9 * r.rect.height(), "{n}: {:?} of {:?}", r.interact_rect, r.rect);
        }
    }
}

#[test]
fn the_drawing_s_scroll_bar_stands_beside_its_values() {
    let rows = (0..30).map(|k| Item { place: Place::Drawing, ..slider(100 + k, &format!("Row {k}")) });
    let mut b = Bench::sized(rows.collect(), Scene::default(), 1000.0, 400.0);
    b.h.run_steps(3);
    let value = b.h.get_by_label("Row 0: 2.0 dB, type a value").rect();
    b.h.hover_at(pos2(value.right() - 2.0, value.top() - 6.0)); // near it, it is at its widest
    b.h.run_steps(30);
    let bars = b.h.output().shapes.iter().filter_map(|s| if let egui::Shape::Rect(r) = &s.shape { Some(r.rect) } else { None });
    let bar = bars.filter(|r| r.width() < 14.0 && r.height() > 60.0 && (r.right() - value.right()).abs() < 20.0).max_by(|a, b| a.width().total_cmp(&b.width()));
    let bar = bar.expect("a bar");
    assert!(bar.width() > 6.0 && bar.left() >= value.right(), "{bar:?} over {value:?}");
}

#[test]
fn a_double_click_on_a_value_types_too() {
    for (between, after) in [(0, 0), (0, 1), (1, 0), (1, 1), (4, 4)] {
        let mut b = Bench::new(vec![slider(7, "Bass"), slider(8, "Treble")]);
        b.h.run_steps(3);
        let p = b.h.get_by_label("Bass: 2.0 dB, type a value").rect().center();
        for k in 0..2 {
            for pressed in [true, false] {
                b.h.event(Event::PointerMoved(p));
                b.h.event(Event::PointerButton { pos: p, button: PointerButton::Primary, pressed, modifiers: Modifiers::NONE });
                if pressed && after == 1 {
                    b.h.step();
                }
            }
            b.h.run_steps(if k == 0 { between } else { 3 });
        }
        b.h.event(Event::Text("5".into()));
        b.h.step();
        b.h.key_press(Key::Enter);
        b.h.run_steps(3);
        let e = b.edits();
        assert!(matches!(&e[..], [Edit::Text(7, 0, t)] if t.contains('5')), "{between} {after}: {e:?}");
        assert!(!b.h.state().wants_keys(&b.h.ctx), "{between} {after}: closed");
    }
}

#[test]
fn the_header_s_value_is_not_cut() {
    for value in [-10.0, 10.0] {
        let mut b = Bench::sized(vec![Item { place: Place::Header, value, ..slider(7, "Volume") }], Scene::default(), 460.0, 400.0);
        b.h.run_steps(3);
        for s in &b.h.output().shapes {
            if let egui::Shape::Text(t) = &s.shape {
                assert!(!t.galley.elided, "{:?}", t.galley.text());
            }
        }
    }
}

#[test]
fn a_reader_hears_which_way_a_slider_goes() {
    let b = Bench::new(vec![slider(7, "Bass")]);
    let s = b.h.get_by_role_and_label(egui::accesskit::Role::Slider, "Bass");
    assert_eq!(s.accesskit_node().orientation(), Some(egui::accesskit::Orientation::Horizontal));
}

// ---- the Mac's findings, second round

#[test]
fn a_double_click_types_however_it_falls_on_the_frames() {
    let mut wrong = Vec::new();
    for n in 0..128 {
        let (gaps, header) = ([n % 4, n / 4 % 4, n / 16 % 4], n >= 64);
        let item = if header { Item { place: Place::Header, ..slider(7, "Bass") } } else { slider(7, "Bass") };
        let mut b = Bench::new(vec![item, slider(8, "Treble")]);
        b.h.run_steps(3);
        let p = b.h.get_by_label("Bass: 2.0 dB, type a value").rect().center();
        b.h.event(Event::PointerMoved(p));
        b.h.run_steps(2);
        for (k, pressed) in [true, false, true, false].into_iter().enumerate() {
            b.h.event(Event::PointerButton { pos: p, button: PointerButton::Primary, pressed, modifiers: Modifiers::NONE });
            b.h.run_steps(*gaps.get(k).unwrap_or(&3));
        }
        b.h.event(Event::Text("5".into()));
        b.h.step();
        b.h.key_press(Key::Enter);
        b.h.run_steps(3);
        let e = b.edits();
        if !matches!(&e[..], [Edit::Text(7, 0, t)] if t == "5") || b.h.state().wants_keys(&b.h.ctx) {
            wrong.push((gaps, header, format!("{e:?}")));
        }
    }
    assert!(wrong.is_empty(), "{} of 128: {wrong:?}", wrong.len());
}

#[test]
fn escape_gives_the_keyboard_back_to_a_menu_opened_by_hand() {
    for alone in [true, false] {
    let mut b = Bench::new(vec![menu(9, "Preset", &[("One", None, 1), ("Two", None, 2)])]);
    b.h.state_mut().alone = alone;
    b.h.run_steps(2);
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Preset").click();
    b.h.run_steps(3);
    assert!(egui::Popup::is_any_open(&b.h.ctx));
    b.h.key_press(Key::Escape);
    b.h.run_steps(3);
    assert!(!egui::Popup::is_any_open(&b.h.ctx));
    assert_eq!(b.h.state().wants_keys(&b.h.ctx), alone, "a host's keys are its own again");
    b.h.key_press(Key::Enter);
    b.h.run_steps(3);
    assert_eq!(egui::Popup::is_any_open(&b.h.ctx), alone, "Return opens it");
    }
}

#[test]
fn tab_goes_on_from_what_was_clicked() {
    let mut b = Bench::new(vec![slider(7, "Bass"), slider(8, "Treble"), slider(9, "Room")]);
    let p = b.at("Treble").center();
    b.button(p, true, Modifiers::NONE);
    b.button(p, false, Modifiers::NONE);
    assert!(!b.h.state().wants_keys(&b.h.ctx));
    let mut seen = Vec::new();
    for _ in 0..2 {
        b.h.key_press(Key::Tab);
        b.h.run_steps(2);
        let at = b.h.ctx.memory(|m| m.focused());
        seen.push(b.h.root().children_recursive().find(|n| n.is_focused()).and_then(|n| n.accesskit_node().label()).unwrap_or(format!("{at:?}")));
    }
    assert_eq!(seen, ["Treble: 0.0 dB, type a value", "Room"]);
}

#[test]
fn tab_goes_on_from_a_clicked_tab_and_a_clicked_choice() {
    let after = |b: &mut Bench, p: Pos2| {
        b.button(p, true, Modifiers::NONE);
        b.button(p, false, Modifiers::NONE);
        assert!(!b.h.state().wants_keys(&b.h.ctx));
        b.h.key_press(Key::Tab);
        b.h.run_steps(2);
        b.h.root().children_recursive().find(|n| n.is_focused()).and_then(|n| n.accesskit_node().label()).unwrap_or_default()
    };
    let scene = Scene { tab: 0, tabs: vec![(0, "Strings".into()), (1, "Sound".into()), (2, "Room".into())], ..Default::default() };
    let mut b = Bench::sized(vec![slider(7, "Bass")], scene, 700.0, 500.0);
    let p = b.h.get_by_role_and_label(egui::accesskit::Role::Tab, "Sound").rect().center();
    assert_eq!(after(&mut b, p), "Room");

    let choices = ["Open", "Straight", "Cup"].iter().zip(0..).map(|(t, code)| Choice { text: (*t).into(), code, ..Default::default() }).collect();
    let mut b = Bench::new(vec![Item { id: 9, kind: Kind::Chips, name: "Mute".into(), choices, ..Default::default() }, slider(7, "Bass")]);
    let p = b.h.get_by_label("Mute: Straight").rect().center();
    assert_eq!(after(&mut b, p), "Mute: Cup");
}

#[test]
fn an_open_text_field_never_stays_without_the_keyboard() {
    let mut b = Bench::new(vec![slider(7, "Bass")]);
    b.h.state_mut().type_into(7, 0, "2.0 dB".into());
    b.h.state_mut().typing.as_mut().unwrap().fresh = false;
    b.h.run_steps(3);
    b.h.key_press(Key::Escape);
    b.h.run_steps(2);
    assert!(!b.h.state().wants_keys(&b.h.ctx));
}

#[test]
fn an_entry_the_keyboard_is_on_shows_it() {
    let mut m = menu(500, "Instrument", &[("Horn", Some("Brass"), 1), ("Trumpet", Some("Brass"), 2), ("Tuba", Some("Brass"), 3)]);
    m.choices[1].chosen = true;
    m.choices.iter_mut().for_each(|c| c.steps = true);
    let mut b = Bench::new(vec![m]);
    b.h.run_steps(2);
    b.h.get_by_role_and_label(egui::accesskit::Role::ComboBox, "Instrument").focus();
    b.h.run_steps(3);
    for _ in 0..2 {
        b.h.key_press(Key::Enter);
        b.h.run_steps(4);
    }
    // what is drawn around an entry, beyond its text
    let framed = |b: &Bench, name: &str| {
        let r = b.h.get_by_label(name).rect();
        b.h.output().shapes.iter().any(|s| matches!(&s.shape, egui::Shape::Rect(q) if q.stroke.width > 1.0 && q.stroke.color == crate::look::ACCENT_TEXT && q.rect.expand(3.0).contains_rect(r) && q.rect.height() < r.height() + 8.0))
    };
    assert!(framed(&b, "Trumpet") && !framed(&b, "Tuba"));
    b.h.key_press(Key::ArrowDown);
    b.h.run_steps(3);
    assert!(framed(&b, "Tuba") && !framed(&b, "Trumpet"));
}
