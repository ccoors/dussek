#include "Tabs.hpp"
#include "Params.hpp"

namespace pe {

Kind paramKind(uint32_t param)
{
    if (param == kBrassMute)
        return Kind::Chips;
    if (paramInfo(param).boolean)
        return Kind::Toggle;
    return paramLabelCount(param) > 0 ? Kind::Dropdown : Kind::Slider;
}

// in the window: the Player tab, appended last so a saved tab keeps its number, beside Sound
static const std::vector<Tab> kTabOrder { kTabSound, kTabPlayer, kTabMorph, kTabTouch, kTabFelt, kTabMics, kTabTuning, kTabCondition, kTabExtras, kTabMidi, kTabAbout };

const std::vector<Tab>& tabOrder() { return kTabOrder; }

const char* tabName(Tab t)
{
    static const char* const names[kTabCount] = { "Sound", "Morph", "Touch", "Felt", "Mics", "Tuning", "Condition", "Extras", "MIDI", "About", "Player" };
    return names[t < kTabCount ? t : 0];
}

const std::vector<TabGroup>& tabGroups(Tab t)
{
    static const std::vector<TabGroup> g[kTabCount] = {
        { { nullptr, { kPresetRow, kBrassMute, kPlungerSet, kPlunger, kGrowl, kFlutter, kBrassVibrato, kMallet, kHammerHardness, kBassHardness, kMidHardness, kSustain, kBoardBass, kBassLevel, kTrebleLevel, kMotorSpeed, kMotorDepth, kBebung, kBendRange, kRoom, kCondition } } },
        {}, // Morph: the list and the pad (Morph X and Y), no rows
        { { nullptr, { kDynamics, kVariation, kRestrike, kSilentBelow } } }, // Touch: the Dynamics, the variation, the re-strike, the silent keys, then the velocity curve
        {}, // Felt: the felt's curves (PE_ITEM_DRAWING), no rows
        { { nullptr, { kDistanceLevel, kLid, kLidOff, kPillow, kSpreadKeys } },
          { "Custom pair", { kMicLX, kMicLY, kMicLZ, kMicRX, kMicRY, kMicRZ, kMicLPattern, kMicLYaw, kMicLPitch,
                               kMicRPattern, kMicRYaw, kMicRPitch, kMicWall } } },
        { { nullptr, { kConcertPitch, kTemperament, kTemperamentKey, kStretch, kUnisonWidth } } },
        { { nullptr, { kWearVariant, kWearHammers, kWearVoicing, kWearAction, kWearDampers, kWearUnisons, kWearTuning,
                       kWearFalseBeats, kWearStrings, kWearSoundboard } } },
        { { "Noises", { kKnock, kTrebleKnock, kKnockTone, kRelease, kPedalNoise, kPedalRing, kSympathetic, kAudioInput, kDamperFall } },
          { "Defects", { kHammerGrooves, kDamperBuzz, kRattle, kPhantom } },
          { "Preparation", { kPrepMode, kPluckPosition, kPluckBrightness, kMuteStrength, kHarmonicNumber, kBoltMass,
                               kBoltPosition, kPaperBuzz } },
          { "CPU load", { kDetail } } },
        {}, // MIDI: MIDI learn's ties, no parameters
        {}, // About: the plugin's and the instrument's text, no parameters
        { { nullptr, { kVirtualPlayer, kBrassSolo, kGlideMode, kGlideHold, kGlideTime, kAirSet, kAir, kAirAdded, kAftertouchTo } } }, // Player: brass
    };
    return g[t < kTabCount ? t : 0];
}

const std::vector<uint32_t>& headerParams()
{
    static const std::vector<uint32_t> p { kInstrumentRow, kStop8, kStop4, kStop8b, kLute, kBuff, kMotor, kSustainLatch, kVolume };
    return p;
}

const std::vector<uint32_t>& morphParams()
{
    static const std::vector<uint32_t> p { kMorphX, kMorphY };
    return p;
}

const std::vector<uint32_t>& drawingParams()
{
    static const std::vector<uint32_t> p { kMicPosition, kMicDistance, kMicSpacing };
    return p;
}

bool tabShown(Tab t, const UiContext& c)
{
    switch (t) {
    case kTabPlayer: // Weidinger's
        return c.plugin == PluginKind::Winds && c.inst != nullptr && c.inst->info.brass;
    case kTabMorph:
        return c.inst != nullptr && c.inst->info.morph_family != 0;
    case kTabFelt:
        return c.inst != nullptr && c.inst->info.hammer_piano;
    case kTabTuning:
    case kTabCondition:
    case kTabExtras: // tabs of rows only
        for (const TabGroup& g : tabGroups(t))
            for (uint32_t p : g.params)
                if (paramVisible(p, c))
                    return true;
        return false;
    default:
        return true;
    }
}

Tab shownTab(Tab chosen, const UiContext& c) { return tabShown(chosen, c) ? chosen : kTabSound; }

} // namespace pe
