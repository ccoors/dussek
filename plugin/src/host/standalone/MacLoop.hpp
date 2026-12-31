#pragma once
#include <cstdint>

namespace pe::host {

/// macOS: hands the program's events on for `seconds`; false once it was asked to quit (its menu, the Dock, a logout)
bool macEvents(double seconds);

/// the window `view` (NSView) stands in fills the screen as its own space
bool macFullScreen(uintptr_t view);
/// it stands whole on its screen, no larger than that has room for
void macKeepOnScreen(uintptr_t view);

} // namespace pe::host
