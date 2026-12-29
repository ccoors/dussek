// Our LV2's window (<name>_ui): opens a pe::host::Window and is its owner. It knows the plugin only through the
// host: the controls' ports, and messages by the event ports (Lv2.hpp).
#include "host/Window.hpp"
#include "host/lv2/Lv2.hpp"

#include <lv2/atom/util.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/parameters/parameters.h>
#include <lv2/patch/patch.h>

#include <cstdio>
#include <set>

namespace pe::host::lv2 {
namespace {

class Lv2Ui final : private WindowOwner {
public:
    Lv2Ui(const char* bundle, LV2UI_Write_Function write, LV2UI_Controller controller, const LV2_URID_Map& map, const LV2_Options_Option* options,
        const LV2UI_Touch* touch, uintptr_t parent)
        : fMap(map)
        , fWrite(write)
        , fController(controller)
        , fTouch(touch)
        , fResources(resourcesIn(bundle != nullptr ? bundle : ""))
        , fFloating(parent == 0)
    {
        std::string title = DISTRHO_PLUGIN_NAME;
        uintptr_t transient = 0;
        for (const LV2_Options_Option* o = options; o != nullptr && o->key != 0; ++o) {
            readOption(*o);
            if (o->key == urid(LV2_UI__windowTitle) && o->type == urid(LV2_ATOM__String) && o->value != nullptr)
                title = (const char*)o->value;
            else if (o->key == urid(PE_LV2_TRANSIENT_WINDOW) && o->type == urid(LV2_ATOM__Long) && o->value != nullptr)
                transient = *(const uintptr_t*)o->value;
        }
        fWindow = Window::open(*this, parent, fScale);
        if (fWindow == nullptr)
            return;
        if (fFloating) {
            fWindow->setTitle(title.c_str());
            if (transient != 0)
                fWindow->setTransient(transient);
        }
        send(kAskForStates, "");
    }
    ~Lv2Ui() override
    {
        fWindow.reset(); // closing, it still sets parameters
        while (!fGestures.empty())
            editParameter(*fGestures.begin(), false); // a drag the closing cut short
    }
    bool good() const { return fWindow != nullptr; }
    LV2UI_Widget widget() const { return (LV2UI_Widget)fWindow->handle(); }

    void portEvent(uint32_t port, uint32_t size, uint32_t format, const void* data)
    {
        if (data == nullptr || fWindow == nullptr) // a host that answers while the window opens or closes
            return;
        if (format == 0) {
            if (size == sizeof(float) && port >= kParams)
                fWindow->parameterChanged(port - kParams, *(const float*)data);
        } else if (format == fEventTransfer && port == kEventsOut && size >= sizeof(LV2_Atom)) {
            const LV2_Atom& a = *(const LV2_Atom*)data;
            if (a.size <= size - sizeof(LV2_Atom))
                takeAtom(a);
        }
    }

    /// not 0: the player has closed the window
    int idleOnce()
    {
        fWindow->idle();
        return fFloating && !fWindow->visible() ? 1 : 0;
    }
    int setVisible(bool visible)
    {
        if (fFloating)
            fWindow->setVisible(visible);
        return 0;
    }
    uint32_t setOptions(const LV2_Options_Option* o)
    {
        const double scale = fScale;
        for (; o != nullptr && o->key != 0; ++o)
            readOption(*o);
        if (fScale != scale)
            fWindow->scaleChanged(fScale);
        return LV2_OPTIONS_SUCCESS;
    }

private:
    LV2_URID urid(const char* uri) const { return fMap.map(fMap.handle, uri); }

    void readOption(const LV2_Options_Option& o)
    {
        if (o.type != urid(LV2_ATOM__Float) || o.value == nullptr || !(*(const float*)o.value > 0))
            return;
        if (o.key == urid(LV2_PARAMETERS__sampleRate))
            fRate = *(const float*)o.value;
#ifndef __APPLE__ // there the system scales
        else if (o.key == urid(LV2_UI__scaleFactor))
            fScale = *(const float*)o.value;
#endif
    }

    void takeAtom(const LV2_Atom& a)
    {
        const char *key, *value;
        if (a.type == fKeyValue) {
            if (readKeyValue(LV2_ATOM_BODY_CONST(&a), a.size, key, value))
                fWindow->stateChanged(key, value);
        } else if (a.type == fObject && a.size >= sizeof(LV2_Atom_Object_Body) && ((const LV2_Atom_Object&)a).body.otype == fSet) {
            const LV2_Atom *property = nullptr, *path = nullptr;
            lv2_atom_object_get((const LV2_Atom_Object*)&a, fProperty, &property, fValue, &path, 0);
            if (property != nullptr && property->type == fUrid && property->size == sizeof(LV2_URID) && ((const LV2_Atom_URID*)property)->body == fPathState
                && path != nullptr && path->type == fPath) {
                const char* const text = (const char*)LV2_ATOM_BODY_CONST(path);
                fWindow->stateChanged(kPathState, std::string(text, strnlen(text, path->size)).c_str());
            }
        }
    }
    void send(const std::string& key, const std::string& value) { send(keyValue(fKeyValue, key, value)); }
    void send(const std::vector<uint8_t>& a) { fWrite(fController, kEventsIn, (uint32_t)a.size(), fEventTransfer, a.data()); }

    // ---- WindowOwner
    void editParameter(uint32_t index, bool begin) override
    {
        if (begin ? !fGestures.insert(index).second : fGestures.erase(index) == 0)
            return;
        if (fTouch != nullptr)
            fTouch->touch(fTouch->handle, kParams + index, begin);
    }
    void setParameterValue(uint32_t index, float value) override { fWrite(fController, kParams + index, sizeof(value), 0, &value); }
    void setState(const char* key, const char* value) override { send(key, value); }
    void sendNote(uint8_t channel, uint8_t key, uint8_t velocity) override
    {
        const char m[3] = { (char)((velocity != 0 ? 0x90 : 0x80) | (channel & 0x0F)), (char)key, (char)velocity };
        send(atom(fMidi, { { m, 3 } }));
    }
    bool requestSize(WindowSize) override { return true; } // the window sizes itself, as up to 0.6.0
    double sampleRate() const override { return fRate; }
    std::string resources() const override { return fResources; }
    void idle() override {} // the host calls ours

    const LV2_URID_Map fMap;
    const LV2UI_Write_Function fWrite;
    const LV2UI_Controller fController;
    const LV2UI_Touch* const fTouch;
    const std::string fResources;
    const bool fFloating;
    const LV2_URID fEventTransfer = urid(LV2_ATOM__eventTransfer), fKeyValue = urid(kKeyValue), fMidi = urid(LV2_MIDI__MidiEvent), fObject = urid(LV2_ATOM__Object),
                   fUrid = urid(LV2_ATOM__URID), fPath = urid(LV2_ATOM__Path), fSet = urid(LV2_PATCH__Set), fProperty = urid(LV2_PATCH__property),
                   fValue = urid(LV2_PATCH__value), fPathState = urid(PE_LV2_PATH_STATE);
    double fRate = 44100, fScale = 0; // the host's scale; 0: it named none
    std::set<uint32_t> fGestures;     // the ones begun
    std::unique_ptr<Window> fWindow;
};

Lv2Ui& self(LV2UI_Handle h) { return *(Lv2Ui*)h; }

LV2UI_Handle instantiate(const LV2UI_Descriptor*, const char* plugin, const char* bundle, LV2UI_Write_Function write, LV2UI_Controller controller, LV2UI_Widget* widget,
    const LV2_Feature* const* features)
{
    const auto* const map = feature<const LV2_URID_Map>(features, LV2_URID__map);
    const auto* const options = feature<const LV2_Options_Option>(features, LV2_OPTIONS__options);
    if (plugin == nullptr || std::strcmp(plugin, DISTRHO_PLUGIN_URI) != 0 || write == nullptr || map == nullptr || options == nullptr) {
        std::fprintf(stderr, "%s's window: the host gives no %s\n", DISTRHO_PLUGIN_NAME, map == nullptr ? LV2_URID__map : options == nullptr ? LV2_OPTIONS__options : "plugin of ours");
        return nullptr;
    }
    auto ui = std::make_unique<Lv2Ui>(bundle, write, controller, *map, options, feature<const LV2UI_Touch>(features, LV2_UI__touch),
        (uintptr_t)feature<void>(features, LV2_UI__parent));
    if (!ui->good())
        return nullptr;
    if (widget != nullptr)
        *widget = ui->widget();
    return ui.release();
}

const void* extensionData(const char* uri)
{
    static const LV2_Options_Interface options = { [](LV2_Handle, LV2_Options_Option*) -> uint32_t { return LV2_OPTIONS_ERR_UNKNOWN; },
        [](LV2_Handle h, const LV2_Options_Option* o) { return self(h).setOptions(o); } };
    static const LV2UI_Idle_Interface idle = { [](LV2UI_Handle h) { return self(h).idleOnce(); } };
    static const LV2UI_Show_Interface show = { [](LV2UI_Handle h) { return self(h).setVisible(true); }, [](LV2UI_Handle h) { return self(h).setVisible(false); } };
    // the plugin writes the program's values to the ports and sends its states: the window hears of them by these
    static const ProgramsUiInterface programs = { [](LV2UI_Handle, uint32_t, uint32_t) {} };
    if (std::strcmp(uri, LV2_OPTIONS__interface) == 0)
        return &options;
    if (std::strcmp(uri, LV2_UI__idleInterface) == 0)
        return &idle;
    if (std::strcmp(uri, LV2_UI__showInterface) == 0)
        return &show;
    if (std::strcmp(uri, PE_LV2_UI_PROGRAMS) == 0)
        return &programs;
    return nullptr;
}

} // namespace
} // namespace pe::host::lv2

LV2_SYMBOL_EXPORT const LV2UI_Descriptor* lv2ui_descriptor(uint32_t index)
{
    using namespace pe::host::lv2;
    static const LV2UI_Descriptor d = { PE_LV2_UI_URI, instantiate, [](LV2UI_Handle h) { delete &self(h); },
        [](LV2UI_Handle h, uint32_t port, uint32_t size, uint32_t format, const void* data) { self(h).portEvent(port, size, format, data); }, extensionData };
    return index == 0 ? &d : nullptr;
}
