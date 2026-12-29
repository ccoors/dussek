#pragma once
// A CLAP session's text, the one DPF writes (and in its VST3 too), so that sessions go both ways: strings,
// each ended by a zero, the last one 0xfe. The program, the states by key, the parameters by symbol.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pe::host {

struct SessionText {
    int program = 0;
    std::vector<std::pair<std::string, std::string>> states, params;
};

std::string formatSession(const SessionText& s);

/// false: not a whole session; `out` then holds what is whole in it (nothing, for another text)
bool parseSession(std::string_view bytes, SessionText& out);

/// a parameter's value as the text holds it, whatever the locale: 12 digits (a float needs 9)
std::string formatValue(float v);

} // namespace pe::host
