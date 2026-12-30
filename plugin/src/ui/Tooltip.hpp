// What the tooltips say (pure; tested in ui_tests).
#pragma once
#include "Tabs.hpp"

#include <cstdint>
#include <string>

namespace pe {
/// the parameter's full name (the instrument's own for the hammer's hardness: "Mallet hardness" …)
std::string tooltipTitle(uint32_t param, const InstrumentEntry& e);
/// the gestures a kind of control takes (`learnable`: MIDI learn's right-click too)
const char* tooltipGestures(Kind kind, bool learnable = false);
/// the Panic button's tooltip (it is no parameter)
extern const char* const kPanicTitle;
extern const char* const kPanicDescription;
/// the header menu's (its button right of Panic)
extern const char* const kMenuTitle;
extern const char* const kMenuDescription;
/// the Touch tab's velocity curve's
extern const char* const kCurveTitle;
/// the MIDI tab's program change switch and its Next / Previous instrument rows
extern const char* const kProgramChangeTitle;
extern const char* const kProgramChangeDescription;
extern const char* const kTakeoverTitle;
extern const char* const kTakeoverDescription;
extern const char* const kAudioEngineTitle;
extern const char* const kAudioEngineDescription;
extern const char* const kAudioDeviceTitle;
extern const char* const kAudioDeviceDescription;
extern const char* const kKnobDescription;
extern const char* const kStepDescription;
extern const char* const kCurveDescription;
extern const char* const kCurveGestures;
/// the Morph tab's plus button, its pad, its rows (the chosen instrument's, a partner's share) and a
/// partner's buttons
extern const char* const kMorphAddTitle;
extern const char* const kMorphAddDescription;
extern const char* const kMorphPadTitle;
extern const char* const kMorphPadDescription;
extern const char* const kMorphPadGestures;
extern const char* const kMorphMainDescription;
extern const char* const kMorphShareDescription;
extern const char* const kMorphUpDescription;
extern const char* const kMorphDownDescription;
extern const char* const kMorphRemoveDescription;
}
