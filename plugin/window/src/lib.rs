//! The plugins' window in egui: `plugin/src/ui/Window.h` is its interface. The plugin's side (C++) says what there is to
//! show; what the player does goes into a queue that side empties. On X11 baseview runs the
//! window on its own thread, so the two share only `Shared`.

mod access;
mod analysis;
mod curve;
mod data;
mod desk;
mod felt;
mod files;
mod look;
mod mics;
#[cfg(test)]
mod mics_tests;
mod pad;
mod page;
mod panel;
#[cfg(test)]
mod panel_tests;
mod points;
mod spectro;
#[cfg(all(test, unix))]
mod spoken;
mod strip;
#[cfg(test)]
mod strip_tests;
#[cfg(test)]
mod tests;
mod viz;
mod widgets;

// the engine's C interface, in the same library
pub use dussek::ffi::*;

use baseview::dpi::{LogicalSize, PhysicalSize};
use baseview::host::{Host, HostCallbacks};
use egui_baseview::{EguiWindow, EguiWindowSettings, Frame, KeyCapture, RepaintNotifier};
use data::{Ask, Edit, Item, Note, PeEdit, PeIds, PeItem, PeScene, PeWindowSetup, Scene, text};
use files::Files;
use raw_window_handle::{DisplayHandle, HandleError, HasDisplayHandle, HasWindowHandle, RawWindowHandle, WindowHandle};
use std::cell::{Cell, RefCell};
use std::collections::VecDeque;
use std::ffi::{CString, c_char};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::rc::Rc;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, MutexGuard};
use std::time::Instant;

#[derive(Default)]
pub struct Shared {
    ids: PeIds,
    items: Mutex<Vec<Item>>,
    scene: Mutex<Arc<Scene>>,
    edits: Mutex<VecDeque<Edit>>,
    notes: Mutex<Vec<Note>>,
    copied: Mutex<Option<String>>,
    played: Mutex<Vec<(u8, Instant)>>,
    asked: Mutex<Option<Ask>>,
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

fn state(scene: &mut Scene, ids: &PeIds, e: &Edit) {
    match e {
        Edit::Value(id, v) if *id == ids.morph_x => scene.morph_at[0] = *v,
        Edit::Value(id, v) if *id == ids.morph_y => scene.morph_at[1] = *v,
        Edit::Value(id, v) => _ = scene.mics.put(ids, *id, *v),
        Edit::Diag(0, v) => scene.diag = *v as u32,
        Edit::Diag(1, v) => scene.view = *v as u32,
        Edit::Diag(2, v) => scene.lo = *v,
        Edit::Diag(3, v) => scene.hi = *v,
        Edit::Diag(4, v) => scene.floor_db = *v,
        Edit::State(t) => match t.split_once('=') {
            Some(("velocity_curve", v)) => scene.curve = v.into(),
            Some(("felt", v)) => scene.felt = v.into(),
            _ => {}
        },
        _ => {}
    }
}

impl Shared {
    /// `show` for the scene
    pub fn set(&self, mut new: Scene) -> bool {
        let mut scene = lock(&self.scene);
        for e in lock(&self.edits).iter() {
            state(&mut new, &self.ids, e);
        }
        let changed = **scene != new;
        *scene = Arc::new(new);
        changed
    }

    /// an edit for the plugin; the control shows it at once
    pub fn edit(&self, e: Edit) {
        let mut items = lock(&self.items);
        put(&mut items, &e);
        state(Arc::make_mut(&mut lock(&self.scene)), &self.ids, &e);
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
    zoom: f32,
    size: egui::Vec2,
    shared: Arc<Shared>,
    page: page::Page,
}

impl Drop for App {
    fn drop(&mut self) {
        self.page.end(&self.shared);
        self.page.panels.close(); // and the engine writes no more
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
        access::attach(&ctx, id);
        self.ctx = Some(ctx);
        Ok(())
    }

    fn ui(&mut self, ui: &mut egui::Ui, frame: &mut Frame) {
        frame.set_clear_color(look::BACK.into());
        let (items, scene) = (lock(&self.shared.items).clone(), lock(&self.shared.scene).clone());
        for n in lock(&self.shared.notes).drain(..) {
            self.page.note(ui.ctx(), n);
        }
        if let Some(a) = lock(&self.shared.asked).take() {
            self.page.ask = Some(a);
        }
        let zoom = scene.zoom.max(50) as f32 / 100.0;
        let now = ui.ctx().zoom_factor();
        if now != self.zoom {
            self.zoom = now;
            let s = frame.baseview_window().size();
            let k = s.scale_factor as f32 * now;
            let keep = egui::vec2(s.physical.width as f32, s.physical.height as f32) / k;
            // the window's size is the plugin's to change, who asks the host: else it would grow with the zoom here
            ui.ctx().send_viewport_cmd(egui::ViewportCommand::InnerSize(keep));
        }
        if now != zoom {
            ui.ctx().set_zoom_factor(zoom); // from the next frame on
        }
        if let Some(t) = lock(&self.shared.copied).take() {
            ui.ctx().copy_text(t);
        }
        if self.page.edges
            && let Some(back) = frame.baseview_window().entered_by_tab()
        {
            self.page.go = Some(back);
        }
        let now = ui.input(|i| i.time);
        self.page.played(now, lock(&self.shared.played).drain(..).map(|(v, t)| (v, t.elapsed().as_secs_f64())));
        self.page.show(ui, &items, &scene, &self.shared);
        if let Some(back) = self.page.leaves.take()
            && !frame.baseview_window().leave_by_tab(back)
        {
            self.page.go = Some(back); // nowhere to go: round
            ui.ctx().request_repaint();
        }
        let keys = self.page.wants_keys(ui.ctx());
        frame.set_key_capture(if keys { KeyCapture::CaptureAll } else { KeyCapture::IgnoreAll });
        frame.baseview_window().want_keys(keys);
        #[cfg(target_os = "macos")]
        frame.baseview_window().want_text(self.page.typing.is_some() || self.page.ask.is_some());
        // a new size: what was laid out by the last frame's (the tabs' second row) once more
        let size = ui.ctx().content_rect().size();
        if std::mem::replace(&mut self.size, size) != size {
            ui.ctx().request_repaint();
        }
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

impl HasDisplayHandle for Parent {
    fn display_handle(&self) -> Result<DisplayHandle<'_>, HandleError> {
        Err(HandleError::NotSupported) // asked for by a file dialog, which does without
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
    files: Files,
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
        let shared = Arc::new(Shared { ids: s.ids, ..Default::default() });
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
        let mut page = page::Page::new(s.format, s.ids);
        page.panels.reader = Some(s.reader);
        page.bottom = s.bottom as f32;
        page.edges = cfg!(windows) && s.parent != 0;
        page.alone = s.program;
        let app = App { ctx: None, zoom: 1.0, size: egui::Vec2::ZERO, shared: shared.clone(), page };
        let asked = Rc::new(Cell::new(None));
        let host = Host::new().with_main_thread(Woken).with_callbacks(Sizes(asked.clone()));
        match EguiWindow::create_with_host(settings, app, Some(host)) {
            Ok(window) => {
                let icon = if s.icon.is_null() { &[] } else { unsafe { std::slice::from_raw_parts(s.icon, s.icon_count) } };
                if s.parent == 0 {
                    desk::made(shared.handle.load(Ordering::Acquire), &text(s.title), &text(s.class_name), s.program, icon);
                }
                Box::into_raw(Box::new(PeWindow { window, shared, repaint, asked, files: Files::default(), last: RefCell::default() }))
            }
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
            // X11: why its thread ended, which nobody else tells
            #[cfg(target_os = "linux")]
            if !w.window.is_open()
                && let Err(e) = w.window.run_until_closed()
            {
                eprintln!("the window ended: {e}");
            }
            #[cfg(not(target_os = "linux"))]
            drop(w);
        });
    }
}

/// # Safety
/// `w` is a window from `pe_window_open`, or null where that failed (nothing is done), here and below.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_show(w: *mut PeWindow, shown: bool) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        let _ = if shown { w.window.show() } else { w.window.hide() };
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_is_open(w: *const PeWindow) -> bool {
    unsafe { w.as_ref() }.is_some_and(|w| w.window.is_open())
}

/// # Safety
/// as `pe_window_show`; `items` holds `count` of them, with their texts and choices
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_items(w: *mut PeWindow, items: *const PeItem, count: usize) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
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
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        if w.shared.set(unsafe { data::scene(&*scene) }) {
            w.repaint.request_repaint();
        }
    });
}

/// # Safety
/// as `pe_window_show`; the edit's text lives until the next call
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_next(w: *mut PeWindow, out: *mut PeEdit) -> bool {
    let Some(w) = (unsafe { w.as_ref() }) else { return false };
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
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        lock(&w.shared.notes).push(Note { title: text(title), body: text(body), item, seconds: ms as f64 / 1000.0 });
        w.repaint.request_repaint();
    });
}

/// # Safety
/// as `pe_window_show`; `velocities` holds `n`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_played(w: *mut PeWindow, velocities: *const u8, n: usize) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        let now = Instant::now();
        let mut p = lock(&w.shared.played);
        p.extend(unsafe { std::slice::from_raw_parts(velocities, n) }.iter().map(|v| (*v, now)));
        let old = p.len().saturating_sub(4096); // a hidden window takes none
        p.drain(..old);
        if lock(&w.shared.items).iter().any(|i| i.kind == data::Kind::Drawing) {
            w.repaint.request_repaint();
        }
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_copy(w: *mut PeWindow, what: *const c_char) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        *lock(&w.shared.copied) = Some(text(what));
        w.repaint.request_repaint();
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_browse(w: *mut PeWindow, id: u32, title: *const c_char, folder: *const c_char) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        let owner = Parent(w.shared.handle.load(Ordering::Acquire));
        w.files.ask(id, text(title), text(folder), &owner, w.shared.clone(), w.repaint.clone());
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_title(w: *mut PeWindow, title: *const c_char) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || desk::title(w.shared.handle.load(Ordering::Acquire), &text(title)));
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_owner(w: *mut PeWindow, owner: usize) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || desk::owner(w.shared.handle.load(Ordering::Acquire), owner));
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
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    let s = w.window.size();
    unsafe { (*width, *height, *scale) = (s.physical.width, s.physical.height, s.scale_factor) };
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_resize(w: *mut PeWindow, width: u32, height: u32) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        w.asked.take(); // what it asked for before (Windows, on opening: its first size at the screen's scale)
        let _ = w.window.resize(PhysicalSize::new(width, height));
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_scale(w: *mut PeWindow, scale: f64) {
    let Some(w) = (unsafe { w.as_ref() }) else { return };
    safely((), || {
        let _ = w.window.suggest_fallback_scale_factor(scale);
    });
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_handle(w: *const PeWindow) -> usize {
    unsafe { w.as_ref() }.map_or(0, |w| w.shared.handle.load(Ordering::Acquire))
}

/// # Safety
/// as `pe_window_show`
#[unsafe(no_mangle)]
pub unsafe extern "C" fn pe_window_asks_size(w: *mut PeWindow, width: *mut u32, height: *mut u32) -> bool {
    let Some(w) = (unsafe { w.as_ref() }) else { return false };
    safely((), || w.window.host_main_thread_callback());
    let Some((x, y)) = w.asked.take() else { return false };
    unsafe { (*width, *height) = (x, y) };
    true
}
