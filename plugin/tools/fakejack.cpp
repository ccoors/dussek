// A JACK server for tests: a libjack.so.0 (LD_LIBRARY_PATH) that plays one client an event file, without a server,
// a device or real time, and writes down what the client did.
//   FAKEJACK_EVENTS  the events (hostcommon.hpp's format; without it, silence)
//   FAKEJACK_OUT     the samples, a WAV; FAKEJACK_LOG the client's calls, a line each
//   FAKEJACK_SETTLE  seconds before the first block (default 2): an instrument loads, and the same block meets it every time
//   FAKEJACK_SECONDS of the WAV (default 3)
//   FAKEJACK_BLOCK, FAKEJACK_RATE  256, 48000
//   FAKEJACK_THEN    what comes after: "term" (SIGTERM, the default), "shutdown" (the server goes), "stay" (blocks in
//                    real time until the client goes), "resize" (as term, but the block size doubles half way)
#include "hostcommon.hpp"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <functional>
#include <mutex>
#include <thread>
#include <unistd.h>

namespace {

struct MidiEvent { // jack_midi_event_t
    uint32_t time;
    size_t size;
    uint8_t* buffer;
};
struct Port {
    std::string name;
    bool midi, output;
    std::vector<float> samples;
    std::vector<pe::tool::Event> events;
    std::atomic<bool> linked { false };
    Port(const char* n, bool m, bool o) : name(n), midi(m), output(o) {}
};
using Process = int (*)(uint32_t, void*);
struct Client {
    std::string name;
    Process process = nullptr, blockSize = nullptr;
    void (*shutdown)(void*) = nullptr;
    void (*threadInit)(void*) = nullptr;
    void *processArg = nullptr, *blockSizeArg = nullptr, *shutdownArg = nullptr, *threadInitArg = nullptr;
    std::vector<Port*> ports;
    std::thread thread;
    std::atomic<bool> stop { false };
};

std::string var(const char* name, const char* fallback)
{
    const char* const v = std::getenv(name);
    return v != nullptr ? v : fallback;
}
double number(const char* name, const char* fallback)
{
    double v = 0;
    pe::tool::readNumber(var(name, fallback), v);
    return v;
}
uint32_t gBlock = (uint32_t)number("FAKEJACK_BLOCK", "256");
const uint32_t gRate = (uint32_t)number("FAKEJACK_RATE", "48000");

void log(const char* format, ...)
{
    static std::mutex mutex;
    static std::FILE* const f = [] {
        const std::string p = var("FAKEJACK_LOG", "");
        return p.empty() ? nullptr : std::fopen(p.c_str(), "a");
    }();
    if (f == nullptr)
        return;
    const std::lock_guard<std::mutex> lock(mutex);
    va_list args;
    va_start(args, format);
    std::vfprintf(f, format, args);
    va_end(args);
    std::fputc('\n', f);
    std::fflush(f);
}

void block(Client& c)
{
    for (Port* p : c.ports)
        p->samples.assign(gBlock, p->output ? 0.5f : 0.0f); // what the client does not write shows
    c.process(gBlock, c.processArg);
}

void play(Client& c)
{
    const std::string then = var("FAKEJACK_THEN", "term"), path = var("FAKEJACK_EVENTS", ""), out = var("FAKEJACK_OUT", "");
    std::vector<pe::tool::Event> events;
    std::string error;
    if (!path.empty() && !pe::tool::readEvents(path.c_str(), gRate, events, error))
        log("%s", error.c_str());
    if (c.threadInit != nullptr)
        c.threadInit(c.threadInitArg);
    Port *in = nullptr, *left = nullptr, *right = nullptr;
    for (Port* p : c.ports)
        if (p->midi || p->output)
            (p->midi ? in : left == nullptr ? left : right) = p;
    for (double left = number("FAKEJACK_SETTLE", "2"); left > 0 && !c.stop; left -= 0.05)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::vector<float> l, r;
    const uint64_t frames = (uint64_t)(number("FAKEJACK_SECONDS", "3") * gRate);
    size_t at = 0;
    bool resized = then != "resize";
    for (uint64_t pos = 0; pos < frames && !c.stop; pos += gBlock) {
        if (!resized && pos >= frames / 2) {
            resized = true;
            gBlock *= 2;
            if (c.blockSize != nullptr)
                c.blockSize(gBlock, c.blockSizeArg);
        }
        if (in != nullptr) {
            in->events.clear();
            for (; at < events.size() && events[at].frame < pos + gBlock; ++at) {
                in->events.push_back(events[at]);
                in->events.back().frame -= pos;
            }
        }
        block(c);
        if (left != nullptr && right != nullptr) {
            l.insert(l.end(), left->samples.begin(), left->samples.end());
            r.insert(r.end(), right->samples.begin(), right->samples.end());
        }
    }
    if (in != nullptr)
        in->events.clear();
    if (!out.empty())
        pe::tool::writeWav(out.c_str(), l, r, gRate);
    log("played");
    if (then == "shutdown") {
        if (c.shutdown != nullptr)
            c.shutdown(c.shutdownArg);
        return;
    }
    if (then != "stay")
        kill(getpid(), SIGTERM);
    for (auto next = std::chrono::steady_clock::now(); !c.stop; std::this_thread::sleep_until(next)) {
        block(c);
        next += std::chrono::microseconds(1000000ull * gBlock / gRate);
    }
}

} // namespace

#define API extern "C" __attribute__((visibility("default")))

API Client* jack_client_open(const char* name, int options, int* status, ...)
{
    if (status != nullptr)
        *status = 0;
    log("open %s, options %d", name, options);
    auto* const c = new Client;
    c->name = name;
    return c;
}
API int jack_client_close(Client* c)
{
    log("close");
    c->stop = true;
    if (c->thread.joinable())
        c->thread.join();
    for (Port* p : c->ports)
        delete p;
    delete c;
    return 0;
}
API char* jack_get_client_name(Client* c) { return c->name.data(); }
API uint32_t jack_get_sample_rate(Client*) { return gRate; }
API uint32_t jack_get_buffer_size(Client*) { return gBlock; }
API int jack_set_process_callback(Client* c, Process f, void* arg)
{
    c->process = f;
    c->processArg = arg;
    return 0;
}
API int jack_set_buffer_size_callback(Client* c, Process f, void* arg)
{
    c->blockSize = f;
    c->blockSizeArg = arg;
    return 0;
}
API int jack_set_sample_rate_callback(Client*, Process, void*) { return 0; }
API int jack_set_thread_init_callback(Client* c, void (*f)(void*), void* arg)
{
    c->threadInit = f;
    c->threadInitArg = arg;
    return 0;
}
API void jack_on_shutdown(Client* c, void (*f)(void*), void* arg)
{
    c->shutdown = f;
    c->shutdownArg = arg;
}
API int jack_activate(Client* c)
{
    log("activate");
    c->thread = std::thread([c] { play(*c); });
    return 0;
}
API int jack_deactivate(Client* c)
{
    log("deactivate");
    c->stop = true;
    if (c->thread.joinable())
        c->thread.join();
    return 0;
}
API Port* jack_port_register(Client* c, const char* name, const char* type, unsigned long flags, unsigned long)
{
    log("port %s, %s, flags %lu", name, type, flags);
    c->ports.push_back(new Port(name, std::strstr(type, "midi") != nullptr, (flags & 2) != 0));
    return c->ports.back();
}
API int jack_port_unregister(Client*, Port* p)
{
    log("unregister %s", p->name.c_str());
    return 0;
}
API void* jack_port_get_buffer(Port* p, uint32_t) { return p->midi ? (void*)p : (void*)p->samples.data(); }
API uint64_t jack_port_uuid(const Port* p) { return std::hash<std::string>()(p->name) | 1; }
API int jack_set_property(Client* c, uint64_t uuid, const char* key, const char* value, const char* type)
{
    for (const Port* p : c->ports)
        if (jack_port_uuid(p) == uuid)
            log("property of %s: %s = %s (%s)", p->name.c_str(), key, value, type);
    return 0;
}
API int jack_port_connected(const Port* p) { return p->linked; }
API int jack_connect(Client* c, const char* from, const char* to)
{
    log("connect %s to %s", from, to);
    for (Port* p : c->ports)
        if (c->name + ":" + p->name == from)
            p->linked = true;
    return 0;
}
/// two playback ports, all there is
API const char** jack_get_ports(Client*, const char*, const char*, unsigned long flags)
{
    if (flags != 0x5) // a device's inputs
        return nullptr;
    auto** const p = (const char**)std::calloc(3, sizeof(char*));
    p[0] = "speakers:playback_1";
    p[1] = "speakers:playback_2";
    return p;
}
API Port* jack_port_by_name(Client*, const char*) { return nullptr; }
API void jack_free(void* p) { std::free(p); }
API uint32_t jack_midi_get_event_count(void* p) { return (uint32_t)((Port*)p)->events.size(); }
API int jack_midi_event_get(MidiEvent* e, void* p, uint32_t i)
{
    std::vector<pe::tool::Event>& all = ((Port*)p)->events;
    if (i >= all.size())
        return -1;
    const uint8_t kind = all[i].msg[0] & 0xF0;
    *e = { (uint32_t)all[i].frame, kind == 0xC0 || kind == 0xD0 ? 2u : 3u, all[i].msg };
    return 0;
}
