// The window's tabs: which there are, which parameter is on which, which an instrument has (pure; tested in ui_tests).
#pragma once
#include "Instruments.hpp"

#include <cstdint>
#include <vector>

namespace pe {

enum Tab : uint32_t { kTabSound, kTabMorph, kTabTouch, kTabFelt, kTabMics, kTabTuning, kTabCondition, kTabExtras, kTabMidi, kTabAbout, kTabPlayer, kTabCount };
enum class Kind { Slider, Toggle, Dropdown, Chips };

/// a tab's group: an optional subheading (nullptr: none) and its parameters
struct TabGroup { const char* title; std::vector<uint32_t> params; };

/// the standalone's buffer sizes on its own audio, in frames
constexpr int kBufferSizeCount = 4;
constexpr uint32_t kBufferSizes[kBufferSizeCount] = { 128, 256, 512, 1024 };

Kind paramKind(uint32_t param);
const char* tabName(Tab t);
/// the tab's groups in order; with the header's and the drawing's controls every parameter is in exactly one
const std::vector<TabGroup>& tabGroups(Tab t);
/// the tab applies to the instrument: Morph where it has partners, Felt on the hammer pianos, a tab
/// of rows (Tuning, Condition, Extras) where one of them is visible; the others always
bool tabShown(Tab t, const UiContext& c);
/// the chosen tab if shown, else Sound: the choice itself stays, so a piano returns to its Felt
Tab shownTab(Tab chosen, const UiContext& c);
/// the header's controls, in order
const std::vector<uint32_t>& headerParams();
/// the three rows under the drawing
const std::vector<uint32_t>& drawingParams();
/// Morph X and Y: the Morph tab's pad, never a row
const std::vector<uint32_t>& morphParams();
/// every tab, in the window's order
const std::vector<Tab>& tabOrder();

} // namespace pe
