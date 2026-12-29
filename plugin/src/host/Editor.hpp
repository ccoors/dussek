#pragma once
// The UI's base and what it asks of the plugin format around it: PianoUI is derived from here, on the drawing library's
// widget; Window.cpp opens it. Both are compiled once for each format.
#include "NanoVG.hpp"
#include "StandaloneAudio.hpp"

#include <algorithm>
#include <cstdint>
#include <string>

namespace pe::host {

enum class Format { Standalone, AudioUnit, Other };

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
