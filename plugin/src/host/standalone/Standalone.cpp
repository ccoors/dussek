#include "host/standalone/Standalone.hpp"

#include "Paths.hpp"
#include "PluginTarget.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

namespace pe::host {

std::string standaloneResources()
{
    const std::string self = executablePath();
    const size_t cut = self.find_last_of("/\\");
    if (cut == std::string::npos)
        return {};
#ifdef __APPLE__
    return self.substr(0, cut) + "/../Resources";
#else
    return self.substr(0, cut) + "/resources";
#endif
}

Standalone::Standalone(AudioDriver& driver, bool (*stop)())
    : fDriver(driver)
    , fStop(stop)
    , fRate(driver.sampleRate())
    , fFrames(driver.bufferSize())
    , fShown(counts().params)
    , fPlugin(createPlugin(*this))
{
    for (uint32_t i = 0; i < fShown.size(); ++i)
        fShown[i].output = fPlugin->param(i).output;
    if (counts().programs > 0)
        fPlugin->loadProgram(0);
}

Standalone::~Standalone()
{
#ifdef PE_STANDALONE_UI
    fWindow.reset(); // saves the session
#endif
}

bool Standalone::run(std::string& error)
{
#ifdef PE_STANDALONE_UI
    fWindow = Window::open(*this, 0, 0);
    if (fWindow == nullptr) {
        error = "no window can be opened";
        return false;
    }
    for (uint32_t i = 0; i < fShown.size(); ++i)
        if (!fShown[i].output)
            fWindow->parameterChanged(i, fPlugin->getParameter(i));
    fWindow->setTitle(identity(kKind).name);
#endif
    fPlugin->activate();
    if (!fDriver.start(*this)) {
        error = "the audio does not start";
        return false;
    }
#ifdef PE_STANDALONE_UI
    fWindow->run();
#else
    for (; !over(); std::this_thread::sleep_for(std::chrono::milliseconds(50)))
        fDriver.idle();
#endif
    fDriver.stop();
    return true;
}

std::string Standalone::resources() const { return standaloneResources(); }

bool Standalone::requestParameter(uint32_t index, float)
{
    if (index >= fShown.size())
        return false;
    fShown[index].changed.store(true, std::memory_order_release); // the plugin has the value already
    return true;
}

void Standalone::process(const float** in, float** out, uint32_t frames, const MidiEvent* events, uint32_t count)
{
    const std::unique_lock<std::mutex> lock(fRunning, std::try_to_lock);
    if (!lock.owns_lock()) { // the rate or the block size is changing
        for (int i = 0; i < 2; ++i)
            std::fill_n(out[i], frames, 0.0f);
        return;
    }
    const uint32_t keys = fKeys.take(fEvents.data(), kMaxBlockEvents); // at the block's start
    const uint32_t more = std::min(count, kMaxBlockEvents - keys);
    std::copy_n(events, more, fEvents.data() + keys);
    fPlugin->run(in, out, frames, fEvents.data(), keys + more);
}

void Standalone::configure(double rate, uint32_t frames)
{
    const std::lock_guard<std::mutex> lock(fRunning);
    const bool newRate = fRate.exchange(rate) != rate, newFrames = fFrames.exchange(frames) != frames;
    if (newFrames)
        fPlugin->bufferSizeChanged(frames);
    if (newRate)
        fPlugin->sampleRateChanged(rate);
    if (newFrames || newRate)
        fPlugin->activate();
}

#ifdef PE_STANDALONE_UI

void Standalone::sendNote(uint8_t channel, uint8_t key, uint8_t velocity)
{
    const uint8_t message[3] = { (uint8_t)((velocity != 0 ? 0x90 : 0x80) | (channel & 0x0F)), key, velocity };
    fKeys.push(message, 3);
}

void Standalone::idle()
{
    if (over()) {
        fWindow->quit();
        return;
    }
    fDriver.idle();
    for (uint32_t i = 0; i < fShown.size(); ++i) {
        Shown& s = fShown[i];
        const float v = fPlugin->getParameter(i);
        if (s.output ? v != s.last : s.changed.exchange(false, std::memory_order_acquire))
            fWindow->parameterChanged(i, v);
        s.last = v;
    }
}

#endif

} // namespace pe::host
