// The shipped presets as the AudioUnit offers them to clap-wrapper (clap.preset-discovery and clap.preset-load, in the
// AudioUnit only): asked as the wrapper asks, each loaded into an instance and looked for in its session. Prints the names in
// order; exit 1 on any failure. ClapPlugin.cpp is compiled in, so this runs on every system.
#include <clap/clap.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

extern "C" const clap_plugin_entry_t clap_entry;

namespace {
using Found = std::vector<std::pair<std::string, std::string>>; // name, key
[[noreturn]] void fail(const std::string& what)
{
    std::fprintf(stderr, "presets: %s\n", what.c_str());
    std::exit(1);
}
} // namespace

int main()
{
    clap_entry.init("");
    const auto* const plugins = (const clap_plugin_factory_t*)clap_entry.get_factory(CLAP_PLUGIN_FACTORY_ID);
    const std::string id = plugins->get_plugin_descriptor(plugins, 0)->id;
    const auto* const f = (const clap_preset_discovery_factory_t*)clap_entry.get_factory(CLAP_PRESET_DISCOVERY_FACTORY_ID);
    if (f == nullptr || f->count(f) != 1)
        fail("no provider");

    bool inside = false;
    const clap_preset_discovery_indexer_t indexer = { CLAP_VERSION, "presets", "", "", "1", &inside,
        [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_filetype_t*) { return true; },
        [](const clap_preset_discovery_indexer_t* i, const clap_preset_discovery_location_t* l) {
            return *(bool*)i->indexer_data = l->kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN && l->location == nullptr;
        },
        [](const clap_preset_discovery_indexer_t*, const clap_preset_discovery_soundpack_t*) { return true; },
        [](const clap_preset_discovery_indexer_t*, const char*) -> const void* { return nullptr; } };
    const auto* const provider = f->create(f, &indexer, f->get_descriptor(f, 0)->id);
    if (provider == nullptr || !provider->init(provider) || !inside)
        fail("the provider names no place");

    struct Heard {
        Found found;
        std::string plugin;
    } heard;
    using R = clap_preset_discovery_metadata_receiver_t;
    R to {};
    to.receiver_data = &heard;
    to.on_error = [](const R*, int32_t, const char* m) { fail(m); };
    to.begin_preset = [](const R* r, const char* name, const char* key) { ((Heard*)r->receiver_data)->found.emplace_back(name, key); return true; };
    to.add_plugin_id = [](const R* r, const clap_universal_plugin_id_t* i) { ((Heard*)r->receiver_data)->plugin = std::string(i->abi) + ":" + i->id; };
    to.set_flags = [](const R*, uint32_t) {};
    if (!provider->get_metadata(provider, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, &to) || heard.found.empty() || heard.plugin != "clap:" + id)
        fail("no presets for " + id);
    provider->destroy(provider);

    const clap_host_t host = { CLAP_VERSION, nullptr, "presets", "", "", "1", [](const clap_host_t*, const char*) -> const void* { return nullptr; },
        [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) {} };
    const clap_plugin_t* const p = plugins->create_plugin(plugins, &host, id.c_str());
    p->init(p);
    const auto* const load = (const clap_plugin_preset_load_t*)p->get_extension(p, CLAP_EXT_PRESET_LOAD);
    const auto* const state = (const clap_plugin_state_t*)p->get_extension(p, CLAP_EXT_STATE);
    if (load == nullptr || load->from_location(p, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, "9999")
        || load->from_location(p, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, nullptr) || load->from_location(p, CLAP_PRESET_DISCOVERY_LOCATION_FILE, "x", "0000"))
        fail("a preset that is not there is loaded");
    std::string last;
    for (size_t i = 0; i < heard.found.size(); ++i) {
        const auto& [name, key] = heard.found[i];
        if (key <= last)
            fail("the wrapper would sort " + name + " elsewhere");
        last = key;
        std::string session;
        const clap_ostream_t out = { &session, [](const clap_ostream_t* s, const void* b, uint64_t n) { ((std::string*)s->ctx)->append((const char*)b, (size_t)n); return (int64_t)n; } };
        if (!load->from_location(p, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key.c_str()) || !state->save(p, &out)
            || session.find("__dpf_program__" + std::string(1, '\0') + std::to_string(i) + '\0') != 0)
            fail(name + " is not in the session");
        std::printf("%s\n", name.c_str());
    }
    p->destroy(p);
    clap_entry.deinit();
    return 0;
}
