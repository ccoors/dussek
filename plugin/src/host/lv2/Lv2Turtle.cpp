// Writes a bundle's turtle files, what a host reads before it loads the plugin: a program of the build, run after
// the plugin is linked (plugin/CMakeLists.txt).
//
//   <name>-lv2-turtle <the bundle's folder> <the name> <the binaries' suffix, e.g. .so>
//
// The layout is DPF's, which wrote them up to 0.6.0: a diff against that release's shows what a host sees change.
#include "host/Plugin.hpp"
#include "host/lv2/Lv2.hpp"
#include "About.hpp"

#include <lv2/buf-size/buf-size.h>
#include <lv2/options/options.h>
#include <lv2/parameters/parameters.h>
#include <lv2/patch/patch.h>
#include <lv2/port-props/port-props.h>
#include <lv2/state/state.h>
#include <lv2/worker/worker.h>

#include <cstdio>
#include <fstream>
#include <locale>
#include <sstream>

namespace {
using namespace pe::host;
using namespace pe::host::lv2;

constexpr const char* kSelf = "<" DISTRHO_PLUGIN_URI;

/// asked, never played
struct Asking : Host {
    double sampleRate() const override { return 44100; }
    uint32_t bufferSize() const override { return 512; }
    bool dummy() const override { return true; }
    void setLatency(uint32_t) override {}
    bool requestParameter(uint32_t, float) override { return false; }
    std::string resources() const override { return {}; }
};

std::string number(float v)
{
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s.precision(12);
    s << (double)v;
    return s.str();
}
std::string number(const ParamDesc& p, float v) { return p.integer ? std::to_string((int)v) : number(v); }

std::string quoted(const std::string& text)
{
    return text.find_first_of("\"\n") != std::string::npos ? "\"\"\"" + text + "\"\"\"" : "\"" + text + "\"";
}

/// "    <attribute> <first> ,\n", the others below the first
std::string list(const std::string& attribute, const std::vector<std::string>& values, const char* end)
{
    std::string t = "    " + attribute;
    for (size_t i = 0; i < values.size(); ++i)
        t += (i == 0 ? "" : std::string(4 + attribute.size(), ' ')) + " " + values[i] + (i + 1 < values.size() ? " ,\n" : end);
    return t;
}

std::string presetUri(uint32_t i)
{
    char n[16];
    std::snprintf(n, sizeof(n), "%03u", i + 1);
    return std::string(kSelf) + "#preset" + n + ">";
}

std::string manifest(const Plugin& p, const std::string& name, const std::string& suffix)
{
    std::string t = "@prefix lv2:  <http://lv2plug.in/ns/lv2core#> .\n"
                    "@prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .\n"
                    "@prefix pset: <http://lv2plug.in/ns/ext/presets#> .\n"
#ifdef PE_LV2_UI
                    "@prefix ui:   <http://lv2plug.in/ns/extensions/ui#> .\n"
#endif
                    "\n";
    t += std::string(kSelf) + ">\n    a lv2:Plugin ;\n    lv2:binary <" + name + "_dsp" + suffix + "> ;\n    rdfs:seeAlso <" + name + "_dsp.ttl> .\n\n";
#ifdef PE_LV2_UI
#if defined(__APPLE__)
    const char* const type = "ui:CocoaUI";
#elif defined(_WIN32)
    const char* const type = "ui:WindowsUI";
#else
    const char* const type = "ui:X11UI";
#endif
    t += std::string("<" PE_LV2_UI_URI ">\n    a ") + type + " ;\n    ui:binary <" + name + "_ui" + suffix + "> ;\n    rdfs:seeAlso <" + name + "_ui.ttl> .\n\n";
#endif
    for (uint32_t i = 0; i < counts().programs; ++i)
        t += presetUri(i) + "\n    a pset:Preset ;\n    lv2:appliesTo " + kSelf + "> ;\n    rdfs:label " + quoted(p.programName(i)) + " ;\n    rdfs:seeAlso <presets.ttl> .\n\n";
    return t;
}

#ifdef PE_LV2_UI
std::string window()
{
    return std::string("@prefix lv2:  <http://lv2plug.in/ns/lv2core#> .\n"
                       "@prefix ui:   <http://lv2plug.in/ns/extensions/ui#> .\n"
                       "@prefix opts: <http://lv2plug.in/ns/ext/options#> .\n\n"
                       "<" PE_LV2_UI_URI ">\n")
        + list("lv2:extensionData", { "opts:interface", "ui:idleInterface", "ui:showInterface", "<" PE_LV2_UI_PROGRAMS ">" }, " ;\n\n")
        + list("lv2:optionalFeature", { "ui:parent", "ui:touch", "ui:requestValue" }, " ;\n\n")
        + list("lv2:requiredFeature", { "opts:options", "ui:idleInterface", "<" LV2_URID__map ">" }, " ;\n\n")
        + list("opts:supportedOption", { "<" LV2_PARAMETERS__sampleRate ">" }, " .\n\n");
}
#endif

std::string unit(const ParamDesc& p)
{
    static const std::pair<const char*, const char*> known[] = { { "dB", "db" }, { "Hz", "hz" }, { "kHz", "khz" }, { "ms", "ms" }, { "s", "s" }, { "%", "pc" } };
    if (p.unit.empty() || p.unit.find(' ') != std::string::npos)
        return {};
    for (const auto& [text, name] : known)
        if (p.unit == text)
            return std::string("        unit:unit unit:") + name + " ;\n";
    return "        unit:unit [\n            a unit:Unit ;\n            rdfs:label  \"" + p.unit + "\" ;\n            unit:symbol \"" + p.unit
        + "\" ;\n            unit:render \"" + (p.integer ? "%d " : "%f ") + p.unit + "\" ;\n        ] ;\n";
}

std::string port(const Plugin& plugin, uint32_t index)
{
    const ParamDesc p = plugin.param(index);
    const auto property = [](const std::string& what) { return "        lv2:portProperty " + what + " ;\n"; };
    std::string t = std::string("        a lv2:") + (p.output ? "Output" : "Input") + "Port, lv2:ControlPort ;\n";
    t += "        lv2:index " + std::to_string(kParams + index) + " ;\n";
    t += "        lv2:name " + quoted(p.name) + " ;\n        lv2:symbol \"" + p.symbol + "\" ;\n";
    if (!p.output)
        t += "        lv2:default " + number(p, p.def) + " ;\n";
    t += "        lv2:minimum " + number(p, p.min) + " ;\n        lv2:maximum " + number(p, p.max) + " ;\n";
    if (p.labels.size() >= 2)
        t += property("lv2:enumeration");
    for (size_t i = 0; i < p.labels.size(); ++i)
        t += std::string(i == 0 ? "        lv2:scalePoint [\n" : "        [\n") + "            rdfs:label  " + quoted(p.labels[i])
            + " ;\n            rdf:value " + std::to_string(i) + " ;\n" + (i + 1 == p.labels.size() ? "        ] ;\n" : "        ] ,\n");
    t += unit(p);
    if (!p.description.empty())
        t += "        rdfs:comment " + quoted(p.description) + " ;\n";
    if (p.boolean)
        t += property("lv2:toggled");
    if (p.integer)
        t += property("lv2:integer");
    if (p.hidden)
        t += property("<" LV2_PORT_PROPS__notOnGUI ">");
    if (!p.automatable && !p.output)
        t += property("<" LV2_PORT_PROPS__expensive "> ,\n                         <" PE_LV2_NOT_AUTOMATABLE ">");
    if (p.group >= 0)
        t += "        pg:group <" DISTRHO_PLUGIN_URI "#portGroup_" + plugin.group((uint32_t)p.group).symbol + "> ;\n";
    return t;
}

std::string ports(const std::vector<std::string>& all)
{
    std::string t;
    for (size_t i = 0; i < all.size(); ++i)
        t += (i == 0 ? "    lv2:port [\n" : "    [\n") + all[i] + (i + 1 == all.size() ? "    ] ;\n\n" : "    ] ,\n");
    return t;
}

std::string audio(bool in, uint32_t first, uint32_t count)
{
    std::vector<std::string> all;
    for (uint32_t i = 0; i < count; ++i) {
        const std::string n = std::to_string(i + 1);
        all.push_back(std::string("        a lv2:") + (in ? "Input" : "Output") + "Port, lv2:AudioPort ;\n        lv2:index " + std::to_string(first + i)
            + " ;\n        lv2:symbol \"lv2_audio_" + (in ? "in_" : "out_") + n + "\" ;\n        lv2:name \"Audio " + (in ? "Input " : "Output ") + n + "\" ;\n");
    }
    return ports(all);
}

std::string events(bool in)
{
    return ports({ std::string("        a lv2:") + (in ? "Input" : "Output") + "Port, atom:AtomPort ;\n        lv2:index " + std::to_string(in ? kEventsIn : kEventsOut)
        + " ;\n        lv2:name \"Events " + (in ? "Input" : "Output") + "\" ;\n        lv2:symbol \"lv2_events_" + (in ? "in" : "out")
        + "\" ;\n        rsz:minimumSize " + std::to_string(kEventRoom) + " ;\n        atom:bufferType atom:Sequence ;\n        atom:supports atom:String ;\n"
        + (in ? "        atom:supports midi:MidiEvent ;\n" : "") + "        atom:supports <" LV2_PATCH__Message "> ;\n        lv2:designation lv2:control ;\n" });
}

std::string description(const Plugin& p)
{
    const Counts n = counts();
    std::string t = "@prefix atom:  <http://lv2plug.in/ns/ext/atom#> .\n"
                    "@prefix dg:    <http://www.darkglass.com/lv2/ns#> .\n"
                    "@prefix doap:  <http://usefulinc.com/ns/doap#> .\n"
                    "@prefix foaf:  <http://xmlns.com/foaf/0.1/> .\n"
                    "@prefix lv2:   <http://lv2plug.in/ns/lv2core#> .\n"
                    "@prefix midi:  <http://lv2plug.in/ns/ext/midi#> .\n"
                    "@prefix mod:   <http://moddevices.com/ns/mod#> .\n"
                    "@prefix opts:  <http://lv2plug.in/ns/ext/options#> .\n"
                    "@prefix pg:    <http://lv2plug.in/ns/ext/port-groups#> .\n"
                    "@prefix patch: <http://lv2plug.in/ns/ext/patch#> .\n"
                    "@prefix rdf:   <http://www.w3.org/1999/02/22-rdf-syntax-ns#> .\n"
                    "@prefix rdfs:  <http://www.w3.org/2000/01/rdf-schema#> .\n"
                    "@prefix rsz:   <http://lv2plug.in/ns/ext/resize-port#> .\n"
                    "@prefix spdx:  <http://spdx.org/rdf/terms#> .\n"
#ifdef PE_LV2_UI
                    "@prefix ui:    <http://lv2plug.in/ns/extensions/ui#> .\n"
#endif
                    "@prefix unit:  <http://lv2plug.in/ns/extensions/units#> .\n\n";
    t += "<" PE_LV2_PATH_STATE ">\n    a lv2:Parameter ;\n    rdfs:label \"\" ;\n    rdfs:range atom:Path .\n\n";
    t += std::string(kSelf) + ">\n    a " DISTRHO_PLUGIN_LV2_CATEGORY ", lv2:Plugin, doap:Project ;\n\n";
    t += list("lv2:extensionData", { "opts:interface", "<" LV2_STATE__interface ">", "<" LV2_WORKER__interface ">", "<" PE_LV2_PROGRAMS ">" }, " ;\n\n");
    t += list("lv2:optionalFeature", { "<" LV2_CORE__hardRTCapable ">", "<" LV2_BUF_SIZE__boundedBlockLength ">", "<" LV2_STATE__mapPath ">",
                                         "<" LV2_STATE__freePath ">", "<" PE_LV2_CHANGE_REQUEST ">" }, " ;\n\n");
    t += list("lv2:requiredFeature", { "opts:options", "<" LV2_URID__map ">", "<" LV2_WORKER__schedule ">" }, " ;\n\n");
    t += list("opts:supportedOption", { "<" LV2_BUF_SIZE__nominalBlockLength ">", "<" LV2_BUF_SIZE__maxBlockLength ">", "<" LV2_PARAMETERS__sampleRate ">" }, " ;\n\n");
    t += list("patch:writable", { "<" PE_LV2_PATH_STATE ">" }, " ;\n\n");
#ifdef PE_LV2_UI
    t += "    ui:ui <" PE_LV2_UI_URI "> ;\n\n";
#endif
    t += audio(true, kAudioIn, DISTRHO_PLUGIN_NUM_INPUTS) + audio(false, kAudioOut, DISTRHO_PLUGIN_NUM_OUTPUTS) + events(true) + events(false);
    t += ports({ "        a lv2:OutputPort, lv2:ControlPort ;\n        lv2:index " + std::to_string(kLatency)
        + " ;\n        lv2:name \"Latency\" ;\n        lv2:symbol \"lv2_latency\" ;\n        lv2:designation lv2:latency ;\n"
          "        lv2:portProperty lv2:reportsLatency, lv2:integer, <" LV2_PORT_PROPS__notOnGUI "> ;\n" });
    std::vector<std::string> params;
    for (uint32_t i = 0; i < n.params; ++i)
        params.push_back(port(p, i));
    t += ports(params);

    const pe::Version v = pe::pluginVersion();
    t += "    rdfs:comment " + quoted(pe::identity(pe::kKind).description) + " ;\n\n";
    t += "    mod:brand " + quoted(pe::kPluginBrand) + " ;\n    mod:label " + quoted(DISTRHO_PLUGIN_NAME) + " ;\n\n";
    t += "    doap:name " + quoted(DISTRHO_PLUGIN_NAME) + " ;\n    doap:license <http://spdx.org/licenses/AGPL-3.0-or-later.html> ;\n\n";
    t += "    doap:maintainer [\n        foaf:name " + quoted(pe::kPluginBrand) + " ;\n        foaf:homepage <" + pe::kProjectUrl + "> ;\n    ] ;\n\n";
    // LV2 knows no major version, and reads a minor of 0 or an odd one as unstable
    t += "    lv2:microVersion " + std::to_string(v.patch) + " ;\n    lv2:minorVersion " + std::to_string(v.minor + (v.major > 0 ? 2 : 0)) + " .\n";
    for (uint32_t i = 0; i < n.groups; ++i) {
        bool in = false, out = false;
        for (uint32_t k = 0; k < n.params; ++k)
            if (const ParamDesc d = p.param(k); d.group == (int)i)
                (d.output ? out : in) = true;
        const GroupDesc g = p.group(i);
        t += "\n<" DISTRHO_PLUGIN_URI "#portGroup_" + g.symbol + ">\n    a pg:" + (in == out ? "Group" : in ? "InputGroup" : "OutputGroup") + " ;\n    lv2:name " + quoted(g.name)
            + " ;\n    lv2:symbol \"" + g.symbol + "\" .\n";
    }
    return t;
}

/// every state and input of each preset, as a host restores them
std::string presets(Plugin& p)
{
    const Counts n = counts();
    std::string t = "@prefix lv2:   <http://lv2plug.in/ns/lv2core#> .\n"
                    "@prefix pset:  <http://lv2plug.in/ns/ext/presets#> .\n"
                    "@prefix owl:   <http://www.w3.org/2002/07/owl#> .\n"
                    "@prefix rdfs:  <http://www.w3.org/2000/01/rdf-schema#> .\n"
                    "@prefix state: <http://lv2plug.in/ns/ext/state#> .\n"
                    "@prefix xsd:   <http://www.w3.org/2001/XMLSchema#> .\n\n";
    for (uint32_t i = 0; i < n.states; ++i)
        if (const StateDesc s = p.state(i); !s.path) // a path is described with the plugin
            t += "<" + stateUri(s) + ">\n    a owl:DatatypeProperty ;\n    rdfs:label \"Plugin state key-value string pair\" ;\n"
                                     "    rdfs:domain state:State ;\n    rdfs:range xsd:string .\n\n";
    for (uint32_t i = 0; i < n.programs; ++i) {
        p.loadProgram(i);
        t += presetUri(i) + "\n    state:state [\n";
        for (uint32_t k = 0; k < n.states; ++k) {
            const StateDesc s = p.state(k);
            const std::string v = p.getState(s.key.c_str());
            t += "        <" + stateUri(s) + ">" + (v.size() < 10 ? " \"" + v + "\" ;\n" : "\n\"\"\"" + v + "\"\"\" ;\n");
        }
        t += "    ] ;\n\n";
        std::string all;
        for (uint32_t k = 0; k < n.params; ++k)
            if (const ParamDesc d = p.param(k); !d.output)
                all += (all.empty() ? "    lv2:port [\n" : " ,\n    [\n") + ("        lv2:symbol \"" + d.symbol) + "\" ;\n        pset:value " + number(d, p.getParameter(k)) + " ;\n    ]";
        t += all + " .\n\n";
    }
    return t;
}

bool write(const std::string& path, const std::string& text)
{
    std::ofstream f(path, std::ios::binary);
    f << text;
    if (f.flush())
        return true;
    std::fprintf(stderr, "cannot write %s\n", path.c_str());
    return false;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 4) {
        std::fprintf(stderr, "usage: %s <bundle> <name> <binary suffix>\n", argv[0]);
        return 1;
    }
    Asking host;
    const std::unique_ptr<Plugin> plugin = createPlugin(host);
    for (uint32_t i = 0; i < counts().states; ++i)
        if (const StateDesc s = plugin->state(i); s.path != (s.key == kPathState)) {
            std::fprintf(stderr, "Lv2.hpp's kPathState is not the state that is a path: %s\n", s.key.c_str());
            return 1;
        }
    const std::string folder = std::string(argv[1]) + "/", name = argv[2];
    return write(folder + "manifest.ttl", manifest(*plugin, name, argv[3])) && write(folder + name + "_dsp.ttl", description(*plugin))
#ifdef PE_LV2_UI
            && write(folder + name + "_ui.ttl", window())
#endif
            && write(folder + "presets.ttl", presets(*plugin))
        ? 0
        : 1;
}
