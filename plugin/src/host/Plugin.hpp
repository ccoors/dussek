#pragma once
// The plugin's DSP side as a plugin format sees it, and what it asks of the format's host. PianoPlugin.cpp
// implements Plugin; each format holds one and is its Host.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pe::host {

/// how much there is of each; the same for every instance (a format may ask before it makes one)
struct Counts {
    uint32_t params, groups, programs, states;
};
Counts counts();

struct ParamDesc {
    bool automatable = false, integer = false, boolean = false, output = false, hidden = false;
    int group = -1; // -1: none
    std::string name, symbol, unit, description;
    float def = 0, min = 0, max = 1;
    std::vector<std::string> labels; // a menu's entries, for the values 0, 1, … (empty: no menu)
};

struct GroupDesc {
    std::string name, symbol;
};

struct StateDesc {
    std::string key, defaultValue;
    bool uiOnly = false; // the DSP side only keeps it for the next session
    bool path = false;   // a file's path
};

struct MidiEvent {
    static constexpr uint32_t kDataSize = 4;
    uint32_t frame, size;
    uint8_t data[kDataSize]; // size > kDataSize (a SysEx): not the message, ignored
};

class Host {
public:
    virtual ~Host() = default;
    virtual double sampleRate() const = 0;
    virtual uint32_t bufferSize() const = 0; // the longest block
    virtual bool dummy() const = 0;          // made to be asked, never to play
    virtual void setLatency(uint32_t frames) = 0;
    /// a value the plugin set itself (MIDI learn; audio thread); false: the host takes no such request
    virtual bool requestParameter(uint32_t index, float value) = 0;
    virtual std::string resources() const = 0; // the folder of the bundle's data; empty: none
};

/// the indices are the host's (Ports.hpp)
class Plugin {
public:
    virtual ~Plugin() = default;

    virtual ParamDesc param(uint32_t index) const = 0;
    virtual GroupDesc group(uint32_t index) const = 0;
    virtual std::string programName(uint32_t index) const = 0;
    virtual StateDesc state(uint32_t index) const = 0; // a session's states are restored in this order, or by key

    virtual void loadProgram(uint32_t index) = 0;
    virtual std::string getState(const char* key) const = 0;
    virtual void setState(const char* key, const char* value) = 0;
    virtual float getParameter(uint32_t index) const = 0;
    virtual void setParameter(uint32_t index, float value) = 0; // any thread, the audio thread too

    virtual void bufferSizeChanged(uint32_t frames) = 0; // while not active
    virtual void sampleRateChanged(double rate) = 0;     // while not active
    virtual void activate() = 0;
    /// silent at once, every key and pedal up, ready for a note at the next sample: beside run(), never during it
    virtual void reset() = 0;
    /// audio thread: never blocks, allocates or frees; the events by frame
    virtual void run(const float** in, float** out, uint32_t frames, const MidiEvent* events, uint32_t count) = 0;
};

/// `host` outlives the plugin; its functions are called from the constructor on
std::unique_ptr<Plugin> createPlugin(Host& host);

} // namespace pe::host
