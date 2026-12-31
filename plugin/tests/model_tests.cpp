// The window's model (src/ui/WindowModel.hpp) without a window: a plugin and a window that write down what they are told.
#include "check.hpp"
#include "EngineValues.hpp"
#include "Format.hpp"
#include "Instruments.hpp"
#include "Paths.hpp"
#include "Ports.hpp"
#include "SharedRegion.hpp"
#include "StandaloneAudio.hpp"
#ifdef PE_HAS_WINDOW
#include "Window.h"
#endif
#include "WindowModel.hpp"
#include "../tools/hostcommon.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

using namespace pe;

const Catalog& committedCatalog(); // ui_tests.cpp

namespace {

constexpr PluginKind K = PluginKind::Keys, W = PluginKind::Winds;

struct Plugin final : host::WindowOwner {
    PluginKind kind = K;
    std::vector<std::string> calls;

    static std::string number(float v)
    {
        char b[32];
        std::snprintf(b, sizeof b, "%g", v);
        return b;
    }
    std::string name(uint32_t host) const
    {
        const uint32_t i = toInternal(kind, host);
        return i < kParamCount ? paramInfo(i).symbol : i < kTotalParams ? diagInfo(i).symbol : "?";
    }
    void editParameter(uint32_t i, bool begin) override { calls.push_back((begin ? "begin " : "end ") + name(i)); }
    void setParameterValue(uint32_t i, float v) override { calls.push_back(name(i) + "=" + number(v)); }
    void setState(const char* k, const char* v) override { calls.push_back(std::string("state ") + k + "=" + v); }
    void sendNote(uint8_t, uint8_t key, uint8_t v) override { calls.push_back("note " + std::to_string(key) + " " + std::to_string(v)); }
    bool requestSize(host::WindowSize) override { return true; }
    double sampleRate() const override { return 48000; }
    std::string resources() const override { return {}; }
    void idle() override { }

    size_t count(const std::string& call) const { return (size_t)std::count(calls.begin(), calls.end(), call); }
    size_t starting(const std::string& start) const
    {
        return (size_t)std::count_if(calls.begin(), calls.end(), [&](const std::string& c) { return c.rfind(start, 0) == 0; });
    }
    size_t at(const std::string& call) const { return (size_t)(std::find(calls.begin(), calls.end(), call) - calls.begin()); }
};

struct Screen final : WindowPort {
    std::vector<std::string> notes, copied, browsed;
    std::vector<int> zooms;
    void note(const std::string& title, const std::string& body, uint32_t item, uint32_t) override
    {
        notes.push_back(title + "|" + body + "|" + std::to_string(item));
    }
    void copy(const std::string& t) override { copied.push_back(t); }
    void browse(uint32_t id, const std::string& title, const std::string&) override { browsed.push_back(std::to_string(id) + "|" + title); }
    void zoomed(int z) override { zooms.push_back(z); }
    uintptr_t handle() const override { return 0; }
};

CatalogPtr committedShared() { return CatalogPtr(&committedCatalog(), [](const Catalog*) { }); }

/// a model with folders of its own, removed at the end (`keep`: another's)
struct Bench {
    std::string dir;
    bool owns = true;
    Plugin plugin;
    Screen screen;
    CatalogPtr catalog = committedShared();
    std::unique_ptr<WindowModel> model;

    explicit Bench(PluginKind k = K, bool standalone = false, const std::string& keep = {})
    {
        plugin.kind = k;
        owns = keep.empty();
        dir = owns ? (std::filesystem::temp_directory_path() / ("pe-model-" + std::to_string(SharedRegion::randomToken()))).generic_string() : keep;
        std::filesystem::create_directories(dir);
        ModelSetup s;
        s.kind = k;
        s.standalone = standalone;
        s.config = dir;
        s.presets = dir + "/presets";
        s.midiMap = dir + "/map.txt";
        s.catalog = [this] { return catalog; };
        model = std::make_unique<WindowModel>(plugin, screen, s);
        plugin.calls.clear();
    }
    ~Bench()
    {
        model.reset();
        std::error_code ec;
        if (owns)
            std::filesystem::remove_all(dir, ec);
    }

    void take(uint32_t kind, uint32_t id, float value = 0, int32_t code = 0, const char* text = "")
    {
        model->take({ kind, id, value, code, text });
    }
    void host(uint32_t i, float v) { model->parameterChanged(toHost(plugin.kind, i), v); }
    void state(const char* k, const std::string& v) { model->stateChanged(k, v.c_str()); }
    void instrument(const char* id) { state("instrument", id); }
    void tab(Tab t)
    {
        take(PE_EDIT_TAB, t);
        plugin.calls.clear();
    }
    /// the choice of the item whose text starts so; -1: none
    int32_t choice(uint32_t id, const std::string& starts, bool learn = false) const
    {
        const Snapshot s = model->snapshot();
        if (const PeItem* i = s.find(id))
            for (uint32_t k = 0; k < (learn ? i->learn_count : i->choice_count); ++k) {
                const PeChoice& c = (learn ? i->learn : i->choices)[k];
                if (std::string(c.text).rfind(starts, 0) == 0)
                    return c.code;
            }
        return -1;
    }
    bool stays(uint32_t id, const std::string& starts) const
    {
        const Snapshot s = model->snapshot();
        const PeItem* i = s.find(id);
        for (uint32_t k = 0; i != nullptr && k < i->choice_count; ++k)
            if (std::string(i->choices[k].text).rfind(starts, 0) == 0)
                return i->choices[k].stays_open;
        return false;
    }
    void pick(uint32_t id, const std::string& starts, const char* typed = nullptr)
    {
        const int32_t c = choice(id, starts);
        if (c < 0)
            std::printf("  no choice %s\n", starts.c_str());
        CHECK(c >= 0);
        take(typed != nullptr ? PE_EDIT_TEXT : PE_EDIT_CHOICE, id, 0, c, typed != nullptr ? typed : "");
    }
    std::string shown(uint32_t id) const
    {
        const Snapshot s = model->snapshot();
        const PeItem* i = s.find(id);
        return i == nullptr ? "(not there)" : i->text != nullptr ? i->text : formatValue(id, i->value);
    }
};

/// everything an item says, as one line
std::string line(const PeItem& i)
{
    const auto t = [](const char* s) { return s != nullptr ? std::string(s) : std::string("-"); };
    std::string l = std::to_string(i.id) + " " + std::to_string(i.kind) + " " + t(i.name) + "|" + t(i.text) + "|" + t(i.tag) + "|" + std::to_string(i.value);
    for (uint32_t k = 0; k < i.choice_count; ++k)
        l += std::string("|") + (i.choices[k].chosen ? "*" : "") + t(i.choices[k].text);
    return l;
}
std::vector<std::string> lines(const Snapshot& s)
{
    std::vector<std::string> l;
    for (const PeItem& i : s.items)
        l.push_back(line(i));
    return l;
}

} // namespace

TEST(a_host_value_reaches_the_items_and_not_the_host)
{
    Bench b;
    b.model->changes();
    b.host(kVolume, -7.5f);
    CHECK(b.plugin.calls.empty());
    CHECK(b.model->changes().items);
    const Snapshot s = b.model->snapshot();
    const PeItem* v = s.find(kVolume);
    CHECK(v != nullptr && v->value == -7.5f && v->place == PE_AT_HEADER && v->kind == PE_ITEM_SLIDER);
    // the diagnostics leave the items alone
    b.model->changes();
    b.host(kDiagPedalOut, 0.5f);
    const auto c = b.model->changes();
    CHECK(!c.items && c.scene && b.model->snapshot().scene.pedal == 0.5f);
}

TEST(an_edit_is_bracketed_and_uses_the_host_s_index)
{
    // Weidinger's ports are not the table's order: the names come back from the host's indices
    for (const PluginKind k : { K, W }) {
        Bench b(k);
        b.take(PE_EDIT_BEGIN, kConcertPitch);
        b.take(PE_EDIT_VALUE, kConcertPitch, 442);
        b.take(PE_EDIT_VALUE, kConcertPitch, 443);
        b.take(PE_EDIT_END, kConcertPitch);
        CHECK((b.plugin.calls == std::vector<std::string> { "begin concert_pitch", "concert_pitch=442", "concert_pitch=443", "end concert_pitch" }));
        b.plugin.calls.clear();
        b.take(PE_EDIT_VALUE, kConcertPitch, 441); // a value alone: a bracket of its own
        CHECK((b.plugin.calls == std::vector<std::string> { "begin concert_pitch", "concert_pitch=441", "end concert_pitch" }));
        b.plugin.calls.clear();
        b.take(PE_EDIT_END, kConcertPitch); // never begun
        CHECK(b.plugin.calls.empty());
        b.take(PE_EDIT_TEXT, kConcertPitch, 0, 0, "445 Hz");
        CHECK(b.plugin.count("concert_pitch=445") == 1 && b.plugin.calls.size() == 3);
        b.plugin.calls.clear();
        b.take(PE_EDIT_TEXT, kConcertPitch, 0, 0, "nonsense");
        CHECK(b.plugin.calls.empty());
        b.take(PE_EDIT_VALUE, 999999, 1);
        b.take(PE_EDIT_VALUE, kConcertPitch, NAN);
        CHECK(b.plugin.starting("concert_pitch") == 0);
    }
}

TEST(the_8_ii_and_the_lute_exclude_each_other)
{
    Bench b;
    b.instrument("flemish");
    b.host(kStop8b, 1);
    b.take(PE_EDIT_VALUE, kLute, 1);
    const std::string lute = paramInfo(kLute).symbol, second = paramInfo(kStop8b).symbol;
    CHECK(b.plugin.count(lute + "=1") == 1 && b.plugin.count(second + "=0") == 1);
    CHECK(b.plugin.count("begin " + second) == 1 && b.plugin.count("end " + second) == 1);
    CHECK(b.model->value(kStop8b) == 0);
}

TEST(another_instrument_clears_the_felt_first)
{
    Bench b;
    b.instrument("grand_a");
    b.state("morph", "grand_b,grand_c");
    b.pick(kInstrumentRow, committedCatalog().find("harp", K)->name);
    CHECK(b.model->instrument().id == "harp");
    // the partners cannot join a harp: they go, and the point with them
    const size_t felt = b.plugin.at("state felt="), inst = b.plugin.at("state instrument=harp"), morph = b.plugin.at("state morph=");
    CHECK(felt < inst && inst < morph && morph < b.plugin.calls.size());
    b.plugin.calls.clear();
    b.pick(kInstrumentRow, committedCatalog().find("grand_a", K)->name);
    CHECK(b.plugin.starting("state morph") == 0); // no partner: nothing changed
}

TEST(a_state_is_migrated_as_in_the_dsp)
{
    Bench b;
    StateRestore dsp;
    for (const auto& [k, v] : std::vector<std::pair<std::string, std::string>> { { kStateVersionKey, "1" }, { "scale_file", "a/b.scl" }, { "velocity_curve", "1:20,127:127" } }) {
        dsp.apply(k, v);
        b.state(k.c_str(), v);
    }
    CHECK(b.model->snapshot().scene.curve == dsp.apply("velocity_curve", "1:20,127:127"));
    b.model->stateChanged("velocity_curve", nullptr); // none: straight
    CHECK(std::string(b.model->snapshot().scene.curve) != "1:20,127:127");
    CHECK(b.plugin.calls.empty());
}

TEST(the_default_ui_state_of_a_host_preset_changes_nothing)
{
    Bench b;
    b.take(PE_EDIT_TAB, kTabTuning);
    b.model->idle(1);
    CHECK(b.plugin.starting("state ui=") == 1);
    b.plugin.calls.clear();
    b.state("ui", formatUiState(UiState {}));
    CHECK(b.model->snapshot().scene.tab == kTabTuning);
    CHECK(b.plugin.starting("state ui=") == 1); // the plugin gets its state back
    UiState other;
    other.tab = kTabMidi;
    other.zoom = 150;
    b.state("ui", formatUiState(other));
    CHECK(b.model->snapshot().scene.tab == kTabMidi && b.screen.zooms.back() == 150);
}

TEST(a_midi_chosen_instrument_reaches_the_host)
{
    Bench b;
    const auto menu = committedCatalog().menu(K);
    b.host(kDiagInstrumentOut, 1 + 3 + 1024);
    CHECK(b.model->instrument().id == menu[3]->id && b.plugin.count("state instrument=" + menu[3]->id) == 1);
    b.plugin.calls.clear();
    b.host(kDiagInstrumentOut, 1 + 3 + 1024);
    b.host(kDiagInstrumentOut, 1 + 900 + 2048);
    CHECK(b.plugin.calls.empty());
}

TEST(mirrored_values_reach_the_host_once)
{
    Bench b;
    const uint32_t token = SharedRegion::randomToken();
    auto r = SharedRegion::create(SharedRegion::nameForToken(token), pe_telemetry_region_size());
    CHECK(r != nullptr && pe_telemetry_init(r->data(), r->size()));
    if (!r)
        return;
    pe_telemetry_set_value(r->data(), r->size(), kVolume, -9);
    b.host(kDiagToken, (float)token);
    b.model->idle(10);
    b.model->idle(20);
    CHECK(b.plugin.count("volume=-9") == 1 && b.model->value(kVolume) == -9);
    b.host(kVolume, -3); // the host's own, newer one stays
    b.model->idle(30);
    CHECK(b.model->value(kVolume) == -3);
}

TEST(the_standalone_s_session_comes_back)
{
    Bench a(K, true);
    a.model->idle(1);
    a.take(PE_EDIT_VALUE, kVolume, -4.5f);
    a.take(PE_EDIT_VALUE, kDetail, 60);
    a.pick(kInstrumentRow, committedCatalog().find("upright_a", K)->name);
    a.take(PE_EDIT_STATE, kItemCurve, 0, 0, "velocity_curve=1:20,127:110");
    a.take(PE_EDIT_PRESS, kItemFeltOriginal);
    a.take(PE_EDIT_DIAG, PE_DIAG_LEVEL, 2);
    a.take(PE_EDIT_TAB, kTabExtras);
    a.model->idle(2);
    const auto before = lines(a.model->snapshot());
    a.model->close();

    Bench c(K, true, a.dir);
    c.model->idle(1);
    const Snapshot s = c.model->snapshot();
    CHECK(lines(s) == before && !before.empty());
    CHECK(std::string(s.scene.curve) == "1:20,127:110" && s.scene.felt_original && s.scene.diag == 2);
    CHECK(c.plugin.count("state instrument=upright_a") == 1 && c.plugin.count("detail=60") == 1);
    // a plugin's window restores none: its host does
    Bench p(K, false, a.dir);
    p.model->idle(1);
    CHECK(p.model->value(kVolume) != -4.5f && p.plugin.calls.empty());
}

TEST(a_rescanned_catalog_keeps_the_choice)
{
    Bench b;
    b.instrument("harp");
    const InstrumentEntry* old = b.model->instrument().entry;
    b.catalog = std::make_shared<const Catalog>(committedCatalog());
    b.model->changes();
    b.model->idle(5);
    CHECK(b.model->instrument().id == "harp" && b.model->instrument().entry != old && b.model->instrument().entry != nullptr);
    CHECK(b.model->changes().items && b.plugin.calls.empty());
}

TEST(the_shipped_felt_comes_while_its_tab_shows)
{
    Bench b;
    b.instrument("grand_a");
    const auto wait = [&] {
        for (int i = 0; i < 400 && b.model->snapshot().scene.felt_shipped == nullptr; ++i) {
            b.model->idle((uint64_t)i);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const Snapshot s = b.model->snapshot();
        return s.scene.felt_shipped != nullptr ? s.scene.felt_shipped->f05[40] : 0.0f;
    };
    b.model->idle(1);
    CHECK(b.model->snapshot().scene.felt_shipped == nullptr); // not asked for
    b.take(PE_EDIT_TAB, kTabFelt);
    const float a = wait();
    CHECK(a > 0);
    if (a == 0)
        return;
    // another piano's, once it is read
    b.instrument("grand_b");
    float other = a;
    for (int i = 0; i < 400 && other == a; ++i) {
        b.model->idle((uint64_t)i);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const Snapshot s = b.model->snapshot();
        other = s.scene.felt_shipped != nullptr ? s.scene.felt_shipped->f05[40] : a;
    }
    CHECK(other > 0 && other != a);
}

// ---- presets and the header's menu

TEST(a_preset_applies_its_instrument_first)
{
    Bench b;
    const Preset* p = nullptr;
    std::string id;
    for (const Preset* q : shippedFullPresets(K))
        for (const auto& [k, v] : presetStates(*q))
            if (k == "instrument" && !v.empty() && v != b.model->instrument().id && committedCatalog().find(v, K) != nullptr) {
                p = q;
                id = v;
            }
    CHECK(p != nullptr);
    if (p == nullptr)
        return;
    b.pick(kPresetRow, p->name);
    CHECK(b.model->instrument().id == id);
    const size_t inst = b.plugin.at("state instrument=" + id);
    size_t other = b.plugin.calls.size();
    for (const char* k : { "state velocity_curve=", "state scale_file=", "begin " })
        for (size_t i = b.plugin.calls.size(); i-- > 0;)
            if (b.plugin.calls[i].rfind(k, 0) == 0)
                other = std::min(other, i);
    CHECK(inst < other && other < b.plugin.calls.size());
    CHECK(b.shown(kPresetRow) == p->name);
    CHECK(b.plugin.starting("detail=") == 0); // the device's own
    b.take(PE_EDIT_VALUE, kConcertPitch, 431);
    CHECK(b.shown(kPresetRow) == "None");
}

TEST(delete_asks_twice_within_3_s)
{
    Bench b;
    b.model->idle(1000);
    b.take(PE_EDIT_VALUE, kConcertPitch, 431);
    b.pick(kPresetRow, "Save as…", "  Low one ");
    CHECK(b.shown(kPresetRow) == "Low one" && b.screen.notes.back().rfind("Saved|", 0) == 0);
    CHECK(b.stays(kPresetRow, "Delete “Low one”"));
    b.pick(kPresetRow, "Delete “Low one”");
    CHECK(!b.stays(kPresetRow, "Delete “Low one”: click again"));
    b.model->idle(4100); // too late: it asks anew
    CHECK(b.stays(kPresetRow, "Delete “Low one”…"));
    b.pick(kPresetRow, "Delete “Low one”…");
    CHECK(b.shown(kPresetRow) == "Low one");
    b.model->idle(6000);
    b.pick(kPresetRow, "Delete “Low one”: click again");
    CHECK(b.shown(kPresetRow) == "None" && b.choice(kPresetRow, "Low one") == -1);
    CHECK(b.screen.notes.back().rfind("Deleted|", 0) == 0);
    CHECK(loadUserPresets(K, b.dir + "/presets").empty());
}

TEST(of_presets_alike_the_one_chosen_or_saved_last_is_shown)
{
    // else its row would offer to delete the other one
    Bench b;
    b.model->idle(1000);
    b.take(PE_EDIT_VALUE, kConcertPitch, 431);
    b.pick(kPresetRow, "Save as…", "Café");
    b.pick(kPresetRow, "Save as…", "Cafü");
    CHECK(b.shown(kPresetRow) == "Cafü" && b.choice(kPresetRow, "Delete “Cafü”…") != -1);
    b.pick(kPresetRow, "Café");
    CHECK(b.shown(kPresetRow) == "Café");
    b.take(PE_EDIT_VALUE, kConcertPitch, 432);
    CHECK(b.shown(kPresetRow) == "None");
}

TEST(a_new_instance_shows_default_not_the_user_s_preset_like_it)
{
    Bench b;
    b.model->idle(1000);
    CHECK(b.shown(kPresetRow) == "Default");
    b.pick(kPresetRow, "Save as…", "Mine");
    CHECK(b.shown(kPresetRow) == "Mine");
    Bench next(K, false, b.dir);
    next.model->idle(1000);
    CHECK(next.shown(kPresetRow) == "Default" && next.choice(kPresetRow, "Mine") != -1);
}

TEST(reset_asks_twice_and_keeps_zoom_tab_and_detail)
{
    Bench b;
    b.model->idle(1000);
    b.pick(kItemMenu, "125 %");
    CHECK(b.model->zoom() == 125 && b.screen.zooms == std::vector<int> { 125 } && loadSavedZoom(b.dir) == 125);
    b.take(PE_EDIT_TAB, kTabTuning);
    b.take(PE_EDIT_VALUE, kDetail, 60);
    b.take(PE_EDIT_VALUE, kConcertPitch, 431);
    b.take(PE_EDIT_STATE, kItemCurve, 0, 0, "velocity_curve=1:20,127:110");
    CHECK(b.stays(kItemMenu, "Reset…"));
    b.pick(kItemMenu, "Reset…");
    CHECK(b.model->value(kConcertPitch) == 431);
    b.model->idle(4100); // too late: it asks anew
    b.pick(kItemMenu, "Reset…");
    CHECK(b.model->value(kConcertPitch) == 431);
    b.pick(kItemMenu, "Reset: click again");
    CHECK(b.model->value(kConcertPitch) == defaultOf(K, kConcertPitch) && b.model->value(kDetail) == 60);
    const Snapshot s = b.model->snapshot();
    CHECK(b.model->zoom() == 125 && s.scene.tab == kTabTuning && std::string(s.scene.curve) != "1:20,127:110");
}

TEST(saving_an_empty_name_saves_nothing)
{
    Bench b;
    b.pick(kPresetRow, "Save as…", "   ");
    CHECK(b.screen.notes.empty() && loadUserPresets(K, b.dir + "/presets").empty());
    // the folder cannot be made (a file is in its place): said, nothing kept
    CHECK(tool::writeFile(b.dir + "/presets", "no folder"));
    b.pick(kPresetRow, "Save as…", "Name");
    CHECK(b.screen.notes.size() == 1 && b.screen.notes[0].rfind("Not saved|", 0) == 0);
}

TEST(the_command_line_is_midi2wav_s)
{
    Bench b;
    b.instrument("grand_a");
    b.take(PE_EDIT_VALUE, kConcertPitch, 431);
    b.take(PE_EDIT_STATE, kItemCurve, 0, 0, "velocity_curve=1:20,127:110");
    b.pick(kItemMenu, "Copy CLI");
    CHECK(b.screen.copied.size() == 1 && b.screen.notes.back().rfind("Copied|", 0) == 0);
    std::vector<float> v;
    for (uint32_t i = 0; i < kParamCount; ++i)
        v.push_back(b.model->value(i));
    PeVelocityCurve c;
    pe_velocity_curve_parse("1:20,127:110", &c);
    const std::string found = standaloneExecutable(K, "", false, std::getenv("PATH"), installedProgramDirs(K));
    CHECK(b.screen.copied[0] == midi2wavLine(v.data(), committedCatalog().find("grand_a", K)->dir, 48000, &c, {}, "", "", found.empty() ? "dussek" : found, ""));
}

TEST(a_new_mic_position_takes_its_default_distance)
{
    Bench b;
    b.host(kMicDistance, 3);
    b.pick(kMicPosition, labelOf(K, kMicPosition, 2));
    CHECK(b.model->value(kMicPosition) == 2 && b.model->value(kMicDistance) == 0);
    CHECK(b.plugin.count("begin " + std::string(paramInfo(kMicDistance).symbol)) == 1);
    // a microphone preset, saved here, is in the same menu and shown while it fits
    b.take(PE_EDIT_VALUE, kMicDistance, 2.5f);
    b.pick(kMicPosition, "Save as…", "Near the tail");
    CHECK(b.shown(kMicPosition) == "Near the tail");
    b.pick(kMicPosition, labelOf(K, kMicPosition, 1));
    CHECK(b.shown(kMicPosition) == labelOf(K, kMicPosition, 1));
    b.pick(kMicPosition, "Near the tail");
    CHECK(b.model->value(kMicPosition) == 2 && b.model->value(kMicDistance) == 2.5f);
}

TEST(an_old_choice_code_is_ignored)
{
    Bench b;
    const int32_t harp = b.choice(kInstrumentRow, committedCatalog().find("harp", K)->name);
    // the folders are scanned again while the menu is open: the harp is gone, then the click arrives
    const std::string only = b.dir + "/only";
    std::filesystem::create_directories(only);
    std::filesystem::copy(committedCatalog().find("grand_a", K)->dir, only + "/grand_a", std::filesystem::copy_options::recursive);
    b.catalog = std::make_shared<const Catalog>(Catalog::scan({ only }));
    b.model->idle(1);
    b.plugin.calls.clear();
    const std::string before = b.model->instrument().id;
    b.take(PE_EDIT_CHOICE, kInstrumentRow, 0, harp);
    b.take(PE_EDIT_CHOICE, kInstrumentRow, 0, 123456789);
    b.take(PE_EDIT_CHOICE, kInstrumentRow, 0, -5);
    b.take(PE_EDIT_CHOICE, kPresetRow, 0, harp); // another menu's
    CHECK(b.plugin.calls.empty() && b.model->instrument().id == before);
    // back again: the same code is the same harp
    b.catalog = committedShared();
    b.model->idle(2);
    b.take(PE_EDIT_CHOICE, kInstrumentRow, 0, harp);
    CHECK(b.model->instrument().id == "harp");
}

TEST(an_instrument_s_folder_and_a_scale_are_asked_for_and_checked)
{
    Bench b;
    b.pick(kInstrumentRow, "Open instrument folder…");
    CHECK(b.screen.browsed.size() == 1);
    b.take(PE_EDIT_FILE, kInstrumentRow); // none chosen
    CHECK(b.plugin.calls.empty() && b.screen.notes.empty());
    b.take(PE_EDIT_FILE, kInstrumentRow, 0, 0, (b.dir + "/instrument.json").c_str());
    CHECK(b.plugin.calls.empty() && b.screen.notes.back().rfind("Not an instrument|", 0) == 0);
    b.take(PE_EDIT_FILE, kInstrumentRow, 0, 0, (committedCatalog().find("trumpet", W)->dir + "/instrument.json").c_str());
    CHECK(b.plugin.calls.empty() && b.screen.notes.back().rfind("Not this plugin's|", 0) == 0);
    const std::string harp = committedCatalog().find("harp", K)->dir;
    b.take(PE_EDIT_FILE, kInstrumentRow, 0, 0, (harp + "/instrument.json").c_str());
    CHECK(b.plugin.count("state instrument=" + harp) == 1);
    // the Scala file: the temperament only once one is read
    const std::string scl = b.dir + "/five.scl";
    CHECK(tool::writeFile(scl, "! five.scl\nfive\n 5\n!\n240.0\n480.0\n720.0\n960.0\n2/1\n"));
    b.tab(kTabTuning);
    b.take(PE_EDIT_CHOICE, kTemperament, 0, (int32_t)pe_temperament_count());
    CHECK(b.screen.browsed.size() == 2 && b.plugin.calls.empty());
    b.take(PE_EDIT_FILE, kTemperament, 0, 0, (b.dir + "/none.scl").c_str());
    CHECK(b.plugin.calls.empty() && b.screen.notes.back().rfind("Not a scale|", 0) == 0);
    b.take(PE_EDIT_FILE, kTemperament, 0, 0, scl.c_str());
    CHECK(b.plugin.count("state scale_file=" + scl) == 1 && b.model->value(kTemperament) == (float)pe_temperament_count());
    CHECK(b.shown(kTemperament) == "five.scl");
}

// ---- MIDI learn, the morph, the standalone's audio

TEST(learn_ties_and_tells_the_dsp)
{
    Bench b;
    b.take(PE_EDIT_LEARN, kVolume, 0, b.choice(kVolume, "Learn MIDI", true));
    CHECK(b.plugin.count("begin " + std::string(diagInfo(kDiagLearnIn).symbol)) == 1 && b.model->snapshot().find(kVolume)->waiting);
    b.plugin.calls.clear();
    b.host(kDiagLearnedOut, (float)packLearned(0, 21));
    const Snapshot s = b.model->snapshot();
    CHECK(!s.find(kVolume)->waiting && std::string(s.find(kVolume)->tag) == "CC 21");
    CHECK(b.plugin.count(std::string(diagInfo(kDiagLearnIn).symbol) + "=0") == 1 && b.plugin.count(std::string(diagInfo(kDiagMapSeqIn).symbol) + "=1") == 1);
    CHECK(MidiMap::load(b.dir + "/map.txt", K).find(kVolume) != nullptr);
    b.host(kDiagLearnedOut, (float)packLearned(0, 22)); // nobody waits
    CHECK(MidiMap::load(b.dir + "/map.txt", K).ties().size() == 1);
    // the MIDI tab lists it; its × forgets it
    b.tab(kTabMidi);
    CHECK(b.shown(kItemTie + kVolume) == "CC 21 · channel 1");
    b.pick(kItemTie + kVolume, "×");
    CHECK(MidiMap::load(b.dir + "/map.txt", K).ties().empty() && b.model->snapshot().find(kItemTie + kVolume) == nullptr);
    b.pick(kItemTie + kTargetNext, "learn");
    CHECK(b.model->snapshot().find(kItemTie + kTargetNext)->waiting);
    b.host(kDiagLearnedOut, (float)packLearned(2, 30));
    CHECK(MidiMap::load(b.dir + "/map.txt", K).find(kTargetNext) != nullptr);
    b.take(PE_EDIT_VALUE, kItemTakeover, 1);
    b.take(PE_EDIT_VALUE, kItemProgramChange, 1);
    const MidiMap m = MidiMap::load(b.dir + "/map.txt", K);
    CHECK(m.softTakeover && m.programChange && m.ties().size() == 1);
}

TEST(escape_or_a_second_click_ends_the_wait)
{
    Bench b;
    const std::string off = std::string(diagInfo(kDiagLearnIn).symbol) + "=0";
    b.take(PE_EDIT_LEARN, kVolume, 0, b.choice(kVolume, "Learn MIDI", true));
    b.take(PE_EDIT_LEARN, kVolume, 0, -1); // Escape, or a press anywhere
    CHECK(b.plugin.count(off) == 1 && !b.model->snapshot().find(kVolume)->waiting);
    b.take(PE_EDIT_LEARN, kVolume, 0, -1);
    CHECK(b.plugin.count(off) == 1);
    b.tab(kTabMidi);
    b.pick(kItemTie + kTargetKnob, "learn");
    b.pick(kItemTie + kTargetKnob, "learning…");
    CHECK(b.plugin.count(off) == 1 && !b.model->snapshot().find(kItemTie + kTargetKnob)->waiting);
    // a wait this window did not begin (a saved session) ends too
    b.plugin.calls.clear();
    b.host(kDiagLearnIn, 5);
    CHECK(b.plugin.count(off) == 1);
}

TEST(an_unwritable_map_changes_nothing)
{
    Bench b;
    std::filesystem::create_directories(b.dir + "/map.txt"); // a folder in its place
    b.take(PE_EDIT_VALUE, kItemTakeover, 1);
    b.tab(kTabMidi);
    CHECK(b.model->snapshot().find(kItemTakeover)->value == 0);
    CHECK(b.plugin.starting(diagInfo(kDiagMapSeqIn).symbol) == 0 && b.screen.notes.size() == 1);
}

TEST(the_pad_offers_both_axes_to_learn)
{
    Bench b;
    b.instrument("grand_a");
    b.tab(kTabMorph);
    b.take(PE_EDIT_LEARN, kItemMorphPad, 0, b.choice(kItemMorphPad, "Morph Y: Learn MIDI", true));
    b.host(kDiagLearnedOut, (float)packLearned(0, 40));
    const MidiMap m = MidiMap::load(b.dir + "/map.txt", K);
    CHECK(m.find(kMorphY) != nullptr && m.find(kMorphX) == nullptr);
    CHECK(b.choice(kItemMorphPad, "Morph X: Learn MIDI", true) >= 0 && b.choice(kItemMorphPad, "Morph Y: Forget CC 40", true) >= 0);
}

TEST(a_partner_removed_moves_the_point)
{
    Bench b;
    b.instrument("grand_a");
    b.tab(kTabMorph);
    b.pick(kItemMorphAdd, committedCatalog().find("grand_b", K)->name);
    b.pick(kItemMorphAdd, committedCatalog().find("grand_c", K)->name);
    CHECK(b.plugin.count("state morph=grand_b,grand_c") == 1);
    CHECK(b.choice(kItemMorphAdd, committedCatalog().find("grand_b", K)->name) == -1 && b.choice(kItemMorphAdd, committedCatalog().find("harp", K)->name) == -1);
    b.pick(kItemMorphRow + 2, "↑");
    CHECK(b.plugin.count("state morph=grand_c,grand_b") == 1);
    // the pad's point: x, then y, held inside the polygon
    b.take(PE_EDIT_BEGIN, kMorphX);
    b.take(PE_EDIT_BEGIN, kMorphY);
    b.take(PE_EDIT_VALUE, kMorphX, 5);
    b.take(PE_EDIT_VALUE, kMorphY, -5);
    b.take(PE_EDIT_END, kMorphX);
    b.take(PE_EDIT_END, kMorphY);
    const Point2 inside = morphClamp(3, 5, -5);
    CHECK_NEAR(b.model->value(kMorphX), inside.x, 1e-5);
    CHECK_NEAR(b.model->value(kMorphY), inside.y, 1e-5);
    CHECK(b.plugin.count("begin morph_x") == b.plugin.count("end morph_x") && b.plugin.count("begin morph_y") == b.plugin.count("end morph_y"));
    b.pick(kItemMorphRow + 1, "×");
    CHECK(b.plugin.count("state morph=grand_b") == 2); // added first, then left
    const Point2 there = morphPointAfter(2, 1, inside);
    CHECK_NEAR(b.model->value(kMorphX), there.x, 1e-5);
    CHECK_NEAR(b.model->value(kMorphY), there.y, 1e-5);
    CHECK(b.model->snapshot().scene.morph_count == 2);
}

TEST(the_audio_rows_need_a_native_backend)
{
    setStandaloneAudioBackend({});
    Bench b(K, true);
    b.tab(kTabMidi);
    CHECK(b.model->snapshot().find(kItemAudioEngine) == nullptr);
    StandaloneAudioBackend a;
    std::string engine = "One";
    uint32_t frames = 256;
    a.getEngines = [] { return std::vector<std::string> { "One", "Two", "Broken" }; };
    a.getCurrentEngine = [&] { return engine; };
    a.selectEngine = [&](const std::string& e, std::string* err) {
        if (e == "Broken") {
            *err = "no such driver";
            return false;
        }
        engine = e;
        return true;
    };
    a.getDevices = [] { return std::vector<std::string> { "Speakers" }; };
    a.getCurrentDevice = [] { return std::string("Speakers"); };
    a.getBufferSize = [&] { return frames; };
    a.selectBufferSize = [&](uint32_t f) { frames = f; return true; };
    setStandaloneAudioBackend(a);
    b.model->idle(1);
    CHECK(b.shown(kItemAudioEngine) == "One" && b.shown(kItemAudioDevice) == "Speakers");
    b.pick(kItemAudioEngine, "Two");
    CHECK(b.shown(kItemAudioEngine) == "Two");
    b.pick(kItemAudioEngine, "Broken");
    CHECK(engine == "Two" && b.screen.notes.back() == "Audio engine|no such driver|" + std::to_string(kItemAudioEngine));
    b.pick(kItemBuffer, "512");
    CHECK(frames == 512);
    setStandaloneAudioBackend({});
}

TEST(closing_ends_everything_once)
{
    Bench b;
    b.take(PE_EDIT_BEGIN, kVolume);
    b.take(PE_EDIT_VALUE, kVolume, -5);
    b.take(PE_EDIT_BEGIN, kDiagPedalIn);
    b.take(PE_EDIT_VALUE, kDiagPedalIn, 0.7f);
    b.take(PE_EDIT_VALUE, kDiagSoftIn, 1); // let go, still down
    b.take(PE_EDIT_LEARN, kVolume, 0, b.choice(kVolume, "Learn MIDI", true));
    b.take(PE_EDIT_NOTE, 60, 90);
    b.take(PE_EDIT_NOTE, 64, 90);
    b.take(PE_EDIT_NOTE, 64, 0);
    b.plugin.calls.clear();
    b.model->close();
    const std::string pedal = diagInfo(kDiagPedalIn).symbol, soft = diagInfo(kDiagSoftIn).symbol, wait = diagInfo(kDiagLearnIn).symbol;
    CHECK(b.plugin.count("end volume") == 1 && b.plugin.count("begin volume") == 0);
    CHECK(b.plugin.count(pedal + "=0") == 1 && b.plugin.count("end " + pedal) == 1 && b.plugin.count("begin " + pedal) == 0);
    CHECK(b.plugin.at(pedal + "=0") < b.plugin.at("end " + pedal));
    CHECK(b.plugin.count(soft + "=0") == 1 && b.plugin.count("begin " + soft) == 1 && b.plugin.count("end " + soft) == 1);
    CHECK(b.plugin.count(wait + "=0") == 1 && b.plugin.count("note 60 0") == 1 && b.plugin.count("note 64 0") == 0);
    const size_t n = b.plugin.calls.size();
    b.model->close();
    b.take(PE_EDIT_VALUE, kVolume, -1); // too late
    b.model->idle(9);
    CHECK(b.plugin.calls.size() == n);
}

TEST(panic_flips_and_the_original_felt_toggles)
{
    Bench b;
    const std::string panic = diagInfo(kDiagPanicIn).symbol, original = diagInfo(kDiagFeltOriginalIn).symbol;
    b.take(PE_EDIT_PRESS, kDiagPanicIn);
    b.take(PE_EDIT_PRESS, kDiagPanicIn);
    CHECK(b.plugin.count(panic + "=1") == 1 && b.plugin.count(panic + "=0") == 1);
    b.take(PE_EDIT_PRESS, kItemFeltOriginal);
    CHECK(b.plugin.count(original + "=1") == 1 && b.model->snapshot().scene.felt_original);
    b.host(kDiagFeltOriginalOut, 0);
    CHECK(!b.model->snapshot().scene.felt_original);
    b.take(PE_EDIT_PRESS, kItemDetail);
    CHECK(b.model->snapshot().scene.tab == kTabExtras);
    b.take(PE_EDIT_STATE, 0, 0, 0, "felt=0:60:+2");
    CHECK(b.plugin.count("state felt=" + std::string(b.model->snapshot().scene.felt)) == 1);
    b.take(PE_EDIT_STATE, 0, 0, 0, "instrument=harp"); // not the window's to set
    CHECK(b.plugin.starting("state instrument") == 0);
}

TEST(the_diagnostics_keep_their_ranges)
{
    Bench b;
    b.take(PE_EDIT_DIAG, PE_DIAG_LEVEL, 99);
    b.take(PE_EDIT_DIAG, PE_DIAG_VIEW, -4);
    b.take(PE_EDIT_DIAG, PE_DIAG_FLOOR, NAN);
    b.take(PE_EDIT_DIAG, 77, 1);
    const PeScene s = b.model->snapshot().scene;
    const UiState d;
    CHECK(s.diag == 0 && s.view == 0 && s.floor_db == d.floorDb);
    // a span far from the last: its two ends together
    for (const auto& [lo, hi] : { std::pair { 20.0f, 200.0f }, std::pair { 1000.0f, 10000.0f } }) {
        b.take(PE_EDIT_DIAG, PE_DIAG_LO, lo);
        b.take(PE_EDIT_DIAG, PE_DIAG_HI, hi);
        const PeScene n = b.model->snapshot().scene;
        CHECK(n.lo == lo && n.hi == hi);
    }
    b.model->idle(1);
    CHECK(b.plugin.starting("state ui=") == 1);
}

// ---- the window's items against the recorded table (visibility.txt)

TEST(the_items_are_the_table_s_rows)
{
    for (const PluginKind k : { K, W }) {
        Bench b(k);
        size_t wrong = 0;
        for (const InstrumentEntry* e : committedCatalog().menu(k)) {
            b.instrument(e->id.c_str());
            for (uint32_t mic = 0; mic < 6; ++mic)
                for (uint32_t prep = 0; prep < 6; ++prep) {
                    b.host(kMicPosition, (float)mic);
                    if (hasPort(k, kPrepMode))
                        b.host(kPrepMode, (float)prep);
                    else if (prep > 0)
                        continue;
                    std::set<uint32_t> shown;
                    bool pad = false; // Morph X and Y: never rows
                    for (const Tab t : tabOrder()) {
                        b.model->take({ PE_EDIT_TAB, t, 0, 0, "" });
                        const Snapshot s = b.model->snapshot();
                        if (s.scene.tab != t)
                            continue;
                        for (const PeItem& i : s.items) {
                            if (i.id < kParamCount) {
                                shown.insert(i.id);
                                wrong += std::strcmp(i.name, displayName(i.id, *e)) != 0 || std::strcmp(i.tip, displayDescription(i.id, *e)) != 0;
                            }
                            pad = pad || i.id == kItemMorphPad;
                        }
                    }
                    UiContext c { e, mic, hasPort(k, kPrepMode) ? prep : 0 };
                    c.plugin = k;
                    wrong += pad != tabShown(kTabMorph, c);
                    for (uint32_t i = 0; i < kParamCount; ++i)
                        if ((shown.count(i) != 0) != paramVisible(i, c)) {
                            if (++wrong <= 10)
                                std::printf("  %s mic %u prep %u: %s %s\n", e->id.c_str(), mic, prep, paramInfo(i).symbol, shown.count(i) ? "shown" : "missing");
                        }
                }
        }
        CHECK(wrong == 0);
    }
}

#ifdef PE_HAS_WINDOW
TEST(the_two_sides_agree_on_the_structs)
{
    const size_t here[] = { sizeof(PeChoice), sizeof(PeItem), sizeof(PeScene), sizeof(PeIds), sizeof(PeEdit), sizeof(PeWindowSetup) };
    size_t there[6] = {};
    CHECK(pe_window_struct_sizes(there, 6) == 6);
    for (int i = 0; i < 6; ++i)
        CHECK(here[i] == there[i]);
}
#endif
