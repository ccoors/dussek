// WindowModel's menus: the instruments, the presets, the header's.
#include "ModelWriter.hpp"
#include "EngineValues.hpp"
#include "Instruments.hpp"
#include "Paths.hpp"
#include "Ports.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace pe {

namespace {
constexpr int32_t kFirstCode = 100000; // below: a parameter's own value
constexpr uint64_t kArmedMs = 3000;
const char* const kOpenFolder = "Open instrument folder…";
} // namespace

int32_t WindowModel::code(const std::string& entry) const
{
    const auto [i, added] = fCodes.emplace(entry, kFirstCode + (int32_t)fEntries.size());
    if (added)
        fEntries.push_back(entry);
    return i->second;
}

/// an entry picked, or the text it asked for typed; `code` names it whatever its menu holds by now
void WindowModel::choose(uint32_t id, int32_t code, const std::string& typed)
{
    if (code < kFirstCode) {
        if (id >= kParamCount || code < 0 || (paramKind(id) != Kind::Dropdown && paramKind(id) != Kind::Chips) || id == kMallet)
            return;
        if (id == kTemperament && code == (int32_t)pe_temperament_count())
            return chooseScale(); // the file first, the temperament once it is chosen
        set(id, (float)code);
        if (id == kMicPosition)
            set(kMicDistance, 0); // its default: the old one may mean nothing there
        return;
    }
    if ((size_t)(code - kFirstCode) >= fEntries.size())
        return;
    const std::string entry = fEntries[(size_t)(code - kFirstCode)];
    const size_t colon = entry.find(':');
    const std::string verb = entry.substr(0, colon), what = colon != std::string::npos ? entry.substr(colon + 1) : std::string();

    if (id == kInstrumentRow) {
        if (verb == "instrument" && fCatalog->find(what, fSetup.kind) != nullptr)
            chooseInstrument(what);
        else if (verb == "folder")
            fPort.browse(kInstrumentRow, "Choose an instrument folder (its instrument.json)", "");
    } else if (id == kMallet) {
        const size_t c = what.find(':');
        if (verb == "mallet" && what.substr(c + 1) == this->entry().id)
            set(kMallet, (float)std::atoi(what.c_str()));
    } else if (id == kPresetRow || id == kMicPosition) {
        const uint32_t row = id == kPresetRow ? kPresetRow : kMicPresetRow;
        const std::string scope = row == kPresetRow ? "-all" : "-mics";
        if (verb == "shipped" + scope || verb == "user" + scope) {
            for (const Preset* p : offered(row))
                if (p->name == what && p->shipped == (verb[0] == 's')) {
                    const Preset chosen = *p;
                    fLastPreset[row] = { chosen.name, chosen.shipped };
                    return applyPreset(chosen);
                }
        } else if (verb == "save" + scope) {
            savePreset(row, typed);
        } else if (verb == "delete" + scope) {
            deletePreset(row, what);
        }
    } else if (id == kItemMenu) {
        if (verb == "zoom") {
            fState.zoom = std::atoi(what.c_str());
            fStateChanged = true;
            saveZoom(fSetup.config, fState.zoom); // the next window's
            fPort.zoomed(fState.zoom);
            dirty();
        } else if (verb == "copy") {
            copyCommandLine();
        } else if (verb == "reset") {
            if (fResetArmed == 0)
                fResetArmed = fNow + kArmedMs;
            else
                resetParameters();
            fChanges.items = true;
        }
    } else {
        audio(id, entry);
        std::vector<std::string> ps = partners();
        const auto at = std::find(ps.begin(), ps.end(), what);
        if (id == kItemMorphAdd && verb == "morph-add" && at == ps.end()) {
            ps.push_back(what);
            setPartners(ps);
        } else if (id >= kItemMorphRow && id < kItemMorphRow + kMorphMax && at != ps.end()) {
            if (verb == "morph-remove")
                ps.erase(at);
            else if (verb == "morph-up" && at != ps.begin())
                std::iter_swap(at, at - 1);
            else if (verb == "morph-down" && at + 1 != ps.end())
                std::iter_swap(at, at + 1);
            else
                return;
            setPartners(ps);
        } else if (id >= kItemTie && id < kItemTie + kTargetCount) {
            const uint32_t target = id - kItemTie;
            if (verb == "forget")
                commitMap([target](MidiMap& m) { m.forget(target); });
            else if (verb == "learn" && (int)target == fLearnTarget)
                cancelLearn();
            else if (verb == "learn")
                startLearn(target, false);
        }
    }
}

void WindowModel::addInstrument(Writer& w) const
{
    const std::vector<const InstrumentEntry*> menu = fCatalog->menu(fSetup.kind);
    const bool none = fChoice.entry == nullptr && menu.empty();
    PeItem& i = w.item(kInstrumentRow, PE_ITEM_MENU, PE_AT_HEADER, "Instrument");
    // none found: where it looked, instead of what the row does
    w.tip(i, none ? kNoInstrumentsTitle : w.keep(tooltipTitle(kInstrumentRow, entry())),
        none ? w.keep(noInstrumentsText(*fCatalog)) : displayDescription(kInstrumentRow, entry()), tooltipGestures(Kind::Dropdown, false));
    i.text = w.keep(fChoice.entry != nullptr ? morphLabel(fChoice.entry->name, partnersPlaying()) : missingLabel(*fCatalog, fChoice.id, fSetup.kind));
    std::vector<PeChoice> c;
    for (const InstrumentEntry* e : menu)
        c.push_back(w.value(e->name.c_str(), code("instrument:" + e->id), e->id == fChoice.id, e->group.c_str()));
    c.push_back(w.choice(kOpenFolder, code("folder")));
    w.choices(i, std::move(c));
}

// ---- presets: the microphones' in the Mic position's menu, everything's on the Sound tab

std::vector<const Preset*> WindowModel::offered(uint32_t row) const
{
    return presetsFor(fSetup.kind, scopeOf(row), (uint32_t)entryBody(entry()), fUserPresets);
}

/// the preset the controls still have (a full one: the instrument too), -1: none; the user's before the shipped (saved under
/// a name, the row shows that name), and of several alike the one chosen or saved last
int WindowModel::currentPreset(uint32_t row) const
{
    const std::vector<const Preset*> o = offered(row);
    const auto last = fLastPreset.find(row);
    int found = -1;
    for (const bool shipped : { false, true })
        for (size_t k = 0; k < o.size(); ++k)
            if (o[k]->shipped == shipped && matchingPreset(fSetup.kind, { o[k] }, fValues) == 0
                && (row != kPresetRow || presetInstrument(*o[k]) == fChoice.id)) {
                if (last != fLastPreset.end() && last->second == std::pair(o[k]->name, shipped))
                    return (int)k;
                if (found < 0)
                    found = (int)k;
            }
    return found;
}

/// the instrument a full preset chooses: its own, else (Default, a user's preset without one) the menu's first
std::string WindowModel::presetInstrument(const Preset& p) const
{
    for (const auto& [k, v] : presetStates(p))
        if (k == "instrument" && !v.empty())
            return v;
    const InstrumentEntry* first = fCatalog->first(fSetup.kind);
    return first != nullptr ? first->id : std::string();
}

WindowModel::States WindowModel::currentStates() const
{
    return { { "instrument", fChoice.id }, { "velocity_curve", curveText() }, { "morph", fMorphState }, { "felt", feltText() }, { "scale_file", fScaleFile } };
}

void WindowModel::addPresets(Writer& w, uint32_t row) const
{
    const std::vector<const Preset*> o = offered(row);
    const int now = currentPreset(row);
    std::vector<PeChoice> c;
    PeItem* i;
    const char* group = nullptr;
    if (row == kMicPresetRow) { // the item is there: addParam's
        i = w.last();
        const uint32_t at = stored(kMicPosition);
        for (uint32_t k = 0; k < paramLabelCount(kMicPosition); ++k)
            c.push_back(w.value(labelOf(fSetup.kind, kMicPosition, k), (int32_t)k, now < 0 && k == at));
        i->text = w.keep(now >= 0 ? o[(size_t)now]->name : std::string(labelOf(fSetup.kind, kMicPosition, at)));
        group = "Presets";
    } else {
        i = &w.item(row, PE_ITEM_MENU, PE_AT_TAB, displayName(row, entry()));
        w.tip(*i, w.keep(tooltipTitle(row, entry())), displayDescription(row, entry()), tooltipGestures(Kind::Dropdown, false));
        i->text = w.keep(presetLabel(o, now));
    }
    const std::string scope = row == kPresetRow ? "-all:" : "-mics:";
    const PresetMenu m = presetMenu(o, now, deleteArmed(row));
    for (size_t k = 0; k < m.items.size(); ++k) {
        const int a = m.actions[k];
        const std::string name = now >= 0 ? o[(size_t)now]->name : std::string();
        PeChoice x = w.choice(w.keep(m.items[k]), 0, a >= 0 && a == now, group);
        if (a >= 0) {
            x.steps = true;
            x.code = code((o[(size_t)a]->shipped ? "shipped" : "user") + scope + o[(size_t)a]->name);
        } else if (a == kPresetSaveAs) {
            x.code = code("save" + scope);
            x.asks = w.keep(now >= 0 && !o[(size_t)now]->shipped ? name : std::string());
        } else {
            x.code = code("delete" + scope + name);
            x.stays_open = !deleteArmed(row);
        }
        c.push_back(x);
    }
    w.choices(*i, std::move(c));
}

void WindowModel::applyPreset(const Preset& p)
{
    if (p.scope == PresetScope::All) {
        // the instrument first (choosing it clears the old one's felt), then the other states (the default where it has none)
        const States states = presetStates(p);
        if (const std::string v = presetInstrument(p); v != fChoice.id && !v.empty()) {
            if (fCatalog->find(v, fSetup.kind) == nullptr && v.find('/') == std::string::npos) {
                const std::string other = otherPluginOf(*fCatalog, v, fSetup.kind);
                fPort.note("Missing instrument",
                    "The preset’s instrument “" + v + "” is " + (other.empty() ? std::string("not installed") : other + "’s") + ": its settings apply to this one.",
                    kPresetRow, 4000);
            } else {
                chooseInstrument(v);
            }
        }
        for (const auto& [k, v] : states)
            if (k != "instrument") {
                fOwner.setState(k.c_str(), v.c_str());
                stateChanged(k.c_str(), v.c_str());
            }
    }
    for (const auto& [i, v] : presetParams(fSetup.kind, p))
        set(i, v);
}

void WindowModel::savePreset(uint32_t row, const std::string& typed)
{
    const size_t a = typed.find_first_not_of(' '), b = typed.find_last_not_of(' ');
    if (a == std::string::npos)
        return; // no name: nothing saved
    const std::string name = typed.substr(a, b - a + 1);
    const uint32_t body = (uint32_t)entryBody(entry());
    std::string err;
    if (!saveUserPreset(fSetup.kind, fSetup.presets, presetFrom(fSetup.kind, name, scopeOf(row), body, fValues, currentStates()), err)) {
        fPort.note("Not saved", err, shownRow(row), 4000);
        return;
    }
    fUserPresets = loadUserPresets(fSetup.kind, fSetup.presets);
    fLastPreset[row] = { name, false };
    std::string kind = bodyName(body);
    std::replace(kind.begin(), kind.end(), '_', ' ');
    fPort.note("Saved", "“" + name + "” is among the presets" + (row == kMicPresetRow ? " of every " + kind + "." : std::string(".")), shownRow(row), 1500);
    dirty();
}

/// the first click arms it, the second within 3 s deletes
void WindowModel::deletePreset(uint32_t row, const std::string& name)
{
    const std::vector<const Preset*> o = offered(row);
    const auto p = std::find_if(o.begin(), o.end(), [&](const Preset* x) { return !x->shipped && x->name == name; });
    if (p == o.end())
        return;
    dirty();
    if (!deleteArmed(row) || fDeleteName != name) {
        fDeleteArmed = fNow + kArmedMs;
        fDeleteRow = row;
        fDeleteName = name;
        return;
    }
    fDeleteArmed = 0;
    if (!deleteUserPreset(**p)) {
        std::fprintf(stderr, "%s: could not delete the preset %s\n", identity(fSetup.kind).name, (*p)->file.c_str());
        fPort.note("Not deleted", (*p)->file, shownRow(row), 4000);
        return;
    }
    fUserPresets = loadUserPresets(fSetup.kind, fSetup.presets);
    fPort.note("Deleted", "The preset “" + name + "” is gone.", shownRow(row), 1500);
}

// ---- the header's menu

void WindowModel::addMenu(Writer& w) const
{
    PeItem& i = w.item(kItemMenu, PE_ITEM_MENU, PE_AT_HEADER, kMenuTitle);
    w.tip(i, kMenuTitle, kMenuDescription, "Click");
    i.text = "⋯";
    std::vector<PeChoice> c;
    for (const int z : kZoomSteps)
        c.push_back(w.choice(w.keep(std::to_string(z) + " %"), code("zoom:" + std::to_string(z)), z == fState.zoom, "Zoom"));
    c.push_back(w.choice("Copy CLI", code("copy")));
    c.push_back(w.choice(fResetArmed != 0 ? "Reset: click again to confirm" : "Reset…", code("reset")));
    c.back().stays_open = fResetArmed == 0;
    w.choices(i, std::move(c));
}

/// every parameter but the device's own back to its default, the velocity curve straight; the instrument, the zoom and the
/// tab stay
void WindowModel::resetParameters()
{
    fResetArmed = 0;
    pe_velocity_curve_parse("", &fCurve);
    setState("velocity_curve", curveText());
    for (const uint32_t i : resetParams())
        if (fValues[i] != defaultOf(fSetup.kind, i))
            set(i, defaultOf(fSetup.kind, i));
}

/// midi2wav's command line for the settings (EngineValues: the DSP's own mapping)
void WindowModel::copyCommandLine()
{
    std::vector<float> v(fValues, fValues + kParamCount);
    v[kPrepMode] = (float)effectivePrep(entry(), stored(kPrepMode)); // what the instrument plays
    v[kMallet] = (float)effectiveMallet(entry(), stored(kMallet));
    std::vector<std::pair<std::string, float>> morph;
    const std::vector<std::string> ps = partners();
    const std::vector<float> w = morphWeights(1 + (uint32_t)ps.size(), fValues[kMorphX], fValues[kMorphY]);
    for (size_t i = 0; i < ps.size(); ++i)
        if (const InstrumentEntry* e = fCatalog->find(ps[i], fSetup.kind))
            morph.push_back({ e->dir, w[i + 1] });
    const bool bent = !fFeltOriginal && std::any_of(std::begin(fFelt.curve), std::end(fFelt.curve), [](const PeFeltCurve& c) { return c.n > 0; });
    const std::string found = standaloneExecutable(fSetup.kind, fSetup.binary, fSetup.standalone, std::getenv("PATH"), installedProgramDirs(fSetup.kind));
    const std::string plain = identity(fSetup.kind).executable;
    // brass: the controllers as this map ties them (midi2wav's own default is a fresh map's)
    fPort.copy(midi2wavLine(v.data(), fChoice.entry != nullptr ? fChoice.entry->dir : std::string(), fOwner.sampleRate(), &fCurve, morph,
        bent ? feltText() : std::string(), fScaleFile, found.empty() ? plain : found, fSetup.kind == PluginKind::Winds ? ccTiesArg(fMap) : std::string()));
    fPort.note("Copied", "The command line (" + plain + " render) for the current settings is on the clipboard.", kItemMenu, 1500);
}

// ---- the Scala file

void WindowModel::chooseScale() { fPort.browse(kTemperament, "Choose a Scala scale (.scl)", folderOf(fScaleFile)); }

std::string WindowModel::scaleLabel() const
{
    if (fScaleFile.empty())
        return "Scala file: none";
    char msg[256];
    return pe_scale_info(fScaleFile.c_str(), msg, sizeof msg) == 0 ? "Scala file: unreadable" : fileNameOf(fScaleFile);
}

} // namespace pe
