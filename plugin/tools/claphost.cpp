// Offline CLAP host for the tests: loads a session, plays an event file into a WAV, saves the session,
// lists the parameters as a host sees them.
//   claphost <file.clap> <plugin id> [--load f] [--save f] [--ids f] [--render events.txt out.wav seconds]
//            [--set id=value ...] [--rate 48000] [--block 256] [--settle 4] [--twice session]
// An event's target is a parameter's ID. The instrument loads in a worker of the plugin's: four single
// blocks over --settle seconds (4) let it build and arrive in one of the four (the engine's noises count
// from there: another --settle, or a much slower machine, can give another file), then 0.5 s of silence; the events' times count from its end.
// --window <prefix>: opens the plugin's window (X11; macOS: less of it, no pictures), clicks, resizes, hides, closes and opens it again; what it
//   saw goes to stdout, pictures to <prefix>-*.ppm. --click x,y: where (a control's place in the window).
// --describe f: all a host can ask without playing. --hostile session: what a careless host may do.
// --reset: a host that resets the plugin while a key is held, as one does before a render.
// --twice: a second instance with that session plays the same events beside the first, unheard.
#include "hostcommon.hpp"
#include <clap/clap.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <clocale>
#include <memory>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#ifdef PE_HOST_X11
#include "x11window.hpp"
#include <map>
#elif defined(PE_HOST_COCOA)
#include "macwindow.hpp"
#include <map>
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
    std::atomic<int> restarts { 0 }; // asked for
    std::vector<float> in[2], out[2];

    Instance(const clap_plugin_factory_t* factory, const char* id)
    {
        host = { CLAP_VERSION, this, "claphost", "", "", "1", [](const clap_host_t*, const char* e) -> const void* {
                    const std::string x = e;
                    return x == CLAP_EXT_THREAD_CHECK ? (const void*)&kThreads : x == CLAP_EXT_PARAMS ? (const void*)&kParams
                        : x == CLAP_EXT_LATENCY ? (const void*)&kLatency : x == CLAP_EXT_STATE ? (const void*)&kState : nullptr; },
            [](const clap_host_t* h) { ++((Instance*)h->host_data)->restarts; }, [](const clap_host_t*) {},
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

/// reset(): silent at once, the next sample's note is played and held, no restart asked for (one would end it)
void held(Instance& i)
{
    const uint32_t n = 256;
    uint64_t at = 0;
    const auto play = [&](double seconds, std::vector<clap_event_midi_t> midi) { // the loudest sample of its last block
        for (int k = (int)(seconds * 48000 / n); k-- > 0; at += n, midi.clear())
            i.process(at, n, midi, {});
        float peak = 0;
        for (const auto& c : i.out)
            for (const float v : c)
                peak = std::max(peak, std::abs(v));
        return peak;
    };
    const auto key = [](uint8_t status, uint8_t note) {
        return std::vector<clap_event_midi_t> { { { sizeof(clap_event_midi_t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0 }, 0, { status, note, 100 } } };
    };
    const auto reset = [&] {
        gProcessing = true;
        i.p->reset(i.p);
        gProcessing = false;
    };
    i.start(48000, n);
    for (int tries = 0; play(0.2, key(0x90, 60)) < 1e-3f; ++tries) { // until the instrument is there
        if (tries == 300)
            fail("no sound");
        play(0.01, key(0x80, 60));
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    i.stop(); // the restart its latency may need
    i.start(48000, n);
    play(0.5, key(0x90, 60));
    const int before = i.restarts;
    reset();
    if (const float left = play(0.02, {}); left > 1e-6f)
        fail("sound after a reset: " + std::to_string(left));
    reset();
    if (const float loud = play(0.5, key(0x90, 64)); loud < 1e-3f)
        fail("a note right after a reset is gone 0.5 s later: " + std::to_string(loud));
    if (i.restarts != before)
        fail("a reset asks for a restart");
    i.stop();
    std::printf("reset: silent, the next note held\n");
}

/// all a host can ask of the plugin without playing it, one line each: two builds of it compare by this
std::string describe(const Instance& one)
{
    std::ostringstream t;
    t.imbue(std::locale::classic());
    const clap_plugin_descriptor_t& d = *one.p->desc;
    t << "plugin\t" << d.id << '\t' << d.name << '\t' << d.vendor << '\t' << d.description;
    for (const char* const* f = d.features; *f != nullptr; ++f)
        t << '\t' << *f;
    t << '\n';
    for (const char* e : { CLAP_EXT_PARAMS, CLAP_EXT_STATE, CLAP_EXT_AUDIO_PORTS, CLAP_EXT_NOTE_PORTS, CLAP_EXT_LATENCY, CLAP_EXT_GUI })
        t << "extension\t" << e << '\t' << (one.p->get_extension(one.p, e) != nullptr) << '\n';
    const auto* const audio = one.ext<clap_plugin_audio_ports_t>(CLAP_EXT_AUDIO_PORTS);
    for (const bool in : { true, false })
        for (uint32_t i = 0; i < audio->count(one.p, in); ++i) {
            clap_audio_port_info_t a {};
            if (!audio->get(one.p, i, in, &a))
                fail("no audio port " + std::to_string(i));
            t << (in ? "input\t" : "output\t") << a.id << '\t' << a.name << '\t' << a.flags << '\t' << a.channel_count << '\t'
              << (a.port_type != nullptr ? a.port_type : "-") << '\t' << a.in_place_pair << '\n';
        }
    const auto* const notes = one.ext<clap_plugin_note_ports_t>(CLAP_EXT_NOTE_PORTS);
    for (const bool in : { true, false })
        for (uint32_t i = 0; i < notes->count(one.p, in); ++i) {
            clap_note_port_info_t n {};
            if (!notes->get(one.p, i, in, &n))
                fail("no note port " + std::to_string(i));
            t << (in ? "notes in\t" : "notes out\t") << n.id << '\t' << n.name << '\t' << n.supported_dialects << '\t' << n.preferred_dialect << '\n';
        }
    const auto* const params = one.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS);
    for (uint32_t i = 0; i < params->count(one.p); ++i) {
        clap_param_info_t info {};
        if (!params->get_info(one.p, i, &info))
            fail("no parameter " + std::to_string(i));
        double now = 0;
        t << "param\t" << info.id << '\t' << info.name << '\t' << info.module << '\t' << info.flags << '\t' << params->get_value(one.p, info.id, &now) << '\t' << now;
        for (const double v : { info.min_value, info.default_value, info.min_value + 0.4 * (info.max_value - info.min_value), info.max_value }) {
            char text[256] = "";
            double back = 0;
            params->value_to_text(one.p, info.id, v, text, sizeof(text));
            params->text_to_value(one.p, info.id, text, &back);
            t << '\t' << text << '=' << back;
        }
        t << '\n';
    }
    if (const auto* const gui = (const clap_plugin_gui_t*)one.p->get_extension(one.p, CLAP_EXT_GUI)) {
        const char* api = "";
        bool floating = true;
        gui->get_preferred_api(one.p, &api, &floating);
        t << "gui\t" << api << '\t' << floating << '\t' << gui->is_api_supported(one.p, api, false) << gui->is_api_supported(one.p, "nothing", false) << '\n';
    }
    return t.str();
}

/// what a careless host may do: the plugin must refuse or ignore it, and still play and save afterwards
void hostile(const clap_plugin_factory_t* factory, const char* id, const std::string& session)
{
    const clap_host_t bare = { CLAP_VERSION, nullptr, "bare", "", "", "1", [](const clap_host_t*, const char*) -> const void* { return nullptr; },
        [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) {} };
    if (factory->create_plugin(factory, &bare, "no.such.plugin") != nullptr)
        fail("a plugin for an unknown id");
    const clap_plugin_t* const never = factory->create_plugin(factory, &bare, id); // destroyed before its init
    never->destroy(never);
    const clap_plugin_t* const p = factory->create_plugin(factory, &bare, id); // a host without extensions
    if (!p->init(p))
        fail("no plugin in a host without extensions");
    const auto* const state = (const clap_plugin_state_t*)p->get_extension(p, CLAP_EXT_STATE);
    const auto* const params = (const clap_plugin_params_t*)p->get_extension(p, CLAP_EXT_PARAMS);
    if (p->get_extension(p, "no.such.extension") != nullptr)
        fail("an unknown extension");

    struct Reader { std::string bytes; size_t at, step; };
    const auto load = [&](const std::string& bytes, size_t step) {
        Reader r { bytes, 0, step };
        const clap_istream_t s = { &r, [](const clap_istream_t* s, void* to, uint64_t n) -> int64_t {
            Reader& r = *(Reader*)s->ctx;
            const size_t k = std::min({ (size_t)n, r.step, r.bytes.size() - r.at });
            std::memcpy(to, r.bytes.data() + r.at, k);
            r.at += k;
            return (int64_t)k;
        } };
        return state->load(p, &s);
    };
    struct Writer { std::string bytes; size_t step; };
    const auto save = [&](size_t step) {
        Writer w { {}, step };
        const clap_ostream_t s = { &w, [](const clap_ostream_t* s, const void* from, uint64_t n) -> int64_t {
            Writer& w = *(Writer*)s->ctx;
            const size_t k = std::min((size_t)n, w.step);
            w.bytes.append((const char*)from, k);
            return (int64_t)k;
        } };
        return state->save(p, &s) ? w.bytes : std::string("refused");
    };
    if (!load(session, SIZE_MAX))
        fail("the session is refused");
    const std::string whole = save(SIZE_MAX);
    if (!load(session, 1) || save(1) != whole)
        fail("a session in single bytes differs");
    const clap_istream_t broken = { nullptr, [](const clap_istream_t*, void*, uint64_t) -> int64_t { return -1; } };
    const clap_ostream_t full = { nullptr, [](const clap_ostream_t*, const void*, uint64_t) -> int64_t { return -1; } };
    if (state->load(p, &broken) || state->save(p, &full))
        fail("a broken stream passes");
    for (const std::string& junk : { std::string(), std::string("junk"), std::string(5000, '\0'), std::string(5000, 'x') })
        if (load(junk, SIZE_MAX))
            fail("junk passes for a session");
    if (save(SIZE_MAX) != whole)
        fail("a session that was refused changed the plugin");

    const uint32_t n = params->count(p);
    clap_param_info_t info {};
    double v = 0;
    char text[8] = "";
    if (params->get_info(p, n, &info) || params->get_value(p, n, &v) || params->get_value(p, CLAP_INVALID_ID, &v)
        || params->value_to_text(p, n, 0, text, sizeof(text)) || params->text_to_value(p, n, "1", &v))
        fail("a parameter that does not exist answers");
    if (params->text_to_value(p, 0, "loud", &v))
        fail("a word passes for a number");
    if (params->value_to_text(p, 0, 0.123456789, text, sizeof(text)) && std::strlen(text) >= sizeof(text))
        fail("a text longer than its room");

    std::vector<float> l(4096), r(4096);
    float* out[2] = { l.data(), r.data() };
    clap_audio_buffer_t bo = { out, nullptr, 2, 0, 0 };
    std::vector<std::vector<char>> events;
    const auto add = [&](const auto& e) { events.emplace_back((const char*)&e, (const char*)&e + sizeof(e)); };
    const auto header = [](uint32_t size, uint16_t space, uint16_t type) { return clap_event_header_t { size, 0, space, type, 0 }; };
    for (const clap_id bad : { n, n + 1000, CLAP_INVALID_ID })
        add(clap_event_param_value_t { header(sizeof(clap_event_param_value_t), 0, CLAP_EVENT_PARAM_VALUE), bad, nullptr, -1, -1, -1, -1, 1.0 });
    add(clap_event_param_value_t { header(sizeof(clap_event_param_value_t), 77, CLAP_EVENT_PARAM_VALUE), 0, nullptr, -1, -1, -1, -1, 1.0 }); // another space's event
    add(clap_event_param_value_t { header(sizeof(clap_event_header_t), 0, CLAP_EVENT_PARAM_VALUE), 0, nullptr, -1, -1, -1, -1, 1.0 });       // cut short
    add(clap_event_note_t { header(sizeof(clap_event_note_t), 0, CLAP_EVENT_NOTE_OFF), -1, 0, -1, -1, 0.0 });                               // every key
    add(clap_event_note_t { header(sizeof(clap_event_note_t), 0, CLAP_EVENT_NOTE_ON), -1, 0, 0, 60, 7.0 });                                 // far too loud
    add(clap_event_midi_t { header(sizeof(clap_event_midi_t), 0, CLAP_EVENT_MIDI), 9, { 0x90, 60, 100 } });                                 // no such port
    const size_t odd = events.size();
    for (int i = 0; i < 3000; ++i) // more than a block has room for, of a controller nothing listens to
        add(clap_event_midi_t { header(sizeof(clap_event_midi_t), 0, CLAP_EVENT_MIDI), 0, { 0xB0, 119, (uint8_t)(i % 128) } });
    const clap_input_events_t in = { &events, [](const clap_input_events_t* l) { return (uint32_t)((decltype(events)*)l->ctx)->size(); },
        [](const clap_input_events_t* l, uint32_t i) { return (const clap_event_header_t*)(*(decltype(events)*)l->ctx)[i].data(); } };
    const clap_output_events_t refuses = { nullptr, [](const clap_output_events_t*, const clap_event_header_t*) { return false; } };
    params->flush(p, &in, &refuses);
    params->flush(p, nullptr, nullptr);
    for (const double rate : { 44100.0, 96000.0, 48000.0 }) {
        if (!p->activate(p, rate, 1, 4096))
            fail("the plugin does not activate again");
        p->start_processing(p);
        clap_process_t pr {};
        pr.steady_time = -1;
        pr.audio_outputs = &bo;
        pr.audio_outputs_count = 1;
        std::vector<float> silence(4096);
        float* quiet[2] = { silence.data(), silence.data() };
        clap_audio_buffer_t bi = { quiet, nullptr, 2, 0, 0 };
        pr.audio_inputs = &bi;
        pr.audio_inputs_count = ((const clap_plugin_audio_ports_t*)p->get_extension(p, CLAP_EXT_AUDIO_PORTS))->count(p, true);
        for (const uint32_t frames : { 0u, 1u, 4096u, 13u }) {
            pr.frames_count = frames;
            pr.in_events = frames == 1 ? nullptr : &in;
            pr.out_events = frames == 1 ? nullptr : &refuses;
            if (p->process(p, &pr) == CLAP_PROCESS_ERROR)
                fail("process() failed at " + std::to_string(frames) + " frames");
        }
        clap_audio_buffer_t mono = { out, nullptr, 1, 0, 0 }; // not the layout the ports have
        pr.audio_outputs = &mono;
        pr.frames_count = 64;
        if (p->process(p, &pr) != CLAP_PROCESS_ERROR)
            fail("one output channel passes for two");
        pr.audio_outputs = nullptr;
        pr.audio_outputs_count = 0;
        if (p->process(p, &pr) != CLAP_PROCESS_ERROR)
            fail("no output passes");
        p->reset(p);
        p->stop_processing(p);
        p->deactivate(p);
    }
    if (const std::string now = save(SIZE_MAX); now != whole) {
        const size_t at = (size_t)(std::mismatch(now.begin(), now.end(), whole.begin(), whole.end()).first - now.begin());
        std::string around = now.substr(at > 40 ? at - 40 : 0, 80);
        std::replace(around.begin(), around.end(), '\0', ' ');
        fail("the odd events changed the session at: " + around);
    }
    // a control the plugin moves itself (the brass's mod wheel, MIDI learn): the host is told. Swept as a hand does,
    // for soft takeover; the MIDI map loads beside the audio thread, so again until it is in, 10 s at most
    p->activate(p, 48000, 1, 4096);
    clap_id wheel = CLAP_INVALID_ID;
    for (uint32_t i = 0; params->get_info(p, i, &info); ++i)
        if (std::strcmp(info.name, "Air added") == 0)
            wheel = info.id;
    struct Told { clap_id wheel; int times; } told { wheel, 0 };
    const clap_output_events_t listens = { &told, [](const clap_output_events_t* o, const clap_event_header_t* e) {
        Told& t = *(Told*)o->ctx;
        t.times += e->type == CLAP_EVENT_PARAM_VALUE && ((const clap_event_param_value_t*)e)->param_id == t.wheel;
        return true; } };
    std::vector<float> none(4096);
    float* quiet[2] = { none.data(), none.data() };
    clap_audio_buffer_t bi = { quiet, nullptr, 2, 0, 0 };
    clap_process_t pr {};
    pr.frames_count = 64;
    pr.in_events = &in;
    pr.out_events = &listens;
    pr.audio_inputs = &bi;
    pr.audio_inputs_count = ((const clap_plugin_audio_ports_t*)p->get_extension(p, CLAP_EXT_AUDIO_PORTS))->count(p, true);
    pr.audio_outputs = &bo;
    pr.audio_outputs_count = 1;
    for (int i = 0; wheel != CLAP_INVALID_ID && told.times == 0; ++i) {
        if (i == 2000)
            fail("the mod wheel's control is not told to the host");
        events.clear();
        add(clap_event_midi_t { header(sizeof(clap_event_midi_t), 0, CLAP_EVENT_MIDI), 0, { 0xB0, 1, (uint8_t)(i % 128) } });
        p->process(p, &pr);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    p->destroy(p); // still active
    std::printf("hostile host: %zu odd events, survived\n", odd);
}

bool tellsSize = false; // --tells-size (X11)

#if defined(PE_HOST_X11) || defined(PE_HOST_COCOA)
#ifdef PE_HOST_X11
using HostWindow = X11Window;
constexpr const char* kWindowApi = CLAP_WINDOW_API_X11;
#else
using HostWindow = MacWindow;
constexpr const char* kWindowApi = CLAP_WINDOW_API_COCOA;
#endif
/// a host with a window: one thread, its timers run by hand
struct WindowHost : HostWindow {
    clap_host_t host {};
    const clap_plugin_t* p = nullptr;
    const clap_plugin_gui_t* gui = nullptr;
    std::map<clap_id, uint32_t> timers;
    clap_id nextTimer = 1;
    int flushes = 0, closed = 0;
    bool playing = false, deaf = false, full = false; // deaf: comes for no flush; full: no room for a larger window
    double late = 0; // the scale, told after the size
    bool tells = false; // the size the plugin wants, back to it before the window is there (REAPER)
    std::pair<uint32_t, uint32_t> want {}; // the size the host knows before the window is there, 0: it asks
    clap_id echo = CLAP_INVALID_ID; // sent back to the plugin with `echoed`
    double echoed = 0;
    int knob = -1; // a MIDI knob's next position (CC 21, the brass's growl)
    struct Out { uint16_t type; clap_id id; double value; };
    std::vector<Out> out;
    std::vector<float> l = std::vector<float>(512), r = l, silence = l;

    static WindowHost& self(const clap_host_t* h) { return *(WindowHost*)h->host_data; }
    WindowHost(const clap_plugin_factory_t* factory, const char* id)
    {
        static const clap_host_gui_t hostGui = { [](const clap_host_t*) {},
            [](const clap_host_t* h, uint32_t x, uint32_t y) {
                WindowHost& s = self(h);
                if (s.full)
                    return false;
                s.size(x, y);
                s.gui->set_size(s.p, x, y);
                return true;
            },
            [](const clap_host_t*) { return true; }, [](const clap_host_t*) { return true; }, [](const clap_host_t* h, bool) { ++self(h).closed; } };
        static const clap_host_timer_support_t hostTimer = {
            [](const clap_host_t* h, uint32_t ms, clap_id* id) { *id = self(h).nextTimer++; self(h).timers[*id] = ms; return true; },
            [](const clap_host_t* h, clap_id id) { return self(h).timers.erase(id) == 1; } };
        static const clap_host_params_t hostParams = { [](const clap_host_t*, clap_param_rescan_flags) {},
            [](const clap_host_t*, clap_id, clap_param_clear_flags) {}, [](const clap_host_t* h) { ++self(h).flushes; } };
        host = { CLAP_VERSION, this, "clapwindow", "", "", "1", [](const clap_host_t*, const char* e) -> const void* {
                    const std::string x = e;
                    return x == CLAP_EXT_GUI ? (const void*)&hostGui : x == CLAP_EXT_TIMER_SUPPORT ? (const void*)&hostTimer
                        : x == CLAP_EXT_PARAMS ? (const void*)&hostParams : x == CLAP_EXT_THREAD_CHECK ? (const void*)&kThreads : nullptr; },
            [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) {} };
        p = factory->create_plugin(factory, &host, id);
        if (p == nullptr || !p->init(p) || (gui = (const clap_plugin_gui_t*)p->get_extension(p, CLAP_EXT_GUI)) == nullptr)
            fail("no plugin with a window");
    }
    /// how many timers it leaves behind
    size_t end()
    {
        p->destroy(p);
        p = nullptr;
        return timers.size();
    }

    clap_output_events_t sink()
    {
        return { this, [](const clap_output_events_t* o, const clap_event_header_t* e) {
            const bool value = e->type == CLAP_EVENT_PARAM_VALUE;
            ((WindowHost*)o->ctx)->out.push_back({ e->type, value ? ((const clap_event_param_value_t*)e)->param_id : ((const clap_event_param_gesture_t*)e)->param_id,
                value ? ((const clap_event_param_value_t*)e)->value : 0 });
            return true; } };
    }
    /// the host's loop for a while: timers, a flush where one was asked for and nothing plays, else blocks
    void run(double seconds)
    {
        const auto* const timer = (const clap_plugin_timer_support_t*)p->get_extension(p, CLAP_EXT_TIMER_SUPPORT);
        const auto* const params = (const clap_plugin_params_t*)p->get_extension(p, CLAP_EXT_PARAMS);
        const clap_output_events_t o = sink();
#ifdef PE_HOST_COCOA // a step can take a whole picture, long where only the processor draws
        const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
        const auto over = [&] { return std::chrono::steady_clock::now() > until; };
#else
        const auto over = [] { return false; };
#endif
        for (int n = (int)(seconds / 0.01), first = n; n-- > 0 && (n > first - 3 || !over()); step()) {
            for (const auto& [id, ms] : std::map<clap_id, uint32_t>(timers))
                timer->on_timer(p, id);
            if (playing) {
                float *pi[2] = { silence.data(), silence.data() }, *po[2] = { l.data(), r.data() };
                clap_audio_buffer_t bi = { pi, nullptr, 2, 0, 0 }, bo = { po, nullptr, 2, 0, 0 };
                clap_process_t pr {};
                pr.steady_time = -1;
                pr.frames_count = 512;
                pr.audio_inputs = &bi;
                pr.audio_outputs = &bo;
                pr.audio_inputs_count = ((const clap_plugin_audio_ports_t*)p->get_extension(p, CLAP_EXT_AUDIO_PORTS))->count(p, true);
                pr.audio_outputs_count = 1;
                pr.out_events = &o;
                clap_event_midi_t turn = { { sizeof(turn), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0 }, 0, { 0xB0, 21, (uint8_t)knob } };
                // a host's echo of a value from before, every other block until the hand sets another
                clap_event_param_value_t late = { { sizeof(late), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }, echo, nullptr, -1, -1, -1, -1, echoed };
                const bool echoes = echo != CLAP_INVALID_ID && n % 2 != 0
                    && std::none_of(out.begin(), out.end(), [](const Out& e) { return e.type == CLAP_EVENT_PARAM_VALUE; });
                const clap_input_events_t in = { echoes ? (void*)&late : knob < 0 ? nullptr : (void*)&turn, [](const clap_input_events_t* i) { return uint32_t(i->ctx != nullptr); },
                    [](const clap_input_events_t* i, uint32_t) { return (const clap_event_header_t*)i->ctx; } };
                pr.in_events = &in;
                knob = -1;
                gProcessing = true;
                p->process(p, &pr);
                gProcessing = false;
            } else if (flushes > 0 && !deaf) {
                flushes = 0;
                params->flush(p, nullptr, &o);
            }
        }
    }
    void open(uint32_t& x, uint32_t& y, double scale = 0)
    {
        if (!gui->create(p, kWindowApi, false) || (scale > 0 && !gui->set_scale(p, scale)) || (want.first != 0 && !gui->set_size(p, want.first, want.second)) || (late > 0 && !gui->set_scale(p, late)) || !gui->get_size(p, &x, &y) || (tells && !gui->set_size(p, x, y)))
            fail("the window was not created");
        make(x, y);
        clap_window_t cw {};
        cw.api = kWindowApi;
#ifdef PE_HOST_X11
        cw.x11 = w;
#else
        cw.cocoa = handle();
#endif
        if (!gui->set_parent(p, &cw) || !gui->show(p))
            fail("the window was not shown");
        gui->get_size(p, &x, &y);
    }
    void close()
    {
        gui->destroy(p);
        unmake();
    }
    std::string session() const
    {
        std::string bytes;
        const clap_ostream_t s = { &bytes, [](const clap_ostream_t* s, const void* from, uint64_t n) -> int64_t {
            ((std::string*)s->ctx)->append((const char*)from, (size_t)n);
            return (int64_t)n;
        } };
        ((const clap_plugin_state_t*)p->get_extension(p, CLAP_EXT_STATE))->save(p, &s);
        return bytes;
    }
    void load(const std::string& bytes)
    {
        struct Reader { const std::string& b; size_t at; } r { bytes, 0 };
        const clap_istream_t s = { &r, [](const clap_istream_t* s, void* to, uint64_t n) -> int64_t {
            Reader& r = *(Reader*)s->ctx;
            const size_t k = std::min((size_t)n, r.b.size() - r.at);
            std::memcpy(to, r.b.data() + r.at, k);
            r.at += k;
            return (int64_t)k;
        } };
        if (!((const clap_plugin_state_t*)p->get_extension(p, CLAP_EXT_STATE))->load(p, &s))
            fail("the session was refused");
    }
    std::string edits()
    {
        std::ostringstream t;
        const auto* const params = (const clap_plugin_params_t*)p->get_extension(p, CLAP_EXT_PARAMS);
        for (const Out& e : out) {
            clap_param_info_t info {};
            params->get_info(p, e.id, &info);
            if ((info.flags & CLAP_PARAM_IS_READONLY) == 0)
                t << (e.type == CLAP_EVENT_PARAM_GESTURE_BEGIN ? " begin " : e.type == CLAP_EVENT_PARAM_GESTURE_END ? " end " : " set ") << e.id
                  << (e.type == CLAP_EVENT_PARAM_VALUE ? "=" + std::to_string(e.value) : "");
        }
        out.clear();
        return t.str();
    }
};

#ifdef PE_HOST_COCOA
int valueX = 0, valueY = 0; // --value: where its value stands as text (macOS)
void windowed(const clap_plugin_factory_t* factory, const char* id, const std::string&, int x, int y)
{
    WindowHost h(factory, id);
    h.takesKeys();
    uint32_t cx = 0, cy = 0;
    const auto say = [](const char* what, const std::string& more) { std::printf("%s: %s\n", what, more.c_str()); std::fflush(stdout); };
    /// a click's edits, to the gesture's end
    const auto click = [&](int at) {
        std::string s;
        h.edits();
        h.click(at, y);
        for (double t = 0; t < 8 && s.find(" end ") == std::string::npos; t += 0.1) {
            h.run(0.1);
            s += h.edits();
        }
        h.run(0.1); // nothing may follow
        return s + h.edits();
    };
    h.open(cx, cy);
    const std::pair<uint32_t, uint32_t> first { cx, cy };
    h.run(3);
    say("opened", std::to_string(cx) + "x" + std::to_string(cy) + ", inside " + h.place());
    const int still = h.drawn();
    h.run(0.4);
    const int moved = h.drawn();
    h.move(x, y);
    h.run(0.4); // the thumb lights up, and what a picture asks for while it is drawn comes too
    say("drawn after one move", std::to_string(h.drawn() - moved) + ", " + std::to_string(moved - still) + " before it");
    say("a click, not active", click(x));
    h.p->activate(h.p, 48000, 1, 512);
    h.p->start_processing(h.p);
    h.playing = true;
    h.run(1); // no double click
    say("a click, playing", click(x - 60)); // off the thumb, which a click only grabs
    uint32_t sx = 1100, sy = 800;
    h.gui->adjust_size(h.p, &sx, &sy);
    h.size(sx, sy);
    h.gui->set_size(h.p, sx, sy);
    h.run(0.5);
    say("resized", h.place());
    h.close();
    h.run(0.5);
    h.open(cx, cy);
    h.run(2);
    say("again", h.place());
    h.size(first.first, first.second); // where x, y is the slider
    h.gui->set_size(h.p, first.first, first.second);
    h.run(0.5);
    say("a click there", click(x));
    h.run(1);
    h.edits();
    h.doubleClick(valueX, valueY); // its text is chosen: what is typed takes its place
    h.type("-5\r");
    std::string typed;
    for (double t = 0; t < 8 && typed.find(" end ") == std::string::npos; t += 0.1) { // as a click's: drawing may be slow
        h.run(0.1);
        typed += h.edits();
    }
    h.run(0.1); // nothing may follow
    say("typed", typed + h.edits());
    h.run(1);
    h.doubleClick(valueX, valueY);
    h.press(14, "e", true); // Option+E: an accent waits for its letter
    h.press(14, "e");
    h.press(49, " ");
    say("an accent and a space", h.reads() + ", the host took " + std::to_string(h.taken()));
    h.press(53, "\x1b");
    say("after Escape", h.reads() + ", the host took " + std::to_string(h.taken()) + h.edits());
    h.press(49, " ");
    say("a space with nothing open", "the host took " + std::to_string(h.taken()));
    say("the layout", h.layoutSays());
    h.click(145, 685); // the Analysis panel, which draws 30 pictures a second, and no more after the mouse's
    for (int k = 0; k < 20; ++k) {
        h.move(x + k, y);
        h.run(0.03);
    }
    h.run(0.5);
    const int open = h.drawn();
    const auto since = std::chrono::steady_clock::now(); // run() takes longer where drawing is slow
    h.run(2);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - since).count();
    say("pictures a second with a panel open", std::to_string(std::lround((h.drawn() - open) / took)));
    h.close();
    if (!h.gui->create(h.p, kWindowApi, true) || !h.gui->show(h.p))
        fail("the window of its own was not created");
    h.run(1);
    say("on its own", std::to_string(h.others()) + ", closed " + std::to_string(h.closed));
    h.closeOthers();
    h.run(1);
    say("closed by the player", std::to_string(h.others()) + ", closed " + std::to_string(h.closed));
    h.gui->show(h.p);
    h.run(1);
    say("shown again", std::to_string(h.others()));
    h.playing = false;
    h.p->stop_processing(h.p);
    h.p->deactivate(h.p);
    h.end(); // with its window open
    h.step(0.5);
    say("destroyed", std::to_string(h.others()));
}
#else
void windowed(const clap_plugin_factory_t* factory, const char* id, const std::string& prefix, int x, int y)
{
    WindowHost h(factory, id);
    uint32_t cx = 0, cy = 0;
    const auto say = [&](const char* what, const std::string& more) { std::printf("%s: %s\n", what, more.c_str()); };
    h.tells = tellsSize;
    h.open(cx, cy, tellsSize ? 1 : 0); // a scale of its own, as REAPER tells it
    h.tells = false;
    const std::pair<uint32_t, uint32_t> first { cx, cy };
    h.run(3); // the instrument's name and the drawing settle
    say("opened", std::to_string(cx) + "x" + std::to_string(cy) + ", inside " + h.place() + ", timers " + std::to_string(h.timers.size()));
    writeFile(prefix + "-1.ppm", h.picture());
    h.edits();
    h.click(x, y);
    say("a click, not active", h.answer());
    const std::string before = h.session();
    h.deaf = true;
    h.run(1); // no double click
    h.click(x - 60, y); // off the thumb, which a click only grabs
    const bool saved = h.until([&] { return h.session() != before; });
    h.deaf = false;
    say("a click before the host comes", saved ? "saved" : "lost from the session");
    h.p->activate(h.p, 48000, 1, 512);
    h.p->start_processing(h.p);
    h.playing = true;
    h.run(1);
    h.edits();
    h.click(x, y);
    say("a click, playing", h.answer());
    h.run(2); // a tip that comes is there
    const std::string still = h.picture();
    h.run(0.3);
    const bool quiet = h.picture() == still;
    h.knob = 100;
    h.until([&] { return h.picture() != still; }, 3);
    say("a MIDI knob", !quiet ? "the window moves by itself" : h.picture() != still ? "seen in the window" : "not seen");
    uint32_t sx = 300, sy = 200;
    h.gui->adjust_size(h.p, &sx, &sy);
    say("least size", std::to_string(sx) + "x" + std::to_string(sy));
    sx = 1100, sy = 800;
    h.gui->adjust_size(h.p, &sx, &sy);
    XResizeWindow(h.d, h.w, sx, sy);
    h.gui->set_size(h.p, sx, sy);
    h.run(0.5);
    say("resized", h.place());
    writeFile(prefix + "-2.ppm", h.picture());
    h.gui->hide(h.p);
    const size_t hidden = h.timers.size();
    h.gui->show(h.p);
    h.gui->show(h.p);
    say("timers hidden, shown twice", std::to_string(hidden) + ", " + std::to_string(h.timers.size()));
    h.close();
    say("timers closed", std::to_string(h.timers.size()));
    h.playing = false;
    h.p->stop_processing(h.p);
    h.p->deactivate(h.p);
    h.timers.clear();
    h.open(cx, cy);
    h.run(1.5);
    say("again", h.place());
    XResizeWindow(h.d, h.w, first.first, first.second); // where x, y is the slider
    h.gui->set_size(h.p, first.first, first.second);
    h.run(0.5);
    writeFile(prefix + "-3.ppm", h.picture());
    // the hand's value stays on show, whatever the host still tells of the one before
    h.p->activate(h.p, 48000, 1, 512);
    h.p->start_processing(h.p);
    h.playing = true;
    const auto* const params = (const clap_plugin_params_t*)h.p->get_extension(h.p, CLAP_EXT_PARAMS);
    std::string late = "never late";
    for (int k = 0; k < 24 && late == "never late"; ++k) {
        h.edits();
        h.echo = CLAP_INVALID_ID;
        h.click(x - (k % 2 != 0 ? 0 : 60), y);
        std::string set;
        h.until([&] { set += h.edits(); return set.find(" end ") != std::string::npos; });
        const size_t at = set.find(" set ");
        double was = 0, is = 0;
        if (at == std::string::npos)
            break; // no slider there
        const clap_id id = (clap_id)std::atoi(set.c_str() + at + 5);
        params->get_value(h.p, id, &was);
        h.run(0.8); // no double click
        h.echo = id;
        h.echoed = was;
        h.click(x - (k % 2 != 0 ? 60 : 0), y);
        h.until([&] { return std::any_of(h.out.begin(), h.out.end(), [](const auto& e) { return e.type == CLAP_EVENT_PARAM_VALUE; }); });
        h.echo = CLAP_INVALID_ID;
        params->get_value(h.p, id, &is);
        h.run(1);
        if (is == was)
            continue; // the echo came last: it counts
        const std::string shown = h.picture();
        h.echo = id;
        h.echoed = is; // now it is told the truth
        h.edits();
        h.run(0.5);
        late = h.picture() == shown ? "the hand's value stays" : "an old value on show";
    }
    say("a host's late echo", late);
    h.echo = CLAP_INVALID_ID;
    h.playing = false;
    h.p->stop_processing(h.p);
    h.p->deactivate(h.p);
    h.close();
    h.want = { 900, 640 };
    h.open(cx, cy);
    say("at the size its host knows", std::to_string(cx) + "x" + std::to_string(cy) + ", inside " + h.place());
    h.close();
    // the size it had at 150 %, handed back before the scale (REAPER); one of another scale; the default is one of 100 %
    const auto size = [&](uint32_t w, uint32_t height, double late) {
        h.want = { w, height };
        h.late = late;
        h.open(cx, cy);
        h.run(0.3);
        const std::string s = h.place();
        h.close();
        return s;
    };
    h.open(cx, cy, 1.5);
    h.size(1000, 700);
    h.gui->set_size(h.p, 1000, 700);
    h.run(0.3);
    h.close();
    say("a size, then the scale", size(1000, 700, 1.5) + ", " + size(1500, 1050, 3) + ", " + size(first.first, first.second, 1.5));
    // a session keeps the size (REAPER does for a CLAP, not for a VST3); one of another screen's scaling is sized anew
    h.want = {};
    h.late = 0;
    const auto opened = [&](double scale) {
        h.open(cx, cy, scale);
        h.run(0.3);
        const std::string s = h.place();
        h.close();
        return s;
    };
    h.open(cx, cy, 1.5);
    h.size(1050, 720);
    h.gui->set_size(h.p, 1050, 720);
    h.run(0.3);
    const std::string kept = h.session(); // with its window open
    h.gui->set_size(h.p, 1200, 900);
    h.run(0.3);
    h.close();
    h.load(kept);
    const std::string there = opened(1.5);
    h.load(kept);
    say("a session's size", there + ", " + opened(3));
    h.want = first;
    h.open(cx, cy);
    h.want = {};
    XSync(h.d, False);
    h.close();
    h.open(cx, cy, 1.5);
    h.run(1);
    say("at 150 %", std::to_string(cx) + "x" + std::to_string(cy) + ", inside " + h.place());
    writeFile(prefix + "-4.ppm", h.picture());
    h.gui->set_scale(h.p, 1);
    h.run(0.5);
    say("back at 100 %", h.place());
    h.full = true;
    h.gui->set_scale(h.p, 2);
    h.run(0.5);
    say("at 200 % without room", h.place());
    h.close();
    h.make(300, 200);
    clap_window_t over {};
    over.api = CLAP_WINDOW_API_X11;
    over.x11 = h.w;
    const char* const title = "Track 1: K\xc3\xb6nig";
    if (!h.gui->create(h.p, CLAP_WINDOW_API_X11, true) || !h.gui->set_transient(h.p, &over))
        fail("the window of its own was not created");
    h.gui->suggest_title(h.p, title);
    h.gui->show(h.p);
    h.run(0.5);
    say("on its own", h.named(title));
    h.gui->hide(h.p);
    h.gui->show(h.p);
    h.gui->suggest_title(h.p, "Track 2");
    h.run(0.5);
    say("renamed", h.named("Track 2"));
    say("timers, destroyed with its window open", std::to_string(h.end()));
}
#endif
#endif

const clap_plugin_entry_t* openEntry(const std::string& path)
{
#ifdef _WIN32
    HMODULE m = LoadLibraryA(path.c_str());
    return m != nullptr ? (const clap_plugin_entry_t*)(void*)GetProcAddress(m, "clap_entry") : nullptr;
#else
    std::string file = path;
#ifdef __APPLE__ // a bundle: the code is in it, under the bundle's name
    while (file.size() > 1 && file.back() == '/')
        file.pop_back();
    const std::string name = file.substr(file.rfind('/') + 1);
    file += "/Contents/MacOS/" + name.substr(0, name.rfind('.'));
#endif
    void* const m = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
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
             "[--set id=value] [--rate r] [--block n] [--twice session] [--describe f] [--hostile session] [--reset] [--window prefix --click x,y]");
    std::string load, save, ids, events, wav, twice, about, odd, window;
    int clickX = 0, clickY = 0;
    bool resets = false;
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
        else if (o == "--describe") about = next();
        else if (o == "--hostile") odd = next();
        else if (o == "--reset") resets = true;
        else if (o == "--tells-size") tellsSize = true;
        else if (o == "--window") window = next();
#ifdef __APPLE__
        else if (o == "--value") { if (std::sscanf(next().c_str(), "%d,%d", &valueX, &valueY) != 2) fail("--value x,y"); }
#endif
        else if (o == "--click") { if (std::sscanf(next().c_str(), "%d,%d", &clickX, &clickY) != 2) fail("--click x,y"); }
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
        if (!about.empty() && !writeFile(about, describe(one)))
            fail("cannot write " + about);
        if (!odd.empty()) {
            std::string session;
            if (!readFile(odd, session))
                fail("cannot read " + odd);
            hostile(factory, argv[2], session);
        }
        if (!window.empty()) {
#if defined(PE_HOST_X11) || defined(PE_HOST_COCOA)
            windowed(factory, argv[2], window, clickX, clickY);
#else
            fail("--window: built without a window");
#endif
        }
        if (!load.empty())
            one.load(load);
        if (resets)
            held(one);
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
