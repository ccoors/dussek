#include "host/SessionText.hpp"

#include <charconv>
#include <locale>
#include <sstream>

namespace pe::host {

namespace {
constexpr std::string_view kProgram = "__dpf_program__", kStates = "__dpf_state_begin__", kStatesEnd = "__dpf_state_end__",
                           kParams = "__dpf_parameters_begin__", kParamsEnd = "__dpf_parameters_end__", kEnd = "\xfe";
}

std::string formatSession(const SessionText& s)
{
    std::string out;
    const auto add = [&](std::string_view t) { out.append(t).push_back('\0'); };
    const auto block = [&](std::string_view begin, const auto& pairs, std::string_view end) {
        add(begin);
        for (const auto& [k, v] : pairs) {
            add(k);
            add(v);
        }
        add(end);
    };
    add(kProgram);
    add(std::to_string(s.program));
    block(kStates, s.states, kStatesEnd);
    block(kParams, s.params, kParamsEnd);
    add(kEnd);
    return out;
}

bool parseSession(std::string_view bytes, SessionText& out)
{
    out = {};
    std::string_view t;
    const auto next = [&] { // the next string, if it is ended
        const size_t end = bytes.find('\0');
        if (end == std::string_view::npos)
            return false;
        t = bytes.substr(0, end);
        bytes.remove_prefix(end + 1);
        return true;
    };
    const auto block = [&](std::string_view begin, auto& to, std::string_view end) {
        if (!next() || t != begin)
            return false;
        while (next()) {
            if (t == end)
                return true;
            const std::string key(t);
            if (!next())
                return false;
            to.emplace_back(key, t);
        }
        return false;
    };
    if (!next() || t != kProgram || !next())
        return false;
    std::from_chars(t.data(), t.data() + t.size(), out.program);
    return block(kStates, out.states, kStatesEnd) && block(kParams, out.params, kParamsEnd) && next() && t == kEnd;
}

std::string formatValue(float v)
{
    std::ostringstream s; // %.12g, without the process's locale
    s.imbue(std::locale::classic());
    s.precision(12);
    s << (double)v;
    return s.str();
}

} // namespace pe::host
