//! The window among the desktop's others: its title, the window it belongs to, the program's icon. baseview has the title
//! alone, and only when it makes the window. On X11 a connection of our own asks for them: baseview's is its thread's.
//! macOS: the title baseview gave it.

pub use system::{made, owner, title};

#[cfg(target_os = "linux")]
mod system {
    use std::error::Error;
    use std::ffi::c_ulong;
    use x11rb::protocol::xproto::{AtomEnum, ConnectionExt as _, PropMode};
    use x11rb::rust_connection::RustConnection;
    use x11rb::wrapper::ConnectionExt as _;

    type Done = Result<(), Box<dyn Error>>;

    fn on(window: usize, f: impl FnOnce(&RustConnection, u32) -> Done) {
        let all = || {
            let (c, _) = x11rb::connect(None)?;
            f(&c, u32::try_from(window)?)?;
            c.sync()?; // before the connection ends
            Done::Ok(())
        };
        if window != 0
            && let Err(e) = all()
        {
            eprintln!("the window's title or owner: {e}");
        }
    }

    fn atom(c: &RustConnection, name: &str) -> Result<u32, Box<dyn Error>> {
        Ok(c.intern_atom(false, name.as_bytes())?.reply()?.atom)
    }

    fn named(c: &RustConnection, w: u32, title: &str) -> Done {
        c.change_property8(PropMode::REPLACE, w, AtomEnum::WM_NAME, AtomEnum::STRING, title.as_bytes())?;
        c.change_property8(PropMode::REPLACE, w, atom(c, "_NET_WM_NAME")?, atom(c, "UTF8_STRING")?, title.as_bytes())?;
        Ok(())
    }

    /// a new floating window, before it is shown
    pub fn made(window: usize, title: &str, class: &str, program: bool, icon: &[c_ulong]) {
        on(window, |c, w| {
            named(c, w, title)?;
            c.change_property8(PropMode::REPLACE, w, AtomEnum::WM_CLASS, AtomEnum::STRING, format!("{class}\0{class}\0").as_bytes())?;
            let normal = atom(c, "_NET_WM_WINDOW_TYPE_NORMAL")?;
            let types = [atom(c, "_NET_WM_WINDOW_TYPE_DIALOG")?, normal];
            c.change_property32(PropMode::REPLACE, w, atom(c, "_NET_WM_WINDOW_TYPE")?, AtomEnum::ATOM, &types[program as usize..])?;
            if let Ok(host) = std::fs::read_to_string("/proc/sys/kernel/hostname") {
                c.change_property8(PropMode::REPLACE, w, AtomEnum::WM_CLIENT_MACHINE, AtomEnum::STRING, host.trim().as_bytes())?;
                c.change_property32(PropMode::REPLACE, w, atom(c, "_NET_WM_PID")?, AtomEnum::CARDINAL, &[std::process::id()])?;
            }
            if program && !icon.is_empty() {
                let icon: Vec<u32> = icon.iter().map(|v| *v as u32).collect();
                c.change_property32(PropMode::REPLACE, w, atom(c, "_NET_WM_ICON")?, AtomEnum::CARDINAL, &icon)?;
            }
            Ok(())
        });
    }

    pub fn title(window: usize, title: &str) {
        on(window, |c, w| named(c, w, title));
    }

    pub fn owner(window: usize, owner: usize) {
        on(window, |c, w| {
            c.change_property32(PropMode::REPLACE, w, AtomEnum::WM_TRANSIENT_FOR, AtomEnum::WINDOW, &[u32::try_from(owner)?])?;
            Ok(())
        });
    }
}

#[cfg(windows)]
mod system {
    use std::ffi::{c_ulong, c_void};
    use std::ptr::null;

    #[link(name = "user32")]
    unsafe extern "system" {
        fn SetWindowTextW(window: *mut c_void, text: *const u16) -> i32;
        fn SetWindowLongPtrW(window: *mut c_void, index: i32, value: isize) -> isize;
        fn SendMessageW(window: *mut c_void, message: u32, w: usize, l: isize) -> isize;
        fn LoadIconW(module: *mut c_void, name: *const u16) -> *mut c_void;
    }
    #[link(name = "kernel32")]
    unsafe extern "system" {
        fn GetModuleHandleW(name: *const u16) -> *mut c_void;
    }
    const OWNER: i32 = -8; // GWLP_HWNDPARENT
    const WM_SETICON: u32 = 0x80;

    pub fn made(window: usize, text: &str, _class: &str, program: bool, _icon: &[c_ulong]) {
        title(window, text);
        if program && window != 0 {
            let icon = unsafe { LoadIconW(GetModuleHandleW(null()), 1 as _) }; // the program's (CMakeLists.txt)
            for size in [0, 1] {
                unsafe { SendMessageW(window as _, WM_SETICON, size, icon as isize) };
            }
        }
    }

    pub fn title(window: usize, title: &str) {
        let wide: Vec<u16> = title.encode_utf16().chain([0]).collect();
        if window != 0 {
            unsafe { SetWindowTextW(window as _, wide.as_ptr()) };
        }
    }

    pub fn owner(window: usize, owner: usize) {
        if window != 0 {
            unsafe { SetWindowLongPtrW(window as _, OWNER, owner as isize) };
        }
    }
}

#[cfg(target_os = "macos")]
mod system {
    use std::ffi::c_ulong;

    pub fn made(_: usize, _: &str, _: &str, _: bool, _: &[c_ulong]) {}
    pub fn title(_: usize, _: &str) {}
    pub fn owner(_: usize, _: usize) {}
}
