// Offline CLAP host for the tests: loads a session, plays an event file into a WAV, saves the session,
// lists the parameters as a host sees them.
//   claphost <file.clap> <plugin id> [--load f] [--save f] [--ids f] [--render events.txt out.wav seconds]
//            [--set id=value ...] [--rate 48000] [--block 256] [--settle 4] [--twice session]
// An event's target is a parameter's ID. The instrument loads in a worker of the plugin's: four single
// blocks over --settle seconds (4) let it build and arrive in one of the four (the engine's noises count
// from there: another --settle, or a much slower machine, can give another file), then 0.5 s of silence; the events' times count from its end.
// --twice: a second instance with that session plays the same events beside the first, unheard.
#include "hostcommon.hpp"
#include <clap/clap.h>

#include <atomic>
#include <chrono>
#include <clocale>
#include <memory>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

using namespace pe::tool;

namespace {

[[noreturn]] void fail(const std::string& what)
{
    std::fprintf(stderr, "claphost: %s\n", what.c_str());
    std::exit(1);
}

std::atomic<bool> gProcessing { false };
const std::thread::id gMain = std::this_thread::get_id();
// one thread plays both parts: the main one outside process(), the audio one inside
const clap_host_thread_check_t kThreads = {
    [](const clap_host_t*) { return std::this_thread::get_id() == gMain && !gProcessing; },
    [](const clap_host_t*) { return std::this_thread::get_id() == gMain && gProcessing.load(); },
};
const clap_host_params_t kParams = { [](const clap_host_t*, clap_param_rescan_flags) {}, [](const clap_host_t*, clap_id, clap_param_clear_flags) {},
    [](const clap_host_t*) {} };
const clap_host_latency_t kLatency = { [](const clap_host_t*) {} };
const clap_host_state_t kState = { [](const clap_host_t*) {} };

struct Instance {
    clap_host_t host {};
    const clap_plugin_t* p = nullptr;
    std::atomic<bool> callback { false };
    std::vector<float> in[2], out[2];

    Instance(const clap_plugin_factory_t* factory, const char* id)
    {
        host = { CLAP_VERSION, this, "claphost", "", "", "1", [](const clap_host_t*, const char* e) -> const void* {
                    const std::string x = e;
                    return x == CLAP_EXT_THREAD_CHECK ? (const void*)&kThreads : x == CLAP_EXT_PARAMS ? (const void*)&kParams
                        : x == CLAP_EXT_LATENCY ? (const void*)&kLatency : x == CLAP_EXT_STATE ? (const void*)&kState : nullptr; },
            [](const clap_host_t*) {}, [](const clap_host_t*) {},
            [](const clap_host_t* h) { ((Instance*)h->host_data)->callback = true; } };
        p = factory->create_plugin(factory, &host, id);
        if (p == nullptr || !p->init(p))
            fail(std::string("no plugin ") + id);
    }
    ~Instance() { p->destroy(p); }

    template <typename T> const T* ext(const char* id) const
    {
        const T* e = (const T*)p->get_extension(p, id);
        return e != nullptr ? e : throw std::runtime_error(std::string("the plugin has no ") + id);
    }
    void idle()
    {
        if (callback.exchange(false))
            p->on_main_thread(p);
    }
    void load(const std::string& path)
    {
        std::string bytes;
        if (!readFile(path, bytes) || bytes.empty())
            fail("cannot read " + path);
        struct Reader { const std::string& b; size_t at = 0; } r { bytes };
        const clap_istream_t s = { &r, [](const clap_istream_t* s, void* to, uint64_t n) -> int64_t {
            Reader& r = *(Reader*)s->ctx;
            const size_t k = std::min((size_t)n, r.b.size() - r.at);
            std::memcpy(to, r.b.data() + r.at, k);
            r.at += k;
            return (int64_t)k;
        } };
        if (!ext<clap_plugin_state_t>(CLAP_EXT_STATE)->load(p, &s))
            fail("the plugin refused " + path);
        idle();
    }
    std::string save() const
    {
        std::string bytes;
        const clap_ostream_t s = { &bytes, [](const clap_ostream_t* s, const void* from, uint64_t n) -> int64_t {
            ((std::string*)s->ctx)->append((const char*)from, (size_t)n);
            return (int64_t)n;
        } };
        if (!ext<clap_plugin_state_t>(CLAP_EXT_STATE)->save(p, &s))
            fail("the plugin saved nothing");
        return bytes;
    }
    void start(double rate, uint32_t block)
    {
        for (auto* v : { in, out })
            for (int c = 0; c < 2; ++c)
                v[c].assign(block, 0.0f);
        if (!p->activate(p, rate, 1, block))
            fail("the plugin did not activate");
        gProcessing = true;
        const bool good = p->start_processing(p);
        gProcessing = false;
        if (!good)
            fail("the plugin did not start");
    }
    void stop()
    {
        gProcessing = true;
        p->stop_processing(p);
        gProcessing = false;
        p->deactivate(p);
    }
    void process(uint64_t steady, uint32_t frames, const std::vector<clap_event_midi_t>& midi, const std::vector<clap_event_param_value_t>& params)
    {
        std::vector<const clap_event_header_t*> all;
        for (const auto& e : midi) all.push_back(&e.header);
        for (const auto& e : params) all.push_back(&e.header);
        std::stable_sort(all.begin(), all.end(), [](auto* a, auto* b) { return a->time < b->time; });
        const clap_input_events_t ein = { &all, [](const clap_input_events_t* l) { return (uint32_t)((decltype(all)*)l->ctx)->size(); },
            [](const clap_input_events_t* l, uint32_t i) { return (*(decltype(all)*)l->ctx)[i]; } };
        const clap_output_events_t eout = { nullptr, [](const clap_output_events_t*, const clap_event_header_t*) { return true; } };
        float *pi[2] = { in[0].data(), in[1].data() }, *po[2] = { out[0].data(), out[1].data() };
        clap_audio_buffer_t bi = { pi, nullptr, 2, 0, 0 }, bo = { po, nullptr, 2, 0, 0 };
        clap_process_t pr {};
        pr.steady_time = (int64_t)steady;
        pr.frames_count = frames;
        const auto* ports = ext<clap_plugin_audio_ports_t>(CLAP_EXT_AUDIO_PORTS);
        pr.audio_inputs_count = ports->count(p, true);
        pr.audio_outputs_count = ports->count(p, false);
        pr.audio_inputs = &bi;
        pr.audio_outputs = &bo;
        pr.in_events = &ein;
        pr.out_events = &eout;
        gProcessing = true;
        const clap_process_status st = p->process(p, &pr);
        gProcessing = false;
        if (st == CLAP_PROCESS_ERROR)
            fail("process() failed");
        idle();
    }
};

const clap_plugin_entry_t* openEntry(const std::string& path)
{
#ifdef _WIN32
    HMODULE m = LoadLibraryA(path.c_str());
    return m != nullptr ? (const clap_plugin_entry_t*)(void*)GetProcAddress(m, "clap_entry") : nullptr;
#else
    void* const m = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (m == nullptr)
        fail(dlerror());
    return (const clap_plugin_entry_t*)dlsym(m, "clap_entry");
#endif
}

clap_id paramId(const std::string& t)
{
    double v = 0;
    if (!readNumber(t, v) || v < 0)
        fail("not a parameter's ID: " + t);
    return (clap_id)v;
}

} // namespace

int main(int argc, char** argv)
try {
    std::setlocale(LC_ALL, ""); // as desktop hosts do: a session under a comma-decimal locale is a test
    if (argc < 3)
        fail("usage: claphost <file.clap> <plugin id> [--load f] [--save f] [--ids f] [--render events.txt out.wav seconds] "
             "[--set id=value] [--rate r] [--block n] [--twice session]");
    std::string load, save, ids, events, wav, twice;
    std::vector<std::pair<clap_id, double>> sets;
    double seconds = 0, rate = 48000, block = 256, settle = 4;
    for (int i = 3; i < argc; ++i) {
        const std::string o = argv[i];
        auto next = [&]() -> std::string { return ++i < argc ? argv[i] : (fail(o + ": a value is missing"), ""); };
        auto number = [&](double& to) { const std::string t = next(); if (!readNumber(t, to) || to <= 0) fail(o + ": " + t); };
        if (o == "--load") load = next();
        else if (o == "--save") save = next();
        else if (o == "--ids") ids = next();
        else if (o == "--twice") twice = next();
        else if (o == "--render") { events = next(); wav = next(); number(seconds); }
        else if (o == "--rate") number(rate);
        else if (o == "--block") number(block);
        else if (o == "--settle") number(settle);
        else if (o == "--set") {
            const std::string t = next();
            const size_t eq = t.find('=');
            double v = 0;
            if (eq == std::string::npos || !readNumber(t.substr(eq + 1), v)) fail("--set: " + t);
            sets.emplace_back(paramId(t.substr(0, eq)), v);
        } else fail("unknown option " + o);
    }
    const clap_plugin_entry_t* const entry = openEntry(argv[1]);
    if (entry == nullptr || !entry->init(argv[1]))
        fail(std::string(argv[1]) + " is no CLAP");
    const auto* const factory = (const clap_plugin_factory_t*)entry->get_factory(CLAP_PLUGIN_FACTORY_ID);
    if (factory == nullptr)
        fail("no plugin factory");
    {
        Instance one(factory, argv[2]);
        if (!ids.empty()) {
            const auto* const params = one.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS);
            std::ostringstream t;
            t.imbue(std::locale::classic());
            for (uint32_t i = 0; i < params->count(one.p); ++i) {
                clap_param_info_t info {};
                if (!params->get_info(one.p, i, &info))
                    fail("no parameter " + std::to_string(i));
                t << info.id << '\t' << info.name << '\t' << info.min_value << '\t' << info.max_value << '\t' << info.default_value << '\t' << info.flags << '\n';
            }
            if (!writeFile(ids, t.str()))
                fail("cannot write " + ids);
        }
        if (!load.empty())
            one.load(load);
        if (!events.empty()) {
            std::vector<Event> ev;
            std::string error;
            if (!readEvents(events.c_str(), rate, ev, error))
                fail(error);
            std::unique_ptr<Instance> two;
            if (!twice.empty()) {
                two = std::make_unique<Instance>(factory, argv[2]);
                two->load(twice);
            }
            const uint32_t n = (uint32_t)block;
            const uint64_t pre = (4 + (uint64_t)std::ceil(0.5 * rate / n)) * n, total = (uint64_t)std::llround(seconds * rate);
            std::vector<float> l, r;
            for (Instance* x : { &one, two.get() })
                if (x != nullptr)
                    x->start(rate, n);
            size_t k = 0;
            for (uint64_t at = 0; at < pre + total; at += n) {
                const bool playing = at >= pre;
                const uint32_t frames = playing ? (uint32_t)std::min<uint64_t>(n, pre + total - at) : n;
                std::vector<clap_event_midi_t> midi;
                std::vector<clap_event_param_value_t> params;
                auto change = [&](clap_id id, double v, uint32_t t) {
                    params.push_back({ { sizeof(clap_event_param_value_t), t, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }, id, nullptr, -1, -1, -1, -1, v });
                };
                if (at == 0)
                    for (const auto& [id, v] : sets)
                        change(id, v, 0);
                for (; playing && k < ev.size() && ev[k].frame < at - pre + frames; ++k) {
                    const uint32_t t = (uint32_t)(ev[k].frame - (at - pre));
                    if (ev[k].midi)
                        midi.push_back({ { sizeof(clap_event_midi_t), t, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0 }, 0, { ev[k].msg[0], ev[k].msg[1], ev[k].msg[2] } });
                    else
                        change(paramId(ev[k].target), ev[k].value, t);
                }
                for (Instance* x : { &one, two.get() })
                    if (x != nullptr)
                        x->process(at, frames, midi, params);
                if (playing) {
                    l.insert(l.end(), one.out[0].begin(), one.out[0].begin() + frames);
                    r.insert(r.end(), one.out[1].begin(), one.out[1].begin() + frames);
                } else if (at < 4ull * n) {
                    std::this_thread::sleep_for(std::chrono::duration<double>(settle / 4));
                }
            }
            for (Instance* x : { &one, two.get() })
                if (x != nullptr)
                    x->stop();
            double db = 0;
            if (!peakDb(l, r, db))
                fail("the output is not finite");
            if (!writeWav(wav.c_str(), l, r, (uint32_t)rate))
                fail("cannot write " + wav);
            std::printf("%s: %.1f s, peak %.2f dBFS\n", wav.c_str(), seconds, db);
        }
        if (!save.empty() && !writeFile(save, one.save()))
            fail("cannot write " + save);
    }
    entry->deinit();
    return 0;
} catch (const std::exception& e) {
    fail(e.what());
}
