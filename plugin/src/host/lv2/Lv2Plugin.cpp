// Our LV2's sound side (<name>_dsp): holds a pe::host::Plugin and is its Host. The ports, the URIs and the states'
// form are DPF's, which made the LV2 up to 0.6.0 (Lv2.hpp, docs/compatibility.md). The window is a file of its own
// (Lv2Ui.cpp): the two speak through the host, by the event ports.
#include "host/Plugin.hpp"
#include "host/lv2/Lv2.hpp"
#include "host/lv2/StateOutbox.hpp"

#include <lv2/atom/util.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/parameters/parameters.h>
#include <lv2/patch/patch.h>
#include <lv2/state/state.h>
#include <lv2/worker/worker.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace pe::host::lv2 {
namespace {

struct Urids {
    explicit Urids(const LV2_URID_Map& m)
        : Int(map(m, LV2_ATOM__Int)), Float(map(m, LV2_ATOM__Float)), String(map(m, LV2_ATOM__String)), Path(map(m, LV2_ATOM__Path))
        , Urid(map(m, LV2_ATOM__URID)), Object(map(m, LV2_ATOM__Object)), Blank(map(m, LV2_ATOM__Blank)), Resource(map(m, LV2_ATOM__Resource)), Sequence(map(m, LV2_ATOM__Sequence))
        , midi(map(m, LV2_MIDI__MidiEvent)), keyValue(map(m, kKeyValue)), set(map(m, LV2_PATCH__Set)), property(map(m, LV2_PATCH__property))
        , value(map(m, LV2_PATCH__value)), pathState(map(m, PE_LV2_PATH_STATE)), nominalLength(map(m, LV2_BUF_SIZE__nominalBlockLength))
        , maxLength(map(m, LV2_BUF_SIZE__maxBlockLength)), sampleRate(map(m, LV2_PARAMETERS__sampleRate))
    {
    }
    const LV2_URID Int, Float, String, Path, Urid, Object, Blank, Resource, Sequence, midi, keyValue, set, property, value, pathState, nominalLength, maxLength, sampleRate;

private:
    static LV2_URID map(const LV2_URID_Map& m, const char* uri) { return m.map(m.handle, uri); }
};

class Lv2Plugin final : private Host {
public:
    Lv2Plugin(double rate, const char* bundle, const LV2_URID_Map& map, const LV2_Worker_Schedule& worker, const LV2_Options_Option* options,
        const ChangeRequest* request)
        : fUrids(map)
        , fWorker(worker)
        , fRequest(request)
        , fResources(resourcesIn(bundle != nullptr ? bundle : ""))
        // lv2lint makes an instance to look at, and has no worker
        , fDummy(std::getenv("RUNNING_UNDER_LV2LINT") != nullptr)
        , fRate(rate)
        , fOutbox(counts().states)
    {
        readOptions(options);
        if (fBuffer == 0)
            fBuffer = 2048;
        const Counts n = counts();
        fPlugin = createPlugin(*this);
        for (uint32_t i = 0; i < n.params; ++i) {
            const ParamDesc p = fPlugin->param(i);
            fOutput.push_back(p.output);
            fLast.push_back(p.output ? 0 : fPlugin->getParameter(i));
        }
        fControls.resize(n.params);
        for (uint32_t i = 0; i < n.states; ++i) {
            fStates.push_back(fPlugin->state(i));
            fStateUrids.push_back(map.map(map.handle, stateUri(fStates.back()).c_str()));
        }
        for (uint32_t i = 0; i < n.programs; ++i)
            fPrograms.push_back(fPlugin->programName(i));
    }

    void connect(uint32_t port, void* to)
    {
        if (port < kEventsIn)
            fAudio[port] = (float*)to;
        else if (port == kEventsIn)
            fEventsIn = (const LV2_Atom_Sequence*)to;
        else if (port == kEventsOut)
            fEventsOut = (LV2_Atom_Sequence*)to;
        else if (port == kLatency)
            fLatencyPort = (float*)to;
        else if (port - kParams < fControls.size())
            fControls[port - kParams] = (float*)to;
    }
    void activate() { fPlugin->activate(); }
    void run(uint32_t frames);

    LV2_State_Status save(LV2_State_Store_Function store, LV2_State_Handle to, const LV2_Feature* const* features) const;
    LV2_State_Status restore(LV2_State_Retrieve_Function retrieve, LV2_State_Handle from, const LV2_Feature* const* features);
    LV2_Worker_Status work(const void* data, uint32_t size);
    uint32_t setOptions(const LV2_Options_Option* options);
    const ProgramDescriptor* program(uint32_t index);
    void selectProgram(uint32_t index);

private:
    // ---- Host
    double sampleRate() const override { return fRate; }
    uint32_t bufferSize() const override { return fBuffer; }
    bool dummy() const override { return fDummy; }
    void setLatency(uint32_t frames) override { fLatency = frames; }
    bool requestParameter(uint32_t index, float value) override
    {
        return fRunning && fRequest != nullptr && fRequest->request_change(fRequest->handle, kParams + index, value) == 0;
    }
    std::string resources() const override { return fResources; }

    uint32_t readOptions(const LV2_Options_Option* options);
    void setPath(const char* path);
    void postState(uint32_t index);
    void postStates();

    // ---- the audio thread's
    void takeEvents(uint32_t frames);
    void takeAtom(const LV2_Atom& a, uint32_t frame);
    void sendStates(uint32_t room);

    const Urids fUrids;
    const LV2_Worker_Schedule fWorker;
    const ChangeRequest* const fRequest;
    const std::string fResources;
    const bool fDummy;
    double fRate;
    uint32_t fBuffer = 0;
    std::atomic<uint32_t> fLatency { 0 };

    std::array<float*, kEventsIn> fAudio {};
    const LV2_Atom_Sequence* fEventsIn = nullptr;
    LV2_Atom_Sequence* fEventsOut = nullptr;
    float* fLatencyPort = nullptr;
    std::vector<float*> fControls;

    std::vector<bool> fOutput;
    std::vector<float> fLast; // what the host's controls were when they were last read
    std::vector<StateDesc> fStates;
    std::vector<LV2_URID> fStateUrids;
    std::vector<std::string> fPrograms;
    ProgramDescriptor fProgram {};

    static constexpr uint32_t kMaxEvents = 1024;
    std::array<MidiEvent, kMaxEvents> fEvents {};
    uint32_t fEventCount = 0;
    bool fRunning = false;
    bool fStatesAsked = false; // by the window, and the worker is not told yet

    StateOutbox fOutbox;
    std::unique_ptr<Plugin> fPlugin; // last: it calls the Host's functions until it is gone
};

// ---- options (not beside run())

uint32_t Lv2Plugin::readOptions(const LV2_Options_Option* o)
{
    uint32_t status = LV2_OPTIONS_SUCCESS, longest = 0;
    for (; o != nullptr && o->key != 0; ++o) {
        const bool length = o->key == fUrids.nominalLength || o->key == fUrids.maxLength;
        if (length && o->type == fUrids.Int && o->value != nullptr && *(const int32_t*)o->value > 0)
            longest = std::max(longest, *(const uint32_t*)o->value); // either may be the longest a host sends
        else if (o->key == fUrids.sampleRate && o->type == fUrids.Float && o->value != nullptr && *(const float*)o->value > 0)
            fRate = *(const float*)o->value;
        else if (length || o->key == fUrids.sampleRate)
            status |= LV2_OPTIONS_ERR_BAD_VALUE;
        else
            status |= LV2_OPTIONS_ERR_BAD_KEY;
    }
    if (longest != 0)
        fBuffer = longest;
    return status;
}

uint32_t Lv2Plugin::setOptions(const LV2_Options_Option* options)
{
    const double rate = fRate;
    const uint32_t buffer = fBuffer;
    const uint32_t status = readOptions(options);
    if (fRate != rate)
        fPlugin->sampleRateChanged(fRate);
    if (fBuffer != buffer)
        fPlugin->bufferSizeChanged(fBuffer);
    return status;
}

// ---- playing

void Lv2Plugin::takeAtom(const LV2_Atom& a, uint32_t frame)
{
    if (a.type == fUrids.midi) {
        // the long messages, which the plugin ignores, take no room
        if (a.size == 0 || a.size > MidiEvent::kDataSize || fEventCount == kMaxEvents)
            return;
        MidiEvent& e = fEvents[fEventCount++];
        e = { frame, a.size, {} };
        std::memcpy(e.data, LV2_ATOM_BODY_CONST(&a), a.size);
    } else if (a.type == fUrids.keyValue) {
        const char *key, *value;
        if (!readKeyValue(LV2_ATOM_BODY_CONST(&a), a.size, key, value))
            return;
        if (std::strcmp(key, kAskForStates) == 0)
            fStatesAsked = true;
        else
            fWorker.schedule_work(fWorker.handle, lv2_atom_total_size(&a), &a);
    } else if ((a.type == fUrids.Object || a.type == fUrids.Blank || a.type == fUrids.Resource) && a.size >= sizeof(LV2_Atom_Object_Body)) {
        // a host's own control for the path (patch:Set)
        const auto& o = (const LV2_Atom_Object&)a;
        const LV2_Atom *property = nullptr, *value = nullptr;
        if (o.body.otype != fUrids.set)
            return;
        lv2_atom_object_get(&o, fUrids.property, &property, fUrids.value, &value, 0);
        if (property != nullptr && property->type == fUrids.Urid && property->size == sizeof(LV2_URID) && ((const LV2_Atom_URID*)property)->body == fUrids.pathState
            && value != nullptr && (value->type == fUrids.Path || value->type == fUrids.String))
            fWorker.schedule_work(fWorker.handle, lv2_atom_total_size(value), value);
    }
}

void Lv2Plugin::takeEvents(uint32_t frames)
{
    fEventCount = 0;
    if (fEventsIn == nullptr || fEventsIn->atom.type != fUrids.Sequence || fEventsIn->atom.size < sizeof(LV2_Atom_Sequence_Body))
        return;
    LV2_ATOM_SEQUENCE_FOREACH (fEventsIn, e)
        takeAtom(e->body, (uint32_t)std::clamp<int64_t>(e->time.frames, 0, frames != 0 ? frames - 1 : 0));
}

void Lv2Plugin::run(uint32_t frames)
{
    // until it is written the port says how much it takes; a host may give both ports one buffer
    const uint32_t room = fEventsOut != nullptr ? fEventsOut->atom.size : 0;
    takeEvents(frames);
    if (fStatesAsked) {
        const LV2_Atom all = { 0, fUrids.keyValue };
        fStatesAsked = fWorker.schedule_work(fWorker.handle, sizeof(all), &all) != LV2_WORKER_SUCCESS; // else again in the next block
    }
    for (uint32_t i = 0; i < fControls.size(); ++i)
        if (const float* const c = fControls[i]; c != nullptr && !fOutput[i] && *c != fLast[i] && std::isfinite(*c)) {
            fLast[i] = *c;
            fPlugin->setParameter(i, *c);
        }

    if (frames != 0 && std::all_of(fAudio.begin(), fAudio.end(), [](const float* b) { return b != nullptr; })) {
        const float* in[DISTRHO_PLUGIN_NUM_INPUTS + 1] = {};
        std::copy_n(fAudio.begin() + kAudioIn, DISTRHO_PLUGIN_NUM_INPUTS, in);
        fRunning = true;
        fPlugin->run(DISTRHO_PLUGIN_NUM_INPUTS != 0 ? in : nullptr, fAudio.data() + kAudioOut, frames, fEvents.data(), fEventCount);
        fRunning = false;
    }

    for (uint32_t i = 0; i < fControls.size(); ++i)
        if (fOutput[i] && fControls[i] != nullptr)
            *fControls[i] = fPlugin->getParameter(i);
    if (fLatencyPort != nullptr)
        *fLatencyPort = (float)fLatency;
    if (fEventsOut != nullptr)
        sendStates(room);
}

/// the states that wait for the window, as far as the port has room; else they wait for the next block
void Lv2Plugin::sendStates(uint32_t room)
{
    if (room < sizeof(LV2_Atom_Sequence_Body)) {
        fEventsOut->atom = { 0, fUrids.Sequence };
        return;
    }
    fEventsOut->atom = { sizeof(LV2_Atom_Sequence_Body), fUrids.Sequence };
    fEventsOut->body = {};
    fOutbox.drain([&](const std::vector<uint8_t>& message) {
        const uint32_t size = (uint32_t)(offsetof(LV2_Atom_Event, body) + message.size()), padded = lv2_atom_pad_size(size);
        if (room - fEventsOut->atom.size < padded)
            return false;
        uint8_t* const at = (uint8_t*)&fEventsOut->body + fEventsOut->atom.size;
        ((LV2_Atom_Event*)at)->time.frames = 0;
        std::memcpy(at + offsetof(LV2_Atom_Event, body), message.data(), message.size());
        std::memset(at + size, 0, padded - size);
        fEventsOut->atom.size += padded;
        return true;
    });
}

// ---- states

void Lv2Plugin::postState(uint32_t index)
{
    fOutbox.post(index, [&]() -> std::vector<uint8_t> {
        const StateDesc& s = fStates[index];
        const std::string v = fPlugin->getState(s.key.c_str());
        if (!s.path)
            return keyValue(fUrids.keyValue, s.key, v);
        // a host hears of it too: patch:Set, the property and the path
        struct Set {
            LV2_Atom_Object object;
            LV2_Atom_Property_Body property;
            LV2_URID name;
            uint32_t pad;
            LV2_Atom_Property_Body value;
        } set {};
        const uint32_t text = (uint32_t)v.size() + 1;
        set.object = { { (uint32_t)(sizeof(Set) - sizeof(LV2_Atom)) + lv2_atom_pad_size(text), fUrids.Object }, { 0, fUrids.set } };
        set.property = { fUrids.property, 0, { sizeof(LV2_URID), fUrids.Urid } };
        set.name = fUrids.pathState;
        set.value = { fUrids.value, 0, { text, fUrids.Path } };
        std::vector<uint8_t> a(sizeof(Set) + lv2_atom_pad_size(text));
        std::memcpy(a.data(), &set, sizeof(Set));
        std::memcpy(a.data() + sizeof(Set), v.data(), v.size());
        return a;
    });
}
void Lv2Plugin::postStates()
{
    for (uint32_t i = 0; i < fStates.size(); ++i)
        postState(i);
}

/// from the host's own control for it
void Lv2Plugin::setPath(const char* path)
{
    fPlugin->setState(kPathState, path);
    for (uint32_t i = 0; i < fStates.size(); ++i)
        if (fStates[i].path)
            postState(i);
}

LV2_Worker_Status Lv2Plugin::work(const void* data, uint32_t size)
{
    if (data == nullptr || size < sizeof(LV2_Atom))
        return LV2_WORKER_ERR_UNKNOWN;
    LV2_Atom a;
    std::memcpy(&a, data, sizeof(a));
    const char* const body = (const char*)data + sizeof(a);
    if (a.size > size - sizeof(a))
        return LV2_WORKER_ERR_UNKNOWN;
    const char *key, *value;
    if (a.type == fUrids.keyValue && a.size == 0)
        postStates();
    else if (a.type == fUrids.keyValue && readKeyValue(body, a.size, key, value)) {
        if (std::none_of(fStates.begin(), fStates.end(), [&](const StateDesc& s) { return s.key == key; }))
            return LV2_WORKER_ERR_UNKNOWN;
        fPlugin->setState(key, value);
    } else if (a.type == fUrids.Path || a.type == fUrids.String)
        setPath(std::string(body, strnlen(body, a.size)).c_str());
    else
        return LV2_WORKER_ERR_UNKNOWN;
    return LV2_WORKER_SUCCESS;
}

void freePath(const LV2_State_Free_Path* f, char* path)
{
    if (f != nullptr)
        f->free_path(f->handle, path);
    else
        std::free(path);
}

LV2_State_Status Lv2Plugin::save(LV2_State_Store_Function store, LV2_State_Handle to, const LV2_Feature* const* features) const
{
    const auto* const map = feature<const LV2_State_Map_Path>(features, LV2_STATE__mapPath);
    const auto* const release = feature<const LV2_State_Free_Path>(features, LV2_STATE__freePath);
    LV2_State_Status status = LV2_STATE_SUCCESS;
    for (uint32_t i = 0; i < fStates.size(); ++i) {
        const StateDesc& s = fStates[i];
        std::string v = fPlugin->getState(s.key.c_str());
        if (s.path) {
            if (v.empty())
                continue; // no file: an empty path is read back as the session file's own
            if (map != nullptr)
                if (char* const p = map->abstract_path(map->handle, v.c_str())) {
                    v = p;
                    freePath(release, p);
                }
        }
        const LV2_State_Status r = store(to, fStateUrids[i], v.c_str(), v.size() + 1, s.path ? fUrids.Path : fUrids.String, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
        if (status == LV2_STATE_SUCCESS)
            status = r;
    }
    return status;
}

/// what releases up to 0.6.0 saved for no file, an empty path, comes back as the session's own file or folder
bool isSessionItself(const std::string& path)
{
    return path.empty() || path.back() == '/' || path.back() == '\\' || (path.size() > 4 && path.compare(path.size() - 4, 4, ".ttl") == 0);
}

LV2_State_Status Lv2Plugin::restore(LV2_State_Retrieve_Function retrieve, LV2_State_Handle from, const LV2_Feature* const* features)
{
    const auto* const map = feature<const LV2_State_Map_Path>(features, LV2_STATE__mapPath);
    const auto* const release = feature<const LV2_State_Free_Path>(features, LV2_STATE__freePath);
    bool any = false;
    for (uint32_t i = 0; i < fStates.size(); ++i) { // in the plugin's order: the states' version first
        const StateDesc& s = fStates[i];
        size_t size = 0;
        uint32_t type = 0, flags = 0;
        const char* const data = (const char*)retrieve(from, fStateUrids[i], &size, &type, &flags);
        if (data == nullptr || size == 0) {
            if (s.path && any)
                fPlugin->setState(s.key.c_str(), ""); // a session that names no file
            continue;
        }
        if (type != (s.path ? fUrids.Path : fUrids.String))
            continue; // a preset's path is a text, an empty one: the player's file stays
        std::string v(data, strnlen(data, size));
        if (s.path) {
            if (map != nullptr && !v.empty())
                if (char* const p = map->absolute_path(map->handle, v.c_str())) {
                    v = p;
                    freePath(release, p);
                }
            if (isSessionItself(v))
                v.clear();
        }
        fPlugin->setState(s.key.c_str(), v.c_str());
        any = true;
    }
    postStates();
    return LV2_STATE_SUCCESS;
}

// ---- programs (Carla's list; other hosts read presets.ttl)

const ProgramDescriptor* Lv2Plugin::program(uint32_t index)
{
    if (index >= fPrograms.size())
        return nullptr;
    fProgram = { index / 128, index % 128, fPrograms[index].c_str() };
    return &fProgram;
}

void Lv2Plugin::selectProgram(uint32_t index)
{
    if (index >= fPrograms.size())
        return;
    fPlugin->loadProgram(index);
    for (uint32_t i = 0; i < fControls.size(); ++i)
        if (!fOutput[i]) {
            fLast[i] = fPlugin->getParameter(i);
            if (fControls[i] != nullptr)
                *fControls[i] = fLast[i]; // the one time a plugin may write its inputs
        }
    postStates();
}

// ---- the C interface

Lv2Plugin& self(LV2_Handle h) { return *(Lv2Plugin*)h; }

LV2_Handle instantiate(const LV2_Descriptor*, double rate, const char* bundle, const LV2_Feature* const* features)
{
    const auto* const map = feature<const LV2_URID_Map>(features, LV2_URID__map);
    const auto* const options = feature<const LV2_Options_Option>(features, LV2_OPTIONS__options);
    const auto* const worker = feature<const LV2_Worker_Schedule>(features, LV2_WORKER__schedule);
    if (map == nullptr || options == nullptr || worker == nullptr) {
        std::fprintf(stderr, "%s: the host has no %s\n", DISTRHO_PLUGIN_NAME, map == nullptr ? LV2_URID__map : options == nullptr ? LV2_OPTIONS__options : LV2_WORKER__schedule);
        return nullptr;
    }
    return new Lv2Plugin(rate, bundle, *map, *worker, options, feature<const ChangeRequest>(features, PE_LV2_CHANGE_REQUEST));
}

const void* extensionData(const char* uri)
{
    static const LV2_Options_Interface options = { [](LV2_Handle, LV2_Options_Option*) -> uint32_t { return LV2_OPTIONS_ERR_UNKNOWN; },
        [](LV2_Handle h, const LV2_Options_Option* o) { return self(h).setOptions(o); } };
    static const LV2_State_Interface state = {
        [](LV2_Handle h, LV2_State_Store_Function f, LV2_State_Handle to, uint32_t, const LV2_Feature* const* x) { return self(h).save(f, to, x); },
        [](LV2_Handle h, LV2_State_Retrieve_Function f, LV2_State_Handle from, uint32_t, const LV2_Feature* const* x) { return self(h).restore(f, from, x); }
    };
    static const LV2_Worker_Interface worker = {
        [](LV2_Handle h, LV2_Worker_Respond_Function, LV2_Worker_Respond_Handle, uint32_t size, const void* data) { return self(h).work(data, size); },
        [](LV2_Handle, uint32_t, const void*) { return LV2_WORKER_SUCCESS; }, nullptr
    };
    static const ProgramsInterface programs = { [](LV2_Handle h, uint32_t i) { return self(h).program(i); },
        [](LV2_Handle h, uint32_t bank, uint32_t program) {
            if (bank < 0x1000000 && program < 128)
                self(h).selectProgram(bank * 128 + program);
        } };
    if (std::strcmp(uri, LV2_OPTIONS__interface) == 0)
        return &options;
    if (std::strcmp(uri, LV2_STATE__interface) == 0)
        return &state;
    if (std::strcmp(uri, LV2_WORKER__interface) == 0)
        return &worker;
    if (std::strcmp(uri, PE_LV2_PROGRAMS) == 0)
        return &programs;
    return nullptr;
}

} // namespace
} // namespace pe::host::lv2

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index)
{
    using namespace pe::host::lv2;
    static const LV2_Descriptor d = { DISTRHO_PLUGIN_URI, instantiate, [](LV2_Handle h, uint32_t port, void* to) { self(h).connect(port, to); },
        [](LV2_Handle h) { self(h).activate(); }, [](LV2_Handle h, uint32_t frames) { self(h).run(frames); }, [](LV2_Handle) {},
        [](LV2_Handle h) { delete &self(h); }, extensionData };
    return index == 0 ? &d : nullptr;
}
