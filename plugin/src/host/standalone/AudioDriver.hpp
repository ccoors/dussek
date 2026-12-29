#pragma once
// What plays the standalone: a JACK server's client, or the system's audio devices and MIDI inputs where there is no server.
#include "host/Plugin.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

namespace pe::host {

/// the most messages a block takes, the window's keys among them
constexpr uint32_t kMaxBlockEvents = 1024;

/// short MIDI messages on their way to the audio thread, which never waits; any other thread writes
class MidiQueue {
public:
    /// false: no room (nothing is playing), the message is lost
    bool push(const uint8_t* data, uint32_t size)
    {
        if (size == 0 || size > MidiEvent::kDataSize)
            return false;
        const std::lock_guard<std::mutex> lock(fWriters);
        const uint32_t to = fWritten.load(std::memory_order_relaxed);
        if (to - fTaken.load(std::memory_order_acquire) == kRoom)
            return false;
        MidiEvent& e = fRing[to % kRoom];
        e = { 0, size, {} };
        std::memcpy(e.data, data, size);
        fWritten.store(to + 1, std::memory_order_release);
        return true;
    }
    /// audio thread: moves what is there to `out`, which has room for `room`; how many
    uint32_t take(MidiEvent* out, uint32_t room)
    {
        const uint32_t from = fTaken.load(std::memory_order_relaxed);
        const uint32_t there = fWritten.load(std::memory_order_acquire) - from, n = there < room ? there : room;
        for (uint32_t i = 0; i < n; ++i)
            out[i] = fRing[(from + i) % kRoom];
        fTaken.store(from + n, std::memory_order_release);
        return n;
    }

private:
    static constexpr uint32_t kRoom = 1024; // a power of two
    std::array<MidiEvent, kRoom> fRing {};
    std::atomic<uint32_t> fWritten { 0 }, fTaken { 0 };
    std::mutex fWriters;
};

/// what a driver plays
class AudioClient {
public:
    virtual ~AudioClient() = default;
    /// audio thread; two channels each way, the events by frame
    virtual void process(const float** in, float** out, uint32_t frames, const MidiEvent* events, uint32_t count) = 0;
    /// another rate or block size from the next block on; any thread but the audio thread's own process()
    virtual void configure(double rate, uint32_t frames) = 0;
};

class AudioDriver {
public:
    virtual ~AudioDriver() = default; // stopped before
    virtual double sampleRate() const = 0;
    virtual uint32_t bufferSize() const = 0;
    virtual bool start(AudioClient& client) = 0; // `client` stays until stop()
    virtual void stop() = 0;
    virtual void idle() {}                      // the window's thread, now and then
    virtual bool gone() const { return false; } // the server ended
};

/// nullptr: no JACK here, or no server runs (none is started)
std::unique_ptr<AudioDriver> openJack(const char* name);
/// the devices and engine audio.txt names, else the system's own; nullptr: `error` says why
std::unique_ptr<AudioDriver> openNative(const char* name, std::string& error);

} // namespace pe::host
