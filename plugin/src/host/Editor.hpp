#pragma once
// The UI's base and what it asks of the plugin format around it. The only UI file that knows DPF: its UI
// class is itself the drawn widget, so it is derived from here and not wrapped as the DSP side is
// (Plugin.hpp). Another format's EditorBase has the same functions.
#include "DistrhoUI.hpp"
#include "DistrhoPluginUtils.hpp"
#include "DistrhoStandaloneUtils.hpp"

#include <cstring>

namespace pe::host {

enum class Format { Standalone, AudioUnit, Other };

/// the standalone's own audio and MIDI (none of it in a plugin)
struct NativeAudio {
    static bool active() { return DISTRHO_NAMESPACE::isUsingNativeAudio(); } // not JACK
    static bool supportsMidi() { return DISTRHO_NAMESPACE::supportsMIDI(); }
    static bool midiEnabled() { return DISTRHO_NAMESPACE::isMIDIEnabled(); }
    static bool requestMidi() { return DISTRHO_NAMESPACE::requestMIDI(); } // opens the inputs present, all again
    static bool supportsBufferSizes() { return DISTRHO_NAMESPACE::supportsBufferSizeChanges(); }
    static bool requestBufferSize(uint32_t frames) { return DISTRHO_NAMESPACE::requestBufferSizeChange(frames); }
};

/// The window, its events and drawing (DGL, NanoVG) and the host's side: editParameter, setParameterValue,
/// setState, sendNote, openFileBrowser, getSampleRate; parameterChanged, stateChanged, uiIdle, …
class EditorBase : public DISTRHO_NAMESPACE::UI {
protected:
    using FileBrowserOptions = DISTRHO_NAMESPACE::FileBrowserOptions; // openFileBrowser's

    EditorBase() : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT) {}

    static Format format()
    {
        const char* const name = DISTRHO_NAMESPACE::getPluginFormatName();
        return std::strcmp(name, "JACK/Standalone") == 0 ? Format::Standalone
            : std::strcmp(name, "AudioUnit") == 0        ? Format::AudioUnit
                                                         : Format::Other;
    }
    /// the folder of the bundle's data (null: none)
    const char* resources() const
    {
        const char* const bundle = getBundlePath();
        return bundle != nullptr ? DISTRHO_NAMESPACE::getResourcePath(bundle) : nullptr;
    }
    /// the file this code was loaded from
    static const char* binary() { return DISTRHO_NAMESPACE::getBinaryFilename(); }
};

} // namespace pe::host

/// the format's entry to the UI: once, at global scope
#define PE_DEFINE_EDITOR(T) \
    START_NAMESPACE_DISTRHO \
    UI* createUI() { return new T(); } \
    END_NAMESPACE_DISTRHO
