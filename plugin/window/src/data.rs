//! What passes between the two sides: `plugin/src/ui/WindowItems.h` and `Window.h` as they are in C, and the window's own
//! copies of them.

use crate::mics::Pair;
use dussek::ffi::{PeBellPose, PeFeltKeys, PeMicSetup};
use dussek::telemetry::Frame;
use std::ffi::{CStr, c_char, c_ulong, c_void};

type Text = *const c_char;

#[repr(C)]
pub struct PeChoice {
    text: Text,
    group: Text,
    tip: Text,
    asks: Text,
    code: i32,
    chosen: bool,
    stays_open: bool,
    steps: bool,
}

#[repr(C)]
pub struct PeItem {
    id: u32,
    kind: u32,
    place: u32,
    name: Text,
    title: Text,
    tip: Text,
    gestures: Text,
    text: Text,
    tag: Text,
    value: f32,
    min: f32,
    max: f32,
    def: f32,
    integer: bool,
    waiting: bool,
    choices: *const PeChoice,
    choice_count: u32,
    learn: *const PeChoice,
    learn_count: u32,
}

#[repr(C)]
pub struct PeScene {
    tab: u32,
    tab_names: *const Text,
    tab_ids: *const u32,
    tab_count: u32,
    diag: u32,
    view: u32,
    lo: f32,
    hi: f32,
    floor_db: f32,
    zoom: i32,
    body: u32,
    mic_position: u32,
    mic_distance: f32,
    mic_spacing_cm: f32,
    lid: f32,
    mic_setup: PeMicSetup,
    bell: PeBellPose,
    mute: u32,
    curve: Text,
    felt: Text,
    felt_shipped: *const PeFeltKeys,
    felt_unreadable: bool,
    felt_original: bool,
    building: bool,
    morph_names: *const Text,
    morph_weights: *const f32,
    morph_count: u32,
    morph_x: f32,
    morph_y: f32,
    key_words: [f32; 8],
    pedal: f32,
    sostenuto: f32,
    soft: f32,
    detail: f32,
    concert_pitch: f32,
    has_pedal: bool,
    has_sostenuto: bool,
    has_soft: bool,
    recorded_lo: i32,
    recorded_hi: i32,
    plays_lo: i32,
    plays_hi: i32,
    reversed_keys: bool,
    bars: bool,
    viz_offered: bool,
    partials_offered: bool,
    working: bool,
    token: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct PeIds {
    pub instrument: u32,
    pub volume: u32,
    pub panic: u32,
    pub menu: u32,
    pub mic_position: u32,
    pub mic_distance: u32,
    pub mic_spacing: u32,
    pub mic_lx: u32,
    pub mic_l_pattern: u32,
    pub mic_wall: u32,
    pub mic_first: u32,
    pub mic_last: u32,
    pub morph_x: u32,
    pub morph_y: u32,
    pub morph_pad: u32,
    pub morph_add: u32,
    pub pedal: u32,
    pub sostenuto: u32,
    pub soft: u32,
    pub felt: u32,
    pub felt_original: u32,
    pub curve: u32,
    pub detail: u32,
    pub detail_param: u32,
    pub tab_touch: u32,
    pub tab_felt: u32,
    pub tab_mics: u32,
    pub tab_morph: u32,
    pub tab_about: u32,
    pub param_count: u32,
}

#[repr(C)]
pub struct PeEdit {
    pub kind: u32,
    pub id: u32,
    pub value: f32,
    pub code: i32,
    pub text: Text,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct PeReader {
    pub ctx: *mut c_void,
    pub open: extern "C" fn(*mut c_void, u32) -> bool,
    pub frame: extern "C" fn(*mut c_void, *mut Frame) -> bool,
    pub audio: extern "C" fn(*mut c_void, *mut f32, usize) -> usize,
    pub dropped: extern "C" fn(*mut c_void) -> u32,
}
unsafe impl Send for PeReader {} // the window's thread alone calls it

#[repr(C)]
pub struct PeWindowSetup {
    pub title: Text,
    pub class_name: Text,
    pub program: bool,
    pub icon: *const c_ulong,
    pub icon_count: usize,
    pub parent: usize,
    pub scale: f64,
    pub width: u32,
    pub height: u32,
    pub min_width: u32,
    pub min_height: u32,
    pub bottom: u32,
    pub ids: PeIds,
    pub format: Format,
    pub reader: PeReader,
}

pub type Format = extern "C" fn(u32, f32, *mut c_char, usize);

pub const SIZES: [usize; 6] = [
    size_of::<PeChoice>(),
    size_of::<PeItem>(),
    size_of::<PeScene>(),
    size_of::<PeIds>(),
    size_of::<PeEdit>(),
    size_of::<PeWindowSetup>(),
];

pub fn formatted(format: Format, id: u32, value: f32) -> String {
    let mut b = [0 as c_char; 128];
    format(id, value, b.as_mut_ptr(), b.len());
    b[127] = 0;
    unsafe { CStr::from_ptr(b.as_ptr()) }.to_string_lossy().into_owned()
}

/// what one of the engine's `…_format` functions writes, however long
pub fn written(write: impl Fn(*mut c_char, usize) -> usize) -> String {
    let mut b = vec![0u8; write(std::ptr::null_mut(), 0) + 1];
    let n = write(b.as_mut_ptr() as _, b.len());
    b.truncate(n);
    String::from_utf8_lossy(&b).into_owned()
}

/// a path to type
pub struct Ask {
    pub id: u32,
    pub title: String,
    pub path: String,
    pub fresh: bool,
}

#[derive(Clone, Copy, PartialEq, Debug, Default)]
pub enum Kind {
    Heading,
    #[default]
    Slider,
    Switch,
    Menu,
    Chips,
    Button,
    Text,
    Drawing,
}

#[derive(Clone, Copy, PartialEq, Debug, Default)]
pub enum Place {
    Header,
    Drawing,
    #[default]
    Tab,
}

#[derive(Clone, PartialEq, Debug, Default)]
pub struct Choice {
    pub text: String,
    pub group: Option<String>,
    pub tip: Option<String>,
    pub asks: Option<String>,
    pub code: i32,
    pub chosen: bool,
    pub stays_open: bool,
    /// an arrow key chooses it on the closed menu
    pub steps: bool,
}

#[derive(Clone, PartialEq, Debug, Default)]
pub struct Item {
    pub id: u32,
    pub kind: Kind,
    pub place: Place,
    pub name: String,
    pub title: String,
    pub tip: String,
    pub gestures: String,
    pub text: Option<String>,
    pub tag: Option<String>,
    pub value: f32,
    pub min: f32,
    pub max: f32,
    pub def: f32,
    pub integer: bool,
    pub waiting: bool,
    pub choices: Vec<Choice>,
    pub learn: Vec<Choice>,
}

#[derive(Clone, PartialEq, Debug, Default)]
pub struct Scene {
    pub tab: u32,
    pub tabs: Vec<(u32, String)>,
    pub diag: u32,
    pub view: u32,
    pub lo: f32,
    pub hi: f32,
    pub floor_db: f32,
    pub zoom: i32,
    pub body: u32,
    pub mics: Pair,
    pub lid: f32,
    pub bell: PeBellPose,
    pub mute: u32,
    pub curve: String,
    pub felt: String,
    pub felt_shipped: Option<Box<PeFeltKeys>>,
    pub felt_unreadable: bool,
    pub felt_original: bool,
    pub building: bool,
    pub morph: Vec<(String, f32)>,
    pub morph_at: [f32; 2],
    pub key_words: [f32; 8],
    pub pedal: f32,
    pub sostenuto: f32,
    pub soft: f32,
    pub detail: f32,
    pub concert_pitch: f32,
    pub has_pedal: bool,
    pub has_sostenuto: bool,
    pub has_soft: bool,
    pub recorded: (i32, i32),
    pub plays: (i32, i32),
    pub reversed_keys: bool,
    pub bars: bool,
    pub viz_offered: bool,
    pub partials_offered: bool,
    pub working: bool,
    pub token: u32,
}

/// `PeEditKind`, in its order
#[derive(Clone, PartialEq, Debug)]
pub enum Edit {
    Begin(u32),
    Value(u32, f32),
    End(u32),
    Text(u32, i32, String),
    Choice(u32, i32),
    Learn(u32, i32),
    Press(u32),
    State(String),
    Tab(u32),
    Diag(u32, f32),
    Note(u32, f32),
    File(u32, String),
}

impl Edit {
    /// as C has it, its text apart
    pub fn parts(self) -> (PeEdit, String) {
        let (kind, id, value, code, text) = match self {
            Edit::Begin(id) => (0, id, 0.0, 0, String::new()),
            Edit::Value(id, v) => (1, id, v, 0, String::new()),
            Edit::End(id) => (2, id, 0.0, 0, String::new()),
            Edit::Text(id, code, t) => (3, id, 0.0, code, t),
            Edit::Choice(id, code) => (4, id, 0.0, code, String::new()),
            Edit::Learn(id, code) => (5, id, 0.0, code, String::new()),
            Edit::Press(id) => (6, id, 0.0, 0, String::new()),
            Edit::State(t) => (7, 0, 0.0, 0, t),
            Edit::Tab(id) => (8, id, 0.0, 0, String::new()),
            Edit::Diag(id, v) => (9, id, v, 0, String::new()),
            Edit::Note(id, v) => (10, id, v, 0, String::new()),
            Edit::File(id, t) => (11, id, 0.0, 0, t),
        };
        (PeEdit { kind, id, value, code, text: std::ptr::null() }, text)
    }
}

/// a short message at an item
#[derive(Clone, PartialEq, Debug)]
pub struct Note {
    pub title: String,
    pub body: String,
    pub item: u32,
    pub seconds: f64,
}

pub fn text(p: Text) -> String {
    optional(p).unwrap_or_default()
}

fn optional(p: Text) -> Option<String> {
    (!p.is_null()).then(|| unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned())
}

unsafe fn slice<'a, T>(p: *const T, n: u32) -> &'a [T] {
    if p.is_null() { &[] } else { unsafe { std::slice::from_raw_parts(p, n as usize) } }
}

fn choices(p: *const PeChoice, n: u32) -> Vec<Choice> {
    unsafe { slice(p, n) }
        .iter()
        .map(|c| Choice {
            text: text(c.text),
            group: optional(c.group),
            tip: optional(c.tip),
            asks: optional(c.asks),
            code: c.code,
            chosen: c.chosen,
            stays_open: c.stays_open,
            steps: c.steps,
        })
        .collect()
}

/// # Safety
/// what `p` points to is as the header says, here and below
pub unsafe fn items(p: *const PeItem, n: usize) -> Vec<Item> {
    use Kind::*;
    unsafe { slice(p, n as u32) }
        .iter()
        .map(|i| Item {
            id: i.id,
            kind: [Heading, Slider, Switch, Menu, Chips, Button, Text, Drawing][i.kind.min(7) as usize],
            place: [Place::Header, Place::Drawing, Place::Tab][i.place.min(2) as usize],
            name: text(i.name),
            title: text(i.title),
            tip: text(i.tip),
            gestures: text(i.gestures),
            text: optional(i.text),
            tag: optional(i.tag),
            value: i.value,
            min: i.min,
            max: i.max,
            def: i.def,
            integer: i.integer,
            waiting: i.waiting,
            choices: choices(i.choices, i.choice_count),
            learn: choices(i.learn, i.learn_count),
        })
        .collect()
}

/// # Safety
/// as `items`
pub unsafe fn scene(s: &PeScene) -> Scene {
    let (names, ids) = unsafe { (slice(s.tab_names, s.tab_count), slice(s.tab_ids, s.tab_count)) };
    let (morph, weights) = unsafe { (slice(s.morph_names, s.morph_count), slice(s.morph_weights, s.morph_count)) };
    Scene {
        tab: s.tab,
        tabs: ids.iter().zip(names).map(|(i, n)| (*i, text(*n))).collect(),
        diag: s.diag,
        view: s.view,
        lo: s.lo,
        hi: s.hi,
        floor_db: s.floor_db,
        zoom: s.zoom,
        body: s.body,
        mics: Pair { position: s.mic_position, distance: s.mic_distance, spacing_cm: s.mic_spacing_cm, setup: s.mic_setup },
        lid: s.lid,
        bell: s.bell,
        mute: s.mute,
        curve: text(s.curve),
        felt: text(s.felt),
        felt_shipped: unsafe { s.felt_shipped.as_ref() }.map(|k| Box::new(*k)),
        felt_unreadable: s.felt_unreadable,
        felt_original: s.felt_original,
        building: s.building,
        morph: morph.iter().zip(weights).map(|(n, w)| (text(*n), *w)).collect(),
        morph_at: [s.morph_x, s.morph_y],
        key_words: s.key_words,
        pedal: s.pedal,
        sostenuto: s.sostenuto,
        soft: s.soft,
        detail: s.detail,
        concert_pitch: s.concert_pitch,
        has_pedal: s.has_pedal,
        has_sostenuto: s.has_sostenuto,
        has_soft: s.has_soft,
        recorded: (s.recorded_lo, s.recorded_hi),
        plays: (s.plays_lo, s.plays_hi),
        reversed_keys: s.reversed_keys,
        bars: s.bars,
        viz_offered: s.viz_offered,
        partials_offered: s.partials_offered,
        working: s.working,
        token: s.token,
    }
}
