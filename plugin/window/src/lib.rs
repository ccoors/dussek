//! The plugins' window in egui: `plugin/src/ui/Window.h` is its interface. The plugin's side (C++) says what there is to
//! show; what the player does goes into a queue that side empties. On X11 baseview runs the
//! window on its own thread, so the two share only `Shared`.

mod access;
mod data;
mod look;
mod page;
#[cfg(test)]
mod tests;
mod widgets;

// the engine's C interface, in the same library
pub use dussek::ffi::*;

use baseview::dpi::{LogicalSize, PhysicalSize};
use baseview::host::{Host, HostCallbacks};
use egui_baseview::{EguiWindow, EguiWindowSettings, Frame, RepaintNotifier};
use data::{Edit, Item, Note, PeEdit, PeItem, PeScene, PeWindowSetup, Scene, text};
use raw_window_handle::{HandleError, HasWindowHandle, RawWindowHandle, WindowHandle};
use std::cell::{Cell, RefCell};
use std::collections::VecDeque;
use std::ffi::{CString, c_char};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::rc::Rc;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, MutexGuard};

#[derive(Default)]
pub struct Shared {
    items: Mutex<Vec<Item>>,
    scene: Mutex<Arc<Scene>>,
    edits: Mutex<VecDeque<Edit>>,
    notes: Mutex<Vec<Note>>,
    copied: Mutex<Option<String>>,
    handle: AtomicUsize,
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

fn put(items: &mut [Item], e: &Edit) {
    if let Edit::Value(id, v) = e
        && let Some(i) = items.iter_mut().find(|i| i.id == *id)
    {
        i.value = *v;
    }
}

impl Shared {
    /// an edit for the plugin; the control shows it at once
    pub fn edit(&self, e: Edit) {
        let mut items = lock(&self.items);
        put(&mut items, &e);
        lock(&self.edits).push_back(e);
    }

    /// what the plugin shows now, with the edits it has not seen; whether that is new
    pub fn show(&self, mut new: Vec<Item>) -> bool {
        let mut items = lock(&self.items);
        for e in lock(&self.edits).iter() {
            put(&mut new, e);
        }
        let changed = *items != new;
        *items = new;
        changed
    }

    pub fn next(&self) -> Option<Edit> {
        lock(&self.edits).pop_front()
    }
}

struct App {
    ctx: Option<egui::Context>,
    shared: Arc<Shared>,
    page: page::Page,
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
        ctx.options_mut(|o| o.zoom_with_keyboard = false); // the menu's steps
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
        let (items, scene) = (lock(&self.shared.items).clone(), lock(&self.shared.scene).clone());
        for n in lock(&self.shared.notes).drain(..) {
            self.page.note(ui.ctx(), n);
        }
        let zoom = scene.zoom.max(50) as f32 / 100.0;
        if ui.ctx().zoom_factor() != zoom {
            ui.ctx().set_zoom_factor(zoom); // from the next frame on
        }
        if let Some(t) = lock(&self.shared.copied).take() {
            ui.ctx().copy_text(t);
        }
        self.page.show(ui, &items, &scene, &self.shared);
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
    /// the text of the edit handed over last
    last: RefCell<CString>,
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
        let app = App { ctx: None, shared: shared.clone(), page: page::Page::new(s.format, s.ids) };
        let asked = Rc::new(Cell::new(None));
        let host = Host::new().with_main_thread(Woken).with_callbacks(Sizes(asked.clone()));
        match EguiWindow::create_with_host(settings, app, Some(host)) {
            Ok(window) => Box::into_raw(Box::new(PeWindow { window, shared, repaint, asked, last: RefCell::default() })),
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
/// as `pe_window_show`; `items` holds `count` of them, with their texts and choices
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_items(w: *mut PeWindow, items: *const PeItem, count: usize) {
    let w = unsafe { &*w };
    safely((), || {
        if w.shared.show(unsafe { data::items(items, count) }) {
            w.repaint.request_repaint();
        }
    });
}

/// # Safety
/// as `pe_window_show`; `scene` with all it points to
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_scene(w: *mut PeWindow, scene: *const PeScene) {
    let w = unsafe { &*w };
    safely((), || {
        let new = unsafe { data::scene(&*scene) };
        let mut old = lock(&w.shared.scene);
        if **old != new {
            *old = Arc::new(new);
            drop(old);
            w.repaint.request_repaint();
        }
    });
}

/// # Safety
/// as `pe_window_show`; the edit's text lives until the next call
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_next(w: *mut PeWindow, out: *mut PeEdit) -> bool {
    let w = unsafe { &*w };
    safely(false, || {
        let Some(e) = w.shared.next() else { return false };
        let (mut e, text) = e.parts();
        let mut last = w.last.borrow_mut();
        *last = CString::new(text.replace('\0', "")).unwrap_or_default();
        e.text = last.as_ptr();
        unsafe { out.write(e) };
        true
    })
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_note(w: *mut PeWindow, title: *const c_char, body: *const c_char, item: u32, ms: u32) {
    let w = unsafe { &*w };
    safely((), || {
        lock(&w.shared.notes).push(Note { title: text(title), body: text(body), item, seconds: ms as f64 / 1000.0 });
        w.repaint.request_repaint();
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_copy(w: *mut PeWindow, what: *const c_char) {
    let w = unsafe { &*w };
    safely((), || {
        *lock(&w.shared.copied) = Some(text(what));
        w.repaint.request_repaint();
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_browse(w: *mut PeWindow, id: u32, _title: *const c_char, _folder: *const c_char) {
    unsafe { &*w }.shared.edit(Edit::File(id, String::new())); // none chosen
}

/// # Safety
/// `out` has room for `n`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_struct_sizes(out: *mut usize, n: usize) -> usize {
    for (i, s) in data::SIZES.iter().enumerate().take(n) {
        unsafe { out.add(i).write(*s) };
    }
    data::SIZES.len()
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
