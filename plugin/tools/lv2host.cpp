// Offline LV2 host for the plugin's tests beside lv2render (which plays and saves): what a careless host does, and
// a host with a window.
//
//   lv2host <URI> --hostile
//   lv2host <URI> --window <prefix> --click x,y [--load state.ttl]
//
// --hostile: each case in a process of its own; one line each, exit 1 if any failed.
// --window (X11): opens the plugin's window, clicks at x,y (a control's place), loads the state, resizes, closes and
//   opens it again, shows it without a host's window; what it saw goes to stdout, pictures to <prefix>-*.ppm.
// LV2_PATH names the bundles' folder. Built where lilv is (plugin/CMakeLists.txt).
#include "hostcommon.hpp"
#ifdef PE_HOST_X11
#include "x11window.hpp"
#endif

#include <lilv/lilv.h>
#include <lv2/atom/atom.h>
#include <lv2/atom/util.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/parameters/parameters.h>
#include <lv2/patch/patch.h>
#include <lv2/state/state.h>
#include <lv2/ui/ui.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>

#include <chrono>
#include <dlfcn.h>
#include <functional>
#include <map>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace pe::tool;

namespace {

[[noreturn]] void fail(const std::string& why)
{
    std::fprintf(stderr, "lv2host: %s\n", why.c_str());
    std::exit(1);
}

std::vector<std::string>& uris()
{
    static std::vector<std::string> u;
    return u;
}
LV2_URID mapped(const char* uri)
{
    auto& u = uris();
    if (u.empty())
        u.reserve(4096); // unmap's pointers stay
    const auto at = std::find(u.begin(), u.end(), uri);
    if (at == u.end())
        u.push_back(uri);
    return (LV2_URID)((size_t)(std::find(u.begin(), u.end(), uri) - u.begin()) + 1);
}
LV2_URID_Map gMap = { nullptr, [](LV2_URID_Map_Handle, const char* uri) { return mapped(uri); } };
LV2_URID_Unmap gUnmap = { nullptr, [](LV2_URID_Unmap_Handle, LV2_URID id) { return id >= 1 && id <= uris().size() ? uris()[id - 1].c_str() : nullptr; } };

struct ChangeRequest { // http://kx.studio/ns/lv2ext/control-input-port-change-request
    void* handle;
    int (*request)(void* handle, uint32_t port, float value);
};

constexpr uint32_t kBlock = 256, kEvents = 8192;
const char* const kKeyValue = "urn:distrho:KeyValueState";

struct World {
    LilvWorld* w = lilv_world_new();
    const LilvPlugin* plugin = nullptr;
    explicit World(const char* uri)
    {
        lilv_world_load_all(w);
        LilvNode* const n = lilv_new_uri(w, uri);
        plugin = lilv_plugins_get_by_uri(lilv_world_get_all_plugins(w), n);
        if (plugin == nullptr)
            fail(std::string("no plugin ") + uri + " (LV2_PATH?)");
    }
    bool is(const LilvPort* p, const char* what) const { return lilv_port_is_a(plugin, p, lilv_new_uri(w, what)); }
};

struct Instance {
    World& world;
    LilvInstance* inst = nullptr;
    LV2_Handle h = nullptr;
    const LV2_Descriptor* desc = nullptr;
    std::vector<std::string> symbols;
    std::vector<float> controls;
    std::vector<bool> output;
    uint32_t eventsIn = 0, eventsOut = 0;
    std::vector<uint32_t> audioIn, audioOut;
    std::vector<float> buffers[4];
    alignas(16) uint8_t in[kEvents] = {}, out[kEvents] = {};
    std::vector<std::vector<uint8_t>> atoms, work; // for the next block; for the worker
    std::map<uint32_t, float> asked;               // the plugin's change requests since they were last looked at
    bool lazy = false;                             // the worker takes nothing

    int32_t length = (int32_t)kBlock;
    float rate = 48000;
    LV2_Options_Option options[3] = { { LV2_OPTIONS_INSTANCE, 0, mapped(LV2_BUF_SIZE__maxBlockLength), 4, mapped(LV2_ATOM__Int), &length },
        { LV2_OPTIONS_INSTANCE, 0, mapped(LV2_PARAMETERS__sampleRate), 4, mapped(LV2_ATOM__Float), &rate }, {} };
    LV2_Worker_Schedule schedule = { this, [](LV2_Worker_Schedule_Handle s, uint32_t n, const void* data) {
                                        auto& self = *(Instance*)s;
                                        if (self.lazy)
                                            return LV2_WORKER_ERR_NO_SPACE;
                                        self.work.emplace_back((const uint8_t*)data, (const uint8_t*)data + n);
                                        return LV2_WORKER_SUCCESS;
                                    } };
    ChangeRequest change = { this, [](void* s, uint32_t port, float v) {
                                auto& self = *(Instance*)s;
                                self.controls[port] = self.asked[port] = v;
                                return 0;
                            } };
    LV2_Feature fMap = { LV2_URID__map, &gMap }, fUnmap = { LV2_URID__unmap, &gUnmap }, fOptions = { LV2_OPTIONS__options, options },
                fWorker = { LV2_WORKER__schedule, &schedule }, fChange = { "http://kx.studio/ns/lv2ext/control-input-port-change-request", &change },
                fBounded = { LV2_BUF_SIZE__boundedBlockLength, nullptr };

    explicit Instance(World& wo, bool bare = false) : world(wo)
    {
        const LV2_Feature* const all[] = { &fMap, &fUnmap, &fOptions, &fWorker, &fChange, &fBounded, nullptr };
        const LV2_Feature* const few[] = { &fMap, &fOptions, &fWorker, nullptr };
        if (bare)
            options[0] = {}; // no lengths, no rate
        inst = lilv_plugin_instantiate(world.plugin, rate, bare ? few : all);
        if (inst == nullptr)
            fail("no instance");
        h = lilv_instance_get_handle(inst);
        desc = lilv_instance_get_descriptor(inst);
        const uint32_t n = lilv_plugin_get_num_ports(world.plugin);
        controls.resize(n);
        output.resize(n);
        for (auto& b : buffers)
            b.resize(kBlock);
        for (uint32_t i = 0; i < n; ++i) {
            const LilvPort* const p = lilv_plugin_get_port_by_index(world.plugin, i);
            symbols.push_back(lilv_node_as_string(lilv_port_get_symbol(world.plugin, p)));
            output[i] = world.is(p, LILV_URI_OUTPUT_PORT);
            if (world.is(p, LILV_URI_AUDIO_PORT))
                (output[i] ? audioOut : audioIn).push_back(i);
            else if (world.is(p, LILV_URI_ATOM_PORT))
                (output[i] ? eventsOut : eventsIn) = i;
            else {
                LilvNode* def = nullptr;
                lilv_port_get_range(world.plugin, p, &def, nullptr, nullptr);
                controls[i] = def != nullptr ? lilv_node_as_float(def) : 0;
                desc->connect_port(h, i, &controls[i]);
            }
        }
        for (size_t i = 0; i < audioIn.size(); ++i)
            desc->connect_port(h, audioIn[i], buffers[i].data());
        for (size_t i = 0; i < audioOut.size(); ++i)
            desc->connect_port(h, audioOut[i], buffers[2 + i].data());
        desc->connect_port(h, eventsIn, in);
        desc->connect_port(h, eventsOut, out);
    }
    ~Instance() { lilv_instance_free(inst); }

    static std::vector<uint8_t> atom(const char* type, const void* body, size_t size)
    {
        std::vector<uint8_t> a(sizeof(LV2_Atom) + size);
        const LV2_Atom head = { (uint32_t)size, mapped(type) };
        std::memcpy(a.data(), &head, sizeof(head));
        std::memcpy(a.data() + sizeof(head), body, size);
        return a;
    }
    void midi(uint8_t a, uint8_t b, uint8_t c)
    {
        const uint8_t m[3] = { a, b, c };
        atoms.push_back(atom(LV2_MIDI__MidiEvent, m, 3));
    }
    /// one block; the worker's part after it
    void block(uint32_t frames = kBlock)
    {
        auto* const s = (LV2_Atom_Sequence*)in;
        s->atom = { sizeof(LV2_Atom_Sequence_Body), mapped(LV2_ATOM__Sequence) };
        s->body = {};
        for (const auto& a : atoms) {
            const uint32_t need = lv2_atom_pad_size((uint32_t)(sizeof(LV2_Atom_Event) - sizeof(LV2_Atom) + a.size()));
            if (sizeof(LV2_Atom) + s->atom.size + need > kEvents)
                break;
            auto* const e = (LV2_Atom_Event*)(in + sizeof(LV2_Atom) + s->atom.size);
            e->time.frames = 0;
            std::memcpy(&e->body, a.data(), a.size());
            s->atom.size += need;
        }
        atoms.clear();
        *(LV2_Atom*)out = { kEvents - (uint32_t)sizeof(LV2_Atom), mapped(LV2_ATOM__Chunk) };
        desc->run(h, frames);
        worked();
    }
    void worked()
    {
        const auto* const w = (const LV2_Worker_Interface*)desc->extension_data(LV2_WORKER__interface);
        for (const auto& a : work)
            w->work(h, [](LV2_Worker_Respond_Handle, uint32_t, const void*) { return LV2_WORKER_SUCCESS; }, this, (uint32_t)a.size(), a.data());
        work.clear();
    }
    uint32_t port(const std::string& symbol) const
    {
        const auto at = std::find(symbols.begin(), symbols.end(), symbol);
        return at == symbols.end() ? UINT32_MAX : (uint32_t)(at - symbols.begin());
    }
    void load(const char* path)
    {
        LilvState* const st = lilv_state_new_from_file(world.w, &gMap, nullptr, path);
        if (st == nullptr)
            fail(std::string("cannot read ") + path);
        const LV2_Feature* const f[] = { &fMap, &fUnmap, nullptr };
        lilv_state_restore(st, inst, [](const char* symbol, void* s, const void* v, uint32_t, uint32_t type) {
            auto& self = *(Instance*)s;
            if (const uint32_t i = self.port(symbol); i != UINT32_MAX)
                self.controls[i] = type == mapped(LV2_ATOM__Int) ? (float)*(const int32_t*)v : *(const float*)v;
        }, this, 0, f);
        lilv_state_free(st);
    }
    /// the first instrument chosen and loaded, which writes a state by itself
    std::map<std::string, std::string> settled()
    {
        for (int n = 0; n < 2000 && states()["urn:distrho:instrument"].empty(); ++n) {
            block();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return states();
    }
    /// the states it saves, by key
    std::map<std::string, std::string> states()
    {
        std::map<std::string, std::string> m;
        const LV2_Feature* const none[] = { nullptr };
        ((const LV2_State_Interface*)desc->extension_data(LV2_STATE__interface))->save(h, [](LV2_State_Handle to, uint32_t key, const void* v, size_t n, uint32_t, uint32_t) {
            (*(std::map<std::string, std::string>*)to)[gUnmap.unmap(nullptr, key)] = std::string((const char*)v, strnlen((const char*)v, n));
            return LV2_STATE_SUCCESS;
        }, &m, 0, none);
        return m;
    }
};

// ---- a careless host

/// `n` bytes that end where the readable memory does
uint8_t* atTheEdge(const std::vector<uint8_t>& bytes)
{
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    auto* const m = (uint8_t*)mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mprotect(m + page, page, PROT_NONE);
    uint8_t* const at = m + page - bytes.size();
    std::memcpy(at, bytes.data(), bytes.size());
    return at;
}

/// true: as it should be
using Case = std::function<bool(World&)>;

const std::vector<std::pair<const char*, Case>>& cases()
{
    static const std::vector<std::pair<const char*, Case>> c = {
        { "a host with the required features alone", [](World& w) {
             Instance i(w, true);
             lilv_instance_activate(i.inst);
             i.midi(0x90, 60, 100);
             for (int n = 0; n < 50; ++n)
                 i.block();
             return i.states().size() >= 6;
         } },
        { "a missing required feature", [](World& w) {
             const LV2_Feature* const none[] = { nullptr };
             return lilv_plugin_instantiate(w.plugin, 48000, none) == nullptr;
         } },
        { "no frames, no audio buffers", [](World& w) {
             Instance i(w);
             for (const auto* ports : { &i.audioIn, &i.audioOut })
                 for (const uint32_t p : *ports)
                     i.desc->connect_port(i.h, p, nullptr);
             lilv_instance_activate(i.inst);
             i.block(0);
             return true;
         } },
        { "event ports that are not connected", [](World& w) {
             Instance i(w);
             i.desc->connect_port(i.h, i.eventsIn, nullptr);
             i.desc->connect_port(i.h, i.eventsOut, nullptr);
             lilv_instance_activate(i.inst);
             i.desc->run(i.h, kBlock);
             return true;
         } },
        { "a port that does not exist", [](World& w) {
             Instance i(w);
             float x = 0;
             i.desc->connect_port(i.h, 5000, &x);
             i.block();
             return true;
         } },
        { "event buffers of every small size", [](World& w) {
             Instance i(w);
             lilv_instance_activate(i.inst);
             for (uint32_t size = 0; size < 700; size += 4) {
                 i.atoms.push_back(Instance::atom(kKeyValue, "__dpf_ui_data__\0", 17)); // the window asks for all states
                 i.block();
                 std::memset(i.out, 0xA5, kEvents);
                 *(LV2_Atom*)i.out = { size, mapped(LV2_ATOM__Chunk) };
                 auto* const s = (LV2_Atom_Sequence*)i.in;
                 s->atom = { sizeof(LV2_Atom_Sequence_Body), mapped(LV2_ATOM__Sequence) };
                 i.desc->run(i.h, kBlock);
                 for (uint32_t k = sizeof(LV2_Atom) + size; k < kEvents; ++k)
                     if (i.out[k] != 0xA5) {
                         std::fprintf(stderr, "a buffer of %u bytes is written past its end\n", size);
                         return false;
                     }
             }
             return true;
         } },
        { "odd events", [](World& w) {
             Instance i(w);
             lilv_instance_activate(i.inst);
             const auto before = i.settled();
             const std::vector<uint8_t> sysex(300, 0x55);
             i.atoms.push_back(Instance::atom(LV2_MIDI__MidiEvent, sysex.data(), sysex.size()));
             i.atoms.push_back(Instance::atom(LV2_MIDI__MidiEvent, sysex.data(), 0));
             i.atoms.push_back(Instance::atom(kKeyValue, "", 0));
             i.atoms.push_back(Instance::atom(kKeyValue, "instrument", 10)); // neither ended nor a value
             i.atoms.push_back(Instance::atom(kKeyValue, "no_such_key\0x\0", 14));
             i.atoms.push_back(Instance::atom(LV2_ATOM__Object, sysex.data(), 4));
             i.atoms.push_back(Instance::atom(LV2_ATOM__Object, std::vector<uint8_t>(8).data(), 8));
             i.block();
             for (int n = 0; n < 900; ++n)
                 i.midi(0xB0, 119, (uint8_t)(n % 128));
             i.block();
             return i.states() == before;
         } },
        { "a worker given cut-off messages", [](World& w) {
             Instance i(w);
             const auto before = i.settled();
             const auto* const wi = (const LV2_Worker_Interface*)i.desc->extension_data(LV2_WORKER__interface);
             for (const auto& a : { Instance::atom(kKeyValue, "instrument", 10), Instance::atom(kKeyValue, "felt\0abc", 8), Instance::atom(kKeyValue, "", 0),
                      Instance::atom(LV2_ATOM__Object, "\0\0\0\0", 4), std::vector<uint8_t>(4) })
                 wi->work(i.h, nullptr, nullptr, (uint32_t)a.size(), atTheEdge(a));
             return i.states() == before;
         } },
        { "a worker that takes nothing for a while", [](World& w) {
             Instance i(w);
             lilv_instance_activate(i.inst);
             i.lazy = true;
             i.atoms.push_back(Instance::atom(kKeyValue, "__dpf_ui_data__\0", 17));
             i.block();
             i.lazy = false;
             for (int n = 0; n < 5; ++n) {
                 i.block();
                 LV2_ATOM_SEQUENCE_FOREACH ((LV2_Atom_Sequence*)i.out, e)
                     return true; // the window gets its states all the same
             }
             return false;
         } },
        { "a state of wrong types and cut-off texts", [](World& w) {
             Instance i(w);
             const auto before = i.settled();
             const LV2_Feature* const none[] = { nullptr };
             const auto* const st = (const LV2_State_Interface*)i.desc->extension_data(LV2_STATE__interface);
             static int round;
             bool kept = true;
             for (round = 0; round < 4; ++round) {
                 st->restore(i.h, [](LV2_State_Handle, uint32_t, size_t* size, uint32_t* type, uint32_t*) -> const void* {
                     static uint8_t* const text = atTheEdge({ 'g', 'r', 'a', 'n', 'd' });
                     *size = round == 3 ? 0 : 5;
                     *type = mapped(round == 0 ? LV2_ATOM__Int : round == 1 ? LV2_ATOM__String : LV2_ATOM__Path);
                     return round == 2 ? nullptr : text;
                 }, nullptr, 0, none);
                 kept = kept && (round != 0 || i.states() == before);
             }
             return kept;
         } },
        { "a tuning file from the host, and sessions with and without one", [](World& w) {
             Instance i(w);
             lilv_instance_activate(i.inst);
             const std::string uri = lilv_node_as_uri(lilv_plugin_get_uri(w.plugin)), file = "/nowhere/a scale.scl";
             const auto path = [&]() -> std::string { auto s = i.settled(); return s.count(uri + "#scale_file") != 0 ? s[uri + "#scale_file"] : "none"; };
             if (path() != "none")
                 return false;
             std::vector<uint32_t> set = { 0, mapped(LV2_PATCH__Set), mapped(LV2_PATCH__property), 0, 4, mapped(LV2_ATOM__URID), mapped((uri + "#scale_file").c_str()), 0,
                 mapped(LV2_PATCH__value), 0, (uint32_t)file.size() + 1, mapped(LV2_ATOM__Path) };
             set.resize(set.size() + (file.size() + 8) / 8 * 2);
             std::memcpy(&set[12], file.c_str(), file.size());
             i.atoms.push_back(Instance::atom(LV2_ATOM__Object, set.data(), set.size() * 4));
             i.block();
             if (path() != file)
                 return false;
             static std::map<uint32_t, std::string> given;
             given = { { mapped("urn:distrho:_state_version"), "1" } };
             static uint32_t type;
             static uint32_t key;
             key = mapped((uri + "#scale_file").c_str());
             type = mapped(LV2_ATOM__Path);
             const auto restored = [&] {
                 const LV2_Feature* const none[] = { nullptr };
                 ((const LV2_State_Interface*)i.desc->extension_data(LV2_STATE__interface))->restore(i.h, [](LV2_State_Handle, uint32_t k, size_t* n, uint32_t* t, uint32_t*) -> const void* {
                     if (given.count(k) == 0)
                         return nullptr;
                     *n = given[k].size() + 1;
                     *t = k == key ? type : mapped(LV2_ATOM__String);
                     return given[k].c_str();
                 }, nullptr, 0, none);
                 return path();
             };
             bool good = restored() == "none"; // a session of ours that names no file
             given[key] = file;
             good = good && restored() == file;
             type = mapped(LV2_ATOM__String); // a preset: a text, empty; the player's file stays
             given[key] = "";
             good = good && restored() == file;
             type = mapped(LV2_ATOM__Path); // 0.6.0's session without one: lilv gives the session's own file
             given[key] = "/a/session/state.ttl";
             return good && restored() == "none";
         } },
        { "a store that refuses", [](World& w) {
             Instance i(w);
             const LV2_Feature* const none[] = { nullptr };
             return ((const LV2_State_Interface*)i.desc->extension_data(LV2_STATE__interface))->save(i.h,
                        [](LV2_State_Handle, uint32_t, const void*, size_t, uint32_t, uint32_t) { return LV2_STATE_ERR_UNKNOWN; }, nullptr, 0, none) != LV2_STATE_SUCCESS;
         } },
        { "programs and options that do not exist", [](World& w) {
             Instance i(w);
             struct Programs { const void* (*get)(LV2_Handle, uint32_t); void (*select)(LV2_Handle, uint32_t, uint32_t); };
             const auto* const p = (const Programs*)i.desc->extension_data("http://kxstudio.sf.net/ns/lv2ext/programs#Interface");
             p->select(i.h, 0, 5000);
             p->select(i.h, 0xFFFFFFFF, 0xFFFFFFFF);
             const auto* const o = (const LV2_Options_Interface*)i.desc->extension_data(LV2_OPTIONS__interface);
             float wrong = 3;
             const LV2_Options_Option set[] = { { LV2_OPTIONS_INSTANCE, 0, mapped(LV2_BUF_SIZE__maxBlockLength), 4, mapped(LV2_ATOM__Float), &wrong },
                 { LV2_OPTIONS_INSTANCE, 0, mapped("urn:nothing"), 4, mapped(LV2_ATOM__Float), &wrong }, {} };
             o->set(i.h, set);
             return p->get(i.h, 5000) == nullptr && p->get(i.h, 0) != nullptr && i.desc->extension_data("urn:nothing") == nullptr;
         } },
    };
    return c;
}

int hostile(World& w)
{
    int failed = 0;
    for (const auto& [name, test] : cases()) {
        std::fflush(nullptr);
        const pid_t child = fork();
        if (child == 0) {
            alarm(60);
            const bool good = test(w);
            std::fflush(nullptr);
            _exit(good ? 0 : 1);
        }
        int status = 0;
        waitpid(child, &status, 0);
        const bool good = WIFEXITED(status) && WEXITSTATUS(status) == 0;
        failed += !good;
        std::printf("%s %s%s\n", good ? "ok  " : "FAIL", name, WIFSIGNALED(status) ? (std::string(": ") + strsignal(WTERMSIG(status))).c_str() : "");
    }
    return failed != 0;
}

#ifdef PE_HOST_X11
// ---- a host with a window

struct WindowHost : X11Window {
    Instance plugin;
    void* library = nullptr;
    const LV2UI_Descriptor* ui = nullptr;
    LV2UI_Handle handle = nullptr;
    LV2UI_Widget widget = nullptr;
    std::string bundle;
    std::vector<float> shown;
    std::ostringstream said; // touches and values from the window
    int closed = 0;          // what idle() last returned

    explicit WindowHost(World& w) : plugin(w), shown(plugin.controls.size(), NAN)
    {
        const LilvUIs* const uis = lilv_plugin_get_uis(w.plugin);
        LILV_FOREACH (uis, i, uis) {
            const LilvUI* const u = lilv_uis_get(uis, i);
            library = dlopen(lilv_file_uri_parse(lilv_node_as_uri(lilv_ui_get_binary_uri(u)), nullptr), RTLD_NOW | RTLD_LOCAL);
            bundle = lilv_file_uri_parse(lilv_node_as_uri(lilv_ui_get_bundle_uri(u)), nullptr);
            const auto f = library != nullptr ? (LV2UI_DescriptorFunction)dlsym(library, "lv2ui_descriptor") : nullptr;
            ui = f != nullptr ? f(0) : nullptr;
            if (ui == nullptr || std::strcmp(ui->URI, lilv_node_as_uri(lilv_ui_get_uri(u))) != 0)
                fail(std::string("the window's file: ") + (library == nullptr ? dlerror() : "not the URI its turtle file says"));
        }
        if (ui == nullptr)
            fail("no window");
        lilv_instance_activate(plugin.inst);
    }
    static void write(LV2UI_Controller c, uint32_t port, uint32_t size, uint32_t protocol, const void* data)
    {
        auto& self = *(WindowHost*)c;
        if (protocol == 0) {
            self.plugin.controls[port] = self.shown[port] = *(const float*)data;
            if (self.plugin.symbols[port].compare(0, 5, "diag_") != 0)
                self.said << " set " << self.plugin.symbols[port] << "=" << *(const float*)data;
        } else
            self.plugin.atoms.emplace_back((const uint8_t*)data, (const uint8_t*)data + size);
    }
    void open(bool embedded)
    {
        static float rate = 48000;
        static LV2_Options_Option options[2] = { { LV2_OPTIONS_INSTANCE, 0, mapped(LV2_PARAMETERS__sampleRate), 4, mapped(LV2_ATOM__Float), &rate }, {} };
        static LV2UI_Touch touch;
        touch = { this, [](LV2UI_Feature_Handle s, uint32_t port, bool grabbed) {
                     auto& self = *(WindowHost*)s;
                     self.said << (grabbed ? " begin " : " end ") << self.plugin.symbols[port];
                 } };
        const LV2_Feature o = { LV2_OPTIONS__options, options }, t = { LV2_UI__touch, &touch }, parent = { LV2_UI__parent, (void*)w }, idle = { LV2_UI__idleInterface, nullptr };
        const LV2_Feature* const features[] = { &plugin.fMap, &plugin.fUnmap, &o, &t, &idle, embedded ? &parent : nullptr, nullptr };
        std::fill(shown.begin(), shown.end(), NAN);
        widget = nullptr;
        handle = ui->instantiate(ui, lilv_node_as_uri(lilv_plugin_get_uri(plugin.world.plugin)), bundle.c_str(), write, this, &widget, features);
        if (handle == nullptr)
            fail("the window was not made");
        if (!embedded && ((const LV2UI_Show_Interface*)ui->extension_data(LV2_UI__showInterface))->show(handle) != 0)
            fail("the window was not shown");
    }
    void run(double seconds) override
    {
        const auto* const idle = (const LV2UI_Idle_Interface*)ui->extension_data(LV2_UI__idleInterface);
        for (int n = (int)(seconds / 0.01); n-- > 0; std::this_thread::sleep_for(std::chrono::milliseconds(10))) {
            plugin.block();
            if (handle == nullptr)
                continue;
            for (uint32_t i = 0; i < shown.size(); ++i)
                if (i != plugin.eventsIn && i != plugin.eventsOut && shown[i] != plugin.controls[i]) {
                    shown[i] = plugin.controls[i];
                    ui->port_event(handle, i, sizeof(float), 0, &shown[i]);
                }
            LV2_ATOM_SEQUENCE_FOREACH ((LV2_Atom_Sequence*)plugin.out, e)
                ui->port_event(handle, plugin.eventsOut, lv2_atom_total_size(&e->body), mapped(LV2_ATOM__eventTransfer), &e->body);
            closed = idle->idle(handle);
            XSync(d, False);
        }
    }
    void close()
    {
        ui->cleanup(handle);
        handle = nullptr;
    }
    std::string edits() override
    {
        const std::string s = said.str();
        said.str("");
        return s;
    }
};

int windowed(World& world, const std::string& prefix, int x, int y, const std::string& state)
{
    WindowHost h(world);
    const auto say = [](const char* what, const std::string& more) { std::printf("%s: %s\n", what, more.c_str()); };
    h.make(1024, 700);
    h.open(true);
    h.run(4);
    const ::Window inner = (::Window)(uintptr_t)h.widget;
    say("opened", h.place() + (inner == h.child() ? ", the widget it names" : ", another widget than it names"));
    writeFile(prefix + "-1.ppm", h.picture());
    h.edits();
    h.click(x, y);
    say("a click", h.answer());
    h.run(2);
    std::string still = h.picture();
    h.run(0.3);
    const bool quiet = h.picture() == still;
    h.plugin.midi(0xB0, 21, 100);
    h.until([&] { return h.picture() != still; }, 3);
    say("a MIDI knob", !quiet ? "the window moves by itself" : h.picture() != still ? "seen in the window" : "not seen");
    if (!state.empty()) {
        h.plugin.load(state.c_str());
        h.run(4);
        writeFile(prefix + "-state.ppm", h.picture());
        h.close();
        h.open(true);
        h.run(3);
        writeFile(prefix + "-state-again.ppm", h.picture());
    }
    XResizeWindow(h.d, h.w, 1100, 800);
    if (h.child() != 0)
        XResizeWindow(h.d, h.child(), 1100, 800); // as suil and the hosts do
    h.run(0.5);
    say("resized", h.place());
    writeFile(prefix + "-2.ppm", h.picture());
    h.close();
    h.run(0.1);
    say("closed", h.place());
    h.unmake();

    h.open(false);
    h.run(1);
    const ::Window own = (::Window)(uintptr_t)h.widget;
    XWindowAttributes a {};
    say("on its own", XGetWindowAttributes(h.d, own, &a) != 0 && a.map_state == IsViewable && h.closed == 0 ? "shown" : "not shown");
    XEvent e {};
    e.xclient = { ClientMessage, 0, True, h.d, own, XInternAtom(h.d, "WM_PROTOCOLS", False), 32, {} };
    e.xclient.data.l[0] = (long)XInternAtom(h.d, "WM_DELETE_WINDOW", False);
    XSendEvent(h.d, own, False, NoEventMask, &e);
    say("closed by the player", h.until([&] { return h.closed != 0; }) ? "the host is told" : "the host is not told");
    ((const LV2UI_Show_Interface*)h.ui->extension_data(LV2_UI__showInterface))->show(h.handle);
    say("shown again", h.until([&] { return h.closed == 0; }) ? "yes" : "no");
    h.close();
    return 0;
}
#endif

} // namespace

int main(int argc, char** argv)
{
    const std::string usage = "usage: lv2host <URI> --hostile | --window <prefix> --click x,y [--load state.ttl]";
    if (argc < 3)
        fail(usage);
    bool careless = false;
    std::string window, state;
    int x = 0, y = 0;
    for (int i = 2; i < argc; ++i) {
        const std::string o = argv[i];
        const auto next = [&]() -> const char* { return ++i < argc ? argv[i] : (fail(o + " needs a value"), ""); };
        if (o == "--hostile") careless = true;
        else if (o == "--window") window = next();
        else if (o == "--load") state = next();
        else if (o == "--click") { if (std::sscanf(next(), "%d,%d", &x, &y) != 2) fail("--click x,y"); }
        else fail(usage);
    }
    World world(argv[1]);
    if (careless)
        return hostile(world);
#ifdef PE_HOST_X11
    return windowed(world, window, x, y, state);
#else
    fail("--window: built without X11");
#endif
}
