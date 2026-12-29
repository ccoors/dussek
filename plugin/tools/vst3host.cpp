// Offline VST3 host for the tests, claphost's counterpart:
//   vst3host <file.vst3> <class id or -> [--load f] [--save f] [--ids f] [--render events.txt out.wav seconds]
//            [--set id=value ...] [--rate 48000] [--block 256] [--settle 4]
// "-": the module's first audio effect. A session is the component's state. --ids: the module's classes,
// how many parameters stand for MIDI controllers, then every other parameter (ID, title, minimum, maximum,
// default as plain values, flags). Values are plain ones. Notes go in as events, controllers by the
// plugin's MIDI mapping. The pre-roll: claphost.cpp.
#include "hostcommon.hpp"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/stringconvert.h"

#include <chrono>
#include <clocale>
#include <set>
#include <thread>

using namespace Steinberg;
using namespace pe::tool;

namespace {

[[noreturn]] void fail(const std::string& what)
{
    std::fprintf(stderr, "vst3host: %s\n", what.c_str());
    std::exit(1);
}

struct Handler : public Vst::IComponentHandler {
    tresult PLUGIN_API beginEdit(Vst::ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(Vst::ParamID, Vst::ParamValue) override { return kResultOk; }
    tresult PLUGIN_API endEdit(Vst::ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32) override { return kResultOk; }
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override
    {
        if (FUnknownPrivate::iidEqual(iid, Vst::IComponentHandler::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid)) {
            *obj = this;
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; } // lives as long as main
    uint32 PLUGIN_API release() override { return 1; }
};

} // namespace

int main(int argc, char** argv)
try {
    std::setlocale(LC_ALL, ""); // as desktop hosts do: a session under a comma-decimal locale is a test
    if (argc < 3)
        fail("usage: vst3host <file.vst3> <class id or -> [--load f] [--save f] [--ids f] [--render events.txt out.wav seconds] "
             "[--set id=value] [--rate r] [--block n] [--settle s]");
    std::string load, save, ids, events, wav;
    std::vector<std::pair<Vst::ParamID, double>> sets;
    double seconds = 0, rate = 48000, block = 256, settle = 4;
    auto paramId = [](const std::string& t) {
        double v = 0;
        if (!readNumber(t, v) || v < 0)
            fail("not a parameter's ID: " + t);
        return (Vst::ParamID)v;
    };
    for (int i = 3; i < argc; ++i) {
        const std::string o = argv[i];
        auto next = [&]() -> std::string { return ++i < argc ? argv[i] : (fail(o + ": a value is missing"), ""); };
        auto number = [&](double& to) { const std::string t = next(); if (!readNumber(t, to) || to <= 0) fail(o + ": " + t); };
        if (o == "--load") load = next();
        else if (o == "--save") save = next();
        else if (o == "--ids") ids = next();
        else if (o == "--render") { events = next(); wav = next(); number(seconds); }
        else if (o == "--rate") number(rate);
        else if (o == "--block") number(block);
        else if (o == "--settle") number(settle);
        else if (o == "--set") {
            const std::string t = next();
            const size_t eq = t.find('=');
            double v = 0;
            if (eq == std::string::npos || !readNumber(t.substr(eq + 1), v)) fail("--set: " + t);
            sets.emplace_back(paramId(t.substr(0, eq)), v);
        } else fail("unknown option " + o);
    }

    std::string error;
    const auto module = VST3::Hosting::Module::create(argv[1], error);
    if (!module)
        fail(std::string(argv[1]) + ": " + error);
    const auto& factory = module->getFactory();
    Vst::HostApplication app;
    factory.setHostContext(&app);
    VST3::UID cls;
    bool found = false;
    for (const auto& c : factory.classInfos()) {
        if (c.category() != kVstAudioEffectClass || found)
            continue;
        found = std::string(argv[2]) == "-" || c.ID().toString() == argv[2];
        cls = c.ID();
    }
    if (!found)
        fail(std::string("no audio effect ") + argv[2]);
    Handler handler;
    {
        IPtr<Vst::IComponent> component = factory.createInstance<Vst::IComponent>(cls);
        if (!component || component->initialize(&app) != kResultOk)
            fail("the component did not start");
        FUnknownPtr<Vst::IAudioProcessor> processor(component);
        IPtr<Vst::IEditController> controller = FUnknownPtr<Vst::IEditController>(component);
        const bool apart = !controller;
        if (apart) {
            TUID id;
            if (component->getControllerClassId(id) == kResultOk)
                controller = factory.createInstance<Vst::IEditController>(VST3::UID::fromTUID(id));
            if (!controller || controller->initialize(&app) != kResultOk)
                fail("no controller");
        }
        controller->setComponentHandler(&handler);
        FUnknownPtr<Vst::IConnectionPoint> a(component), b(controller);
        if (apart && a && b) {
            a->connect(b);
            b->connect(a);
        }
        FUnknownPtr<Vst::IMidiMapping> midiMap(controller);
        auto mapped = [&](int16 channel, int cc, Vst::ParamID& id) {
            return midiMap && midiMap->getMidiControllerAssignment(0, channel, (Vst::CtrlNumber)cc, id) == kResultOk;
        };

        if (!ids.empty()) {
            std::ostringstream t;
            t.imbue(std::locale::classic());
            for (const auto& c : factory.classInfos())
                t << "class\t" << c.ID().toString() << '\t' << c.category() << '\t' << c.name() << '\n';
            std::set<Vst::ParamID> controllers;
            for (int16 ch = 0; ch < 16; ++ch)
                for (int cc = 0; cc < Vst::kCountCtrlNumber; ++cc)
                    if (Vst::ParamID id = 0; mapped(ch, cc, id))
                        controllers.insert(id);
            t << "midi\t" << controllers.size() << '\n';
            for (int32 i = 0; i < controller->getParameterCount(); ++i) {
                Vst::ParameterInfo info {};
                if (controller->getParameterInfo(i, info) != kResultOk)
                    fail("no parameter " + std::to_string(i));
                if (controllers.count(info.id) != 0)
                    continue;
                t << info.id << '\t' << Vst::StringConvert::convert(info.title) << '\t' << controller->normalizedParamToPlain(info.id, 0) << '\t'
                  << controller->normalizedParamToPlain(info.id, 1) << '\t' << controller->normalizedParamToPlain(info.id, info.defaultNormalizedValue)
                  << '\t' << info.stepCount << '\t' << info.flags << '\n';
            }
            if (!writeFile(ids, t.str()))
                fail("cannot write " + ids);
        }
        if (!load.empty()) {
            std::string bytes;
            if (!readFile(load, bytes) || bytes.empty())
                fail("cannot read " + load);
            MemoryStream s(bytes.data(), (TSize)bytes.size());
            if (component->setState(&s) != kResultOk)
                fail("the plugin refused " + load);
            s.seek(0, IBStream::kIBSeekSet, nullptr);
            controller->setComponentState(&s);
        }
        if (!events.empty()) {
            std::vector<Event> ev;
            if (!readEvents(events.c_str(), rate, ev, error))
                fail(error);
            const uint32_t n = (uint32_t)block;
            Vst::ProcessSetup setup { Vst::kRealtime, Vst::kSample32, (int32)n, rate };
            if (processor->setupProcessing(setup) != kResultOk)
                fail("setupProcessing failed");
            for (auto type : { Vst::kAudio, Vst::kEvent })
                for (auto dir : { Vst::kInput, Vst::kOutput })
                    for (int32 i = 0; i < component->getBusCount(type, dir); ++i)
                        component->activateBus(type, dir, i, true);
            if (component->setActive(true) != kResultOk)
                fail("the plugin did not activate");
            processor->setProcessing(true);
            const uint64_t pre = (4 + (uint64_t)std::ceil(0.5 * rate / n)) * n, total = (uint64_t)std::llround(seconds * rate);
            std::vector<float> in[2], out[2], l, r;
            for (auto* v : { in, out })
                for (int c = 0; c < 2; ++c)
                    v[c].assign(n, 0.0f);
            float *pi[2] = { in[0].data(), in[1].data() }, *po[2] = { out[0].data(), out[1].data() };
            size_t k = 0;
            for (uint64_t at = 0; at < pre + total; at += n) {
                const bool playing = at >= pre;
                const uint32_t frames = playing ? (uint32_t)std::min<uint64_t>(n, pre + total - at) : n;
                Vst::EventList notes;
                Vst::ParameterChanges changes, outChanges;
                auto change = [&](Vst::ParamID id, double normalized, uint32_t t) {
                    int32 q = 0, point = 0;
                    changes.addParameterData(id, q)->addPoint((int32)t, normalized, point);
                };
                if (at == 0)
                    for (const auto& [id, v] : sets)
                        change(id, controller->plainParamToNormalized(id, v), 0);
                for (; playing && k < ev.size() && ev[k].frame < at - pre + frames; ++k) {
                    const Event& e = ev[k];
                    const uint32_t t = (uint32_t)(e.frame - (at - pre));
                    if (!e.midi) {
                        const Vst::ParamID id = paramId(e.target);
                        change(id, controller->plainParamToNormalized(id, e.value), t);
                        continue;
                    }
                    const int kind = e.msg[0] & 0xf0;
                    const int16 channel = e.msg[0] & 0x0f;
                    if (kind == 0x90 || kind == 0x80) {
                        Vst::Event x {};
                        x.sampleOffset = (int32)t;
                        if (kind == 0x90 && e.msg[2] > 0) {
                            x.type = Vst::Event::kNoteOnEvent;
                            x.noteOn = { channel, e.msg[1], 0.0f, e.msg[2] / 127.0f, 0, -1 };
                        } else {
                            x.type = Vst::Event::kNoteOffEvent;
                            x.noteOff = { channel, e.msg[1], e.msg[2] / 127.0f, -1, 0.0f };
                        }
                        notes.addEvent(x);
                    } else if (Vst::ParamID id = 0; kind == 0xb0 && mapped(channel, e.msg[1], id)) {
                        change(id, e.msg[2] / 127.0, t);
                    } else {
                        fail("an event this host cannot send");
                    }
                }
                Vst::AudioBusBuffers bi, bo;
                bi.numChannels = bo.numChannels = 2;
                bi.channelBuffers32 = pi;
                bo.channelBuffers32 = po;
                Vst::ProcessContext context {};
                context.sampleRate = rate;
                context.projectTimeSamples = (int64)at;
                Vst::ProcessData d;
                d.processMode = Vst::kRealtime;
                d.symbolicSampleSize = Vst::kSample32;
                d.numSamples = (int32)frames;
                d.numInputs = component->getBusCount(Vst::kAudio, Vst::kInput);
                d.numOutputs = 1;
                d.inputs = &bi;
                d.outputs = &bo;
                d.inputEvents = &notes;
                d.inputParameterChanges = &changes;
                d.outputParameterChanges = &outChanges;
                d.processContext = &context;
                if (processor->process(d) != kResultOk)
                    fail("process() failed");
                if (playing) {
                    l.insert(l.end(), out[0].begin(), out[0].begin() + frames);
                    r.insert(r.end(), out[1].begin(), out[1].begin() + frames);
                } else if (at < 4ull * n) {
                    std::this_thread::sleep_for(std::chrono::duration<double>(settle / 4));
                }
            }
            processor->setProcessing(false);
            component->setActive(false);
            double db = 0;
            if (!peakDb(l, r, db))
                fail("the output is not finite");
            if (!writeWav(wav.c_str(), l, r, (uint32_t)rate))
                fail("cannot write " + wav);
            std::printf("%s: %.1f s, peak %.2f dBFS\n", wav.c_str(), seconds, db);
        }
        if (!save.empty()) {
            MemoryStream s;
            if (component->getState(&s) != kResultOk)
                fail("the plugin saved nothing");
            if (!writeFile(save, std::string(s.getData(), (size_t)s.getSize())))
                fail("cannot write " + save);
        }
        if (apart && a && b) {
            a->disconnect(b);
            b->disconnect(a);
        }
        if (apart)
            controller->terminate();
        controller = nullptr;
        processor = nullptr;
        component->terminate();
    }
    return 0;
} catch (const std::exception& e) {
    fail(e.what());
}
