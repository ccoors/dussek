//! What a screen reader is told of every tab of every instrument: the real items, from the window's model
//! (tests/window_fixture.cpp, built by CMake; without it these tests return early).

use crate::data::{Item, Kind, PeIds, PeItem, PeScene, Scene, items, scene, text};
use crate::page::Page;
use egui::accesskit::Role;
use egui_kittest::Harness;
use egui_kittest::kittest::{NodeT, Queryable};
use std::ffi::{CString, c_char, c_int, c_void};
use std::sync::Arc;

unsafe extern "C" {
    fn dlopen(path: *const c_char, flags: c_int) -> *mut c_void;
    fn dlsym(library: *mut c_void, name: *const c_char) -> *mut c_void;
}

struct Fixture {
    count: extern "C" fn() -> u32,
    open: extern "C" fn(u32) -> *const c_char,
    show: extern "C" fn(u32, *mut u32, *mut *const PeScene) -> *const PeItem,
    format: crate::data::Format,
    ids: PeIds,
}

fn fixture() -> Option<Fixture> {
    let path = std::env::var("PE_WINDOW_FIXTURE").unwrap_or(concat!(env!("CARGO_MANIFEST_DIR"), "/../build/window_fixture.so").into());
    let path = CString::new(path).unwrap();
    let library = unsafe { dlopen(path.as_ptr(), 2) }; // RTLD_NOW
    if library.is_null() {
        eprintln!("no {path:?}: built by CMake");
        return None;
    }
    let find = |name: &std::ffi::CStr| unsafe { dlsym(library, name.as_ptr()) };
    unsafe {
        let ids: extern "C" fn() -> PeIds = std::mem::transmute(find(c"pe_fixture_ids"));
        Some(Fixture {
            count: std::mem::transmute(find(c"pe_fixture_count")),
            open: std::mem::transmute(find(c"pe_fixture_open")),
            show: std::mem::transmute(find(c"pe_fixture_show")),
            format: std::mem::transmute(find(c"pe_fixture_format")),
            ids: ids(),
        })
    }
}

impl Fixture {
    fn tab(&self, tab: u32) -> (Vec<Item>, Scene) {
        let (mut n, mut s) = (0, std::ptr::null());
        let i = (self.show)(tab, &mut n, &mut s);
        unsafe { (items(i, n as usize), scene(&*s)) }
    }
}

struct Heard {
    role: Role,
    name: String,
    value: Option<String>,
    on: Option<egui::accesskit::Toggled>,
    chosen: Option<bool>,
    more: String,
}

fn heard(f: &Fixture, items: Vec<Item>, scene: Scene) -> Vec<Heard> {
    let shared = Arc::new(crate::Shared { ids: f.ids, ..Default::default() });
    let look = std::sync::Once::new();
    let mut h = Harness::builder().with_size(egui::vec2(1000.0, 3000.0)).build_ui_state(
        move |ui, page: &mut Page| {
            look.call_once(|| crate::look::apply(ui.ctx()));
            page.show(ui, &items, &scene, &shared);
        },
        Page::new(f.format, f.ids),
    );
    h.state_mut().panels.reader = Some(crate::tests::reader(Box::leak(Box::default())));
    h.run_steps(3);
    let all = h.query_all(egui_kittest::kittest::By::new().predicate(|_| true));
    all.map(|n| n.accesskit_node())
        .map(|n| Heard { role: n.role(), name: n.label().unwrap_or_default(), value: n.value(), on: n.toggled(), chosen: n.is_selected(),
            more: n.description().unwrap_or_default() })
        .collect()
}

#[test]
fn a_menu_s_choice_and_a_slider_s_text_reach_linux_readers() {
    use egui::accesskit::{Node, NodeId, TreeId, TreeInfo, TreeUpdate};
    let node = |role, name: &str, value: &str, more: &str| {
        let mut n = Node::new(role);
        n.set_label(name);
        n.set_value(value);
        n.set_description(more);
        n
    };
    let nodes = [node(Role::ComboBox, "Mic position", "Player", "Where"), node(Role::Slider, "Condition", "10 % · Normal", "Its age."),
        node(Role::Slider, "Mic distance", "1.25 m", ""), node(Role::Button, "Panic", "", "Silence"), node(Role::ComboBox, "Menu", "⋯", "")];
    let nodes = nodes.into_iter().enumerate().map(|(i, n)| (NodeId(i as u64), n)).collect();
    let told = crate::access::with_values(TreeUpdate { nodes, tree: Some(TreeInfo::new(NodeId(0))), tree_id: TreeId::ROOT, focus: NodeId(0) });
    let said: Vec<_> = told.nodes.iter().map(|(_, n)| (n.label().unwrap(), n.description().unwrap())).collect();
    assert_eq!(said, [("Mic position: Player", "Where"), ("Condition", "10 % · Normal. Its age."), ("Mic distance", "1.25 m."), ("Panic", "Silence"), ("Menu", "")]);
}

/// a row's value as it is written beside it
fn shown(f: &Fixture, i: &Item) -> String {
    i.text.clone().unwrap_or_else(|| crate::data::formatted(f.format, i.id, i.value))
}

#[test]
fn a_reader_hears_every_control_of_every_instrument() {
    let Some(f) = fixture() else { return };
    let mut wrong = std::collections::BTreeMap::new();
    for i in 0..(f.count)() {
        let name = text((f.open)(i));
        for (id, tab) in f.tab(0).1.tabs {
            let (items, scene) = f.tab(id);
            let level = (id + i) % 6; // the panels at the bottom, in turn
            let all = heard(&f, items.clone(), Scene { diag: level, viz_offered: true, partials_offered: true, token: 77, ..scene });
            let mut bad = |what: String| {
                wrong.entry(what).or_insert_with(|| format!("{name}, {tab}, panel {level}"));
            };
            let mut names = std::collections::HashSet::new();
            for h in &all {
                let value = h.value.as_deref().unwrap_or("").trim();
                match h.role {
                    Role::Slider | Role::ComboBox if value.is_empty() => bad(format!("{:?} without a value: {}", h.role, h.name)),
                    Role::Switch if h.on.is_none() => bad(format!("neither on nor off: {}", h.name)),
                    Role::Tab if h.chosen.is_none() && h.on.is_none() => bad(format!("a tab neither chosen nor not: {}", h.name)),
                    Role::Slider | Role::ComboBox | Role::Switch | Role::Tab | Role::Button | Role::TextInput | Role::Image => {}
                    _ => continue,
                }
                if h.name.trim().is_empty() || h.name.len() > 90 {
                    bad(format!("{:?} without a name one can listen to: {:?}", h.role, h.name));
                }
                if !names.insert((format!("{:?}", h.role), &h.name)) {
                    bad(format!("twice: {:?} {}", h.role, h.name));
                }
            }
            for i in &items {
                let role = match i.kind {
                    Kind::Slider => Role::Slider,
                    Kind::Switch => Role::Switch,
                    Kind::Menu if i.id == f.ids.menu => Role::Button, // it holds no value
                    Kind::Menu => Role::ComboBox,
                    Kind::Button if i.choices.is_empty() => Role::Button,
                    _ => continue,
                };
                let Some(h) = all.iter().find(|h| h.role == role && h.name == i.name) else {
                    bad(format!("not told: {}", i.name));
                    continue;
                };
                if role == Role::Slider && h.value.as_deref() != Some(&shown(&f, i)) {
                    bad(format!("{}: {:?} is not {}", i.name, h.value, shown(&f, i)));
                }
                if !i.tip.is_empty() && h.more.is_empty() {
                    bad(format!("no explanation: {}", i.name));
                }
            }
        }
    }
    assert!(wrong.is_empty(), "{wrong:#?}");
}
