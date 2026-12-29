// The standalone as a JACK client. libjack is opened at run time (no JACK installed: the native audio), so its few
// types and functions stand here.
#include "Autoconnect.hpp"
#include "host/standalone/AudioDriver.hpp"

#include <chrono>
#include <cstdlib>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace pe::host {
namespace {

struct jack_client_t;
struct jack_port_t;
struct jack_midi_event_t {
    uint32_t time;
    size_t size;
    uint8_t* buffer;
};
constexpr int kNoStartServer = 0x01;
constexpr unsigned long kIsInput = 0x1, kIsOutput = 0x2, kIsPhysical = 0x4;
constexpr const char *kAudio = "32 bit float mono audio", *kMidi = "8 bit raw midi";

struct Library {
#ifdef _WIN32
#define PE_JACK_CALL __cdecl
#else
#define PE_JACK_CALL
#endif
    using Block = int(PE_JACK_CALL*)(uint32_t, void*);
    using Notice = void(PE_JACK_CALL*)(void*);
    jack_client_t*(PE_JACK_CALL* client_open)(const char*, int, int*, ...);
    int(PE_JACK_CALL* client_close)(jack_client_t*);
    char*(PE_JACK_CALL* get_client_name)(jack_client_t*);
    uint32_t(PE_JACK_CALL* get_sample_rate)(jack_client_t*);
    uint32_t(PE_JACK_CALL* get_buffer_size)(jack_client_t*);
    int(PE_JACK_CALL* set_process_callback)(jack_client_t*, Block, void*);
    int(PE_JACK_CALL* set_buffer_size_callback)(jack_client_t*, Block, void*);
    int(PE_JACK_CALL* set_sample_rate_callback)(jack_client_t*, Block, void*);
    void(PE_JACK_CALL* on_shutdown)(jack_client_t*, Notice, void*);
    int(PE_JACK_CALL* activate)(jack_client_t*);
    int(PE_JACK_CALL* deactivate)(jack_client_t*);
    jack_port_t*(PE_JACK_CALL* port_register)(jack_client_t*, const char*, const char*, unsigned long, unsigned long);
    int(PE_JACK_CALL* port_unregister)(jack_client_t*, jack_port_t*);
    void*(PE_JACK_CALL* port_get_buffer)(jack_port_t*, uint32_t);
    int(PE_JACK_CALL* port_connected)(const jack_port_t*);
    int(PE_JACK_CALL* connect)(jack_client_t*, const char*, const char*);
    const char**(PE_JACK_CALL* get_ports)(jack_client_t*, const char*, const char*, unsigned long);
    void(PE_JACK_CALL* free)(void*);
    uint32_t(PE_JACK_CALL* midi_get_event_count)(void*);
    int(PE_JACK_CALL* midi_event_get)(jack_midi_event_t*, void*, uint32_t);
    // an old server's library may be without them
    uint64_t(PE_JACK_CALL* port_uuid)(const jack_port_t*);
    int(PE_JACK_CALL* set_property)(jack_client_t*, uint64_t, const char*, const char*, const char*);

    bool load()
    {
#if defined(__APPLE__)
        const char* const names[] = { "libjack.0.dylib", "/usr/local/lib/libjack.0.dylib", "/opt/homebrew/lib/libjack.0.dylib" };
#elif defined(_WIN64)
        const char* const names[] = { "libjack64.dll" };
#elif defined(_WIN32)
        const char* const names[] = { "libjack.dll" };
#else
        const char* const names[] = { "libjack.so.0" };
#endif
        for (const char* n : names)
#ifdef _WIN32
            if ((fFile = LoadLibraryA(n)) != nullptr)
#else
            if ((fFile = dlopen(n, RTLD_NOW | RTLD_LOCAL)) != nullptr)
#endif
                break;
        if (fFile == nullptr)
            return false;
        find(port_uuid, "jack_port_uuid");
        find(set_property, "jack_set_property");
        bool all = true;
#define PE_FIND(f) all = find(f, "jack_" #f) && all;
        PE_FIND(client_open) PE_FIND(client_close) PE_FIND(get_client_name) PE_FIND(get_sample_rate) PE_FIND(get_buffer_size)
        PE_FIND(set_process_callback) PE_FIND(set_buffer_size_callback) PE_FIND(set_sample_rate_callback) PE_FIND(on_shutdown)
        PE_FIND(activate) PE_FIND(deactivate) PE_FIND(port_register) PE_FIND(port_unregister) PE_FIND(port_get_buffer)
        PE_FIND(port_connected) PE_FIND(connect) PE_FIND(get_ports) PE_FIND(free) PE_FIND(midi_get_event_count) PE_FIND(midi_event_get)
#undef PE_FIND
        return all;
    }

private:
    template <typename F> bool find(F& f, const char* name)
    {
#ifdef _WIN32
        f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(fFile, name)));
#else
        f = reinterpret_cast<F>(dlsym(fFile, name));
#endif
        return f != nullptr;
    }
#ifdef _WIN32
    HMODULE fFile = nullptr;
#else
    void* fFile = nullptr;
#endif
};

class JackDriver final : public AudioDriver {
public:
    JackDriver(const Library& jack, jack_client_t* client)
        : j(jack)
        , fClient(client)
        , fRate(j.get_sample_rate(client))
        , fFrames(j.get_buffer_size(client))
    {
        fIn = { port("audio_in_1", "Audio Input 1", false), port("audio_in_2", "Audio Input 2", false) };
        fOut = { port("audio_out_1", "Audio Output 1", true), port("audio_out_2", "Audio Output 2", true) };
        fMidi = j.port_register(client, "events-in", kMidi, kIsInput, 0);
    }
    ~JackDriver() override
    {
        if (fGone) // the client went with its server
            return;
        for (jack_port_t* p : { fMidi, fIn[0], fIn[1], fOut[0], fOut[1] })
            if (p != nullptr)
                j.port_unregister(fClient, p);
        j.client_close(fClient);
    }
    bool good() const { return fMidi != nullptr && fIn[0] != nullptr && fIn[1] != nullptr && fOut[0] != nullptr && fOut[1] != nullptr; }

    double sampleRate() const override { return fRate; }
    uint32_t bufferSize() const override { return fFrames; }
    bool gone() const override { return fGone; }

    bool start(AudioClient& client) override
    {
        fPlayed = &client;
        j.set_process_callback(fClient, [](uint32_t n, void* p) { return self(p).process(n); }, this);
        j.set_buffer_size_callback(fClient, [](uint32_t n, void* p) { return self(p).configure(self(p).fRate, n); }, this);
        j.set_sample_rate_callback(fClient, [](uint32_t n, void* p) { return self(p).configure(n, self(p).fFrames); }, this);
        j.on_shutdown(fClient, [](void* p) { self(p).fGone = true; }, this);
        fStarted = Clock::now();
        return j.activate(fClient) == 0;
    }
    void stop() override
    {
        if (!fGone)
            j.deactivate(fClient);
    }

    /// Under PipeWire nothing links a JACK client's ports. If nothing else has (a session manager, the user's routing) half
    /// a second after the start, the outputs go to the first playback device (pe::autoconnectPlan).
    void idle() override
    {
#ifdef __linux__
        using namespace std::chrono_literals;
        const auto since = Clock::now() - fStarted;
        if (fLinked || fGone || since < 500ms)
            return;
        fLinked = since > 10s || !autoconnectWanted(std::getenv("DUSSEK_AUTOCONNECT")) || j.port_connected(fOut[0]) > 0 || j.port_connected(fOut[1]) > 0;
        if (fLinked)
            return;
        std::vector<std::string> devices;
        if (const char** const names = j.get_ports(fClient, nullptr, kAudio, kIsInput | kIsPhysical)) {
            for (const char** n = names; *n != nullptr; ++n)
                devices.emplace_back(*n);
            j.free(names);
        }
        const std::string me = std::string(j.get_client_name(fClient)) + ":";
        for (const auto& [from, to] : autoconnectPlan({ me + "audio_out_1", me + "audio_out_2" }, devices)) {
            j.connect(fClient, from.c_str(), to.c_str());
            fLinked = true; // else there is no device yet
        }
#endif
    }

private:
    using Clock = std::chrono::steady_clock;
    static JackDriver& self(void* p) { return *static_cast<JackDriver*>(p); }

    jack_port_t* port(const char* symbol, const char* name, bool output)
    {
        jack_port_t* const p = j.port_register(fClient, symbol, kAudio, output ? kIsOutput : kIsInput, 0);
        const uint64_t id = p != nullptr && j.port_uuid != nullptr && j.set_property != nullptr ? j.port_uuid(p) : 0;
        if (id != 0) {
            const std::string order = std::to_string(fPorts);
            j.set_property(fClient, id, "http://jackaudio.org/metadata/pretty-name", name, "text/plain");
            j.set_property(fClient, id, "http://jackaudio.org/metadata/order", order.c_str(), "http://www.w3.org/2001/XMLSchema#integer");
            j.set_property(fClient, id, "http://jackaudio.org/metadata/signal-type", "AUDIO", "text/plain");
        }
        ++fPorts;
        return p;
    }

    int process(uint32_t frames)
    {
        const float* in[2];
        float* out[2];
        for (int i = 0; i < 2; ++i) {
            in[i] = (const float*)j.port_get_buffer(fIn[i], frames);
            out[i] = (float*)j.port_get_buffer(fOut[i], frames);
        }
        void* const midi = j.port_get_buffer(fMidi, frames);
        uint32_t n = 0;
        jack_midi_event_t e;
        for (uint32_t i = 0, count = j.midi_get_event_count(midi); i < count && n < fEvents.size(); ++i) {
            if (j.midi_event_get(&e, midi, i) != 0 || e.size == 0 || e.size > MidiEvent::kDataSize)
                continue; // a SysEx: not the plugin's
            fEvents[n] = { e.time, (uint32_t)e.size, {} };
            std::memcpy(fEvents[n++].data, e.buffer, e.size);
        }
        fPlayed->process(in, out, frames, fEvents.data(), n);
        return 0;
    }
    int configure(uint32_t rate, uint32_t frames)
    {
        fRate = rate;
        fFrames = frames;
        fPlayed->configure(rate, frames);
        return 0;
    }

    const Library& j;
    jack_client_t* const fClient;
    std::atomic<uint32_t> fRate, fFrames;
    std::atomic<bool> fGone { false };
    int fPorts = 0;
    std::array<jack_port_t*, 2> fIn {}, fOut {};
    jack_port_t* fMidi = nullptr;
    AudioClient* fPlayed = nullptr;
    std::array<MidiEvent, kMaxBlockEvents> fEvents {}; // audio thread
    Clock::time_point fStarted;
    bool fLinked = false;
};

} // namespace

std::unique_ptr<AudioDriver> openJack(const char* name)
{
    static Library jack {}; // stays open: the server's threads run its code
    static const bool there = jack.load();
    int status = 0;
    jack_client_t* const client = there ? jack.client_open(name, kNoStartServer, &status) : nullptr;
    if (client == nullptr)
        return nullptr;
    auto driver = std::make_unique<JackDriver>(jack, client);
    return driver->good() ? std::move(driver) : nullptr;
}

} // namespace pe::host
