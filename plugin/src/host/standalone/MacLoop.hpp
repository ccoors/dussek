#pragma once

namespace pe::host {

/// macOS: hands the program's events on for `seconds`; false once it was asked to quit (its menu, the Dock, a logout)
bool macEvents(double seconds);

} // namespace pe::host
