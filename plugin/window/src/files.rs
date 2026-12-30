//! A file to choose: the system's own dialog, beside the window; where Linux has none (neither a portal nor zenity), a
//! field for the path in the window.

use crate::data::Edit;
#[cfg(target_os = "linux")]
use crate::{data::Ask, lock};
use crate::{Parent, Shared};
use egui_baseview::RepaintNotifier;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};

#[derive(Default)]
pub struct Files {
    open: Arc<AtomicBool>,
}

/// no dialog is open any more, however its thread ends
struct Over(Arc<AtomicBool>);

impl Drop for Over {
    fn drop(&mut self) {
        self.0.store(false, Ordering::Release);
    }
}

impl Files {
    /// on the plugin's main thread: macOS opens its panel there. The answer comes as an edit; one dialog at a time
    pub fn ask(&self, id: u32, title: String, folder: String, owner: &Parent, shared: Arc<Shared>, repaint: RepaintNotifier) {
        if self.open.swap(true, Ordering::AcqRel) {
            return;
        }
        let over = Over(self.open.clone());
        stay();
        let mut dialog = rfd::AsyncFileDialog::new().set_title(&title).set_parent(owner);
        if !folder.is_empty() {
            dialog = dialog.set_directory(&folder);
        }
        // Linux: the thread asks first, a portal may take its time to start
        #[cfg(not(target_os = "linux"))]
        let chosen = dialog.pick_file();
        std::thread::spawn(move || {
            let _over = over;
            #[cfg(target_os = "linux")]
            if !possible() {
                let path = if folder.is_empty() { folder } else { folder + "/" };
                *lock(&shared.asked) = Some(Ask { id, title, path, fresh: true });
                repaint.request_repaint();
                return;
            }
            #[cfg(target_os = "linux")]
            let chosen = dialog.pick_file();
            let path = pollster::block_on(chosen).map(|f| f.path().to_string_lossy().into_owned());
            shared.edit(Edit::File(id, path.unwrap_or_default()));
            repaint.request_repaint();
        });
    }
}

/// zenity, or a portal that offers file dialogs
#[cfg(target_os = "linux")]
fn possible() -> bool {
    let zenity = || std::env::var_os("PATH").is_some_and(|p| std::env::split_paths(&p).any(|d| d.join("zenity").is_file()));
    let portal = || -> zbus::Result<u32> {
        let bus = zbus::blocking::Connection::session()?;
        let (at, face) = ("/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser");
        zbus::blocking::Proxy::new(&bus, "org.freedesktop.portal.Desktop", at, face)?.get_property("version")
    };
    zenity() || portal().is_ok()
}

/// the dialog's thread may outlive the window: the host must not unload this file under it
#[cfg(windows)]
fn stay() {
    #[link(name = "kernel32")]
    unsafe extern "system" {
        fn GetModuleHandleExW(flags: u32, name: *const std::ffi::c_void, module: *mut *mut std::ffi::c_void) -> i32;
    }
    const PIN: u32 = 1;
    const FROM_ADDRESS: u32 = 4;
    let mut module = std::ptr::null_mut();
    unsafe { GetModuleHandleExW(PIN | FROM_ADDRESS, stay as *const () as _, &mut module) };
}
#[cfg(not(windows))]
fn stay() {} // Linux: linked so (CMakeLists.txt, nodelete)

/// `~/` is the home folder
pub fn home(path: &str) -> String {
    match (path.strip_prefix("~/"), std::env::var("HOME")) {
        (Some(rest), Ok(home)) => format!("{home}/{rest}"),
        _ => path.to_owned(),
    }
}
