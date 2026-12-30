//! How many threads a build takes (an instrument's compile, its responses, a felt's measurement):
//! every core by default (the offline tools), fewer where an audio thread shares the machine (the
//! plugin, `pe_set_build_threads`): a build on every core slowed the audio thread's blocks 2–3×
//! at their tail (the shared cache, the cores' siblings, the clock).
use std::cell::Cell;
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};

/// 0: every core (up to 16)
static BUILD_THREADS: AtomicUsize = AtomicUsize::new(0);

/// The threads a build spreads its work over.
pub fn build_threads() -> usize {
    match BUILD_THREADS.load(Ordering::Relaxed) {
        0 => std::thread::available_parallelism().map_or(4, |n| n.get()).min(16),
        n => n,
    }
}

/// At most `n` threads per build from now on (0: every core), for the whole process.
pub fn set_build_threads(n: usize) {
    BUILD_THREADS.store(n.min(16), Ordering::Relaxed);
}

thread_local! {
    static STOP: Cell<Option<&'static AtomicBool>> = const { Cell::new(None) };
}

/// The flag that ends this thread's build once set, if it has one (`stoppable`).
pub(crate) fn stop_flag() -> Option<&'static AtomicBool> {
    STOP.get()
}

/// Runs `f`; the measurements in it (seconds: `Instrument::strike_peaks`) end with an error once `stop`
/// is set. A thread `f` starts takes the flag over with `stoppable(stop_flag(), …)`.
pub(crate) fn stoppable<T>(stop: Option<&'static AtomicBool>, f: impl FnOnce() -> T) -> T {
    struct Before(Option<&'static AtomicBool>);
    impl Drop for Before {
        fn drop(&mut self) {
            STOP.set(self.0);
        }
    }
    let _before = Before(STOP.replace(stop));
    f()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_stop_flag_is_the_threads_own_and_ends_with_the_call() {
        static A: AtomicBool = AtomicBool::new(false);
        assert!(stop_flag().is_none());
        stoppable(Some(&A), || {
            assert!(stop_flag().is_some_and(|f| std::ptr::eq(f, &A)));
            assert!(std::thread::spawn(|| stop_flag().is_none()).join().unwrap());
            stoppable(None, || assert!(stop_flag().is_none()));
            assert!(stop_flag().is_some());
        });
        assert!(stop_flag().is_none());
    }

    #[test]
    fn every_core_by_default_and_a_limit_when_set() {
        let all = std::thread::available_parallelism().map_or(4, |n| n.get()).min(16);
        assert_eq!(build_threads(), all);
        set_build_threads(3);
        assert_eq!(build_threads(), 3);
        set_build_threads(0);
        assert_eq!(build_threads(), all);
    }
}
