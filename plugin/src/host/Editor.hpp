#pragma once
// The UI's base and what it asks of the plugin format around it. DPF's UI class is itself the drawn widget, so
// the UI is derived from here and not wrapped as the DSP side is (Plugin.hpp). Two bases with the same
// functions: DPF's formats have the one on DPF's UI class; our own (PE_OWN_EDITOR) the one on its drawing
// library alone, which Window.cpp opens.
#ifndef PE_OWN_EDITOR
#include "DistrhoUI.hpp"
#include "DistrhoPluginUtils.hpp"
#include "DistrhoStandaloneUtils.hpp"
#else
#include "NanoVG.hpp"
#include "StandaloneAudio.hpp"
#endif

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

namespace pe::host {

enum class Format { Standalone, AudioUnit, Other };

#ifndef PE_OWN_EDITOR

/// the standalone's own audio and MIDI (none of it in a plugin)
struct NativeAudio {
    static bool active() { return DISTRHO_NAMESPACE::isUsingNativeAudio(); } // not JACK
    static bool supportsMidi() { return DISTRHO_NAMESPACE::supportsMIDI(); }
    static bool midiEnabled() { return DISTRHO_NAMESPACE::isMIDIEnabled(); }
    static bool requestMidi() { return DISTRHO_NAMESPACE::requestMIDI(); } // opens the inputs present, all again
    static bool supportsBufferSizes() { return DISTRHO_NAMESPACE::supportsBufferSizeChanges(); }
    static uint32_t bufferSize() { return DISTRHO_NAMESPACE::getBufferSize(); }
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

#else // PE_OWN_EDITOR

/// the standalone's own audio and MIDI (StandaloneAudio.hpp); a plugin has none, nor the standalone under JACK
struct NativeAudio {
    static bool active() { return hasStandaloneAudioBackend(); }
    static bool supportsMidi() { return hasStandaloneMidi(); }
    static bool midiEnabled() { return !standaloneMidiInputs().empty(); }
    static bool requestMidi() { return openStandaloneMidiInputs(); } // opens the inputs present, all again
    static bool supportsBufferSizes() { return currentStandaloneBufferSize() != 0; }
    static uint32_t bufferSize() { return currentStandaloneBufferSize(); }
    static bool requestBufferSize(uint32_t frames) { return selectStandaloneBufferSize(frames); }
};

class WindowOwner;

class EditorBase : public DGL_NAMESPACE::NanoTopLevelWidget {
public:
    // ---- from the format (Window.cpp)
    virtual void parameterChanged(uint32_t, float) {}
    virtual void stateChanged(const char*, const char*) {}
    virtual void uiIdle() {}
    virtual void uiFocus(bool, DGL_NAMESPACE::CrossingMode) {}
    virtual void uiScaleFactorChanged(double) {}
    virtual void uiFileBrowserSelected(const char*) {} // nullptr: none chosen

protected:
    using FileBrowserOptions = DGL_NAMESPACE::FileBrowserOptions;

    EditorBase();

    void editParameter(uint32_t index, bool started);
    void setParameterValue(uint32_t index, float value);
    void setState(const char* key, const char* value);
    void sendNote(uint8_t channel, uint8_t key, uint8_t velocity);
    double getSampleRate() const;
    bool openFileBrowser(const FileBrowserOptions& options);
    void setSize(uint32_t width, uint32_t height); // the window's, which the host may refuse

    static Format format()
    {
#if defined(PE_STANDALONE_UI)
        return Format::Standalone;
#elif defined(PE_WRAPPED_AU)
        return Format::AudioUnit;
#else
        return Format::Other;
#endif
    }
    const char* resources() const { return fResources.empty() ? nullptr : fResources.c_str(); }
    static const char* binary();

private:
    friend class DglWindow; // Window.cpp
    WindowOwner& fOwner;
    const std::string fResources;
    bool fReady = false; // made: the host has its size
};

EditorBase* createEditor();

} // namespace pe::host

#define PE_DEFINE_EDITOR(T) \
    pe::host::EditorBase* pe::host::createEditor() { return new T(); }

#endif
