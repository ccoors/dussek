#include "Presets.hpp"
#include "Ports.hpp"
#include "Numbers.hpp"
#include "Paths.hpp"

#include "Params.hpp"
#include "dussek.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace pe {

namespace {

const char* const kStates[] = { "instrument", "velocity_curve", "morph", "felt", "scale_file" };

constexpr uint32_t kGrand = 0, kUpright = 1, kBellBody = 18;

/// a Custom pair: position (m), pattern (%: 0 omni, 50 cardioid, 100 figure-8), aim (yaw: 0 to the
/// tail, 180 to the player; °), tilt (°), per microphone; the upright's wall (m; < 0: not set)
Preset custom(const char* name, uint32_t body, const float l[6], const float r[6], float wall = -1)
{
    Preset p;
    p.name = name;
    p.scope = PresetScope::Mics;
    p.body = body;
    p.shipped = true;
    p.values = { { "mic_position", 5.0f },
                 { "mic_l_x", l[0] }, { "mic_l_y", l[1] }, { "mic_l_z", l[2] },
                 { "mic_l_pattern", l[3] }, { "mic_l_yaw", l[4] }, { "mic_l_pitch", l[5] },
                 { "mic_r_x", r[0] }, { "mic_r_y", r[1] }, { "mic_r_z", r[2] },
                 { "mic_r_pattern", r[3] }, { "mic_r_yaw", r[4] }, { "mic_r_pitch", r[5] } };
    if (wall >= 0)
        p.values.push_back({ "mic_wall", wall });
    return p;
}

/// an ORTF pair (two cardioids 17 cm apart, 110° between them) centered at `c` (m), aimed at the body's origin, the
/// left microphone the one towards −x
Preset ortf(const char* name, uint32_t body, const double c[3])
{
    const double pi = 3.14159265358979323846;
    const double yaw = std::atan2(-c[0], -c[1]) * 180 / pi, pitch = std::atan2(-c[2], std::hypot(c[0], c[1])) * 180 / pi;
    const double a = yaw * pi / 180, across[2] = { std::cos(a), -std::sin(a) }; // to the aim's right
    // the aim's right is +x when facing +y; facing −y it is −x: the left microphone stays on −x
    const double side = across[0] >= 0 ? 1 : -1;
    const auto wrap = [](double d) { return d > 180 ? d - 360 : d <= -180 ? d + 360 : d; };
    float l[6], r[6];
    for (int m = 0; m < 2; ++m) {
        float* o = m == 0 ? l : r;
        const double s = (m == 0 ? -0.085 : 0.085) * side;
        o[0] = (float)(c[0] + s * across[0]);
        o[1] = (float)(c[1] + s * across[1]);
        o[2] = (float)c[2];
        o[3] = 50;
        o[4] = (float)wrap(yaw + (m == 0 ? -55 : 55) * side);
        o[5] = (float)pitch;
    }
    return custom(name, body, l, r);
}

/// the other bodies' (the harps, the bars, the guitars, the zithers; not a bell, whose pose is each instrument's): ORTF
/// at the player's seat (the engine's Player pair's middle) and 1.5 m in front (towards the audience, at the Audience
/// pair's height)
void addOtherBodies(std::vector<Preset>& v)
{
    for (uint32_t body = 2; body < kBellBody; ++body) {
        PeMicGeometry player {}, audience {};
        if (!pe_mic_geometry(body, nullptr, 1, 0.5, 0, 1, nullptr, &player)
            || !pe_mic_geometry(body, nullptr, 2, 0.5, 0, 1, nullptr, &audience))
            continue;
        double seat[3], front[3];
        for (int k = 0; k < 3; ++k) {
            seat[k] = (player.mics[0][k] + player.mics[1][k]) / 2;
            front[k] = (audience.mics[0][k] + audience.mics[1][k]) / 2;
        }
        front[1] = 1.5;
        v.push_back(ortf("ORTF at the player's seat", body, seat));
        v.push_back(ortf("ORTF in front at 1.5 m", body, front));
    }
}

int symbolIndex(const std::string& symbol)
{
    for (uint32_t i = 0; i < kParamCount; ++i)
        if (symbol == paramInfo(i).symbol)
            return (int)i;
    return -1;
}

std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string num(float v)
{
    char buf[32];
    const std::to_chars_result r = std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, r.ptr);
}

/// a state's value on one line: backslash, newline and carriage return escaped
std::string escape(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else o += c;
    }
    return o;
}

std::string unescape(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char c = s[++i];
            o += c == 'n' ? '\n' : c == 'r' ? '\r' : c;
        } else {
            o += s[i];
        }
    }
    return o;
}

bool lessByName(const Preset* a, const Preset* b) { return a->name < b->name; }

} // namespace

bool micScoped(uint32_t param)
{
    switch (param) {
    case kMicPosition: case kMicDistance: case kMicSpacing: case kDistanceLevel: case kMicWall:
    case kMicLX: case kMicLY: case kMicLZ: case kMicRX: case kMicRY: case kMicRZ:
    case kMicLPattern: case kMicLYaw: case kMicLPitch: case kMicRPattern: case kMicRYaw: case kMicRPitch:
        return true;
    default:
        return false;
    }
}

bool presetState(const std::string& key)
{
    return std::any_of(std::begin(kStates), std::end(kStates), [&](const char* s) { return key == s; });
}

const char* bodyName(uint32_t body)
{
    const char* n = pe_body_name(body);
    return n != nullptr ? n : pe_body_name(0);
}

bool bodyIndex(const std::string& name, uint32_t& body)
{
    for (uint32_t i = 0; const char* n = pe_body_name(i); ++i)
        if (name == n) {
            body = i;
            return true;
        }
    return false;
}

namespace {
/// Default (every parameter and state at the plugin's default, the instrument the menu's first), then the
/// plugin's files (plugin/presets/<plugin>/), embedded by the build
void addFull(PluginKind k, const char* const* texts, std::vector<Preset>& v)
{
    Preset d;
    d.name = "Default";
    d.scope = PresetScope::All;
    d.shipped = true;
    v.push_back(d);
    for (const char* const* t = texts; *t != nullptr; ++t) {
        Preset f;
        if (parsePreset(k, *t, f)) {
            f.shipped = true;
            v.push_back(std::move(f));
        }
    }
}

const std::vector<Preset>& shippedKeys()
{
    // the grand's coordinates: origin the soundboard's center, x to the treble, y to the tail, z up (the
    // player's ears at about (0, −1.25, 0.45)); the upright's: the board in the x–z plane, the player at −y
    static const std::vector<Preset> p = [] {
        std::vector<Preset> v;
        // two cardioids 17 cm apart, 110° between them, at the player's head, tilted to the board
        const float ortfL[6] = { -0.085f, -1.25f, 0.45f, 50, -55, -19 }, ortfR[6] = { 0.085f, -1.25f, 0.45f, 50, 55, -19 };
        v.push_back(custom("ORTF at the player's seat", kGrand, ortfL, ortfR));
        // one cardioid over the rear of the board, aimed down towards the hammers: both at one point (mono)
        const float jazz[6] = { -0.10f, 0.50f, 0.40f, 50, 180, -55 };
        v.push_back(custom("Jazz: one mic near the tail", kGrand, jazz, jazz));
        // two omnis 60 cm apart, 30 cm over the strings, under the open lid
        const float overL[6] = { -0.30f, -0.25f, 0.30f, 0, 0, -90 }, overR[6] = { 0.30f, -0.25f, 0.30f, 0, 0, -90 };
        v.push_back(custom("Spaced pair over the strings", kGrand, overL, overR));
        // two omnis 60 cm apart at 4 m on the curved side, at a standing listener's height
        const float hallL[6] = { 4.0f, -0.55f, 0.90f, 0, -90, -10 }, hallR[6] = { 4.0f, 0.05f, 0.90f, 0, -90, -10 };
        v.push_back(custom("Concert pair at 4 m", kGrand, hallL, hallR));
        // the upright: two cardioids 50 cm apart over the open top, aimed down
        const float topL[6] = { -0.25f, 0.05f, 1.00f, 50, 0, -85 }, topR[6] = { 0.25f, 0.05f, 1.00f, 50, 0, -85 };
        v.push_back(custom("Pair over the open top", kUpright, topL, topR));
        // two omnis 60 cm apart behind the board, the piano 1.2 m from the wall
        const float backL[6] = { -0.30f, 0.45f, 0.00f, 0, 180, 0 }, backR[6] = { 0.30f, 0.45f, 0.00f, 0, 180, 0 };
        v.push_back(custom("Pair behind the board", kUpright, backL, backR, 1.2f));
        const float uOrtfL[6] = { -0.085f, -1.00f, 0.45f, 50, -55, -24 }, uOrtfR[6] = { 0.085f, -1.00f, 0.45f, 50, 55, -24 };
        v.push_back(custom("ORTF at the player's seat", kUpright, uOrtfL, uOrtfR));
        addOtherBodies(v);
        static const char* const texts[] = {
#include "ShippedPresets-dussek.inc"
            nullptr };
        addFull(PluginKind::Keys, texts, v);
        return v;
    }();
    return p;
}

const std::vector<Preset>& shippedWinds()
{
    // no microphone presets for the bell yet
    static const std::vector<Preset> p = [] {
        std::vector<Preset> v;
        static const char* const texts[] = {
#include "ShippedPresets-weidinger.inc"
            nullptr };
        addFull(PluginKind::Winds, texts, v);
        return v;
    }();
    return p;
}
} // namespace

const std::vector<Preset>& shippedPresets(PluginKind k) { return k == PluginKind::Winds ? shippedWinds() : shippedKeys(); }

std::string formatPreset(PluginKind k, const Preset& p)
{
    std::string s = "# " + std::string(identity(k).name) + " preset\nversion = " + std::to_string(kStateVersion) + "\nname = " + p.name + "\nscope = " + (p.scope == PresetScope::All ? "all" : "mics") + "\n";
    if (p.scope == PresetScope::Mics)
        s += std::string("body = ") + bodyName(p.body) + "\n";
    for (const auto& [k, v] : p.values)
        s += "param." + k + " = " + num(v) + "\n";
    for (const auto& [k, v] : p.states)
        s += "state." + k + " = " + escape(v) + "\n";
    return s;
}

bool parsePreset(PluginKind k, const std::string& text, Preset& out)
{
    const PluginKind other = k == PluginKind::Winds ? PluginKind::Keys : PluginKind::Winds;
    const std::string foreign = "# " + std::string(identity(other).name) + " preset";
    Preset p;
    bool scope = false, body = false;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (trim(line) == foreign)
            return false; // the other plugin's (each has its folder and extension: a file moved by hand)
        if (line.empty() || line[0] == '#')
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (k == "version") {
            p.version = parseStateVersion(v.c_str());
        } else if (k == "name") {
            p.name = v;
        } else if (k == "scope") {
            scope = v == "mics" || v == "all";
            p.scope = v == "all" ? PresetScope::All : PresetScope::Mics;
        } else if (k == "body") {
            body = bodyIndex(v, p.body);
        } else if (k.rfind("param.", 0) == 0) {
            float x = 0;
            if (pe::parseFloat(v.data(), v.data() + v.size(), x) != nullptr && std::isfinite(x))
                p.values.push_back({ k.substr(6), x });
        } else if (k.rfind("state.", 0) == 0 && presetState(k.substr(6))) {
            p.states.push_back({ k.substr(6), unescape(v) });
        }
    }
    if (p.name.empty() || !scope || (p.scope == PresetScope::Mics && !body))
        return false;
    for (auto& [k, v] : p.states)
        v = migrateState(p.version, k, v);
    out = std::move(p);
    return true;
}

std::string presetDir(PluginKind k)
{
    const std::string data = pe::dataDirs().data;
    return data.empty() ? data : data + "/" + identity(k).presetFolder;
}

std::vector<Preset> loadUserPresets(PluginKind k, const std::string& dir)
{
    namespace fs = std::filesystem;
    std::vector<Preset> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir.empty() ? fs::path() : fs::path(dir), ec), end; !dir.empty() && !ec && it != end; it.increment(ec)) {
        const std::string n = it->path().filename().string();
        const std::string ext = identity(k).presetExtension;
        if (n.size() <= ext.size() || n.compare(n.size() - ext.size(), ext.size(), ext) != 0)
            continue;
        std::ifstream f(dir + "/" + n);
        std::stringstream ss;
        ss << f.rdbuf();
        Preset p;
        if (f && parsePreset(k, ss.str(), p)) {
            p.file = dir + "/" + n;
            out.push_back(std::move(p));
        }
    }
    std::sort(out.begin(), out.end(), [](const Preset& a, const Preset& b) { return a.name < b.name; });
    return out;
}

std::string presetFile(PluginKind k, const std::string& dir, const std::string& name)
{
    std::string safe;
    for (unsigned char c : name)
        safe += (std::isalnum(c) || c == '-' || c == '_' || c == ' ') ? (char)c : '_';
    safe = trim(safe);
    if (safe.empty())
        safe = "preset";
    return dir + "/" + safe + identity(k).presetExtension;
}

bool saveUserPreset(PluginKind k, const std::string& dir, const Preset& p, std::string& error)
{
    error.clear();
    if (dir.empty()) {
        error = "no folder for presets (the environment names no user folder)";
        return false;
    }
    // the folder and its parents (…/dussek/presets)
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        error = "cannot make " + dir + ": " + ec.message();
        return false;
    }
    // the file it has already, wherever that is; else one no other has: names may differ in what a file name leaves out
    std::string path;
    for (const Preset& q : loadUserPresets(k, dir))
        if (q.name == p.name && q.scope == p.scope && (q.scope == PresetScope::All || q.body == p.body))
            path = q.file;
    if (path.empty()) {
        const std::string first = presetFile(k, dir, p.name), ext = identity(k).presetExtension;
        path = first;
        for (int n = 2; std::filesystem::exists(path, ec); ++n)
            path = first.substr(0, first.size() - ext.size()) + " " + std::to_string(n) + ext;
    }
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        f << formatPreset(k, p);
        if (!f) {
            error = "cannot write " + tmp;
            return false;
        }
    }
    std::filesystem::rename(tmp, path, ec); // replaces the old file, also on Windows (std::rename does not)
    if (ec) {
        error = "cannot write " + path + ": " + ec.message();
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

bool deleteUserPreset(const Preset& p) { return !p.shipped && !p.file.empty() && std::remove(p.file.c_str()) == 0; }

std::vector<const Preset*> presetsFor(PluginKind k, PresetScope scope, uint32_t body, const std::vector<Preset>& user)
{
    std::vector<const Preset*> shipped, mine;
    auto fits = [&](const Preset& p) { return p.scope == scope && (scope == PresetScope::All || p.body == body); };
    for (const Preset& p : shippedPresets(k))
        if (fits(p))
            shipped.push_back(&p);
    for (const Preset& p : user)
        if (fits(p))
            mine.push_back(&p);
    std::stable_sort(mine.begin(), mine.end(), lessByName);
    shipped.insert(shipped.end(), mine.begin(), mine.end());
    return shipped;
}

std::vector<std::pair<uint32_t, float>> presetParams(PluginKind k, const Preset& p)
{
    std::vector<std::pair<uint32_t, float>> out;
    // a full preset: every parameter at its default, then the file's values (a shipped one lists only
    // what differs)
    if (p.scope == PresetScope::All)
        for (uint32_t i = 0; i < kParamCount; ++i)
            out.push_back({ i, defaultOf(k, i) });
    for (const auto& [symbol, v] : p.values) {
        const int i = symbolIndex(symbol);
        // a microphone preset sets microphones only, whatever its file says; a plugin its own ports only
        if (i < 0 || !hasPort(k, (uint32_t)i) || (p.scope == PresetScope::Mics && !micScoped((uint32_t)i)))
            continue;
        const ParamInfo& d = paramInfo((uint32_t)i);
        const float x = std::clamp(v, d.min, d.max);
        if (p.scope == PresetScope::All)
            out[(size_t)i].second = x;
        else
            out.push_back({ (uint32_t)i, x });
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const auto& q) { return isRuntimeParam(q.first); }), out.end());
    return out;
}

std::vector<std::pair<uint32_t, float>> runtimeParams(PluginKind k, const Preset& p)
{
    std::vector<std::pair<uint32_t, float>> out;
    for (const auto& [symbol, v] : p.values)
        if (const int i = symbolIndex(symbol); i >= 0 && isRuntimeParam((uint32_t)i) && hasPort(k, (uint32_t)i))
            out.push_back({ (uint32_t)i, std::clamp(v, paramInfo((uint32_t)i).min, paramInfo((uint32_t)i).max) });
    return out;
}

std::vector<std::pair<std::string, std::string>> presetStates(const Preset& p)
{
    std::vector<std::pair<std::string, std::string>> out;
    if (p.scope != PresetScope::All)
        return out;
    for (const char* k : kStates) {
        // a state the file leaves out: its default (empty: the menu's first, straight, none, shipped, none)
        auto it = std::find_if(p.states.begin(), p.states.end(), [&](const auto& s) { return s.first == k; });
        out.push_back({ k, it != p.states.end() ? it->second : std::string() });
    }
    return out;
}

std::vector<const Preset*> shippedFullPresets(PluginKind k)
{
    std::vector<const Preset*> out;
    for (const Preset& p : shippedPresets(k))
        if (p.scope == PresetScope::All)
            out.push_back(&p);
    return out;
}

int matchingPreset(PluginKind kind, const std::vector<const Preset*>& offered, const float* values)
{
    for (size_t k = 0; k < offered.size(); ++k) {
        const std::vector<std::pair<uint32_t, float>> ps = presetParams(kind, *offered[k]);
        if (ps.empty())
            continue;
        const bool same = std::all_of(ps.begin(), ps.end(), [&](const std::pair<uint32_t, float>& q) {
            const ParamInfo& d = paramInfo(q.first);
            // within half the smallest step a control shows (an integer's 0.5; a float's 1/1000 of its range)
            const float tol = d.integer || d.boolean ? 0.5f : 1e-3f * (d.max - d.min);
            return std::fabs(values[q.first] - q.second) <= tol;
        });
        if (same)
            return (int)k;
    }
    return -1;
}

PresetMenu presetMenu(const std::vector<const Preset*>& offered, int current, bool deleteArmed)
{
    PresetMenu m;
    for (size_t i = 0; i < offered.size(); ++i) {
        m.items.push_back(offered[i]->name);
        m.actions.push_back((int)i);
    }
    m.items.push_back("Save as…");
    m.actions.push_back(kPresetSaveAs);
    if (current >= 0 && (size_t)current < offered.size() && !offered[(size_t)current]->shipped) {
        const std::string& n = offered[(size_t)current]->name;
        m.items.push_back(deleteArmed ? "Delete “" + n + "”: click again to confirm" : "Delete “" + n + "”…");
        m.actions.push_back(kPresetDelete);
    }
    return m;
}

std::string presetLabel(const std::vector<const Preset*>& offered, int current)
{
    return current >= 0 && (size_t)current < offered.size() ? offered[(size_t)current]->name : std::string("None");
}

Preset presetFrom(PluginKind k, const std::string& name, PresetScope scope, uint32_t body, const float* values,
                  const std::vector<std::pair<std::string, std::string>>& states)
{
    Preset p;
    p.name = name;
    p.scope = scope;
    p.body = body;
    for (uint32_t i = 0; i < kParamCount; ++i)
        if (hasPort(k, i) && !isRuntimeParam(i) && (scope == PresetScope::All || micScoped(i)))
            p.values.push_back({ paramInfo(i).symbol, values[i] });
    if (scope == PresetScope::All)
        for (const auto& [k, v] : states)
            if (presetState(k))
                p.states.push_back({ k, v });
    return p;
}

Preset sessionPreset(PluginKind k, uint32_t body, const float* values, const std::vector<std::pair<std::string, std::string>>& states)
{
    Preset p = presetFrom(k, "Session", PresetScope::All, body, values, states);
    for (uint32_t i = 0; i < kParamCount; ++i)
        if (isRuntimeParam(i) && hasPort(k, i))
            p.values.push_back({ paramInfo(i).symbol, values[i] });
    return p;
}

std::string standaloneSessionPath(PluginKind k, const std::string& config)
{
    if (config.empty())
        return std::string();
    return config + "/" + (k == PluginKind::Winds ? "weidinger-session.txt" : "session.txt");
}

std::string formatStandaloneSession(PluginKind k, const StandaloneSession& s)
{
    Preset p = s.preset;
    if (p.name.empty())
        p.name = "Session";
    p.scope = PresetScope::All;
    std::string out = formatPreset(k, p);
    if (s.hasUi && !s.ui.empty())
        out += "state.ui = " + escape(s.ui) + "\n";
    if (s.feltOriginal)
        out += "diag.felt_original = 1\n";
    return out;
}

bool parseStandaloneSession(PluginKind k, const std::string& text, StandaloneSession& out)
{
    StandaloneSession s;
    if (!parsePreset(k, text, s.preset) || s.preset.scope != PresetScope::All)
        return false;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        if (key == "state.ui") {
            s.ui = unescape(val);
            s.hasUi = !s.ui.empty();
        } else if (key == "diag.felt_original") {
            s.feltOriginal = (val == "1" || val == "true");
        }
    }
    out = std::move(s);
    return true;
}

bool saveStandaloneSession(PluginKind k, const std::string& config, const StandaloneSession& s)
{
    const std::string path = standaloneSessionPath(k, config);
    if (path.empty())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(config, ec);
    if (ec)
        return false;
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        f << formatStandaloneSession(k, s);
        if (!f)
            return false;
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::remove(tmp.c_str());
        std::ofstream f(path, std::ios::trunc);
        f << formatStandaloneSession(k, s);
        return (bool)f;
    }
    return true;
}

bool loadStandaloneSession(PluginKind k, const std::string& config, StandaloneSession& out)
{
    const std::string path = standaloneSessionPath(k, config);
    if (path.empty())
        return false;
    std::ifstream f(path);
    if (!f)
        return false;
    std::stringstream ss;
    ss << f.rdbuf();
    return parseStandaloneSession(k, ss.str(), out);
}

} // namespace pe
