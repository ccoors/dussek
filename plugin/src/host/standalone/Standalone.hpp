#pragma once
// The standalone: the plugin, played by an AudioDriver, with the window of its own. Main thread but for what is said.
#include "host/standalone/AudioDriver.hpp"
#ifdef PE_STANDALONE_UI
#include "host/Window.hpp"
#endif

#include <vector>

namespace pe::host {

class Standalone final : private Host,
                         private AudioClient
#ifdef PE_STANDALONE_UI
    ,
                         private WindowOwner
#endif
{
public:
    /// `stop`: asked now and then, true ends the program (a signal)
    Standalone(AudioDriver& driver, bool (*stop)());
    ~Standalone() override;
    /// until the player closes the window, `stop`, or the audio server's end; false: it cannot play or show itself, `error`
    bool run(std::string& error);

private:
    // ---- Host
    double sampleRate() const override { return fRate; }
    uint32_t bufferSize() const override { return fFrames; }
    bool dummy() const override { return false; }
    void setLatency(uint32_t) override {}
    bool requestParameter(uint32_t index, float value) override;
    std::string resources() const override;

    // ---- AudioClient
    void process(const float** in, float** out, uint32_t frames, const MidiEvent* events, uint32_t count) override;
    void configure(double rate, uint32_t frames) override;

    bool over() const { return fStop() || fDriver.gone(); }

#ifdef PE_STANDALONE_UI
    // ---- WindowOwner: an edit reaches the plugin at once, as it takes them on any thread
    void editParameter(uint32_t, bool) override {}
    void setParameterValue(uint32_t index, float value) override { fPlugin->setParameter(index, value); }
    void setState(const char* key, const char* value) override { fPlugin->setState(key, value); }
    void sendNote(uint8_t channel, uint8_t key, uint8_t velocity) override;
    bool requestSize(WindowSize) override { return true; }
    void idle() override;
#endif

    AudioDriver& fDriver;
    bool (*const fStop)();
    std::atomic<double> fRate;
    std::atomic<uint32_t> fFrames;
    std::mutex fRunning; // held by a block, and while the rate or the block size changes
    MidiQueue fKeys;     // the window's
    std::array<MidiEvent, kMaxBlockEvents> fEvents {}; // audio thread
    struct Shown {
        bool output = false;
        float last = 0;                      // an output's, as the window has it
        std::atomic<bool> changed { false }; // set by MIDI
    };
    std::vector<Shown> fShown;
    std::unique_ptr<Plugin> fPlugin; // it calls the functions above until it is gone
#ifdef PE_STANDALONE_UI
    std::unique_ptr<Window> fWindow;
#endif
};

/// the program's resources folder: `resources` beside it, in a macOS app Contents/Resources (it need not exist)
std::string standaloneResources();

} // namespace pe::host
