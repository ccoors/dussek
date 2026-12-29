#pragma once
// What the LV2's three parts agree on, the sound side (Lv2Plugin.cpp), the window (Lv2Ui.cpp) and the turtle files
// (Lv2Turtle.cpp): the ports, the URIs, the messages. All of it is what DPF made up to 0.6.0, which saved
// sessions and hosts' automation refer to (docs/compatibility.md): nothing here is renamed.
#include "host/Plugin.hpp"
#include "PluginTarget.hpp"

#include <lv2/atom/atom.h>
#include <lv2/core/lv2.h>
#include <lv2/ui/ui.h>
#include <lv2/urid/urid.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace pe::host::lv2 {

// ---- the ports, in order
constexpr uint32_t kAudioIn = 0;
constexpr uint32_t kAudioOut = kAudioIn + DISTRHO_PLUGIN_NUM_INPUTS;
constexpr uint32_t kEventsIn = kAudioOut + DISTRHO_PLUGIN_NUM_OUTPUTS;
constexpr uint32_t kEventsOut = kEventsIn + 1;
constexpr uint32_t kLatency = kEventsOut + 1;
constexpr uint32_t kParams = kLatency + 1; // the first parameter's
constexpr uint32_t kEventRoom = 2048;      // the event ports' least size

// ---- URIs
#define PE_LV2_UI_URI DISTRHO_PLUGIN_URI "#DPF_UI"
#define PE_LV2_PROGRAMS "http://kxstudio.sf.net/ns/lv2ext/programs#Interface"
#define PE_LV2_UI_PROGRAMS "http://kxstudio.sf.net/ns/lv2ext/programs#UIInterface"
#define PE_LV2_CHANGE_REQUEST "http://kx.studio/ns/lv2ext/control-input-port-change-request"
#define PE_LV2_NOT_AUTOMATABLE "http://kxstudio.sf.net/ns/lv2ext/props#NonAutomatable"
#define PE_LV2_TRANSIENT_WINDOW "http://kxstudio.sf.net/ns/lv2ext/props#TransientWindowId"

/// a state's property in a session. A path is a parameter of the plugin's own, which a host can show and set
/// (patch:writable); the window's side knows no StateDesc, hence the name here (the turtle writer checks it)
constexpr const char* kPathState = "scale_file";
#define PE_LV2_PATH_STATE DISTRHO_PLUGIN_URI "#scale_file"
inline std::string stateUri(const StateDesc& s)
{
    return (s.path ? DISTRHO_PLUGIN_URI "#" : "urn:distrho:") + s.key;
}

// ---- the messages between the window and the sound side: an atom of this type, the key and the value, each with
// its ending 0
constexpr const char* kKeyValue = "urn:distrho:KeyValueState";
constexpr const char* kAskForStates = "__dpf_ui_data__"; // as a key: the window wants every state

/// an atom of `type`, its body the parts one after the other
inline std::vector<uint8_t> atom(LV2_URID type, std::initializer_list<std::string_view> parts)
{
    std::vector<uint8_t> a(sizeof(LV2_Atom));
    for (const std::string_view p : parts)
        a.insert(a.end(), p.begin(), p.end());
    const LV2_Atom head = { (uint32_t)(a.size() - sizeof(LV2_Atom)), type };
    std::memcpy(a.data(), &head, sizeof(head));
    return a;
}
inline std::vector<uint8_t> keyValue(LV2_URID type, const std::string& key, const std::string& value)
{
    return atom(type, { { key.c_str(), key.size() + 1 }, { value.c_str(), value.size() + 1 } });
}
/// false: `body` is not a key and a value, each with its end
inline bool readKeyValue(const void* body, uint32_t size, const char*& key, const char*& value)
{
    key = (const char*)body;
    const char* const end = key + size;
    const char* const keyEnd = (const char*)std::memchr(key, 0, size);
    if (keyEnd == nullptr || keyEnd == key || keyEnd + 1 == end)
        return false;
    value = keyEnd + 1;
    return std::memchr(value, 0, (size_t)(end - value)) != nullptr;
}

// ---- the KXStudio extensions the bundles declare since the first release (Carla): their C interfaces
struct ProgramDescriptor {
    uint32_t bank, program;
    const char* name;
};
struct ProgramsInterface {
    const ProgramDescriptor* (*get_program)(LV2_Handle, uint32_t index);
    void (*select_program)(LV2_Handle, uint32_t bank, uint32_t program);
};
struct ProgramsUiInterface {
    void (*select_program)(LV2UI_Handle, uint32_t bank, uint32_t program);
};
/// the host changes a control input for the plugin (called in run()); 0: done
struct ChangeRequest {
    void* handle;
    int (*request_change)(void* handle, uint32_t port, float value);
};

template <typename T> T* feature(const LV2_Feature* const* features, const char* uri)
{
    for (; features != nullptr && *features != nullptr; ++features)
        if (std::strcmp((*features)->URI, uri) == 0)
            return (T*)(*features)->data;
    return nullptr;
}

inline std::string resourcesIn(std::string bundle)
{
#ifdef _WIN32
    constexpr char kSlash = '\\';
#else
    constexpr char kSlash = '/';
#endif
    if (!bundle.empty() && bundle.back() != '/' && bundle.back() != kSlash)
        bundle += kSlash;
    return bundle + "resources";
}

} // namespace pe::host::lv2
