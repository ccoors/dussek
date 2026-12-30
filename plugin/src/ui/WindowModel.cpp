#include "ModelWriter.hpp"
#include "EngineValues.hpp"
#include "Format.hpp"
#include "Instruments.hpp"
#include "Paths.hpp"
#include "PedalMixer.hpp"
#include "Ports.hpp"
#include "StandaloneAudio.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pe {

namespace {
bool uiPedal(uint32_t i) { return i == kDiagPedalIn || i == kDiagSostenutoIn || i == kDiagSoftIn; }

std::string formatted(size_t (*format)(const void*, char*, size_t), const void* what)
{
    std::string s(512, '\0');
    size_t n = format(what, s.data(), s.size());
    if (n >= s.size()) {
        s.resize(n + 1);
        n = format(what, s.data(), s.size());
    }
    s.resize(n);
    return s;
}

/// a value on the parameter's range; whole where it is
float onRange(uint32_t i, float v)
{
    const ParamInfo& p = i < kParamCount ? paramInfo(i) : diagInfo(i);
    v = std::clamp(v, p.min, p.max);
    return p.integer ? std::round(v) : v;
}
} // namespace

ModelSetup ModelSetup::of(PluginKind kind, bool standalone, const std::string& binary, const std::string& resources)
{
    ModelSetup s;
    s.kind = kind;
    s.standalone = standalone;
    s.binary = binary;
    s.config = dataDirs().config;
    s.presets = presetDir(kind);
    s.midiMap = midiMapPath(kind);
    s.catalog = [resources] { return sharedCatalog(resources.empty() ? nullptr : resources.c_str()); };
    return s;
}

const PeItem* Snapshot::find(uint32_t id) const
{
    const auto i = std::find_if(items.begin(), items.end(), [id](const PeItem& x) { return x.id == id; });
    return i != items.end() ? &*i : nullptr;
}

WindowModel::WindowModel(host::WindowOwner& owner, WindowPort& port, ModelSetup setup)
    : fOwner(owner)
    , fPort(port)
    , fSetup(std::move(setup))
    , fCatalog(fSetup.catalog())
    , fChoice(pe::choose(*fCatalog, "", fSetup.kind))
    , fState(initialUiState(fSetup.config)) // the scale last picked; a host's saved state, when it comes, wins
    , fUserPresets(loadUserPresets(fSetup.kind, fSetup.presets))
    , fMap(MidiMap::load(fSetup.midiMap, fSetup.kind))
{
    for (uint32_t i = 0; i < kParamCount; ++i)
        fValues[i] = defaultOf(fSetup.kind, i);
    for (uint32_t i = kParamCount; i < kTotalParams; ++i)
        fValues[i] = diagInfo(i).def;
    fMorphX = fValues[kMorphX];
    pe_velocity_curve_parse("", &fCurve);
    pe_felt_parse("", &fFelt);
    loadLicense();
    // the standalone on its own audio: the MIDI inputs present open at start, others by the MIDI tab's Rescan (it opens
    // them all anew, cutting held notes)
    if (hasStandaloneAudioBackend() && hasStandaloneMidi() && standaloneMidiInputs().empty())
        openStandaloneMidiInputs();
}

// ---- the plugin's side

void WindowModel::parameterChanged(uint32_t host, float value)
{
    const uint32_t i = toInternal(fSetup.kind, host);
    if (i >= kTotalParams || fClosed)
        return;
    const bool same = fValues[i] == value;
    fValues[i] = value;
    if (i < kParamCount) {
        if (i == kMorphX || i == kMorphY)
            askShippedFelt(); // the felt under the bends moves with the point
        if (!same) {
            sessionChanged();
            dirty();
        }
        return;
    }
    if (i == kDiagToken) {
        if (!same || !fTelemetry.isOpen()) {
            fMirrorSeen = false; // another region: its sequences anew
            fTelemetry.open((uint32_t)value, false);
        }
    } else if (i == kDiagLearnIn && value != 0 && fLearnTarget < 0) {
        setDiag(kDiagLearnIn, 0); // a wait this window did not begin (a saved session, one closed while it waited)
    } else if (i == kDiagLearnedOut) {
        learned(value);
    } else if (i == kDiagInstrumentOut) {
        midiInstrument(value);
    } else if (i == kDiagFeltOriginalOut && fFeltOriginal != (value >= 0.5f)) {
        fFeltOriginal = value >= 0.5f; // what plays, whoever chose it
        sessionChanged();
        fChanges.scene = true;
    }
    if (!same)
        fChanges.scene = true;
}

void WindowModel::stateChanged(const char* key, const char* value)
{
    if (fClosed)
        return;
    // the host hands over the saved values as they were: migrated here as on the DSP's side (StateVersion.hpp)
    const std::string k = key, v = fRestore.apply(k, value != nullptr ? value : "");
    if (k == "instrument") {
        fChoice = pe::choose(*fCatalog, v, fSetup.kind);
        loadLicense();
        askShippedFelt();
    } else if (k == "felt") {
        pe_felt_parse(v.c_str(), &fFelt); // unreadable: none
    } else if (k == "scale_file") {
        fScaleFile = v;
    } else if (k == "morph") {
        fMorphState = v;
        askShippedFelt();
    } else if (k == "velocity_curve") {
        pe_velocity_curve_parse(v.c_str(), &fCurve); // unreadable: straight
    } else if (k == "ui") {
        // a host's preset (the build writes every state into the LV2 bundle's, this one at its default): the window stays
        // as it is, and the plugin gets its state back
        if (value != nullptr && formatUiState(UiState {}) == v) {
            if (formatUiState(fState) != v)
                fOwner.setState("ui", formatUiState(fState).c_str());
            return;
        }
        applyUiState(parseUiState(v.c_str()));
    } else {
        return;
    }
    sessionChanged();
    dirty();
}

// ---- values

uint32_t WindowModel::stored(uint32_t i) const { return (uint32_t)std::max(0L, std::lround(fValues[i])); }

UiContext WindowModel::context() const
{
    UiContext c { fChoice.entry, stored(kMicPosition), stored(kPrepMode) };
    c.plugin = fSetup.kind;
    c.brassMute = stored(kBrassMute);
    c.virtualPlayer = fValues[kVirtualPlayer] >= 0.5f;
    return c;
}

void WindowModel::edit(uint32_t i, bool begin)
{
    if (const uint32_t h = toHost(fSetup.kind, i); h != kNoPort)
        fOwner.editParameter(h, begin);
}

void WindowModel::send(uint32_t i, float v)
{
    fValues[i] = v;
    if (const uint32_t h = toHost(fSetup.kind, i); h != kNoPort)
        fOwner.setParameterValue(h, v);
}

void WindowModel::put(uint32_t i, float v)
{
    if (!std::isfinite(v) || (i < kParamCount && !hasPort(fSetup.kind, i)))
        return; // not this plugin's: it keeps its default, as in the DSP
    v = onRange(i, v);
    if (v == fValues[i])
        return;
    send(i, v);
    if (i >= kParamCount) {
        fChanges.scene = true;
        return;
    }
    if (const uint32_t other = exclusiveStop(i); other < kParamCount && v >= 0.5f && fValues[other] >= 0.5f)
        set(other, 0);
    sessionChanged();
    dirty();
}

void WindowModel::set(uint32_t i, float v)
{
    if (!std::isfinite(v))
        return;
    const bool alone = fHeld.count(i) == 0;
    if (alone)
        edit(i, true);
    put(i, v);
    if (alone)
        edit(i, false);
}

void WindowModel::setDiag(uint32_t i, float v)
{
    edit(i, true);
    send(i, v);
    edit(i, false);
    fChanges.scene = true;
}

void WindowModel::setState(const char* key, const std::string& value)
{
    fOwner.setState(key, value.c_str());
    sessionChanged();
    dirty();
}

std::string WindowModel::curveText() const
{
    return formatted([](const void* c, char* b, size_t n) { return pe_velocity_curve_format((const PeVelocityCurve*)c, b, n); }, &fCurve);
}

std::string WindowModel::feltText() const
{
    return formatted([](const void* f, char* b, size_t n) { return pe_felt_format((const PeFelt*)f, b, n); }, &fFelt);
}

void WindowModel::loadLicense()
{
    std::string md;
    fLicenseFound = fChoice.entry != nullptr && readTextFile(fChoice.entry->dir + "/LICENSE.md", md);
    fLicense = markdownLines(md);
}

void WindowModel::chooseInstrument(const std::string& id)
{
    fChoice = pe::choose(*fCatalog, id, fSetup.kind);
    // the bends were the old instrument's. Cleared first: a build between the two states then plays the old one unbent
    // (cheap, dropped), never measures the old bends on the new one (3–7 s)
    pe_felt_parse("", &fFelt);
    setState("felt", "");
    setState("instrument", id);
    // the partners that may join this instrument stay
    const std::vector<std::string> before = parsePartners(fMorphState), kept = partners();
    if (kept != before) {
        fMorphState = formatPartners(kept);
        setState("morph", fMorphState);
        if (kept.size() != before.size())
            placeMorphPoint(morphPointAfter(before.size(), kept.size(), { fValues[kMorphX], fValues[kMorphY] }));
    }
    loadLicense();
    askShippedFelt();
}

/// the shipped felt of the instrument and the morph's point that play, asked for while its tab shows (the newest wins)
void WindowModel::askShippedFelt()
{
    if (fChoice.entry == nullptr || shownTab((Tab)fState.tab, context()) != kTabFelt)
        return;
    std::vector<std::string> dirs { fChoice.entry->dir };
    const std::vector<std::string> ps = partners();
    const std::vector<float> w = morphWeights(1 + (uint32_t)ps.size(), fValues[kMorphX], fValues[kMorphY]);
    std::vector<float> weights { w[0] };
    for (size_t i = 0; i < ps.size(); ++i)
        if (const InstrumentEntry* e = fCatalog->find(ps[i], fSetup.kind)) {
            dirs.push_back(e->dir);
            weights.push_back(w[i + 1]);
        }
    std::string key;
    for (size_t i = 0; i < dirs.size(); ++i)
        key += dirs[i] + "=" + std::to_string(weights[i]) + ",";
    if (key == fFeltFor)
        return;
    fFeltFor = key;
    fFeltFetch.request(std::move(dirs), std::move(weights));
}

void WindowModel::applyUiState(const UiState& s)
{
    const bool zoomed = s.zoom != fState.zoom;
    fState = s;
    if (zoomed)
        fPort.zoomed(fState.zoom);
    askShippedFelt();
    dirty();
}

void WindowModel::selectTab(uint32_t t)
{
    if (t >= kTabCount || t == fState.tab) // the stored choice: Sound clicked while a hidden Felt is stored chooses Sound
        return;
    fState.tab = t;
    fStateChanged = true;
    askShippedFelt();
    dirty();
}

void WindowModel::setDiagnostics(uint32_t setting, float v)
{
    if (!std::isfinite(v))
        return;
    UiState s = fState;
    switch (setting) {
    case PE_DIAG_LEVEL: s.diag = (int)v; break;
    case PE_DIAG_VIEW: s.view = (int)v; break;
    case PE_DIAG_LO: fLo = v; return; // the span moves once its end is here too
    case PE_DIAG_HI:
        s.lo = fLo;
        s.hi = v;
        break;
    case PE_DIAG_FLOOR: s.floorDb = v; break;
    default: return;
    }
    fState = parseUiState(formatUiState(s).c_str()); // on its ranges
    fStateChanged = true;
    fChanges.scene = true;
}

/// a drawing's own state: "velocity_curve=…", "felt=…"
void WindowModel::editState(const std::string& text)
{
    const size_t eq = text.find('=');
    const std::string key = text.substr(0, eq), value = eq != std::string::npos ? text.substr(eq + 1) : std::string();
    if (key == "velocity_curve") {
        pe_velocity_curve_parse(value.c_str(), &fCurve);
        setState("velocity_curve", curveText());
    } else if (key == "felt") {
        pe_felt_parse(value.c_str(), &fFelt);
        setState("felt", feltText());
    }
}

/// a file dialog's answer
void WindowModel::file(uint32_t id, const std::string& path)
{
    if (path.empty())
        return; // none chosen: as it was
    if (id == kInstrumentRow) { // the folder of the file chosen (its instrument.json, or any file in it)
        const std::string dir = folderOf(path);
        const char* const plugin = identity(fSetup.kind).name;
        const InstrumentEntry* found = Catalog::outside(dir);
        if (found == nullptr) {
            const std::string why = Catalog::whyNot(dir);
            std::fprintf(stderr, "%s: %s: no instrument: %s\n", plugin, dir.c_str(), why.c_str());
            fPort.note("Not an instrument", why.empty() ? "The engine cannot read it." : why, id, 6000);
        } else if (!ofKind(*found, fSetup.kind)) {
            const char* const other = identity(fSetup.kind == PluginKind::Winds ? PluginKind::Keys : PluginKind::Winds).name;
            const std::string why = std::string("Not a ") + plugin + " instrument: open it in " + other + ".";
            std::fprintf(stderr, "%s: %s: %s\n", plugin, dir.c_str(), why.c_str());
            fPort.note("Not this plugin's", why, id, 4000);
        } else {
            chooseInstrument(dir);
        }
    } else if (id == kTemperament) {
        char msg[256];
        if (pe_scale_info(path.c_str(), msg, sizeof msg) == 0) {
            std::fprintf(stderr, "%s: %s\n", identity(fSetup.kind).name, msg);
            fPort.note("Not a scale", msg, id, 6000); // the temperament as it was
            return;
        }
        fScaleFile = path;
        setState("scale_file", path);
        set(kTemperament, (float)pe_temperament_count());
    }
}

/// an instrument MIDI chose (1 + its menu position + 1024 × a count, 0 once another choice replaced it): shown, and passed on
/// to the host
void WindowModel::midiInstrument(float v)
{
    if (v == fInstrumentOut)
        return;
    fInstrumentOut = v;
    const long at = std::lround(v) % 1024 - 1;
    const std::vector<const InstrumentEntry*> menu = fCatalog->menu(fSetup.kind);
    if (at >= 0 && at < (long)menu.size() && menu[(size_t)at]->id != fChoice.id)
        chooseInstrument(menu[(size_t)at]->id);
}

/// values MIDI set that the host never heard of (it takes no request): to the host, those set while no window was open too
void WindowModel::pollMirror()
{
    for (uint32_t i = 0; i < kParamCount; ++i) {
        uint32_t seq;
        float v;
        if (!fTelemetry.readValue(i, seq, v))
            return;
        if (mirrorApplies(!fMirrorSeen, seq, fMirrorSeqs[i], v, fValues[i]))
            set(i, v);
        fMirrorSeqs[i] = seq;
    }
    fMirrorSeen = true;
}

// ---- the window's side

void WindowModel::take(const PeEdit& e)
{
    if (fClosed)
        return;
    const uint32_t i = e.id;
    const bool parameter = i < kParamCount || uiPedal(i);
    switch (e.kind) {
    case PE_EDIT_BEGIN:
        if (parameter && fHeld.insert(i).second)
            edit(i, true);
        break;
    case PE_EDIT_END:
        if (fHeld.erase(i) != 0)
            edit(i, false);
        break;
    case PE_EDIT_VALUE:
        if (i == kMorphX)
            fMorphX = e.value; // the point moves once its y is here too
        else if (i == kMorphY)
            morphPoint(fMorphX, e.value);
        else if (parameter)
            set(i, e.value);
        else if (i == kItemProgramChange)
            commitMap([&](MidiMap& m) { m.programChange = e.value >= 0.5f; });
        else if (i == kItemTakeover)
            commitMap([&](MidiMap& m) { m.softTakeover = e.value >= 0.5f; });
        break;
    case PE_EDIT_TEXT:
        if (e.code != 0)
            choose(i, e.code, e.text);
        else if (float v; i < kParamCount && parseValue(i, e.text, v))
            set(i, v);
        break;
    case PE_EDIT_CHOICE: choose(i, e.code, std::string()); break;
    case PE_EDIT_LEARN: learn(e.code); break;
    case PE_EDIT_PRESS:
        if (i == kDiagPanicIn) {
            setDiag(i, panicNext(fValues[i]));
        } else if (i == kItemFeltOriginal) {
            fFeltOriginal = !fFeltOriginal; // shown at once; kDiagFeltOriginalOut confirms it
            setDiag(kDiagFeltOriginalIn, panicNext(fValues[kDiagFeltOriginalIn]));
            sessionChanged();
        } else if (i == kItemDetail) {
            selectTab(kTabExtras);
        } else if (i == kItemCopyLink) {
            fPort.copy(kProjectUrl);
            fPort.note("Copied", "The project's link is on the clipboard.", i, 1500);
        }
        break;
    case PE_EDIT_STATE: editState(e.text); break;
    case PE_EDIT_TAB: selectTab(i); break;
    case PE_EDIT_DIAG: setDiagnostics(i, e.value); break;
    case PE_EDIT_NOTE:
        if (i > 127)
            break;
        if (const uint8_t v = (uint8_t)std::clamp(e.value, 0.0f, 127.0f); v > 0) {
            fNotes.insert((uint8_t)i);
            fOwner.sendNote(0, (uint8_t)i, v);
        } else if (fNotes.erase((uint8_t)i) != 0) {
            fOwner.sendNote(0, (uint8_t)i, 0);
        }
        break;
    case PE_EDIT_FILE: file(i, e.text); break;
    }
}

void WindowModel::idle(uint64_t nowMs)
{
    if (fClosed)
        return;
    fNow = nowMs;
    if (fSetup.standalone && !fSessionLoaded)
        restoreSession();
    if (const CatalogPtr c = fSetup.catalog(); c != fCatalog) { // the folders were scanned again
        fCatalog = c;
        fChoice = pe::choose(*fCatalog, fChoice.id, fSetup.kind);
        loadLicense();
        dirty();
    }
    if (PeFeltKeys k {}; fFeltFetch.poll(k, &fFeltReadable)) {
        fShipped = k;
        fShippedKnown = fFeltReadable; // else the old instrument's would be drawn
        fChanges.scene = true;
    }
    pollMirror();
    if (fWorking.update(fValues[kDiagWorkingOut] >= 0.5f, nowMs))
        fChanges.scene = true;
    for (uint64_t* armed : { &fResetArmed, &fDeleteArmed })
        if (*armed != 0 && nowMs >= *armed) {
            *armed = 0;
            fChanges.items = true;
        }
    if (fStateChanged) {
        fStateChanged = false;
        setState("ui", formatUiState(fState));
    }
    if (fSetup.standalone)
        pollPlacement();
}

void WindowModel::close()
{
    if (fClosed)
        return;
    if (fStateChanged)
        setState("ui", formatUiState(fState));
    saveSession();
    if (fLearnTarget >= 0)
        cancelLearn(); // the DSP would keep the next CC
    for (const uint32_t i : { (uint32_t)kDiagPedalIn, (uint32_t)kDiagSostenutoIn, (uint32_t)kDiagSoftIn })
        if (fValues[i] != 0)
            set(i, 0); // no pedal stays down behind a closed window
    for (const uint32_t i : fHeld)
        edit(i, false);
    fHeld.clear();
    for (const uint8_t n : fNotes)
        fOwner.sendNote(0, n, 0);
    fNotes.clear();
    fClosed = true;
}

WindowModel::Changes WindowModel::changes()
{
    const Changes c = fChanges;
    fChanges = { false, false };
    return c;
}

// ---- the standalone's session

void WindowModel::sessionChanged()
{
    if (fSessionLoaded && !fRestoring)
        fSessionDirty = true;
}

void WindowModel::restoreSession()
{
    fRestoring = true;
    fPlacement = loadWindowPlacement(fSetup.config);
    StandaloneSession s;
    if (loadStandaloneSession(fSetup.kind, fSetup.config, s)) {
        applyPreset(s.preset);
        for (const auto& [i, v] : runtimeParams(fSetup.kind, s.preset))
            set(i, v);
        if (s.feltOriginal != fFeltOriginal) {
            fFeltOriginal = s.feltOriginal;
            setDiag(kDiagFeltOriginalIn, panicNext(fValues[kDiagFeltOriginalIn]));
        }
        if (s.hasUi) {
            applyUiState(parseUiState(s.ui.c_str()));
            setState("ui", formatUiState(fState));
        }
    }
    fPlacement.zoom = fState.zoom;
    if (const uintptr_t h = fPort.handle(); h != 0) {
        applyWindowPlacementToNativeWindow(h, fPlacement);
        queryWindowPlacementFromNativeWindow(h, fPlacement);
        saveWindowPlacement(fSetup.config, fPlacement);
    }
    fRestoring = false;
    fSessionLoaded = true;
    fSessionDirty = false;
}

void WindowModel::saveSession()
{
    if (!fSessionLoaded)
        return;
    if (fSessionDirty) {
        StandaloneSession s;
        s.preset = sessionPreset(fSetup.kind, (uint32_t)entryBody(entry()), fValues, currentStates());
        s.ui = formatUiState(fState);
        s.hasUi = true;
        s.feltOriginal = fFeltOriginal;
        saveStandaloneSession(fSetup.kind, fSetup.config, s);
        fSessionDirty = false;
    }
    if (const uintptr_t h = fPort.handle(); h != 0) {
        fPlacement.zoom = fState.zoom;
        queryWindowPlacementFromNativeWindow(h, fPlacement);
        saveWindowPlacement(fSetup.config, fPlacement);
    }
}

/// the window's place, kept once it has rested for 0.2 s
void WindowModel::pollPlacement()
{
    const uintptr_t h = fPort.handle();
    if (h == 0)
        return;
    WindowPlacementState now = fPlacement;
    now.zoom = fState.zoom;
    if (queryWindowPlacementFromNativeWindow(h, now) && formatWindowPlacement(now) != formatWindowPlacement(fPlacement)) {
        fPlacement = now;
        fPlacementAt = fNow + 1; // not 0
    }
    if (fPlacementAt != 0 && fNow >= fPlacementAt + 200) {
        fPlacementAt = 0;
        saveWindowPlacement(fSetup.config, fPlacement);
    }
}

// ---- what is shown

PeMicSetup WindowModel::micSetup() const
{
    PeMicSetup s {};
    for (int i = 0; i < 2; ++i) {
        for (int k = 0; k < 3; ++k)
            s.pos[i][k] = fValues[kMicLX + i * 3 + k];
        s.pattern[i] = fValues[kMicLPattern + 3 * i] / 100.0;
        s.yaw[i] = fValues[kMicLYaw + 3 * i];
        s.pitch[i] = fValues[kMicLPitch + 3 * i];
    }
    s.wall = fValues[kMicWall];
    return s;
}

void WindowModel::addParam(Writer& w, uint32_t p, uint32_t place, const UiContext& c) const
{
    if (p == kInstrumentRow)
        return addInstrument(w);
    if (presetRow(p))
        return addPresets(w, p);
    if (!paramVisible(p, c))
        return;
    const InstrumentEntry& e = entry();
    const ParamInfo& info = paramInfo(p);
    const Kind kind = paramKind(p);
    PeItem& i = w.item(p, kind == Kind::Slider ? PE_ITEM_SLIDER : kind == Kind::Toggle ? PE_ITEM_SWITCH : kind == Kind::Chips ? PE_ITEM_CHIPS : PE_ITEM_MENU, place,
        displayName(p, e));
    w.tip(i, w.keep(tooltipTitle(p, e)), displayDescription(p, e), tooltipGestures(kind, true));
    i.value = fValues[p];
    i.min = info.min;
    i.max = info.max;
    i.def = defaultOf(fSetup.kind, p);
    i.integer = info.integer;
    i.waiting = (int)p == fLearnTarget;
    if (const Tie* t = fMap.find(p))
        i.tag = w.keep(tieLabel(*t));
    std::vector<PeChoice> learn;
    w.learnable(fMap, p, "", learn);
    w.learn(i, std::move(learn));

    if (p == kMicDistance || p == kMicSpacing) {
        const PeMicSetup s = micSetup();
        PeMicGeometry g {};
        pe_mic_geometry((uint32_t)entryBody(e), &e.info.bell, stored(kMicPosition), fValues[kMicSpacing] / 100.0, fValues[kMicDistance], engineLid(fValues), &s, &g);
        i.text = w.keep(p == kMicDistance ? formatMicDistance(fValues[p], g.has_pair, g.distance) : formatMicSpacing(fValues[p], g.has_pair, g.spacing));
    }
    std::vector<PeChoice> choices;
    if (p == kMicPosition)
        return addPresets(w, kMicPresetRow); // the positions, then this body's presets
    if (kind == Kind::Chips) {
        const uint32_t now = effectiveMute(e, stored(p));
        for (uint32_t k = 0; k < entryMutes(e); ++k)
            choices.push_back(w.choice(muteLabel(e, k), (int32_t)muteKind(e, k), k == now));
    } else if (p == kMallet) {
        const uint32_t now = effectiveMallet(e, stored(p));
        for (uint32_t k = 0; k < entryMallets(e); ++k)
            choices.push_back(w.choice(w.keep(malletLabel(e, k)), code("mallet:" + std::to_string(k) + ":" + e.id), k == now));
    } else if (p == kPrepMode) {
        uint32_t v[5];
        const uint32_t n = entryPreparations(e, v), now = effectivePrep(e, stored(p));
        choices.push_back(w.choice(paramLabel(p, 0), 0, now == 0));
        for (uint32_t k = 0; k < n; ++k)
            choices.push_back(w.choice(paramLabel(p, v[k]), (int32_t)v[k], now == v[k]));
    } else if (kind == Kind::Dropdown) {
        const uint32_t now = (uint32_t)std::lround(fValues[p] - info.min);
        for (uint32_t k = 0; k < paramLabelCount(p); ++k)
            choices.push_back(w.choice(labelOf(fSetup.kind, p, k), (int32_t)std::lround(info.min) + (int32_t)k, k == now));
    }
    if (choices.empty())
        return;
    for (const PeChoice& k : choices)
        if (k.chosen)
            i.text = k.text;
    if (p == kTemperament && fValues[p] == (float)pe_temperament_count())
        i.text = w.keep(scaleLabel());
    w.choices(i, std::move(choices));
}

void WindowModel::addAbout(Writer& w) const
{
    w.text(PE_TEXT_TITLE, std::string(identity(fSetup.kind).name) + " " + versionText());
    w.text(PE_TEXT_DIM, std::string("Built from commit ") + buildCommit());
    w.text(PE_TEXT_DIM, kPluginLicenseLine);
    w.text(PE_TEXT_DIM, kThirdPartyLine);
    PeItem& link = w.item(kItemCopyLink, PE_ITEM_BUTTON, PE_AT_TAB, "Copy link");
    link.text = kProjectUrl;
    w.heading(PE_AT_TAB, "Instrument");
    if (fChoice.entry == nullptr)
        return w.text(PE_TEXT_PLAIN, "The chosen instrument is missing.");
    w.text(PE_TEXT_TITLE, fChoice.entry->name);
    w.text(PE_TEXT_DIM, fChoice.entry->dir);
    if (!fLicenseFound || fLicense.empty())
        return w.text(PE_TEXT_PLAIN, "No LICENSE.md in its folder: its terms are unknown.");
    for (const TextLine& l : fLicense)
        if (l.heading)
            w.heading(PE_AT_TAB, w.keep(l.text));
        else
            w.text(PE_TEXT_PLAIN, l.text);
}

void WindowModel::addScene(Snapshot& s, const UiContext& c) const
{
    Writer w(s);
    Snapshot::Held& h = *s.held;
    const InstrumentEntry& e = entry();
    PeScene& o = s.scene;
    o.tab = shownTab((Tab)fState.tab, c);
    for (const Tab t : tabOrder())
        if (tabShown(t, c)) {
            h.tabIds.push_back(t);
            h.tabNames.push_back(tabName(t));
        }
    o.tab_ids = h.tabIds.data();
    o.tab_names = h.tabNames.data();
    o.tab_count = (uint32_t)h.tabIds.size();
    o.diag = (uint32_t)std::max(0, fState.diag);
    o.view = (uint32_t)std::max(0, fState.view);
    o.lo = fState.lo;
    o.hi = fState.hi;
    o.floor_db = fState.floorDb;
    o.zoom = fState.zoom;

    o.body = (uint32_t)entryBody(e);
    o.mic_position = stored(kMicPosition);
    o.mic_distance = fValues[kMicDistance];
    o.mic_spacing_cm = fValues[kMicSpacing];
    o.lid = (float)engineLid(fValues);
    o.mic_setup = micSetup();
    o.bell = e.info.bell;
    o.mute = entryBody(e) == BodyKind::Bell ? muteKind(e, effectiveMute(e, stored(kBrassMute))) : 0;

    o.curve = w.keep(curveText());
    o.felt = w.keep(feltText());
    h.shipped = fShipped;
    o.felt_shipped = fShippedKnown ? &h.shipped : nullptr;
    o.felt_unreadable = !fFeltReadable;
    o.felt_original = fFeltOriginal;
    o.building = fValues[kDiagBuildingOut] >= 0.5f;

    for (const std::string& n : morphNames())
        h.names.push_back(w.keep(n));
    h.weights = morphWeights((uint32_t)h.names.size(), fValues[kMorphX], fValues[kMorphY]);
    o.morph_names = h.names.data();
    o.morph_weights = h.weights.data();
    o.morph_count = (uint32_t)h.names.size();
    o.morph_x = fValues[kMorphX];
    o.morph_y = fValues[kMorphY];

    for (int k = 0; k < 8; ++k)
        o.key_words[k] = fValues[kDiagKeys0 + k];
    o.pedal = fValues[kDiagPedalOut];
    o.sostenuto = fValues[kDiagSostenutoOut];
    o.soft = fValues[kDiagSoftOut];
    o.detail = paramVisible(kDetail, c) ? fValues[kDetail] : 100.0f;
    o.concert_pitch = fValues[kConcertPitch];
    const Pedals p = entryPedals(e);
    o.has_pedal = p.sustain;
    o.has_sostenuto = p.sostenuto;
    o.has_soft = p.soft;
    int lo = 21, hi = 108;
    entryRecorded(e, lo, hi);
    o.recorded_lo = lo;
    o.recorded_hi = hi;
    entryPlays(e, lo, hi);
    o.plays_lo = lo;
    o.plays_hi = hi;
    o.reversed_keys = e.info.reversed_keys;
    o.bars = e.info.bars;
    o.viz_offered = o.partials_offered = !e.info.brass;
    o.working = fWorking.visible();
    o.token = (uint32_t)std::max(0.0f, fValues[kDiagToken]);
}

Snapshot WindowModel::snapshot() const
{
    Snapshot s;
    s.held->catalog = fCatalog;
    const UiContext c = context();
    addScene(s, c);
    Writer w(s);
    for (const uint32_t p : headerParams())
        addParam(w, p, PE_AT_HEADER, c);
    PeItem& panic = w.item(kDiagPanicIn, PE_ITEM_BUTTON, PE_AT_HEADER, kPanicTitle);
    w.tip(panic, kPanicTitle, kPanicDescription, "Click");
    addMenu(w);
    for (const uint32_t p : drawingParams())
        addParam(w, p, PE_AT_DRAWING, c);

    const Tab tab = (Tab)s.scene.tab;
    const size_t before = s.items.size();
    for (const TabGroup& g : tabGroups(tab)) {
        if (g.title != nullptr && std::any_of(g.params.begin(), g.params.end(), [&](uint32_t p) { return paramVisible(p, c); }))
            w.heading(PE_AT_TAB, g.title);
        for (const uint32_t p : g.params)
            addParam(w, p, PE_AT_TAB, c);
    }
    if (tab == kTabTouch)
        w.tip(w.item(kItemCurve, PE_ITEM_DRAWING, PE_AT_TAB, kCurveTitle), kCurveTitle, kCurveDescription, kCurveGestures);
    else if (tab == kTabFelt)
        w.item(kItemFelt, PE_ITEM_DRAWING, PE_AT_TAB, "Felt");
    else if (tab == kTabMorph)
        addMorph(w);
    else if (tab == kTabMidi)
        addMidi(w);
    else if (tab == kTabAbout)
        addAbout(w);
    if (s.items.size() == before)
        w.text(PE_TEXT_DIM, "Nothing here applies to this instrument.");
    return s;
}

PeIds WindowModel::ids()
{
    PeIds i {};
    i.instrument = kInstrumentRow;
    i.volume = kVolume;
    i.panic = kDiagPanicIn;
    i.menu = kItemMenu;
    i.mic_position = kMicPosition;
    i.mic_distance = kMicDistance;
    i.mic_spacing = kMicSpacing;
    i.mic_lx = kMicLX;
    i.mic_l_pattern = kMicLPattern;
    i.mic_wall = kMicWall;
    i.mic_first = kMicPosition;
    i.mic_last = kMicRPitch;
    i.morph_x = kMorphX;
    i.morph_y = kMorphY;
    i.morph_pad = kItemMorphPad;
    i.morph_add = kItemMorphAdd;
    i.pedal = kDiagPedalIn;
    i.sostenuto = kDiagSostenutoIn;
    i.soft = kDiagSoftIn;
    i.felt = kItemFelt;
    i.felt_original = kItemFeltOriginal;
    i.curve = kItemCurve;
    i.detail = kItemDetail;
    i.detail_param = kDetail;
    i.tab_touch = kTabTouch;
    i.tab_felt = kTabFelt;
    i.tab_mics = kTabMics;
    i.tab_morph = kTabMorph;
    i.tab_about = kTabAbout;
    i.param_count = kParamCount;
    return i;
}

} // namespace pe
