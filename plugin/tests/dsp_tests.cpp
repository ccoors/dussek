// The plugin's DSP side through its own interface (src/host/Plugin.hpp), no plugin format: built as Dussek
#include "check.hpp"
#include "host/Plugin.hpp"
#include "Params.hpp"
#include "Ports.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

using namespace pe;

namespace {
constexpr uint32_t kFrames = 256;

struct TestHost : host::Host {
    bool isDummy = false;
    uint32_t latency = 0;
    double sampleRate() const override { return 48000; }
    uint32_t bufferSize() const override { return kFrames; }
    bool dummy() const override { return isDummy; }
    void setLatency(uint32_t frames) override { latency = frames; }
    bool requestParameter(uint32_t, float) override { return false; }
    std::string resources() const override { return {}; }
};

struct Player {
    std::unique_ptr<host::Plugin> plugin;
    std::vector<float> l = std::vector<float>(kFrames), r = l, silence = l;
    float peak = 0;
    bool finite = true;

    explicit Player(TestHost& h) : plugin(host::createPlugin(h)) {}
    void run(const std::vector<host::MidiEvent>& events = {})
    {
        const float* in[2] = { silence.data(), silence.data() };
        float* out[2] = { l.data(), r.data() };
        plugin->run(in, out, kFrames, events.data(), (uint32_t)events.size());
        for (uint32_t i = 0; i < kFrames; ++i) {
            peak = std::max({ peak, std::fabs(l[i]), std::fabs(r[i]) });
            finite = finite && std::isfinite(l[i]) && std::isfinite(r[i]);
        }
    }
    /// the instrument built and taken; false after 60 s
    bool load()
    {
        plugin->activate();
        for (int i = 0; i < 6000; ++i) {
            run();
            if (plugin->getParameter(toHost(PluginKind::Keys, kDiagWorkingOut)) == 0.0f)
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }
};

host::MidiEvent note(uint8_t status, uint8_t key, uint8_t velocity) { return { 0, 3, { status, key, velocity, 0 } }; }
} // namespace

TEST(the_plugin_describes_what_the_lock_records)
{
    TestHost h;
    const auto p = host::createPlugin(h);
    std::ifstream f(std::string(PE_TESTS_DIR) + "/params.lock");
    std::string line;
    uint32_t n = 0;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream in(line);
        uint32_t index;
        std::string symbol, unit, flags;
        float min, max, def;
        in >> index >> symbol >> min >> max >> def >> unit >> flags;
        const host::ParamDesc d = p->param(index);
        CHECK(d.symbol == symbol);
        CHECK(d.min == min && d.max == max);
        CHECK_NEAR(d.def, def, 1e-5);
        CHECK(p->getParameter(index) == d.def);
        CHECK(d.unit == (unit == "-" ? "" : unit));
        CHECK(d.automatable == (flags.find('a') != std::string::npos));
        CHECK(d.integer == (flags.find('i') != std::string::npos));
        CHECK(d.boolean == (flags.find('b') != std::string::npos));
        CHECK(!d.output && !d.hidden && !d.name.empty() && !d.description.empty());
        CHECK(d.group >= 0 && (uint32_t)d.group < host::counts().groups);
        ++n;
    }
    uint32_t ports = 0;
    for (uint32_t i = 0; i < kParamCount; ++i)
        ports += hasPort(PluginKind::Keys, i); // the brass's own have none in Dussek
    CHECK(n == ports);
    CHECK(host::counts().params == ports + (kTotalParams - kParamCount));
    for (uint32_t i = n; i < host::counts().params; ++i)
        CHECK(p->param(i).hidden && p->param(i).group == -1);
}

TEST(the_plugin_goes_at_once_while_a_felt_is_measured)
{
    TestHost h;
    Player p(h);
    if (!p.load())
        return; // no instruments
    p.plugin->setParameter(toHost(PluginKind::Keys, kHammerHardness), 5.0f);
    for (int i = 0; i < 30; ++i) { // the worker is at it
        p.run();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(p.plugin->getParameter(toHost(PluginKind::Keys, kDiagWorkingOut)) != 0.0f);
    const auto t0 = std::chrono::steady_clock::now();
    p.plugin.reset();
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (s >= 0.5)
        std::fprintf(stderr, "gone after %.2f s\n", s);
    CHECK(s < 0.5);
}

TEST(a_state_set_is_the_state_given_back)
{
    TestHost h;
    const auto p = host::createPlugin(h);
    CHECK(p->state(0).key == "_state_version"); // first: the others are migrated from it
    const std::pair<const char*, const char*> set[] = { { "instrument", "grand_c" }, { "morph", "grand_b" },
        { "velocity_curve", "1:1,64:90,127:127" }, { "felt", "s:21=6,48=0;p:;c:;d:" }, { "scale_file", "/scales/example.scl" } };
    for (const auto& [k, v] : set)
        p->setState(k, v);
    for (const auto& [k, v] : set)
        CHECK(p->getState(k) == v);
    uint32_t known = 0;
    for (uint32_t i = 0; i < host::counts().states; ++i) {
        const host::StateDesc d = p->state(i);
        CHECK(!d.key.empty());
        CHECK(d.uiOnly == (d.key == "ui"));
        CHECK(d.path == (d.key == "scale_file"));
        known += std::any_of(std::begin(set), std::end(set), [&](const auto& s) { return d.key == s.first; });
    }
    CHECK(known == std::size(set));
}

TEST(a_program_sets_its_parameters_and_instrument)
{
    TestHost h;
    const auto p = host::createPlugin(h);
    CHECK(host::counts().programs > 1);
    const uint32_t volume = toHost(PluginKind::Keys, kVolume);
    p->setParameter(volume, -20.0f);
    p->setState("instrument", "harp");
    p->loadProgram(0);
    CHECK(p->programName(0) == "Default");
    CHECK(p->getParameter(volume) == p->param(volume).def);
    CHECK(p->getState("instrument") != "harp");
}

TEST(a_note_sounds)
{
    TestHost h;
    Player p(h);
    CHECK(p.load());
    CHECK(h.latency > 0);
    CHECK(p.peak == 0.0f);
    p.run({ note(0x90, 60, 100) });
    for (int i = 0; i < 100; ++i)
        p.run();
    CHECK(p.finite);
    CHECK(20 * std::log10(p.peak + 1e-12f) > -40);
}

TEST(a_long_message_is_ignored)
{
    // two instances, the same note; one is given a long message beside it, whose first bytes would be a loud note
    TestHost h;
    Player a(h), b(h);
    CHECK(a.load() && b.load());
    host::MidiEvent longOne { 10, 300, { 0x90, 72, 127, 0 } };
    a.run({ note(0x90, 60, 100) });
    b.run({ note(0x90, 60, 100), longOne, { 20, 0, {} }, { 21, 1, { 0xF8 } } });
    CHECK(b.finite);
    for (int i = 0; i < 40; ++i) {
        a.run();
        b.run();
        CHECK(b.finite);
    }
    CHECK(b.peak > 0);
    CHECK_NEAR(a.peak, b.peak, 0.05 * a.peak); // each hammer blow varies a little with the time since the load
}

#ifdef __linux__
TEST(a_dummy_starts_no_thread)
{
    const auto threads = [] {
        const auto d = std::filesystem::directory_iterator("/proc/self/task");
        return std::distance(begin(d), end(d));
    };
    // a thread that was joined stays listed for some milliseconds: the count comes to rest before it is taken
    const auto atRest = [&] {
        auto n = threads();
        for (int same = 0; same < 10; ++same) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (const auto now = threads(); now != n) {
                n = now;
                same = -1;
            }
        }
        return n;
    };
    const auto before = atRest();
    TestHost h;
    h.isDummy = true;
    const auto p = host::createPlugin(h);
    CHECK(atRest() == before);
    TestHost playing;
    const auto q = host::createPlugin(playing);
    CHECK(atRest() == before + 1);
}
#endif

int main()
{
#ifdef _WIN32
    _putenv_s("DUSSEK_INSTRUMENTS", PE_INSTRUMENTS_DIR);
#else
    setenv("DUSSEK_INSTRUMENTS", PE_INSTRUMENTS_DIR, 1);
#endif
    return check::runAll();
}
