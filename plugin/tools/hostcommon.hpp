#pragma once
// What the offline test hosts (claphost, vst3host) share: the event file (lv2render's format), the WAV,
// and (ui_tests alone, so far) the text DPF saves a CLAP and a VST3 session as. Header only; ui_tests covers it.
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

/// A session as DPF's CLAP and VST3 write it: strings, each ended by a zero, the whole by 0xfe and a zero
struct SessionText {
    std::string program;
    std::vector<std::pair<std::string, std::string>> states, params;
};

inline std::string formatSession(const SessionText& s)
{
    std::string out;
    auto add = [&](const std::string& t) { out += t; out += '\0'; };
    add("__dpf_program__");
    add(s.program);
    add("__dpf_state_begin__");
    for (const auto& [k, v] : s.states) { add(k); add(v); }
    add("__dpf_state_end__");
    add("__dpf_parameters_begin__");
    for (const auto& [k, v] : s.params) { add(k); add(v); }
    add("__dpf_parameters_end__");
    add("\xfe");
    return out;
}

inline bool parseSession(const std::string& bytes, SessionText& out)
{
    std::vector<std::string> t;
    for (size_t at = 0; at < bytes.size();) {
        const size_t end = bytes.find('\0', at);
        if (end == std::string::npos)
            return false;
        t.push_back(bytes.substr(at, end - at));
        at = end + 1;
    }
    if (t.empty() || t.back() != "\xfe")
        return false;
    t.pop_back();
    out = {};
    size_t i = 0;
    if (t.size() >= 2 && t[0] == "__dpf_program__") {
        out.program = t[1];
        i = 2;
    }
    auto block = [&](const char* begin, const char* end, std::vector<std::pair<std::string, std::string>>& to) {
        if (i >= t.size() || t[i] != begin)
            return false;
        for (++i; i < t.size() && t[i] != end; i += 2) {
            if (i + 1 >= t.size())
                return false;
            to.emplace_back(t[i], t[i + 1]);
        }
        return i++ < t.size();
    };
    return block("__dpf_state_begin__", "__dpf_state_end__", out.states)
        && block("__dpf_parameters_begin__", "__dpf_parameters_end__", out.params) && i == t.size();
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
