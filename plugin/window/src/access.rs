//! The window for screen readers: egui describes its controls (AccessKit), an egui plugin hands that to the system and
//! the reader's requests back. Nothing is described until a reader asks.

use accesskit::{ActionHandler, ActionRequest, ActivationHandler, Role, TreeUpdate};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

/// `handle`: the system's window (PeWindow's)
pub fn attach(ctx: &egui::Context, handle: usize) {
    let reader = Reader { ctx: ctx.clone(), active: Default::default(), requests: Default::default() };
    // one that cannot (macOS: a view observed already) leaves a window without a reader, not none
    let system = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| system::Adapter::new(handle, &reader))).ok();
    ctx.add_plugin(Access(system.map(|s| Attached { reader, system: Mutex::new(s) })));
}

/// at the window's end: the reader holds the context and the context the reader, so neither would go by itself
pub fn detach(ctx: &egui::Context) {
    let gone = ctx.with_plugin(|a: &mut Access| a.0.take());
    drop(gone);
}

/// what a reader calls, from a thread of its own
#[derive(Clone)]
struct Reader {
    ctx: egui::Context,
    active: Arc<AtomicBool>,
    requests: Arc<Mutex<Vec<ActionRequest>>>,
}

impl ActivationHandler for Reader {
    fn request_initial_tree(&mut self) -> Option<TreeUpdate> {
        self.active.store(true, Ordering::Release);
        self.ctx.request_repaint(); // the next frame brings it
        None
    }
}

#[cfg(target_os = "linux")]
impl accesskit::DeactivationHandler for Reader {
    fn deactivate_accessibility(&mut self) {
        self.active.store(false, Ordering::Release);
    }
}

impl ActionHandler for Reader {
    fn do_action(&mut self, request: ActionRequest) {
        if let Ok(mut q) = self.requests.lock()
            && q.len() < 256
        {
            q.push(request);
        }
        self.ctx.request_repaint();
    }
}

struct Attached {
    reader: Reader,
    system: Mutex<system::Adapter>,
}
struct Access(Option<Attached>);

impl egui::Plugin for Access {
    fn debug_name(&self) -> &'static str {
        "access"
    }
    fn input_hook(&mut self, ctx: &egui::Context, input: &mut egui::RawInput) {
        let Some(at) = &mut self.0 else { return };
        if at.reader.active.load(Ordering::Acquire) { ctx.enable_accesskit() } else { ctx.disable_accesskit() }
        for e in &input.events {
            if let egui::Event::WindowFocused(f) = e
                && let Ok(a) = at.system.get_mut()
            {
                a.focus(*f);
            }
        }
        if let Ok(mut q) = at.reader.requests.lock() {
            input.events.extend(q.drain(..).map(egui::Event::AccessKitActionRequest));
        }
    }
    fn output_hook(&mut self, _: &egui::Context, output: &mut egui::FullOutput) {
        if let Some(update) = output.platform_output.accesskit_update.take()
            && let Some(at) = &mut self.0
            && let Ok(a) = at.system.get_mut()
        {
            a.update(update);
        }
    }
}

/// Linux' readers get a value as a number alone: a menu's choice goes into its name, a slider's text (`10 % · Normal`)
/// before its explanation
#[cfg_attr(not(target_os = "linux"), allow(dead_code))]
pub fn with_values(mut update: TreeUpdate) -> TreeUpdate {
    for (_, n) in &mut update.nodes {
        let Some(value) = n.value().filter(|v| v.chars().any(char::is_alphanumeric)).map(str::to_owned) else { continue };
        match n.role() {
            Role::ComboBox => n.set_label(format!("{}: {value}", n.label().unwrap_or_default())),
            Role::Slider => n.set_description(format!("{value}. {}", n.description().unwrap_or_default()).trim_end().to_owned()),
            _ => {}
        }
    }
    update
}

#[cfg(target_os = "linux")]
mod system {
    use super::{Reader, TreeUpdate, with_values};

    pub struct Adapter(accesskit_unix::Adapter);

    impl Adapter {
        pub fn new(_: usize, r: &Reader) -> Self {
            Self(accesskit_unix::Adapter::new(r.clone(), r.clone(), r.clone()))
        }
        pub fn focus(&mut self, on: bool) {
            self.0.update_window_focus_state(on);
        }
        pub fn update(&mut self, tree: TreeUpdate) {
            self.0.update_if_active(|| with_values(tree));
        }
    }
}

#[cfg(windows)]
mod system {
    use super::{Reader, TreeUpdate};
    use accesskit_windows::{HWND, SubclassingAdapter};

    pub struct Adapter(SubclassingAdapter);
    // egui wants its plugins to be; the window's thread alone, which made it, touches it
    unsafe impl Send for Adapter {}

    impl Adapter {
        pub fn new(handle: usize, r: &Reader) -> Self {
            Self(SubclassingAdapter::new(HWND(handle as _), r.clone(), r.clone()))
        }
        pub fn focus(&mut self, _: bool) {} // it sees the window's messages
        pub fn update(&mut self, tree: TreeUpdate) {
            if let Some(events) = self.0.update_if_active(|| tree) {
                events.raise();
            }
        }
    }
}

#[cfg(target_os = "macos")]
mod system {
    use super::{Reader, TreeUpdate};
    use accesskit_macos::SubclassingAdapter;

    pub struct Adapter(SubclassingAdapter);
    // egui wants its plugins to be; the main thread alone, which made it, touches it
    unsafe impl Send for Adapter {}

    impl Adapter {
        pub fn new(handle: usize, r: &Reader) -> Self {
            Self(unsafe { SubclassingAdapter::new(handle as _, r.clone(), r.clone()) }) // the window's own view
        }
        pub fn focus(&mut self, on: bool) {
            if let Some(events) = self.0.update_view_focus_state(on) {
                events.raise();
            }
        }
        pub fn update(&mut self, tree: TreeUpdate) {
            if let Some(events) = self.0.update_if_active(|| tree) {
                events.raise();
            }
        }
    }
}
