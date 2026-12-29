#pragma once
// What the offline test hosts (claphost, vst3host) share: the event file (lv2render's format), the
// WAV, whole files. Header only; ui_tests covers it.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace pe::tool {

struct Event {
    uint64_t frame = 0;
    bool midi = false;
    uint8_t msg[3] = {};
    std::string target; // a parameter change: the host's name for it (CLAP, VST3: the ID)
    double value = 0;
};

/// a number whatever the process's locale is
inline bool readNumber(const std::string& text, double& out)
{
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    return (bool)(in >> out) && (in >> std::ws).eof();
}

/// "<s> <status> <data1> <data2>" or "@<s> <target>=<value>" per line, '#' starts a comment; by frame
inline bool readEvents(const char* path, double rate, std::vector<Event>& out, std::string& error)
{
    std::ifstream f(path);
    if (!f) {
        error = std::string("cannot read ") + path;
        return false;
    }
    std::string line;
    for (int n = 1; std::getline(f, line); ++n) {
        line.resize(std::min(line.size(), line.find('#')));
        std::istringstream in(line);
        std::string at;
        if (!(in >> at))
            continue;
        Event e;
        double t = 0;
        bool good = false;
        if (at[0] == '@') {
            std::string change;
            in >> change;
            const size_t eq = change.find('=');
            good = readNumber(at.substr(1), t) && eq != std::string::npos && eq > 0 && readNumber(change.substr(eq + 1), e.value);
            e.target = change.substr(0, eq);
        } else {
            int b[3] = {};
            good = readNumber(at, t) && (in >> b[0] >> b[1] >> b[2]);
            for (int i = 0; i < 3; ++i) {
                good = good && b[i] >= 0 && b[i] < 256;
                e.msg[i] = (uint8_t)b[i];
            }
            e.midi = true;
        }
        if (!good || t < 0) {
            error = std::string(path) + ":" + std::to_string(n) + ": not an event";
            return false;
        }
        e.frame = (uint64_t)std::llround(t * rate);
        out.push_back(e);
    }
    std::stable_sort(out.begin(), out.end(), [](const Event& a, const Event& b) { return a.frame < b.frame; });
    return true;
}

/// 32-bit float, stereo
inline bool writeWav(const char* path, const std::vector<float>& l, const std::vector<float>& r, uint32_t rate)
{
    std::FILE* f = std::fopen(path, "wb");
    if (f == nullptr)
        return false;
    const uint32_t bytes = (uint32_t)(l.size() * 8);
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(3); u16(2); u32(rate); u32(rate * 8); u16(8); u16(32);
    std::fwrite("data", 1, 4, f); u32(bytes);
    for (size_t i = 0; i < l.size(); ++i) {
        std::fwrite(&l[i], 4, 1, f);
        std::fwrite(&r[i], 4, 1, f);
    }
    const bool good = std::ferror(f) == 0;
    return std::fclose(f) == 0 && good;
}

/// finite throughout; the peak in dBFS (-300: silence)
inline bool peakDb(const std::vector<float>& l, const std::vector<float>& r, double& db)
{
    float peak = 0;
    for (const std::vector<float>* c : { &l, &r })
        for (float v : *c) {
            if (!std::isfinite(v))
                return false;
            peak = std::max(peak, std::fabs(v));
        }
    db = peak > 0 ? 20 * std::log10((double)peak) : -300;
    return true;
}

inline bool readFile(const std::string& path, std::string& out)
{
    std::ifstream f(path, std::ios::binary);
    out.assign(std::istreambuf_iterator<char>(f), {});
    return (bool)f || f.eof();
}
inline bool writeFile(const std::string& path, const std::string& bytes)
{
    std::ofstream f(path, std::ios::binary);
    f << bytes;
    return (bool)f.flush();
}

} // namespace pe::tool
