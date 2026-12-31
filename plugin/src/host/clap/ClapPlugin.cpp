// Our CLAP: holds a pe::host::Plugin, is its Host and, with a window, the window's owner.
// What it saves, the IDs and the order things are applied in are DPF's, which made the CLAP up to 0.6.0
// (docs/compatibility.md): a parameter's ID is its host index, the session is SessionText.
// Compiled once more inside clap-wrapper (cmake/Wrappers.cmake) it is the VST3 (PE_WRAPPED_VST3), with the IDs and the
// class ID of DPF's, and the AudioUnit (PE_WRAPPED_AU), with the shipped presets as its factory presets. In both a
// parameter shows itself as it did in DPF's (PE_WRAPPED).
#include "host/EditQueue.hpp"
#include "host/Plugin.hpp"
#include "host/SessionText.hpp"
#ifdef PE_CLAP_UI
#include "host/Window.hpp"
#endif
#include "About.hpp"
#include "Numbers.hpp"
#include "PluginTarget.hpp"
#include "Presets.hpp"

#include <clap/clap.h>
#if defined(PE_WRAPPED_VST3) || defined(PE_WRAPPED_AU)
#define PE_WRAPPED
#endif
#ifdef PE_WRAPPED_VST3
#include <clapwrapper/vst3.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pe::host {
namespace {

// never freed: a host that ends without destroying its plugins leaves their threads reading it
std::string& gPath = *new std::string; // the .clap file, or macOS's bundle (the entry's init); of a VST3 the bundle

// a parameter's ID: its host index, after what DPF's VST3 had before it (its own, one for each MIDI controller)
#if !defined(PE_WRAPPED_VST3)
constexpr clap_id kFirstId = 0;
#elif defined(PE_CLAP_UI)
constexpr clap_id kFirstId = 2084;
#else
constexpr clap_id kFirstId = 2082;
#endif

#if defined(__APPLE__)
constexpr const char* kWindowApi = CLAP_WINDOW_API_COCOA;
#elif defined(_WIN32)
constexpr const char* kWindowApi = CLAP_WINDOW_API_WIN32;
#else
constexpr const char* kWindowApi = CLAP_WINDOW_API_X11;
#define PE_HOST_TIMER 1 // X11's events come when we look for them: the host's timer drives the window
#endif
constexpr uint32_t kIdleMs = 16;

template <size_t N> void copyText(char (&to)[N], const std::string& from)
{
    const size_t n = std::min(from.size(), N - 1);
    std::memcpy(to, from.data(), n);
    to[n] = '\0';
}

class ClapPlugin final : private Host
#ifdef PE_CLAP_UI
    , private WindowOwner
#endif
{
public:
    explicit ClapPlugin(const clap_host_t* host);
    const clap_plugin_t* clap() { return &fClap; }

private:
    static ClapPlugin& self(const clap_plugin_t* p) { return *(ClapPlugin*)p->plugin_data; }
    template <typename T> const T* hostExtension(const char* id) const { return (const T*)fHost->get_extension(fHost, id); }

    // ---- Host
    double sampleRate() const override { return fRate; }
    uint32_t bufferSize() const override { return fBuffer; }
    bool dummy() const override { return false; }
    void setLatency(uint32_t frames) override { fLatency = frames; }
    bool requestParameter(uint32_t index, float value) override;
    std::string resources() const override
    {
#if defined(__APPLE__) || defined(PE_WRAPPED_VST3)
        return gPath + "/Contents/Resources";
#elif defined(_WIN32)
        return gPath + "\\resources";
#else
        return gPath + "/resources";
#endif
    }

    // ---- the plugin's life (main thread)
    bool init();
    bool activate(double rate, uint32_t frames);

    // ---- playing (audio thread)
    clap_process_status process(const clap_process_t& p);
    void takeEdits(const clap_output_events_t* out);
    void takeEvent(const clap_event_header_t& e, bool notes, const clap_output_events_t* out);
    void addMidi(uint32_t frame, uint8_t a, uint8_t b, uint8_t c);
    void showOutputs();
    void showValue(uint32_t index, float value);
    static void tell(const clap_output_events_t* out, uint16_t type, uint32_t index, float value, uint32_t frame);

    // ---- params
    void flush(const clap_input_events_t* in, const clap_output_events_t* out);
    float value(uint32_t index) const; // main thread
    /// false: no parameter has this ID
    bool indexOf(clap_id id, uint32_t& index) const { return (index = id - kFirstId) < fParams.size(); }
    bool paramInfo(uint32_t index, clap_param_info_t& info) const;
    bool valueText(clap_id id, double v, char* to, uint32_t size) const;
    bool textValue(clap_id id, const char* text, double& v) const;

    // ---- state
    bool save(const clap_ostream_t& to) const;
    bool load(const clap_istream_t& from);
    void setProgram(uint32_t index);
    void valuesChanged(); // told to the host and the window

    static const void* extension(const clap_plugin_t* p, const char* id);

    const clap_host_t* const fHost;
    clap_plugin_t fClap {};
    const clap_host_params_t* fHostParams = nullptr;
    const clap_host_latency_t* fHostLatency = nullptr;

    double fRate = 44100; // until the host activates the plugin
    uint32_t fBuffer = 1024;
    std::vector<ParamDesc> fParams;
    std::vector<std::string> fStates; // the keys, sorted
    int fProgram = 0;
    std::atomic<bool> fReset { false }; // the host wants silence before the next block
    std::atomic<uint32_t> fLatency { 0 };
    uint32_t fToldLatency = 0;
    std::atomic<bool> fRestartAsked { false };

    // what the window is to show: values the host or the plugin set (written by the audio side)
    struct Shown {
        std::atomic<float> value { 0 };
        std::atomic<bool> changed { false };
    };
    std::vector<Shown> fShown;
    std::unique_ptr<EditQueue> fEdits;

    // the audio side's
    static constexpr uint32_t kMaxEvents = 1024, kMaxKeys = 64;
    std::array<MidiEvent, kMaxEvents> fEvents {};
    uint32_t fEventCount = 0;
    std::array<MidiEvent, kMaxKeys> fKeys {}; // the window's, until the next block
    uint32_t fKeyCount = 0;
    const clap_output_events_t* fOut = nullptr; // while the plugin runs

#ifdef PE_CLAP_UI
    // ---- WindowOwner
    void editParameter(uint32_t index, bool begin) override;
    void setParameterValue(uint32_t index, float value) override;
    void setState(const char* key, const char* value) override { fPlugin->setState(key, value); }
    void sendNote(uint8_t channel, uint8_t key, uint8_t velocity) override;
    bool requestSize(WindowSize s) override;
    void idle() override;
    void push(const Edit& e);

    // ---- gui
    static const clap_plugin_gui_t* gui();
    bool createWindow(bool floating);
    void destroyWindow();
    bool openWindow();
    bool show();
    bool hide();
    void refreshWindow();
    /// the host's units: points on macOS, pixels elsewhere
    static constexpr const char* kSizeKey = "window_size"; // the session's, no state of the plugin's
    std::string windowSize() const;
    void setWindowSize(const std::string& text);
    std::string uiState() const;
    double unit() const
    {
#ifdef __APPLE__
        return fWindow != nullptr ? fWindow->scale() : 1.0;
#else
        return 1.0;
#endif
    }

    const clap_host_gui_t* fHostGui = nullptr;
    const clap_host_timer_support_t* fHostTimer = nullptr;
    clap_id fTimer = CLAP_INVALID_ID;
    bool fGui = false, fFloating = false, fShownWindow = false;
    double fScale = 0; // the host's; 0: it named none
    WindowSize fSize { 0, 0 }; // the next window's in the host's units, 0: the default
    double fSizeScale = 0;     // the host's, then
    bool fHadWindow = false;   // here or in the session: the UI state is its own, also where it is the default one
    uintptr_t fParent = 0, fTransient = 0;
    std::string fTitle;
    std::vector<bool> fGestures; // the ones begun
#endif
    std::unique_ptr<Plugin> fPlugin; // it calls the Host's functions until it is gone
#ifdef PE_CLAP_UI
    std::unique_ptr<Window> fWindow; // last: closing, it still sets parameters
#endif
};

const clap_plugin_descriptor_t* descriptor()
{
    static const char* const features[] = { PE_PLUGIN_CLAP_FEATURES, nullptr };
    static const std::string version = [] {
        const Version v = pluginVersion();
        return std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch);
    }();
    static const clap_plugin_descriptor_t d = { CLAP_VERSION, identity(kKind).clapId, identity(kKind).name, kPluginBrand,
        kProjectUrl, "", "", version.c_str(), identity(kKind).description, features };
    return &d;
}

// ---- life

ClapPlugin::ClapPlugin(const clap_host_t* host)
    : fHost(host)
{
    fClap.desc = descriptor();
    fClap.plugin_data = this;
    fClap.init = [](const clap_plugin_t* p) { return self(p).init(); };
    fClap.destroy = [](const clap_plugin_t* p) {
#ifdef PE_CLAP_UI
        self(p).hide(); // a host that leaves the window open gets its timer back
#endif
        delete &self(p);
    };
    fClap.activate = [](const clap_plugin_t* p, double rate, uint32_t, uint32_t most) { return self(p).activate(rate, most); };
    fClap.deactivate = [](const clap_plugin_t*) {};
    fClap.start_processing = [](const clap_plugin_t*) { return true; };
    fClap.stop_processing = [](const clap_plugin_t*) {};
    // never a restart: a wrapper resets as it stops, each restart would ask for the next and end every held note
    fClap.reset = [](const clap_plugin_t* p) { self(p).fReset = true; };
    fClap.process = [](const clap_plugin_t* p, const clap_process_t* pr) { return self(p).process(*pr); };
    fClap.get_extension = extension;
    fClap.on_main_thread = [](const clap_plugin_t*) {};
}

bool ClapPlugin::init()
{
    fHostParams = hostExtension<clap_host_params_t>(CLAP_EXT_PARAMS);
    fHostLatency = hostExtension<clap_host_latency_t>(CLAP_EXT_LATENCY);
    const Counts n = counts();
    fEdits = std::make_unique<EditQueue>(n.params);
    fShown = std::vector<Shown>(n.params);
    fPlugin = createPlugin(*this);
    for (uint32_t i = 0; i < n.params; ++i)
        fParams.push_back(fPlugin->param(i));
    for (uint32_t i = 0; i < n.states; ++i)
        fStates.push_back(fPlugin->state(i).key);
    std::sort(fStates.begin(), fStates.end());
    for (uint32_t i = 0; i < n.params; ++i)
        fShown[i].value = fPlugin->getParameter(i);
    fToldLatency = fLatency;
#ifdef PE_CLAP_UI
    fHostGui = hostExtension<clap_host_gui_t>(CLAP_EXT_GUI);
    fHostTimer = hostExtension<clap_host_timer_support_t>(CLAP_EXT_TIMER_SUPPORT);
    fGestures.resize(n.params);
#endif
    return true;
}

bool ClapPlugin::activate(double rate, uint32_t frames)
{
    if (rate != fRate) {
        fRate = rate;
        fPlugin->sampleRateChanged(rate);
    }
    if (frames != fBuffer) {
        fBuffer = frames;
        fPlugin->bufferSizeChanged(frames);
    }
    fPlugin->activate();
    fRestartAsked = false;
    if (const uint32_t now = fLatency; now != fToldLatency) {
        fToldLatency = now;
        if (fHostLatency != nullptr)
            fHostLatency->changed(fHost); // allowed here alone
    }
    return true;
}

// ---- playing

void ClapPlugin::tell(const clap_output_events_t* out, uint16_t type, uint32_t index, float value, uint32_t frame)
{
    if (out == nullptr)
        return;
    if (type == CLAP_EVENT_PARAM_VALUE) {
        const clap_event_param_value_t e = { { sizeof(e), frame, CLAP_CORE_EVENT_SPACE_ID, type, CLAP_EVENT_IS_LIVE }, index + kFirstId, nullptr, -1, -1, -1, -1, value };
        out->try_push(out, &e.header);
    } else {
        const clap_event_param_gesture_t e = { { sizeof(e), frame, CLAP_CORE_EVENT_SPACE_ID, type, CLAP_EVENT_IS_LIVE }, index + kFirstId };
        out->try_push(out, &e.header);
    }
}

void ClapPlugin::showValue(uint32_t index, float value)
{
    fShown[index].value.store(value, std::memory_order_relaxed);
    fShown[index].changed.store(true, std::memory_order_release);
}

bool ClapPlugin::requestParameter(uint32_t index, float value)
{
    if (fOut == nullptr || index >= fShown.size())
        return false;
    tell(fOut, CLAP_EVENT_PARAM_VALUE, index, value, 0);
    showValue(index, value);
    return true;
}

/// the window's edits: into the plugin and on to the host
void ClapPlugin::takeEdits(const clap_output_events_t* out)
{
    fEdits->drain([&](const Edit& e) {
        switch (e.kind) {
        case Edit::Begin: tell(out, CLAP_EVENT_PARAM_GESTURE_BEGIN, e.index, 0, 0); break;
        case Edit::End: tell(out, CLAP_EVENT_PARAM_GESTURE_END, e.index, 0, 0); break;
        case Edit::Set:
            fPlugin->setParameter(e.index, e.value);
            tell(out, CLAP_EVENT_PARAM_VALUE, e.index, e.value, 0);
            break;
        case Edit::Note:
            if (fKeyCount < kMaxKeys)
                fKeys[fKeyCount++] = { 0, 3, { e.midi[0], e.midi[1], e.midi[2], 0 } };
            break;
        }
    });
}

void ClapPlugin::addMidi(uint32_t frame, uint8_t a, uint8_t b, uint8_t c)
{
    if (fEventCount < kMaxEvents)
        fEvents[fEventCount++] = { frame, 3, { a, b, c, 0 } };
}

void ClapPlugin::takeEvent(const clap_event_header_t& h, bool notes, const clap_output_events_t* out)
{
    if (h.space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;
    if (h.type == CLAP_EVENT_PARAM_VALUE && h.size >= sizeof(clap_event_param_value_t)) {
        const auto& e = (const clap_event_param_value_t&)h;
        uint32_t index;
        if (!indexOf(e.param_id, index) || fParams[index].output)
            return;
        const ParamDesc& p = fParams[index]; // a wrapper's steps come back from 0..1, a little off
        const float v = p.integer || p.boolean ? std::round((float)e.value) : (float)e.value;
        fPlugin->setParameter(index, v);
        showValue(index, v);
    } else if (notes && h.type == CLAP_EVENT_MIDI && h.size >= sizeof(clap_event_midi_t)) {
        const auto& e = (const clap_event_midi_t&)h;
        if (e.port_index == 0)
            addMidi(h.time, e.data[0], e.data[1], e.data[2]);
    } else if (notes && (h.type == CLAP_EVENT_NOTE_ON || h.type == CLAP_EVENT_NOTE_OFF) && h.size >= sizeof(clap_event_note_t)) {
        // the port asks for MIDI alone, but Bitwig and the wrappers to other formats send these anyway
        const auto& e = (const clap_event_note_t&)h;
        if (e.port_index > 0 || e.key < 0 || e.key > 127)
            return;
        const int velocity = std::clamp((int)(std::clamp(e.velocity, 0.0, 1.0) * 127 + 0.5), 0, 127);
        addMidi(h.time, (uint8_t)((h.type == CLAP_EVENT_NOTE_ON ? 0x90 : 0x80) | (std::max<int>(e.channel, 0) & 0x0F)), (uint8_t)e.key, (uint8_t)velocity);
        if (h.type == CLAP_EVENT_NOTE_OFF && out != nullptr) { // else a host, or a wrapper, keeps it among the sounding ones
            const clap_event_note_t end = { { sizeof(end), h.time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_END, 0 }, e.note_id, e.port_index, e.channel, e.key, 0 };
            out->try_push(out, &end.header);
        }
    }
}

/// the diagnostics' values that changed: the window's alone (a host took them for the parameter touched last)
void ClapPlugin::showOutputs()
{
    for (uint32_t i = 0; i < fParams.size(); ++i) {
        if (!fParams[i].output)
            continue;
        const float v = fPlugin->getParameter(i);
        if (v == fShown[i].value.load(std::memory_order_relaxed))
            continue;
        showValue(i, v);
    }
}

clap_process_status ClapPlugin::process(const clap_process_t& p)
{
    if (fReset.exchange(false))
        fPlugin->reset(); // here, whatever thread it came from
    takeEdits(p.out_events);
    fEventCount = 0;
    if (p.in_events != nullptr)
        for (uint32_t i = 0, n = p.in_events->size(p.in_events); i < n; ++i)
            if (const clap_event_header_t* const e = p.in_events->get(p.in_events, i))
                takeEvent(*e, true, p.out_events);
    const uint32_t last = fEventCount != 0 ? fEvents[fEventCount - 1].frame : 0;
    for (uint32_t i = 0; i < fKeyCount; ++i)
        addMidi(last, fKeys[i].data[0], fKeys[i].data[1], fKeys[i].data[2]);
    fKeyCount = 0;
    if (p.frames_count == 0)
        return CLAP_PROCESS_CONTINUE;

    const auto channels = [](const clap_audio_buffer_t* buffers, uint32_t count, auto* to, uint32_t want) {
        uint32_t n = 0;
        for (uint32_t b = 0; b < count; ++b)
            for (uint32_t c = 0; c < buffers[b].channel_count; ++c, ++n)
                if (n < want)
                    to[n] = buffers[b].data32 != nullptr ? buffers[b].data32[c] : nullptr;
        return n == want && std::all_of(to, to + want, [](auto* x) { return x != nullptr; });
    };
    constexpr uint32_t kIn = PE_PLUGIN_NUM_INPUTS, kOut = PE_PLUGIN_NUM_OUTPUTS;
    const float* in[kIn + 1] = {};
    float* out[kOut] = {};
    if (!channels(p.audio_inputs, p.audio_inputs_count, in, kIn) || !channels(p.audio_outputs, p.audio_outputs_count, out, kOut))
        return CLAP_PROCESS_ERROR;

    fOut = p.out_events;
    fPlugin->run(kIn != 0 ? in : nullptr, out, p.frames_count, fEvents.data(), fEventCount);
    fOut = nullptr;
    showOutputs();
    if (fLatency != fToldLatency && !fRestartAsked.exchange(true))
        fHost->request_restart(fHost); // told in activate()
    return CLAP_PROCESS_CONTINUE;
}

// ---- params

/// no processing beside it: the main thread while the plugin is not active, else the audio thread
void ClapPlugin::flush(const clap_input_events_t* in, const clap_output_events_t* out)
{
    takeEdits(out);
    if (in != nullptr)
        for (uint32_t i = 0, n = in->size(in); i < n; ++i)
            if (const clap_event_header_t* const e = in->get(in, i))
                takeEvent(*e, false, out);
    showOutputs();
}

float ClapPlugin::value(uint32_t index) const
{
    float v;
    return fEdits->pendingValue(index, v) ? v : fPlugin->getParameter(index); // the window's last word, taken or not
}

bool ClapPlugin::paramInfo(uint32_t index, clap_param_info_t& info) const
{
    if (index >= fParams.size())
        return false;
    const ParamDesc& p = fParams[index];
    info = {};
    info.id = index + kFirstId;
    // a host lists the steps one by one (REAPER: a number of 24 bits takes a minute and 7 GB): none for a mere number
    const bool steps = p.boolean || (p.integer && p.max - p.min <= 4096);
    info.flags = (p.output ? CLAP_PARAM_IS_READONLY : p.automatable ? CLAP_PARAM_IS_AUTOMATABLE : 0)
        | (steps ? CLAP_PARAM_IS_STEPPED : 0) | (p.hidden ? CLAP_PARAM_IS_HIDDEN : 0);
    copyText(info.name, p.name);
    // the folder a host shows the parameter in
    if (p.group >= 0)
        copyText(info.module, fPlugin->group((uint32_t)p.group).name);
#ifdef PE_WRAPPED
    if (!p.labels.empty())
        info.flags |= CLAP_PARAM_IS_ENUM;
#endif
    info.min_value = p.min;
    info.max_value = p.max;
    info.default_value = p.def;
    return true;
}

bool ClapPlugin::valueText(clap_id id, double v, char* to, uint32_t size) const
{
    uint32_t index;
    if (!indexOf(id, index) || size == 0)
        return false;
    const ParamDesc& p = fParams[index];
    if (p.boolean)
        v = v > p.min + (p.max - p.min) * 0.5f ? p.max : p.min;
    else if (p.integer)
        v = std::round(v);
    if (v >= 0 && v < (double)p.labels.size() && v == std::floor(v))
        std::snprintf(to, size, "%s", p.labels[(size_t)v].c_str());
    else if (p.integer)
        std::snprintf(to, size, "%d", (int)v);
    else
        std::snprintf(to, size, "%f", v); // as the player writes numbers: the locale's comma
#ifdef PE_WRAPPED
    // the wrapper has no word for a unit; DPF named it
    if (const size_t n = std::strlen(to); !p.unit.empty() && p.labels.empty())
        std::snprintf(to + n, size - n, " %s", p.unit.c_str());
#endif
    return true;
}

bool ClapPlugin::textValue(clap_id id, const char* text, double& v) const
{
    uint32_t index;
    if (!indexOf(id, index) || text == nullptr)
        return false;
    const ParamDesc& p = fParams[index];
    if (const auto l = std::find(p.labels.begin(), p.labels.end(), text); l != p.labels.end()) {
        v = (double)(l - p.labels.begin());
        return true;
    }
    std::string t(text);
    std::replace(t.begin(), t.end(), ',', '.');
    t.erase(0, t.find_first_not_of(" +"));
    float number;
    if (parseFloat(t.data(), t.data() + t.size(), number) == nullptr)
        return false;
    v = p.integer ? std::round(number) : number;
    return true;
}

// ---- state

bool ClapPlugin::save(const clap_ostream_t& to) const
{
    SessionText s;
    s.program = fProgram;
    for (const std::string& k : fStates)
        s.states.emplace_back(k, fPlugin->getState(k.c_str()));
    for (uint32_t i = 0; i < fParams.size(); ++i)
        if (const ParamDesc& p = fParams[i]; !p.output)
            s.params.emplace_back(p.symbol, p.integer ? std::to_string(std::lround(value(i))) : formatValue(value(i)));
#ifdef PE_CLAP_UI
    if (const std::string size = windowSize(); !size.empty())
        s.states.emplace_back(kSizeKey, size);
#endif
    const std::string text = formatSession(s);
    for (size_t at = 0; at < text.size();) {
        const int64_t n = to.write(&to, text.data() + at, text.size() - at);
        if (n <= 0)
            return false;
        at += (size_t)n;
    }
    return true;
}

bool ClapPlugin::load(const clap_istream_t& from)
{
    std::string text;
    char part[4096];
    for (int64_t n; (n = from.read(&from, part, sizeof(part))) != 0; text.append(part, (size_t)n))
        if (n < 0)
            return false;
    SessionText s;
    if (!parseSession(text, s) && s.states.empty() && s.params.empty())
        return false; // cut off, what is whole of it counts
    // the program first: a parameter an older session does not know gets the program's value, its default
    if (s.program >= 0 && (uint32_t)s.program < counts().programs)
        setProgram((uint32_t)s.program);
    for (const auto& [k, v] : s.states) {
        if (std::binary_search(fStates.begin(), fStates.end(), k))
            fPlugin->setState(k.c_str(), v.c_str());
#ifdef PE_CLAP_UI
        else if (k == kSizeKey)
            setWindowSize(v);
#endif
    }
    for (const auto& [symbol, text] : s.params)
        for (uint32_t i = 0; i < fParams.size(); ++i)
            if (float v; !fParams[i].output && fParams[i].symbol == symbol && parseFloat(text.data(), text.data() + text.size(), v) != nullptr) {
                fPlugin->setParameter(i, v);
                break;
            }
    valuesChanged();
    return true;
}

void ClapPlugin::setProgram(uint32_t index)
{
    fProgram = (int)index;
    fPlugin->loadProgram(index);
}

void ClapPlugin::valuesChanged()
{
    if (fHostParams != nullptr)
        fHostParams->rescan(fHost, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT);
#ifdef PE_CLAP_UI
    refreshWindow();
#endif
}

// ---- the window

#ifdef PE_CLAP_UI

void ClapPlugin::push(const Edit& e)
{
    const bool asked = fEdits->pending();
    fEdits->push(e);
    if (!asked && fHostParams != nullptr)
        fHostParams->request_flush(fHost); // a host that is not processing would not come for it
}

void ClapPlugin::editParameter(uint32_t index, bool begin)
{
    if (index >= fParams.size() || fGestures[index] == begin)
        return;
    fGestures[index] = begin;
    push({ begin ? Edit::Begin : Edit::End, index });
}

void ClapPlugin::setParameterValue(uint32_t index, float value)
{
    if (index < fParams.size())
        push({ Edit::Set, index, value });
}

void ClapPlugin::sendNote(uint8_t channel, uint8_t key, uint8_t velocity)
{
    push({ Edit::Note, 0, 0, { (uint8_t)((velocity != 0 ? 0x90 : 0x80) | (channel & 0x0F)), key, velocity } });
}

bool ClapPlugin::requestSize(WindowSize s)
{
    if (fFloating)
        return true;
    return fHostGui->request_resize(fHost, (uint32_t)(s.width / unit()), (uint32_t)(s.height / unit()));
}

void ClapPlugin::idle()
{
    fEdits->retry();
    if (fWindow == nullptr)
        return;
    fWindow->idle();
    for (uint32_t i = 0; i < fShown.size(); ++i)
        if (fShown[i].changed.exchange(false, std::memory_order_acquire))
            fWindow->parameterChanged(i, value(i)); // not the one told: the hand may have set another since
    if (fFloating && fShownWindow && !fWindow->visible()) { // the player closed it
        hide();
        fHostGui->closed(fHost, false);
    }
}

/// all the plugin has, for a window just opened or a session just loaded
void ClapPlugin::refreshWindow()
{
    if (fWindow == nullptr)
        return;
    for (const std::string& k : fStates)
        fWindow->stateChanged(k.c_str(), fPlugin->getState(k.c_str()).c_str());
    for (uint32_t i = 0; i < fParams.size(); ++i) {
        fShown[i].changed.store(false, std::memory_order_relaxed);
        fWindow->parameterChanged(i, value(i));
    }
}

bool ClapPlugin::createWindow(bool floating)
{
    if (fGui || fHostGui == nullptr)
        return false;
#ifdef PE_HOST_TIMER
    if (fHostTimer == nullptr)
        return false; // nothing would drive it
#endif
    fGui = true;
    fFloating = floating;
    fScale = 0;
    fParent = fTransient = 0;
    fTitle.clear();
    return true;
}

void ClapPlugin::destroyWindow()
{
    hide();
    if (fWindow != nullptr && !fFloating) { // it opens as large as it was
        const WindowSize s = fWindow->size();
        fSize = { (uint32_t)(s.width / unit()), (uint32_t)(s.height / unit()) };
        fSizeScale = fScale > 0 ? fScale : fWindow->scale();
        fHadWindow = true;
    }
    fWindow.reset();
    for (uint32_t i = 0; i < fGestures.size(); ++i)
        editParameter(i, false); // a drag the closing cut short
    fGui = false;
}

/// for the session: a host may not keep it (REAPER, for a VST3). Empty: the default
std::string ClapPlugin::windowSize() const
{
    WindowSize s = fSize;
    double scale = fSizeScale;
    if (fWindow != nullptr && !fFloating) {
        s = fWindow->size();
        s = { (uint32_t)(s.width / unit()), (uint32_t)(s.height / unit()) };
        scale = fScale > 0 ? fScale : fWindow->scale();
    }
    if (scale <= 0)
        scale = 1;
    const double k = scale / unit();
    const WindowSize d = Window::openingSize(uiState());
    if (s.width == 0 || (s.width == (uint32_t)std::lround(d.width * k) && s.height == (uint32_t)std::lround(d.height * k)))
        return {};
    return std::to_string(s.width) + " " + std::to_string(s.height) + " " + formatValue((float)scale);
}

/// what a window opens with. Empty: none was open yet, the player's last zoom counts
std::string ClapPlugin::uiState() const
{
    std::string s = fPlugin->getState("ui");
    for (uint32_t i = 0; !fHadWindow && i < fStates.size(); ++i)
        if (const StateDesc d = fPlugin->state(i); d.key == "ui" && d.defaultValue == s)
            return {};
    return s;
}

/// an open window stays as it is
void ClapPlugin::setWindowSize(const std::string& text)
{
    const char *at = text.data(), *const end = at + text.size();
    float v[3] {}; // width, height, the scale they are at
    for (float& x : v) {
        while (at != nullptr && at < end && *at == ' ')
            ++at;
        if (at == nullptr || (at = parseFloat(at, end, x)) == nullptr)
            return;
    }
    if (fWindow != nullptr || !(v[0] >= 2 && v[0] <= 16384 && v[1] >= 2 && v[1] <= 16384 && v[2] >= 0.1f && v[2] <= 16))
        return;
    fSize = { (uint32_t)v[0], (uint32_t)v[1] };
    fSizeScale = v[2];
    fHadWindow = true;
}

bool ClapPlugin::openWindow()
{
    if (fWindow != nullptr)
        return true;
    if (!fGui || (!fFloating && fParent == 0))
        return false;
    fWindow = Window::open(*this, fParent, fScale, uiState());
    if (fWindow == nullptr)
        return false;
#ifndef __APPLE__ // points there, whatever the screen
    // a host that tells no scale: a session's size may be of another screen's
    if (const double k = fWindow->scale() / fSizeScale; !fFloating && fSize.width != 0 && fScale <= 0 && fSizeScale > 0 && std::fabs(k - 1) > 1e-3) {
        fSize = { (uint32_t)std::lround(fSize.width * k), (uint32_t)std::lround(fSize.height * k) };
        fHostGui->request_resize(fHost, fSize.width, fSize.height);
    }
#endif
    if (!fFloating && fSize.width != 0)
        fWindow->setSize({ (uint32_t)(fSize.width * unit()), (uint32_t)(fSize.height * unit()) });
    refreshWindow();
    if (!fTitle.empty())
        fWindow->setTitle(fTitle.c_str());
    if (fTransient != 0)
        fWindow->setTransient(fTransient);
    if (fHostGui->resize_hints_changed != nullptr)
        fHostGui->resize_hints_changed(fHost);
    return true;
}

bool ClapPlugin::show()
{
    if (!openWindow())
        return false;
    if (fShownWindow)
        return true;
    if (fFloating)
        fWindow->setVisible(true);
#ifdef PE_HOST_TIMER
    if (!fHostTimer->register_timer(fHost, kIdleMs, &fTimer)) {
        fTimer = CLAP_INVALID_ID;
        return false;
    }
#else
    fWindow->startTimer(kIdleMs);
#endif
    fShownWindow = true;
    return true;
}

bool ClapPlugin::hide()
{
    if (fTimer != CLAP_INVALID_ID)
        fHostTimer->unregister_timer(fHost, fTimer);
    fTimer = CLAP_INVALID_ID;
    if (fWindow != nullptr) {
        fWindow->stopTimer();
        if (fFloating)
            fWindow->setVisible(false);
    }
    fShownWindow = false;
    return true;
}

const clap_plugin_gui_t* ClapPlugin::gui()
{
    using P = const clap_plugin_t*;
    using W = const clap_window_t*;
    static const clap_plugin_gui_t g = {
        [](P, const char* api, bool) { return std::strcmp(api, kWindowApi) == 0; },
        [](P, const char** api, bool* floating) { *api = kWindowApi; *floating = false; return true; },
        [](P p, const char* api, bool floating) { return std::strcmp(api, kWindowApi) == 0 && self(p).createWindow(floating); },
        [](P p) { self(p).destroyWindow(); },
        [](P p, double scale) {
#ifndef __APPLE__ // there the system scales
            ClapPlugin& s = self(p);
            if (scale <= 0)
                return false;
            if (s.fScale != scale && s.fWindow != nullptr)
                s.fWindow->scaleChanged(scale);
            s.fScale = scale;
            if (s.fWindow == nullptr) {
                // a size of another scale grows with it; one told before any scale is as the host means it
                if (const double k = s.fSizeScale > 0 ? scale / s.fSizeScale : 1; k != 1)
                    s.fSize = { (uint32_t)std::lround(s.fSize.width * k), (uint32_t)std::lround(s.fSize.height * k) };
                s.fSizeScale = scale;
            }
#endif
            return true;
        },
        [](P p, uint32_t* w, uint32_t* h) {
            const ClapPlugin& s = self(p);
            if (s.fWindow == nullptr && s.fSize.width != 0) {
                *w = s.fSize.width;
                *h = s.fSize.height;
                return true;
            }
            const WindowSize size = s.fWindow != nullptr ? s.fWindow->size() : Window::openingSize(s.uiState());
            const double k = s.fWindow != nullptr ? 1 / s.unit() : s.fScale > 0 ? s.fScale : 1;
            *w = (uint32_t)(size.width * k);
            *h = (uint32_t)(size.height * k);
            return true;
        },
        [](P) { return true; },
        [](P p, clap_gui_resize_hints_t* h) {
            const ClapPlugin& s = self(p);
            const WindowSize least = s.fWindow != nullptr ? s.fWindow->minimumSize() : Window::defaultSize();
            *h = { true, true, false, least.width, least.height };
            return true;
        },
        [](P p, uint32_t* w, uint32_t* h) {
            const ClapPlugin& s = self(p);
            if (s.fWindow == nullptr)
                return true; // set_size() keeps it, and the window makes the best of it
            const WindowSize least = s.fWindow->minimumSize();
            *w = std::max(*w, (uint32_t)(least.width / s.unit()));
            *h = std::max(*h, (uint32_t)(least.height / s.unit()));
            return true;
        },
        [](P p, uint32_t w, uint32_t h) {
            ClapPlugin& s = self(p);
            if (w < 2 || h < 2)
                return false;
            if (s.fWindow == nullptr) { // REAPER knows it before the window has a parent
                const WindowSize d = Window::openingSize(s.uiState());
                if (s.fScale <= 0 && w == d.width && h == d.height) {
                    s.fSize = {}; // what get_size() said before the scale: the default, at any
                } else if (w != s.fSize.width || h != s.fSize.height) {
                    s.fSize = { w, h };
                    s.fSizeScale = s.fScale;
                }
                return true;
            }
            s.fWindow->setSize({ (uint32_t)(w * s.unit()), (uint32_t)(h * s.unit()) });
            return true;
        },
        [](P p, W w) {
            ClapPlugin& s = self(p);
            if (!s.fGui || s.fFloating || std::strcmp(w->api, kWindowApi) != 0)
                return false;
            s.fParent = (uintptr_t)w->ptr;
#ifdef PE_WRAPPED_AU // the wrapper's view never calls show(), which starts the window's timer
            return s.show();
#else
            return s.openWindow();
#endif
        },
        [](P p, W w) {
            ClapPlugin& s = self(p);
            if (!s.fGui || !s.fFloating)
                return false;
            s.fTransient = (uintptr_t)w->ptr;
            if (s.fWindow != nullptr)
                s.fWindow->setTransient(s.fTransient);
            return true;
        },
        [](P p, const char* title) {
            ClapPlugin& s = self(p);
            if (!s.fFloating || title == nullptr)
                return;
            s.fTitle = title;
            if (s.fWindow != nullptr)
                s.fWindow->setTitle(title);
        },
        [](P p) { return self(p).show(); },
        [](P p) { return self(p).hide(); },
    };
    return &g;
}

#endif // PE_CLAP_UI

// ---- the extensions' tables

const void* ClapPlugin::extension(const clap_plugin_t*, const char* id)
{
    using P = const clap_plugin_t*;
#ifdef PE_WRAPPED_AU
    static const clap_plugin_preset_load_t presets = { [](P p, uint32_t kind, const char*, const char* key) {
        const uint32_t i = key != nullptr ? (uint32_t)std::strtoul(key, nullptr, 10) : ~0u;
        if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN || i >= counts().programs)
            return false;
        self(p).setProgram(i);
        self(p).valuesChanged();
        return true;
    } };
    if (std::strcmp(id, CLAP_EXT_PRESET_LOAD) == 0)
        return &presets;
#endif
    static const clap_plugin_params_t params = {
        [](P p) { return (uint32_t)self(p).fParams.size(); },
        [](P p, uint32_t i, clap_param_info_t* info) { return self(p).paramInfo(i, *info); },
        [](P p, clap_id i, double* v) { uint32_t k; return self(p).indexOf(i, k) && (*v = self(p).value(k), true); },
        [](P p, clap_id i, double v, char* to, uint32_t size) { return self(p).valueText(i, v, to, size); },
        [](P p, clap_id i, const char* text, double* v) { return self(p).textValue(i, text, *v); },
        [](P p, const clap_input_events_t* in, const clap_output_events_t* out) { self(p).flush(in, out); },
    };
    static const clap_plugin_state_t state = {
        [](P p, const clap_ostream_t* s) { return self(p).save(*s); },
        [](P p, const clap_istream_t* s) { return self(p).load(*s); },
    };
    static const clap_plugin_audio_ports_t audio = {
        [](P, bool in) { return in ? uint32_t(PE_PLUGIN_NUM_INPUTS != 0) : 1u; },
        [](P, uint32_t i, bool in, clap_audio_port_info_t* info) {
            constexpr bool pair = PE_PLUGIN_NUM_INPUTS == PE_PLUGIN_NUM_OUTPUTS;
            if (i != 0 || (in && PE_PLUGIN_NUM_INPUTS == 0))
                return false;
            *info = {};
            copyText(info->name, in ? "Audio Input" : "Audio Output");
            info->flags = CLAP_AUDIO_PORT_IS_MAIN;
            info->channel_count = in ? PE_PLUGIN_NUM_INPUTS : PE_PLUGIN_NUM_OUTPUTS;
            info->port_type = CLAP_PORT_STEREO;
            info->in_place_pair = pair ? 0 : CLAP_INVALID_ID;
            return true;
        },
    };
    static const clap_plugin_note_ports_t notes = {
        [](P, bool in) { return in ? 1u : 0u; },
        [](P, uint32_t i, bool in, clap_note_port_info_t* info) {
            if (i != 0 || !in)
                return false;
            *info = { 0, CLAP_NOTE_DIALECT_MIDI, CLAP_NOTE_DIALECT_MIDI, "Event/MIDI Input" };
            return true;
        },
    };
    static const clap_plugin_latency_t latency = { [](P p) { return self(p).fLatency.load(); } };
    const auto is = [&](const char* e) { return std::strcmp(id, e) == 0; };
#ifdef PE_CLAP_UI
#ifdef PE_HOST_TIMER
    static const clap_plugin_timer_support_t timer = { [](P p, clap_id) { self(p).idle(); } };
    if (is(CLAP_EXT_TIMER_SUPPORT))
        return &timer;
#endif
    if (is(CLAP_EXT_GUI))
        return gui();
#endif
    return is(CLAP_EXT_PARAMS) ? &params : is(CLAP_EXT_STATE) ? &state : is(CLAP_EXT_AUDIO_PORTS) ? (const void*)&audio
        : is(CLAP_EXT_NOTE_PORTS) ? (const void*)&notes : is(CLAP_EXT_LATENCY) ? (const void*)&latency : nullptr;
}

const clap_plugin_factory_t kFactory = {
    [](const clap_plugin_factory_t*) { return 1u; },
    [](const clap_plugin_factory_t*, uint32_t i) { return i == 0 ? descriptor() : nullptr; },
    [](const clap_plugin_factory_t*, const clap_host_t* host, const char* id) -> const clap_plugin_t* {
        if (host == nullptr || !clap_version_is_compatible(host->clap_version) || std::strcmp(id, descriptor()->id) != 0)
            return nullptr;
        return (new ClapPlugin(host))->clap();
    },
};

#ifdef PE_WRAPPED_VST3
// The class ID a project names: DPF's, on every system the same 16 bytes: "DPF clas", the plugin's four letters and the
// maker's, each four back to front. The wrapper swaps the first eight as COM writes a GUID, except on Windows.
#define PE_TEXT_OF(x) #x
#define PE_TEXT(x) PE_TEXT_OF(x)
constexpr const char* kFour = PE_TEXT(PE_PLUGIN_UNIQUE_ID) PE_TEXT(PE_PLUGIN_BRAND_ID);
const uint8_t kClassId[16] = {
#ifdef _WIN32
    ' ', 'F', 'P', 'D', 's', 'a', 'l', 'c',
#else
    'D', 'P', 'F', ' ', 'a', 's', 'c', 'l',
#endif
    (uint8_t)kFour[3], (uint8_t)kFour[2], (uint8_t)kFour[1], (uint8_t)kFour[0],
    (uint8_t)kFour[7], (uint8_t)kFour[6], (uint8_t)kFour[5], (uint8_t)kFour[4]
};
const clap_plugin_info_as_vst3_t kVst3Class = { nullptr, &kClassId, PE_PLUGIN_VST3_CATEGORIES };
const clap_plugin_factory_as_vst3_t kVst3Factory = { nullptr, nullptr, "",
    [](const clap_plugin_factory_as_vst3_t*, uint32_t) { return &kVst3Class; }, nullptr };
#endif

#ifdef PE_WRAPPED_AU
// The shipped presets, by number, for the wrapper's list of factory presets (a project keeps the number). Not in the
// CLAP: hosts there would show them in their browsers, which DPF's CLAP did not do.
const clap_preset_discovery_provider_descriptor_t kPresetsDesc = { CLAP_VERSION, "shipped", "Shipped presets", kPluginBrand };

/// on a thread of the wrapper's
bool presetNames(const clap_preset_discovery_provider_t*, uint32_t kind, const char*, const clap_preset_discovery_metadata_receiver_t* to)
{
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN)
        return false;
    const clap_universal_plugin_id_t id = { "clap", identity(kKind).clapId };
    const std::vector<const Preset*> presets = shippedFullPresets(kKind); // the programs (PianoPlugin.cpp)
    for (size_t i = 0; i < presets.size(); ++i) {
        char key[8]; // the wrapper sorts them as text
        std::snprintf(key, sizeof(key), "%04u", (unsigned)(i % 10000));
        if (!to->begin_preset(to, presets[i]->name.c_str(), key))
            break;
        to->add_plugin_id(to, &id);
        to->set_flags(to, CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT);
    }
    return true;
}

const clap_preset_discovery_factory_t kPresetFactory = {
    [](const clap_preset_discovery_factory_t*) { return 1u; },
    [](const clap_preset_discovery_factory_t*, uint32_t i) { return i == 0 ? &kPresetsDesc : nullptr; },
    [](const clap_preset_discovery_factory_t*, const clap_preset_discovery_indexer_t* indexer, const char* id) -> const clap_preset_discovery_provider_t* {
        if (std::strcmp(id, kPresetsDesc.id) != 0)
            return nullptr;
        return new clap_preset_discovery_provider_t { &kPresetsDesc, (void*)indexer,
            [](const clap_preset_discovery_provider_t* p) {
                const auto* const to = (const clap_preset_discovery_indexer_t*)p->provider_data;
                const clap_preset_discovery_location_t inside = { CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Shipped presets", CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr };
                return to->declare_location(to, &inside);
            },
            [](const clap_preset_discovery_provider_t* p) { delete p; }, presetNames,
            [](const clap_preset_discovery_provider_t*, const char*) -> const void* { return nullptr; } };
    }
};
#endif

bool init(const char* path)
{
    gPath = path != nullptr ? path : "";
#if defined(PE_WRAPPED_VST3) && !defined(__APPLE__)
    for (int i = 0; i < 3; ++i) // <bundle>/Contents/<system>/<file>
        gPath.erase(std::min(gPath.find_last_of("/\\"), gPath.size()));
#endif
    return true;
}

const void* factory(const char* id)
{
#ifdef PE_WRAPPED_VST3
    if (std::strcmp(id, CLAP_PLUGIN_FACTORY_INFO_VST3) == 0)
        return &kVst3Factory;
#endif
#ifdef PE_WRAPPED_AU
    if (std::strcmp(id, CLAP_PRESET_DISCOVERY_FACTORY_ID) == 0)
        return &kPresetFactory;
#endif
    return std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &kFactory : nullptr;
}

} // namespace
} // namespace pe::host

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = { CLAP_VERSION, pe::host::init, [] {}, pe::host::factory };
