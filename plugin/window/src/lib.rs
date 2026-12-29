//! The plugins' window in egui, a trial of one tab: `plugin/src/ui/Window.h` is its interface. The plugin's side
//! (C++) says which rows there are; what the player does goes into a queue that side empties. On X11 baseview runs the
//! window on its own thread, so the two share only `Shared`.

mod access;
mod look;
mod rows;

// the engine's C interface, in the same library
pub use dussek::ffi::*;

use baseview::dpi::{LogicalSize, PhysicalSize};
use baseview::host::{Host, HostCallbacks};
use egui_baseview::{EguiWindow, EguiWindowSettings, Frame, RepaintNotifier};
use raw_window_handle::{HandleError, HasWindowHandle, RawWindowHandle, WindowHandle};
use std::cell::Cell;
use std::collections::VecDeque;
use std::ffi::{CStr, c_char};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::rc::Rc;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, MutexGuard};

#[repr(C)]
pub struct PeRow {
    id: u32,
    kind: u32,
    place: u32,
    name: *const c_char,
    tip: *const c_char,
    value: f32,
    min: f32,
    max: f32,
    def: f32,
    integer: bool,
    labels: *const *const c_char,
    groups: *const *const c_char,
    count: u32,
}

#[repr(C)]
pub struct PeEdit {
    kind: u32,
    id: u32,
    value: f32,
    text: [c_char; 128],
}

#[repr(C)]
pub struct PeWindowSetup {
    title: *const c_char,
    parent: usize,
    scale: f64,
    width: u32,
    height: u32,
    min_width: u32,
    min_height: u32,
    format: extern "C" fn(u32, f32, *mut c_char, usize),
}

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Kind {
    Slider,
    Switch,
    Menu,
}

#[derive(Clone, PartialEq, Debug)]
pub struct Row {
    pub id: u32,
    pub kind: Kind,
    pub header: bool,
    pub name: String,
    pub tip: String,
    pub value: f32,
    pub min: f32,
    pub max: f32,
    pub def: f32,
    pub integer: bool,
    pub labels: Vec<String>,
    pub groups: Vec<String>,
}

#[derive(Clone, PartialEq, Debug)]
pub enum Edit {
    Begin(u32),
    Value(u32, f32),
    End(u32),
    Text(u32, String),
}

#[derive(Default)]
pub struct Shared {
    rows: Mutex<Vec<Row>>,
    edits: Mutex<VecDeque<Edit>>,
    handle: AtomicUsize,
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

impl Shared {
    /// an edit for the plugin; the row shows it at once
    pub fn edit(&self, e: Edit) {
        if let Edit::Value(id, v) = e
            && let Some(r) = lock(&self.rows).iter_mut().find(|r| r.id == id)
        {
            r.value = v;
        }
        lock(&self.edits).push_back(e);
    }
}

pub type Format = extern "C" fn(u32, f32, *mut c_char, usize);

pub fn formatted(format: Format, id: u32, value: f32) -> String {
    let mut b = [0 as c_char; 128];
    format(id, value, b.as_mut_ptr(), b.len());
    b[127] = 0;
    unsafe { CStr::from_ptr(b.as_ptr()) }.to_string_lossy().into_owned()
}

struct App {
    ctx: Option<egui::Context>,
    shared: Arc<Shared>,
    page: rows::Page,
}

impl Drop for App {
    fn drop(&mut self) {
        if let Some(ctx) = self.ctx.take() {
            access::detach(&ctx);
        }
    }
}

impl egui_baseview::App for App {
    fn build(&mut self, ctx: egui::Context, frame: &mut Frame) -> Result<(), baseview::HandlerError> {
        look::apply(&ctx);
        let raw = frame.baseview_window().window_handle().map(|h| h.as_raw());
        let id = match raw {
            Ok(RawWindowHandle::Xcb(h)) => h.window.get() as usize,
            Ok(RawWindowHandle::Xlib(h)) => h.window as usize,
            Ok(RawWindowHandle::Win32(h)) => h.hwnd.get() as usize,
            Ok(RawWindowHandle::AppKit(h)) => h.ns_view.as_ptr() as usize,
            _ => 0,
        };
        self.shared.handle.store(id, Ordering::Release);
        access::attach(&ctx);
        self.ctx = Some(ctx);
        Ok(())
    }

    fn ui(&mut self, ui: &mut egui::Ui, frame: &mut Frame) {
        frame.set_clear_color(look::BACK.into());
        let rows = lock(&self.shared.rows).clone();
        self.page.show(ui, &rows, &self.shared);
    }
}

struct Parent(usize);

impl HasWindowHandle for Parent {
    fn window_handle(&self) -> Result<WindowHandle<'_>, HandleError> {
        #[cfg(target_os = "linux")]
        let raw = RawWindowHandle::Xlib(raw_window_handle::XlibWindowHandle::new(self.0 as _));
        #[cfg(windows)]
        let raw = RawWindowHandle::Win32(raw_window_handle::Win32WindowHandle::new(
            std::num::NonZeroIsize::new(self.0 as isize).ok_or(HandleError::Unavailable)?,
        ));
        #[cfg(target_os = "macos")]
        let raw = RawWindowHandle::AppKit(raw_window_handle::AppKitWindowHandle::new(
            std::ptr::NonNull::new(self.0 as *mut _).ok_or(HandleError::Unavailable)?,
        ));
        Ok(unsafe { WindowHandle::borrow_raw(raw) })
    }
}

/// a size the window took by itself, until the plugin asks
struct Sizes(Rc<Cell<Option<(u32, u32)>>>);

impl HostCallbacks for Sizes {
    fn request_resize(&mut self, s: baseview::WindowSize) -> Result<(), baseview::HandlerError> {
        self.0.set(Some((s.physical.width, s.physical.height)));
        Ok(())
    }
    fn destroyed(&mut self) {}
}

struct Woken; // the plugin's idle() asks by itself

impl baseview::host::HostMainThreadCaller for Woken {
    fn call_main_thread(&mut self) {}
}

pub struct PeWindow {
    window: baseview::Window,
    shared: Arc<Shared>,
    repaint: RepaintNotifier,
    asked: Rc<Cell<Option<(u32, u32)>>>,
}

fn text(p: *const c_char) -> String {
    if p.is_null() { String::new() } else { unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned() }
}

/// nothing unwinds into C++
fn safely<T>(otherwise: T, f: impl FnOnce() -> T) -> T {
    catch_unwind(AssertUnwindSafe(f)).unwrap_or(otherwise)
}

/// # Safety
/// `s` is a setup whose texts live through the call; its `format` outlives the window.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_open(s: *const PeWindowSetup) -> *mut PeWindow {
    safely(std::ptr::null_mut(), || {
        let s = unsafe { &*s };
        let shared = Arc::new(Shared::default());
        let repaint = RepaintNotifier::new();
        let mut settings = EguiWindowSettings::new()
            .with_title(text(s.title))
            .with_size(LogicalSize::new(s.width as f64, s.height as f64))
            .with_min_size(Some(LogicalSize::new(s.min_width as f64, s.min_height as f64)))
            .with_fallback_scale_factor((s.scale > 0.0).then_some(s.scale))
            .with_repaint_notifier(repaint.clone());
        if s.parent != 0 {
            settings = settings.with_parent(&Parent(s.parent));
        }
        let app = App { ctx: None, shared: shared.clone(), page: rows::Page::new(s.format) };
        let asked = Rc::new(Cell::new(None));
        let host = Host::new().with_main_thread(Woken).with_callbacks(Sizes(asked.clone()));
        match EguiWindow::create_with_host(settings, app, Some(host)) {
            Ok(window) => Box::into_raw(Box::new(PeWindow { window, shared, repaint, asked })),
            Err(e) => {
                eprintln!("the window cannot be opened: {e}");
                std::ptr::null_mut()
            }
        }
    })
}

/// # Safety
/// `w` comes from `pe_window_open` and is not used again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_close(w: *mut PeWindow) {
    if !w.is_null() {
        safely((), || {
            let w = unsafe { Box::from_raw(w) };
            if !w.window.is_open()
                && let Err(e) = w.window.run_until_closed()
            {
                eprintln!("the window ended: {e}"); // else nobody tells
            }
        });
    }
}

/// # Safety
/// `w` is an open window's, here and below.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_show(w: *mut PeWindow, shown: bool) {
    let w = unsafe { &*w };
    safely((), || {
        let _ = if shown { w.window.show() } else { w.window.hide() };
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_is_open(w: *const PeWindow) -> bool {
    unsafe { &*w }.window.is_open()
}

/// # Safety
/// as `pe_window_show`; `rows` holds `count` rows with their texts
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_rows(w: *mut PeWindow, rows: *const PeRow, count: usize) {
    let w = unsafe { &*w };
    safely((), || {
        let texts = |p: *const *const c_char, n: u32| -> Vec<String> {
            if p.is_null() { Vec::new() } else { (0..n as usize).map(|i| text(unsafe { *p.add(i) })).collect() }
        };
        let new: Vec<Row> = (0..count)
            .map(|i| unsafe { &*rows.add(i) })
            .map(|r| Row {
                id: r.id,
                kind: [Kind::Slider, Kind::Switch, Kind::Menu][r.kind.min(2) as usize],
                header: r.place == 0,
                name: text(r.name),
                tip: text(r.tip),
                value: r.value,
                min: r.min,
                max: r.max,
                def: r.def,
                integer: r.integer,
                labels: texts(r.labels, r.count),
                groups: texts(r.groups, r.count),
            })
            .collect();
        let mut old = lock(&w.shared.rows);
        if *old != new {
            *old = new;
            drop(old);
            w.repaint.request_repaint();
        }
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_next(w: *mut PeWindow, out: *mut PeEdit) -> bool {
    let Some(e) = lock(&unsafe { &*w }.shared.edits).pop_front() else { return false };
    let mut o = PeEdit { kind: 0, id: 0, value: 0.0, text: [0; 128] };
    match e {
        Edit::Begin(id) => (o.kind, o.id) = (0, id),
        Edit::Value(id, v) => (o.kind, o.id, o.value) = (1, id, v),
        Edit::End(id) => (o.kind, o.id) = (2, id),
        Edit::Text(id, t) => {
            (o.kind, o.id) = (3, id);
            for (d, s) in o.text.iter_mut().take(127).zip(t.bytes()) {
                *d = s as c_char;
            }
        }
    }
    unsafe { out.write(o) };
    true
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_size(w: *const PeWindow, width: *mut u32, height: *mut u32, scale: *mut f64) {
    let s = unsafe { &*w }.window.size();
    unsafe { (*width, *height, *scale) = (s.physical.width, s.physical.height, s.scale_factor) };
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_resize(w: *mut PeWindow, width: u32, height: u32) {
    let w = unsafe { &*w };
    safely((), || {
        let _ = w.window.resize(PhysicalSize::new(width, height));
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_scale(w: *mut PeWindow, scale: f64) {
    let w = unsafe { &*w };
    safely((), || {
        let _ = w.window.suggest_fallback_scale_factor(scale);
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_handle(w: *const PeWindow) -> usize {
    unsafe { &*w }.shared.handle.load(Ordering::Acquire)
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_asks_size(w: *mut PeWindow, width: *mut u32, height: *mut u32) -> bool {
    let w = unsafe { &*w };
    safely((), || w.window.host_main_thread_callback());
    let Some((x, y)) = w.asked.take() else { return false };
    unsafe { (*width, *height) = (x, y) };
    true
}
