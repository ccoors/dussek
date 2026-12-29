//! The window for screen readers: egui describes its controls (AccessKit), an egui plugin hands that to the system and
//! the reader's requests back. Linux alone in this trial; nothing is described until a reader asks.

#[cfg(not(target_os = "linux"))]
pub fn attach(_: &egui::Context) {}
#[cfg(not(target_os = "linux"))]
pub fn detach(_: &egui::Context) {}

#[cfg(target_os = "linux")]
pub fn attach(ctx: &egui::Context) {
    ctx.add_plugin(linux::Access::new(ctx));
}

/// at the window's end: the reader holds the context and the context the reader, so neither would go by itself
#[cfg(target_os = "linux")]
pub fn detach(ctx: &egui::Context) {
    let gone = ctx.with_plugin(|a: &mut linux::Access| a.0.take());
    drop(gone);
}

#[cfg(target_os = "linux")]
mod linux {
    use accesskit::{ActionHandler, ActionRequest, ActivationHandler, DeactivationHandler, TreeUpdate};
    use accesskit_unix::Adapter;
    use std::sync::atomic::{AtomicBool, Ordering};
    use std::sync::{Arc, Mutex};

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
    impl DeactivationHandler for Reader {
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

    pub struct Attached {
        reader: Reader,
        adapter: Mutex<Adapter>,
    }
    pub struct Access(pub Option<Attached>);

    impl Access {
        pub fn new(ctx: &egui::Context) -> Self {
            let reader = Reader { ctx: ctx.clone(), active: Default::default(), requests: Default::default() };
            let adapter = Adapter::new(reader.clone(), reader.clone(), reader.clone());
            Self(Some(Attached { reader, adapter: Mutex::new(adapter) }))
        }
    }

    impl egui::Plugin for Access {
        fn debug_name(&self) -> &'static str {
            "access"
        }
        fn input_hook(&mut self, ctx: &egui::Context, input: &mut egui::RawInput) {
            let Some(at) = &mut self.0 else { return };
            if at.reader.active.load(Ordering::Acquire) { ctx.enable_accesskit() } else { ctx.disable_accesskit() }
            for e in &input.events {
                if let egui::Event::WindowFocused(f) = e
                    && let Ok(a) = at.adapter.get_mut()
                {
                    a.update_window_focus_state(*f);
                }
            }
            if let Ok(mut q) = at.reader.requests.lock() {
                input.events.extend(q.drain(..).map(egui::Event::AccessKitActionRequest));
            }
        }
        fn output_hook(&mut self, _: &egui::Context, output: &mut egui::FullOutput) {
            if let Some(update) = output.platform_output.accesskit_update.take()
                && let Some(at) = &mut self.0
                && let Ok(a) = at.adapter.get_mut()
            {
                a.update_if_active(|| update);
            }
        }
    }
}
