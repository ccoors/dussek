// What the plugins' windows show of every instrument, for the window crate's tests (plugin/window/src/spoken.rs loads this
// library): the real items and scenes, from the window's model.
#include "Catalog.hpp"
#include "SharedRegion.hpp"
#include "WindowModel.hpp"
#include "ui/Format.hpp"

#include <cstdio>
#include <filesystem>

using namespace pe;

namespace {

struct Owner final : host::WindowOwner {
    void editParameter(uint32_t, bool) override { }
    void setParameterValue(uint32_t, float) override { }
    void setState(const char*, const char*) override { }
    void sendNote(uint8_t, uint8_t, uint8_t) override { }
    bool requestSize(host::WindowSize) override { return true; }
    double sampleRate() const override { return 48000; }
    std::string resources() const override { return {}; }
    void idle() override { }
};

struct Port final : WindowPort {
    void note(const std::string&, const std::string&, uint32_t, uint32_t) override { }
    void copy(const std::string&) override { }
    void browse(uint32_t, const std::string&, const std::string&) override { }
    void zoomed(int) override { }
    uintptr_t handle() const override { return 0; }
};

CatalogPtr catalog()
{
    static const CatalogPtr c = std::make_shared<Catalog>(Catalog::scan({ PE_INSTRUMENTS_DIR }));
    return c;
}

struct Shown {
    PluginKind kind;
    const InstrumentEntry* entry;
};

const std::vector<Shown>& all()
{
    static const std::vector<Shown> v = [] {
        std::vector<Shown> s;
        for (const PluginKind k : { PluginKind::Keys, PluginKind::Winds })
            for (const InstrumentEntry* e : catalog()->menu(k))
                s.push_back({ k, e });
        return s;
    }();
    return v;
}

struct Window {
    std::string dir = (std::filesystem::temp_directory_path() / ("pe-fixture-" + std::to_string(SharedRegion::randomToken()))).generic_string();
    Owner owner;
    Port port;
    std::unique_ptr<WindowModel> model;
    Snapshot shown;

    explicit Window(const Shown& s)
    {
        std::filesystem::create_directories(dir);
        ModelSetup m;
        m.kind = s.kind;
        m.standalone = true; // it has the most rows
        m.config = dir;
        m.presets = dir + "/presets";
        m.midiMap = dir + "/map.txt";
        m.catalog = catalog;
        model = std::make_unique<WindowModel>(owner, port, m);
        model->stateChanged("instrument", s.entry->id.c_str());
        for (const Shown& other : all())
            if (other.kind == s.kind && other.entry != s.entry) { // a partner to morph with, where one can be
                model->stateChanged("morph", other.entry->id.c_str());
                break;
            }
    }
    ~Window()
    {
        model.reset();
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::unique_ptr<Window> gWindow;

} // namespace

#define SHOWN extern "C" __attribute__((visibility("default")))

SHOWN uint32_t pe_fixture_count() { return (uint32_t)all().size(); }

/// the instrument's name; its window's tabs are pe_fixture_show's
SHOWN const char* pe_fixture_open(uint32_t i)
{
    gWindow = std::make_unique<Window>(all()[i]);
    return all()[i].entry->name.c_str();
}

/// what a tab shows, until the next call
SHOWN const PeItem* pe_fixture_show(uint32_t tab, uint32_t* count, const PeScene** scene)
{
    gWindow->model->take({ PE_EDIT_TAB, tab, 0, 0, "" });
    gWindow->shown = gWindow->model->snapshot();
    *count = (uint32_t)gWindow->shown.items.size();
    *scene = &gWindow->shown.scene;
    return gWindow->shown.items.data();
}

SHOWN PeIds pe_fixture_ids() { return WindowModel::ids(); }

SHOWN void pe_fixture_format(uint32_t id, float value, char* out, size_t size)
{
    std::snprintf(out, size, "%s", id < kParamCount ? formatValue(id, value).c_str() : "");
}
