#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace pe {

// Persisted standalone audio settings stored in <config>/audio.txt.
struct StandaloneAudioConfig {
    std::string engine;
    std::string device;
    uint32_t bufferSize = 0;
};

StandaloneAudioConfig parseStandaloneAudioConfig(const std::string& text);
std::string formatStandaloneAudioConfig(const StandaloneAudioConfig& cfg);

std::filesystem::path standaloneAudioConfigPath();
StandaloneAudioConfig loadStandaloneAudioConfig();
void saveStandaloneAudioConfig(const StandaloneAudioConfig& cfg);
void saveStandaloneBufferSize(uint32_t frames);

// Runtime callbacks registered by the standalone's own audio (host/standalone/NativeDriver.cpp).
// In a plugin, under JACK and in unit tests without one, these return sensible defaults without touching audio hardware.
struct StandaloneAudioBackend {
    std::function<std::vector<std::string>()> getEngines;
    std::function<std::string()> getCurrentEngine;
    std::function<bool(const std::string& engine, std::string* errorOut)> selectEngine;

    std::function<std::vector<std::string>()> getDevices;
    std::function<std::string()> getCurrentDevice;
    std::function<bool(const std::string& device, std::string* errorOut)> selectDevice;

    std::function<bool()> hasControlPanel;
    std::function<bool()> openControlPanel;

    std::function<std::vector<std::string>()> getMidiInputs;
    std::function<bool()> openMidiInputs; // every input present, those open already again; false: none (unset: no MIDI)

    std::function<uint32_t()> getBufferSize; // 0: no stream
    std::function<bool(uint32_t frames)> selectBufferSize;
};

void setStandaloneAudioBackend(StandaloneAudioBackend backend);
bool hasStandaloneAudioBackend();

std::vector<std::string> standaloneAudioEngines();
std::string currentStandaloneAudioEngine();
bool selectStandaloneAudioEngine(const std::string& engine, std::string* errorOut = nullptr);

std::vector<std::string> standaloneAudioDevices();
std::string currentStandaloneAudioDevice();
bool selectStandaloneAudioDevice(const std::string& device, std::string* errorOut = nullptr);

bool hasStandaloneAudioControlPanel();
bool openStandaloneAudioControlPanel();

std::vector<std::string> standaloneMidiInputs();
bool hasStandaloneMidi();
bool openStandaloneMidiInputs();

uint32_t currentStandaloneBufferSize();
bool selectStandaloneBufferSize(uint32_t frames);

}  // namespace pe
