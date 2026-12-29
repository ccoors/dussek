/*
 * The standalone on the system's own audio and MIDI (RtAudio, RtMidi), with a choice of engine and device:
 * from DPF's RtAudioBridge.hpp, extended with Windows' ASIO and DirectSound and the choice.
 * Copyright (C) 2021-2025 Filipe Coelho <falktx@falktx.com>
 * Copyright (C) 2026 Delio Siret <31051797+deliosiret@users.noreply.github.com>
 *
 * Permission to use, copy, modify, and/or distribute this software for any purpose with
 * or without fee is hereby granted, provided that the above copyright notice and this
 * permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD
 * TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN
 * NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
 * DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER
 * IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
 * CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#include "StandaloneAudio.hpp"
#include "host/standalone/AudioDriver.hpp"

#if defined(__APPLE__)
#define __MACOSX_CORE__
#define PE_RTMIDI
#elif defined(_WIN32)
#define __WINDOWS_WASAPI__
#define __WINDOWS_ASIO__
#define __WINDOWS_DS__
#define __WINDOWS_MM__
#define PE_RTMIDI
#else
#ifdef PE_PULSEAUDIO
#define __LINUX_PULSE__
#endif
#ifdef PE_ALSA
#define __LINUX_ALSA__
#define PE_RTMIDI
#endif
#if !defined(PE_PULSEAUDIO) && !defined(PE_ALSA)
#define __RTAUDIO_DUMMY__
#endif
#endif
#ifndef PE_RTMIDI
#define __RTMIDI_DUMMY__
#endif
#define RTMIDI_DO_NOT_ENSURE_UNIQUE_PORTNAMES

// their sources too: one file sees the settings above
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#endif
#include "rtaudio/RtAudio.cpp"
#include "rtmidi/RtMidi.cpp"
#ifdef __clang__
#pragma clang diagnostic pop
#endif

#if defined(_WIN32)
#include "asiodrivers.h"
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace pe::host {
namespace {

class NativeDriver final : public AudioDriver {
    using uint = unsigned int;
    static constexpr uint32_t kDefaultFrames = 512;

    const std::string clientName;
    RtAudio* handle = nullptr;
    RtAudio::Api currentApi = RtAudio::UNSPECIFIED;
    std::string currentDevice;
    std::string lastError;
    uint32_t frames = 0, rate = 0;
    uint streamOutChannels = 0;
    AudioClient* client = nullptr; // from start() to stop()

    // audio thread, while a stream runs
    std::vector<float> silence, unheard; // the inputs; a mono device's second channel
    std::array<MidiEvent, kMaxBlockEvents> events {};

    MidiQueue midi;
    std::vector<std::unique_ptr<RtMidiIn>> midiInputs;
    std::vector<std::string> midiInputNames;

public:
    explicit NativeDriver(const char* name)
        : clientName(name)
    {
    }

    ~NativeDriver() override
    {
        setStandaloneAudioBackend({});
        midiInputs.clear();
        closeStream();
    }

    double sampleRate() const override { return rate; }
    uint32_t bufferSize() const override { return frames; }

    bool start(AudioClient& c) override
    {
        client = &c;
        return startStream();
    }

    void stop() override
    {
        midiInputs.clear();
        midiInputNames.clear();
        closeStream();
        client = nullptr;
    }

    static std::string apiToDisplayName(const RtAudio::Api api)
    {
        switch (api)
        {
        case RtAudio::WINDOWS_WASAPI: return "WASAPI";
        case RtAudio::WINDOWS_ASIO:   return "ASIO";
        case RtAudio::WINDOWS_DS:     return "DirectSound";
        case RtAudio::LINUX_PULSE:    return "PulseAudio";
        case RtAudio::LINUX_ALSA:     return "ALSA";
        case RtAudio::UNIX_JACK:      return "JACK";
        case RtAudio::MACOSX_CORE:    return "CoreAudio";
        case RtAudio::RTAUDIO_DUMMY:  return "Dummy";
        default:                      return "Default";
        }
    }

    static RtAudio::Api displayNameToApi(const std::string& name)
    {
        std::vector<RtAudio::Api> apis;
        RtAudio::getCompiledApi(apis);
        for (const auto api : apis)
        {
            if (apiToDisplayName(api) == name)
                return api;
        }
        return RtAudio::UNSPECIFIED;
    }

    static std::vector<RtAudio::Api> compiledApis()
    {
        std::vector<RtAudio::Api> apis;
        RtAudio::getCompiledApi(apis);
        const auto it = std::find(apis.begin(), apis.end(), RtAudio::WINDOWS_WASAPI);
        if (it != apis.end() && it != apis.begin())
        {
            apis.erase(it);
            apis.insert(apis.begin(), RtAudio::WINDOWS_WASAPI);
        }
        return apis;
    }

    std::vector<std::string> getEngineNames() const
    {
        std::vector<std::string> names;
        for (const auto api : compiledApis())
            names.push_back(apiToDisplayName(api));
        return names;
    }

    std::string getCurrentEngineName() const
    {
        if (handle != nullptr)
            return apiToDisplayName(handle->getCurrentApi());
        if (currentApi != RtAudio::UNSPECIFIED)
            return apiToDisplayName(currentApi);
        const auto apis = compiledApis();
        return apis.empty() ? std::string("Default") : apiToDisplayName(apis.front());
    }

    std::string getCurrentDeviceName() const
    {
        return currentDevice.empty() ? std::string("Default") : currentDevice;
    }

    std::vector<std::string> getDeviceNamesForApi(const RtAudio::Api api)
    {
        std::vector<std::string> names;
#if defined(_WIN32)
        if (api == RtAudio::WINDOWS_ASIO)
        {
            AsioDrivers asio;
            const long count = asio.asioGetNumDev();
            for (long i = 0; i < count; ++i)
            {
                char drvName[64] = {};
                if (asio.asioGetDriverName(static_cast<int>(i), drvName, sizeof(drvName)) == ASE_OK && drvName[0] != '\0')
                {
                    if (std::find(names.begin(), names.end(), drvName) == names.end())
                        names.push_back(drvName);
                }
            }
            return names;
        }
#endif
        if (api != RtAudio::WINDOWS_ASIO)
            names.push_back("Default");

        if (handle != nullptr && handle->getCurrentApi() == api)
        {
            const uint count = handle->getDeviceCount();
            for (uint i = 0; i < count; ++i)
            {
                try {
                    const RtAudio::DeviceInfo info = handle->getDeviceInfo(i);
                    if (!info.name.empty() && (api == RtAudio::WINDOWS_ASIO || info.outputChannels > 0))
                    {
                        if (std::find(names.begin(), names.end(), info.name) == names.end())
                            names.push_back(info.name);
                    }
                } catch (...) {}
            }
            return names;
        }

        try {
            RtAudio temp(api);
            const uint count = temp.getDeviceCount();
            for (uint i = 0; i < count; ++i)
            {
                try {
                    const RtAudio::DeviceInfo info = temp.getDeviceInfo(i);
                    if (!info.name.empty() && (api == RtAudio::WINDOWS_ASIO || info.outputChannels > 0))
                    {
                        if (std::find(names.begin(), names.end(), info.name) == names.end())
                            names.push_back(info.name);
                    }
                } catch (...) {}
            }
        } catch (...) {}

        return names;
    }

    std::vector<std::string> getDeviceNames()
    {
        const RtAudio::Api api = (handle != nullptr) ? handle->getCurrentApi() : currentApi;
        return getDeviceNamesForApi(api);
    }

    void registerBackend()
    {
        StandaloneAudioBackend backend;
        backend.getEngines = [this]() {
            return getEngineNames();
        };
        backend.getCurrentEngine = [this]() {
            return getCurrentEngineName();
        };
        backend.selectEngine = [this](const std::string& engineName, std::string* errorOut) {
            const RtAudio::Api targetApi = displayNameToApi(engineName);
            if (targetApi == RtAudio::UNSPECIFIED)
            {
                if (errorOut != nullptr)
                    *errorOut = "Unknown audio engine: " + engineName;
                return false;
            }
            const bool ok = switchAudio(targetApi, std::string());
            if (!ok && errorOut != nullptr)
                *errorOut = lastError.empty() ? ("Could not initialize " + engineName) : lastError;
            return ok;
        };
        backend.getDevices = [this]() {
            return getDeviceNames();
        };
        backend.getCurrentDevice = [this]() {
            return getCurrentDeviceName();
        };
        backend.selectDevice = [this](const std::string& deviceName, std::string* errorOut) {
            const RtAudio::Api api = (handle != nullptr) ? handle->getCurrentApi() : currentApi;
            const std::string wanted = (deviceName == "Default") ? std::string() : deviceName;
            const bool ok = switchAudio(api, wanted);
            if (!ok && errorOut != nullptr)
                *errorOut = lastError.empty() ? ("Could not open " + deviceName) : lastError;
            return ok;
        };
        backend.hasControlPanel = [this]() {
#if defined(_WIN32)
            return handle != nullptr
                && handle->getCurrentApi() == RtAudio::WINDOWS_ASIO
                && AsioDrivers::currentDriver() != nullptr;
#else
            return false;
#endif
        };
        backend.openControlPanel = [this]() {
#if defined(_WIN32)
            if (handle != nullptr
                && handle->getCurrentApi() == RtAudio::WINDOWS_ASIO
                && AsioDrivers::currentDriver() != nullptr)
            {
                return ASIOControlPanel() == ASE_OK;
            }
#endif
            return false;
        };
        backend.getMidiInputs = [this]() {
            return midiInputNames;
        };
#ifdef PE_RTMIDI
        backend.openMidiInputs = [this]() {
            openMidiInputs();
            return !midiInputs.empty();
        };
#endif
        backend.getBufferSize = [this]() {
            return handle != nullptr ? frames : 0u;
        };
        backend.selectBufferSize = [this](uint32_t wanted) {
            return switchBufferSize(wanted);
        };
        setStandaloneAudioBackend(std::move(backend));
    }

    /// what the last session chose, else what there is; false: error() says why
    bool open()
    {
        const StandaloneAudioConfig saved = loadStandaloneAudioConfig();

        uint32_t initialBuffer = saved.bufferSize;
        if (initialBuffer == 0)
            initialBuffer = kDefaultFrames;

        const auto apis = compiledApis();
        RtAudio::Api preferredApi = apis.empty() ? RtAudio::UNSPECIFIED : apis.front();
        if (!saved.engine.empty())
        {
            const RtAudio::Api parsed = displayNameToApi(saved.engine);
            if (parsed != RtAudio::UNSPECIFIED)
                preferredApi = parsed;
        }

        const std::string wantedDevice = (saved.device == "Default") ? std::string() : saved.device;

        bool opened = openStream(initialBuffer, preferredApi, wantedDevice);
        if (!opened && !wantedDevice.empty())
            opened = openStream(initialBuffer, preferredApi, std::string());

        if (!opened)
        {
            for (const auto fallbackApi : apis)
            {
                if (fallbackApi == preferredApi)
                    continue;
                if (openStream(initialBuffer, fallbackApi, std::string()))
                {
                    opened = true;
                    break;
                }
            }
        }

        if (!opened)
            return false;

        registerBackend();
        openMidiInputs();
        return true;
    }

    const std::string& error() const { return lastError; }

private:
    /// every input there is, those open already again
    void openMidiInputs()
    {
#ifdef PE_RTMIDI
        midiInputs.clear();
        midiInputNames.clear();
        uint count = 0;
        try {
            count = RtMidiIn(RtMidi::UNSPECIFIED, clientName).getPortCount();
        } catch (const RtMidiError& err) {
            std::fprintf(stderr, "no MIDI: %s\n", err.what());
        }
        for (uint i = 0; i < count; ++i) {
            try {
                auto in = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, clientName);
                const std::string name = in->getPortName(i);
                in->ignoreTypes(true, true, true);
                in->setCallback(midiCallback, this);
                in->openPort(i, "events-in");
                midiInputs.push_back(std::move(in));
                midiInputNames.push_back(name);
            } catch (const RtMidiError& err) {
                std::fprintf(stderr, "MIDI input %u does not open: %s\n", i, err.what());
            }
        }
#endif
    }

    static void midiCallback(double, std::vector<unsigned char>* message, void* self)
    {
        static_cast<NativeDriver*>(self)->midi.push(message->data(), (uint32_t)message->size());
    }

    void closeStream()
    {
        if (handle == nullptr)
            return;
        try {
            if (handle->isStreamRunning())
                handle->stopStream();
        } catch (...) {}
        try {
            if (handle->isStreamOpen())
                handle->closeStream();
        } catch (...) {}
        delete handle;
        handle = nullptr;
    }

    bool startStream()
    {
        if (handle == nullptr)
            return false;
        try {
            handle->startStream();
        } catch (const RtAudioError& err) {
            lastError = err.what();
            std::fprintf(stderr, "the audio does not start: %s\n", err.what());
            return false;
        }
        return true;
    }

    /// another engine, device or block size, playing; what was there before if that does not work (false: lastError)
    bool reopen(const RtAudio::Api api, const std::string& device, const uint32_t wantedFrames)
    {
        const RtAudio::Api oldApi = (handle != nullptr) ? handle->getCurrentApi() : currentApi;
        const std::string oldDevice = currentDevice;
        const uint32_t oldFrames = frames != 0 ? frames : kDefaultFrames;
        const auto play = [this] {
            if (client != nullptr)
                client->configure(rate, frames);
            return client == nullptr || startStream();
        };

        closeStream();
        if (openStream(wantedFrames, api, device) && play())
            return true;

        const std::string failed = lastError;
        closeStream();
        if (oldApi != RtAudio::UNSPECIFIED && openStream(oldFrames, oldApi, oldDevice))
            play();
        lastError = failed;
        return false;
    }

    bool switchAudio(const RtAudio::Api api, const std::string& device)
    {
        if (!reopen(api, device, frames != 0 ? frames : kDefaultFrames))
            return false;
        StandaloneAudioConfig cfg = loadStandaloneAudioConfig();
        cfg.engine = getCurrentEngineName();
        cfg.device = getCurrentDeviceName();
        cfg.bufferSize = frames;
        saveStandaloneAudioConfig(cfg);
        return true;
    }

    bool switchBufferSize(const uint32_t wanted)
    {
        if (handle == nullptr || !reopen(handle->getCurrentApi(), currentDevice, wanted))
            return false;
        saveStandaloneBufferSize(frames);
        return true;
    }

    bool openStream(uint32_t nextBufferSize, const RtAudio::Api api, const std::string& wantedDevice)
    {
        RtAudio* rtaudio = nullptr;
        try {
            rtaudio = new RtAudio(api);
        } catch (const RtAudioError& err) {
            lastError = err.what();
            return false;
        }

        const uint devCount = rtaudio->getDeviceCount();
        if (devCount == 0)
        {
            lastError = "No audio devices found for " + apiToDisplayName(rtaudio->getCurrentApi());
                        delete rtaudio;
            return false;
        }

        std::vector<uint> candidates;
        std::vector<std::string> candidateNames;

        if (!wantedDevice.empty())
        {
#if defined(_WIN32)
            if (rtaudio->getCurrentApi() == RtAudio::WINDOWS_ASIO)
            {
                AsioDrivers asio;
                const long n = asio.asioGetNumDev();
                for (long i = 0; i < n && static_cast<uint>(i) < devCount; ++i)
                {
                    char drvName[64] = {};
                    if (asio.asioGetDriverName(static_cast<int>(i), drvName, sizeof(drvName)) == ASE_OK)
                    {
                        if (wantedDevice == drvName || std::strncmp(wantedDevice.c_str(), drvName, 31) == 0)
                        {
                            candidates.push_back(static_cast<uint>(i));
                            candidateNames.push_back(drvName);
                            break;
                        }
                    }
                }
            }
#endif
            if (candidates.empty())
            {
                for (uint i = 0; i < devCount; ++i)
                {
                    try {
                        const RtAudio::DeviceInfo info = rtaudio->getDeviceInfo(i);
                        if (info.name == wantedDevice)
                        {
                            candidates.push_back(i);
                            candidateNames.push_back(wantedDevice);
                            break;
                        }
                    } catch (...) {}
                }
            }
            if (candidates.empty() && api == RtAudio::WINDOWS_ASIO)
            {
                for (uint i = 0; i < devCount; ++i)
                {
                    try {
                        const RtAudio::DeviceInfo info = rtaudio->getDeviceInfo(i);
                        if (std::strncmp(wantedDevice.c_str(), info.name.c_str(), 31) == 0)
                        {
                            candidates.push_back(i);
                            candidateNames.push_back(wantedDevice);
                            break;
                        }
                    } catch (...) {}
                }
            }
            if (candidates.empty())
            {
                lastError = "Audio device not found: " + wantedDevice;
                delete rtaudio;
                return false;
            }
        }
        else
        {
            const uint defOut = rtaudio->getDefaultOutputDevice();
            if (defOut < devCount)
                candidates.push_back(defOut);
            for (uint i = 0; i < devCount; ++i)
            {
                if (std::find(candidates.begin(), candidates.end(), i) == candidates.end())
                    candidates.push_back(i);
            }
#if defined(_WIN32)
            AsioDrivers asio;
            for (const uint idx : candidates)
            {
                if (rtaudio->getCurrentApi() == RtAudio::WINDOWS_ASIO)
                {
                    char drvName[64] = {};
                    if (asio.asioGetDriverName(static_cast<int>(idx), drvName, sizeof(drvName)) == ASE_OK)
                        candidateNames.push_back(drvName);
                    else
                        candidateNames.push_back(std::string());
                }
                else
                {
                    candidateNames.push_back(std::string());
                }
            }
#else
            candidateNames.resize(candidates.size());
#endif
        }

        if (nextBufferSize == 0)
            nextBufferSize = kDefaultFrames;

        for (size_t cIdx = 0; cIdx < candidates.size(); ++cIdx)
        {
            if (rtaudio == nullptr)
            {
                try {
                    rtaudio = new RtAudio(api);
                } catch (const RtAudioError& err) {
                    lastError = err.what();
                    return false;
                }
            }

            RtAudio::StreamParameters outParams;
            outParams.deviceId = candidates[cIdx];
            outParams.nChannels = 2;

            uint targetSampleRate = 48000;
            try {
                const RtAudio::DeviceInfo devInfo = rtaudio->getDeviceInfo(outParams.deviceId);
                if (!devInfo.sampleRates.empty())
                {
                    const auto& rates = devInfo.sampleRates;
                    if (std::find(rates.begin(), rates.end(), 48000u) != rates.end())
                        targetSampleRate = 48000;
                    else if (devInfo.preferredSampleRate != 0
                             && std::find(rates.begin(), rates.end(), devInfo.preferredSampleRate) != rates.end())
                        targetSampleRate = devInfo.preferredSampleRate;
                    else if (std::find(rates.begin(), rates.end(), 44100u) != rates.end())
                        targetSampleRate = 44100;
                    else
                        targetSampleRate = rates.front();
                }
                if (outParams.nChannels > devInfo.outputChannels && devInfo.outputChannels > 0)
                    outParams.nChannels = devInfo.outputChannels;
            } catch (...) {}

            RtAudio::StreamOptions opts;
            opts.flags = RTAUDIO_NONINTERLEAVED | RTAUDIO_ALSA_USE_DEFAULT;
#ifndef __APPLE__
            // on macOS it asks CoreAudio for blocks of about 15 samples, which cost too much
            opts.flags |= RTAUDIO_MINIMIZE_LATENCY;
#endif
            opts.streamName = clientName;

            uint chosenBuffer = nextBufferSize;
            try {
                rtaudio->openStream(&outParams, nullptr, RTAUDIO_FLOAT32, targetSampleRate, &chosenBuffer, audioCallback, this, &opts);
            } catch (const RtAudioError& err) {
                lastError = err.what();
                std::fprintf(stderr, "audio device %u does not open: %s\n", outParams.deviceId, err.what());
                delete rtaudio;
                rtaudio = nullptr;
                continue;
            }

            handle = rtaudio;
            currentApi = rtaudio->getCurrentApi();
            currentDevice = candidateNames[cIdx];
            streamOutChannels = outParams.nChannels;
            frames = chosenBuffer != 0 ? chosenBuffer : nextBufferSize;
            rate = rtaudio->getStreamSampleRate();
            silence.assign(frames, 0.0f);
            unheard.assign(frames, 0.0f);
            lastError.clear();
            return true;
        }
        return false;
    }

    static int audioCallback(void* const outputBuffer, void*, const uint n, double, RtAudioStreamStatus, void* const userData)
    {
        NativeDriver& self = *static_cast<NativeDriver*>(userData);
        float* const outs = static_cast<float*>(outputBuffer);
        if (outs == nullptr)
            return 0;
        if (self.client == nullptr || n > self.frames)
        {
            std::memset(outs, 0, sizeof(float) * n * self.streamOutChannels);
            return 0;
        }
        const float* in[2] = { self.silence.data(), self.silence.data() };
        float* out[2] = { outs, self.streamOutChannels > 1 ? outs + n : self.unheard.data() };
        const uint32_t count = self.midi.take(self.events.data(), kMaxBlockEvents); // at the block's start
        self.client->process(in, out, n, self.events.data(), count);
        return 0;
    }
};

} // namespace

std::unique_ptr<AudioDriver> openNative(const char* name, std::string& error)
{
    auto driver = std::make_unique<NativeDriver>(name);
    if (driver->open())
        return driver;
    error = driver->error().empty() ? "no audio device" : driver->error();
    return nullptr;
}

} // namespace pe::host
