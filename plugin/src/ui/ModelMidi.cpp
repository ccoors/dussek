// WindowModel's MIDI learn and its tab, the standalone's audio there, and the morph.
#include "ModelWriter.hpp"
#include "Instruments.hpp"
#include "StandaloneAudio.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pe {

static const char* const kAsioControlPanel = "ASIO control panel…";

// ---- MIDI learn

/// a right-click's choice (target × 4 + its place in learnMenuItems); -1: the wait ends (Escape, a click elsewhere)
void WindowModel::learn(int32_t code)
{
    if (code < 0) {
        if (fLearnTarget >= 0)
            cancelLearn();
        return;
    }
    const uint32_t target = (uint32_t)code / 4;
    if (target >= kTargetCount)
        return;
    if (code % 4 == 2)
        commitMap([target](MidiMap& m) { m.forget(target); });
    else
        startLearn(target, code % 4 == 1);
}

/// `alt`: the menu's second way, a relative knob's (a switch: a pad flipping it)
void WindowModel::startLearn(uint32_t target, bool alt)
{
    fLearnTarget = (int)target;
    fLearnAlt = alt;
    setDiag(kDiagLearnIn, (float)(target + 1));
    dirty();
}

void WindowModel::cancelLearn()
{
    fLearnTarget = -1;
    setDiag(kDiagLearnIn, 0);
    dirty();
}

/// the DSP caught a CC for the waiting control
void WindowModel::learned(float v)
{
    uint8_t channel, cc;
    bool zero;
    if (fLearnTarget < 0 || !unpackLearned(v, channel, cc, zero))
        return;
    const uint32_t target = (uint32_t)fLearnTarget;
    const bool alt = fLearnAlt, toggle = target < kParamCount && paramInfo(target).boolean;
    cancelLearn();
    commitMap([&](MidiMap& m) { m.tie(target, channel, cc, zero, alt && !toggle, alt && toggle); });
}

/// a change made to the map's file as it is now (another instance's ties stay), the DSP told to read it again; a file that
/// cannot be written: no change, for the DSP would never hear of it
void WindowModel::commitMap(const std::function<void(MidiMap&)>& change)
{
    if (fMap.update(fSetup.midiMap, change)) {
        setDiag(kDiagMapSeqIn, std::fmod(fValues[kDiagMapSeqIn] + 1.0f, 16777216.0f));
    } else {
        std::fprintf(stderr, "%s: the MIDI map could not be written to '%s': the change is not kept\n", identity(fSetup.kind).name, fSetup.midiMap.c_str());
        fPort.note("Not kept", "The MIDI map could not be written: " + fSetup.midiMap, kItemMenu, 4000);
    }
    dirty();
}

void WindowModel::addMidi(Writer& w) const
{
    const auto row = [&](uint32_t target) {
        PeItem& i = w.item(kItemTie + target, PE_ITEM_BUTTON, PE_AT_TAB, targetName(target));
        const Tie* t = fMap.find(target);
        i.waiting = (int)target == fLearnTarget;
        i.text = t != nullptr ? w.keep(tieLabel(*t) + " · channel " + tieChannel(*t)) : "not tied";
        if (stepTarget(target))
            w.tip(i, targetName(target), target == kTargetKnob ? kKnobDescription : kStepDescription,
                target == kTargetKnob ? "Click learn, then turn the knob · × removes the tie" : "Click learn, then press a button · × removes the tie");
        PeChoice c = t != nullptr ? w.choice("×", code("forget")) : w.choice(i.waiting ? "learning…" : "learn", code("learn"));
        c.tip = t != nullptr ? "Remove the tie" : nullptr;
        w.choices(i, { c });
    };
    for (const Tie& t : fMap.ties())
        row(t.target);
    for (const uint32_t t : { kTargetNext, kTargetPrevious, kTargetKnob })
        if (fMap.find(t) == nullptr)
            row(t);
    for (const bool program : { true, false }) {
        const char* const title = program ? kProgramChangeTitle : kTakeoverTitle;
        PeItem& i = w.item(program ? kItemProgramChange : kItemTakeover, PE_ITEM_SWITCH, PE_AT_TAB, title);
        w.tip(i, title, program ? kProgramChangeDescription : kTakeoverDescription, "Click to switch on or off");
        i.value = (program ? fMap.programChange : fMap.softTakeover) ? 1.0f : 0.0f;
        i.max = 1;
    }
    if (hasStandaloneAudioBackend())
        addAudio(w);
}

// ---- the standalone on its own audio, without JACK

void WindowModel::addAudio(Writer& w) const
{
    w.heading(PE_AT_TAB, "Audio and MIDI");
    for (const bool engine : { true, false }) {
        const char* const title = engine ? kAudioEngineTitle : kAudioDeviceTitle;
        PeItem& i = w.item(engine ? kItemAudioEngine : kItemAudioDevice, PE_ITEM_MENU, PE_AT_TAB, title);
        w.tip(i, title, engine ? kAudioEngineDescription : kAudioDeviceDescription, "Click to choose");
        std::string now = engine ? currentStandaloneAudioEngine() : currentStandaloneAudioDevice();
        if (now.empty())
            now = "Default";
        std::vector<std::string> names = engine ? standaloneAudioEngines() : standaloneAudioDevices();
        if (names.empty())
            names.push_back(now);
        std::vector<PeChoice> c;
        for (const std::string& n : names)
            c.push_back(w.choice(w.keep(n), code((engine ? "engine:" : "device:") + n), n == now));
        if (!engine && hasStandaloneAudioControlPanel())
            c.push_back(w.choice(kAsioControlPanel, code("panel")));
        i.text = w.keep(now);
        w.choices(i, std::move(c));
    }
    if (const uint32_t now = currentStandaloneBufferSize(); now != 0) {
        PeItem& i = w.item(kItemBuffer, PE_ITEM_CHIPS, PE_AT_TAB, "Buffer");
        std::vector<PeChoice> c;
        for (const uint32_t n : kBufferSizes)
            c.push_back(w.choice(w.keep(std::to_string(n)), code("buffer:" + std::to_string(n)), n == now));
        w.choices(i, std::move(c));
    }
    PeItem& i = w.item(kItemRescan, PE_ITEM_BUTTON, PE_AT_TAB, "MIDI inputs");
    std::string ports;
    for (const std::string& p : standaloneMidiInputs())
        ports += (ports.empty() ? "" : ", ") + p;
    i.text = w.keep(ports.empty() ? std::string("none open") : ports);
    w.choices(i, { w.choice("Rescan", code("rescan")) });
}

/// `entry`: what `code` was given for an audio row's choice
void WindowModel::audio(uint32_t id, const std::string& entry)
{
    const size_t colon = entry.find(':');
    const std::string verb = entry.substr(0, colon), name = colon != std::string::npos ? entry.substr(colon + 1) : std::string();
    std::string err;
    if (id == kItemAudioEngine && verb == "engine") {
        if (!selectStandaloneAudioEngine(name, &err))
            fPort.note(kAudioEngineTitle, err.empty() ? "Could not switch audio engine." : err, id, 10000);
    } else if (id == kItemAudioDevice && verb == "device") {
        if (!selectStandaloneAudioDevice(name, &err))
            fPort.note(kAudioDeviceTitle, err.empty() ? "Could not open audio device." : err, id, 10000);
    } else if (id == kItemAudioDevice && verb == "panel") {
        if (!openStandaloneAudioControlPanel())
            fPort.note("ASIO", "The driver's ASIO control panel could not be opened.", id, 4000);
    } else if (id == kItemBuffer && verb == "buffer") {
        selectStandaloneBufferSize((uint32_t)std::atoi(name.c_str()));
    } else if (id == kItemRescan && verb == "rescan") {
        if (hasStandaloneMidi())
            openStandaloneMidiInputs();
    } else {
        return;
    }
    dirty();
}

// ---- the morph

std::vector<std::string> WindowModel::partners() const { return shownPartners(fMorphState, *fCatalog, fChoice.id); }

/// the partners with a share (none while the main instrument plays alone)
uint32_t WindowModel::partnersPlaying() const
{
    const std::vector<float> w = morphWeights(1 + (uint32_t)partners().size(), fValues[kMorphX], fValues[kMorphY]);
    return w[0] < 1.0f ? (uint32_t)std::count_if(w.begin() + 1, w.end(), [](float x) { return x > 0; }) : 0;
}

/// the chosen instrument's name, then the partners'
std::vector<std::string> WindowModel::morphNames() const
{
    std::vector<std::string> names { fChoice.entry != nullptr ? fChoice.entry->name : fChoice.id };
    for (const std::string& p : partners()) {
        const InstrumentEntry* e = fCatalog->find(p, fSetup.kind);
        names.push_back(e != nullptr ? e->name : p);
    }
    return names;
}

/// the instruments that may join, not in the list yet
std::vector<std::string> WindowModel::morphOffers() const
{
    const std::vector<std::string> ps = partners();
    std::vector<std::string> out;
    for (const InstrumentEntry* e : fCatalog->menu(fSetup.kind)) {
        std::vector<std::string> with = ps;
        with.push_back(e->id);
        if (std::find(ps.begin(), ps.end(), e->id) == ps.end() && validPartners(with, *fCatalog, fChoice.id).size() > ps.size())
            out.push_back(e->id);
    }
    return out;
}

void WindowModel::setPartners(std::vector<std::string> ids)
{
    const size_t before = partners().size();
    ids = validPartners(ids, *fCatalog, fChoice.id);
    fMorphState = formatPartners(ids);
    setState("morph", fMorphState);
    const Point2 here { fValues[kMorphX], fValues[kMorphY] }, there = morphPointAfter(before, ids.size(), here);
    if (there.x != here.x || there.y != here.y)
        placeMorphPoint(there);
    askShippedFelt();
}

void WindowModel::placeMorphPoint(Point2 q)
{
    for (const uint32_t i : { (uint32_t)kMorphX, (uint32_t)kMorphY })
        set(i, i == kMorphX ? q.x : q.y);
    fMorphX = fValues[kMorphX];
}

/// the pad's point dragged: held inside the polygon
void WindowModel::morphPoint(float x, float y)
{
    if (!std::isfinite(x) || !std::isfinite(y))
        return;
    const Point2 q = morphClamp(1 + (uint32_t)partners().size(), x, y);
    set(kMorphX, q.x);
    set(kMorphY, q.y);
    askShippedFelt();
}

void WindowModel::addMorph(Writer& w) const
{
    const std::vector<std::string> names = morphNames(), ps = partners();
    const std::vector<float> share = morphWeights((uint32_t)names.size(), fValues[kMorphX], fValues[kMorphY]);
    for (size_t k = 0; k < names.size(); ++k) {
        PeItem& i = w.item(kItemMorphRow + (uint32_t)k, k == 0 ? PE_ITEM_TEXT : PE_ITEM_BUTTON, PE_AT_TAB, w.keep(names[k]));
        w.tip(i, i.name, k == 0 ? kMorphMainDescription : kMorphShareDescription, "");
        i.text = w.keep(std::to_string((int)std::lround(share[k] * 100)) + " %");
        if (k == 0)
            continue;
        const std::string& id = ps[k - 1];
        PeChoice up = w.choice("↑", code("morph-up:" + id)), down = w.choice("↓", code("morph-down:" + id)), remove = w.choice("×", code("morph-remove:" + id));
        up.tip = kMorphUpDescription;
        down.tip = kMorphDownDescription;
        remove.tip = kMorphRemoveDescription;
        w.choices(i, { up, down, remove });
    }
    if (const std::vector<std::string> offers = morphOffers(); !offers.empty()) {
        PeItem& i = w.item(kItemMorphAdd, PE_ITEM_MENU, PE_AT_TAB, kMorphAddTitle);
        w.tip(i, kMorphAddTitle, kMorphAddDescription, "Click");
        i.text = "+ Add";
        std::vector<PeChoice> c;
        for (const std::string& id : offers) {
            const InstrumentEntry* e = fCatalog->find(id, fSetup.kind);
            c.push_back(w.choice(e->name.c_str(), code("morph-add:" + id), false, e->group.c_str()));
        }
        w.choices(i, std::move(c));
    }
    PeItem& pad = w.item(kItemMorphPad, PE_ITEM_DRAWING, PE_AT_TAB, kMorphPadTitle);
    w.tip(pad, kMorphPadTitle, kMorphPadDescription, kMorphPadGestures);
    pad.waiting = fLearnTarget == (int)kMorphX || fLearnTarget == (int)kMorphY;
    std::vector<PeChoice> learn;
    for (const uint32_t t : { (uint32_t)kMorphX, (uint32_t)kMorphY })
        w.learnable(fMap, t, std::string(paramInfo(t).name) + ": ", learn);
    w.learn(pad, std::move(learn));
}

} // namespace pe
