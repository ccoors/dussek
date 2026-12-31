// Offline VST3 host for the tests, claphost's counterpart:
//   vst3host <file.vst3> <class id or -> [--load f] [--save f] [--ids f] [--render events.txt out.wav seconds]
//            [--set id=value ...] [--rate 48000] [--block 256] [--settle 4] [--no-input]
//            [--beside other.vst3] [--hostile] [--leave] [--obey] [--window prefix --click x,y]
// "-": the module's first audio effect. A session is the component's state. --ids: the module's classes,
// how many parameters stand for MIDI controllers, then every other parameter (ID, title, minimum, maximum,
// default as plain values, steps, flags, the texts at 0, the default, 0.4 and 1). Values are plain ones. Notes go in
// as events, controllers by the plugin's MIDI mapping. The pre-roll: claphost.cpp.
// --no-input: the host gives no input bus. --beside: a second plugin in the same process, each unloaded and loaded
//   again while the other is there. --obey: stops and starts the plugin whenever it asks for that. --hostile: what a careless host may do. --leave: the process ends with the plugin in it.
// --window <prefix>: opens the plugin's window (X11), clicks (--click: where), resizes, takes it out and puts it into
//   another window; what it saw goes to stdout, pictures to <prefix>-*.ppm.
#include "hostcommon.hpp"

#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstunits.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/stringconvert.h"

#include <atomic>
#include <chrono>
#include <clocale>
#include <set>
#include <thread>
#ifdef PE_HOST_X11
#include "x11window.hpp"
#include <map>
#endif

using namespace Steinberg;
using namespace pe::tool;

namespace {

[[noreturn]] void fail(const std::string& what)
{
    std::fprintf(stderr, "vst3host: %s\n", what.c_str());
    std::exit(1);
}

struct Handler : public Vst::IComponentHandler {
    std::string edits;
    std::atomic<int> restarts { 0 }; // asked for
    Vst::IEditController* controller = nullptr;
    tresult PLUGIN_API beginEdit(Vst::ParamID id) override { return say(" begin ", id); }
    tresult PLUGIN_API performEdit(Vst::ParamID id, Vst::ParamValue v) override 
    {
        // a host may read the value back at once (REAPER keeps what it reads)
        const bool there = controller == nullptr || std::abs(controller->getParamNormalized(id) - v) < 1e-9;
        return say(" set ", id, "=" + std::to_string(v) + (there ? "" : "(the controller has another)"));
    }
    tresult PLUGIN_API endEdit(Vst::ParamID id) override { return say(" end ", id); }
    tresult say(const char* what, Vst::ParamID id, const std::string& more = "")
    {
        edits += what + std::to_string(id) + more;
        return kResultOk;
    }
    tresult PLUGIN_API restartComponent(int32) override
    {
        ++restarts;
        return kResultOk;
    }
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

VST3::UID effect(const VST3::Hosting::PluginFactory& factory, const std::string& named)
{
    for (const auto& c : factory.classInfos())
        if (c.category() == kVstAudioEffectClass && (named == "-" || c.ID().toString() == named))
            return c.ID();
    fail("no audio effect " + named);
}

/// a plugin of the module, its two halves connected
struct Instance {
    IPtr<Vst::IComponent> component;
    IPtr<Vst::IAudioProcessor> processor;
    IPtr<Vst::IEditController> controller;
    IPtr<Vst::IConnectionPoint> a, b;
    bool apart = false;

    Instance(const VST3::Hosting::PluginFactory& factory, const VST3::UID& cls, FUnknown* app, Handler& handler)
        : component(factory.createInstance<Vst::IComponent>(cls))
    {
        if (!component || component->initialize(app) != kResultOk)
            fail("the component did not start");
        processor = FUnknownPtr<Vst::IAudioProcessor>(component);
        controller = FUnknownPtr<Vst::IEditController>(component);
        apart = !controller;
        if (apart) {
            TUID id;
            if (component->getControllerClassId(id) == kResultOk)
                controller = factory.createInstance<Vst::IEditController>(VST3::UID::fromTUID(id));
            if (!controller || controller->initialize(app) != kResultOk)
                fail("no controller");
            a = FUnknownPtr<Vst::IConnectionPoint>(component);
            b = FUnknownPtr<Vst::IConnectionPoint>(controller);
        }
        handler.controller = controller;
        controller->setComponentHandler(&handler);
        if (a && b) {
            a->connect(b);
            b->connect(a);
        }
    }
    ~Instance()
    {
        controller->setComponentHandler(nullptr);
        if (a && b) {
            a->disconnect(b);
            b->disconnect(a);
        }
        if (apart)
            controller->terminate();
        controller = nullptr;
        processor = nullptr;
        component->terminate();
    }
    void start(double rate, uint32_t block)
    {
        Vst::ProcessSetup setup { Vst::kRealtime, Vst::kSample32, (int32)block, rate };
        if (processor->setupProcessing(setup) != kResultOk)
            fail("setupProcessing failed");
        for (auto type : { Vst::kAudio, Vst::kEvent })
            for (auto dir : { Vst::kInput, Vst::kOutput })
                for (int32 i = 0; i < component->getBusCount(type, dir); ++i)
                    component->activateBus(type, dir, i, true);
        if (component->setActive(true) != kResultOk)
            fail("the plugin did not activate");
        processor->setProcessing(true);
    }
    void stop()
    {
        processor->setProcessing(false);
        component->setActive(false);
    }
    std::string save() const
    {
        MemoryStream s;
        if (component->getState(&s) != kResultOk)
            fail("the plugin saved nothing");
        return std::string(s.getData(), (size_t)s.getSize());
    }
};

/// the session without the instrument's name, which the plugin writes in once it has loaded one
std::string kept(const Instance& i)
{
    const std::string s = i.save();
    return s.substr(std::min(s.size(), s.find("volume")));
}

/// two plugins in one process, each gone and back while the other is there
void beside(const std::string& one, const std::string& other, FUnknown* app)
{
    std::string error;
    const auto open = [&](const std::string& path) {
        auto m = VST3::Hosting::Module::create(path, error);
        return m ? m : (fail(path + ": " + error), m);
    };
    Handler handler;
    auto a = open(one), b = open(other);
    const auto make = [&](const VST3::Hosting::Module::Ptr& m) {
        m->getFactory().setHostContext(app);
        auto i = std::make_unique<Instance>(m->getFactory(), effect(m->getFactory(), "-"), app, handler);
        i->start(48000, 256);
        return i;
    };
    auto x = make(a), y = make(b);
    const auto name = [&](const VST3::Hosting::Module::Ptr& m) { return m->getFactory().classInfos().front().name(); };
    std::string first = one, second = other, na = name(a), nb = name(b), sa = kept(*x), sb = kept(*y);
    for (int i = 0; i < 4; ++i) {
        x->stop();
        x = nullptr;
        a = nullptr;
        std::this_thread::sleep_for(std::chrono::milliseconds(60)); // the other's own threads run meanwhile
        if (kept(*y) != sb)
            fail(nb + " changed as " + na + " left");
        a = open(first);
        x = make(a);
        if (kept(*x) != sa || name(a) != na)
            fail(na + " came back another");
        std::swap(a, b);
        std::swap(x, y);
        std::swap(first, second);
        std::swap(na, nb);
        std::swap(sa, sb);
    }
    x->stop();
    y->stop();
    std::printf("side by side: %s, %s\n", na.c_str(), nb.c_str());
}

/// a host that stops and starts the plugin whenever it asks for that (REAPER): the asking comes to an end, else no note lasts
void obey(Instance& p, Handler& handler)
{
    std::vector<float> l(256), r(256), none(256);
    float *po[2] = { l.data(), r.data() }, *pi[2] = { none.data(), none.data() };
    int late = 0;
    p.start(48000, 256);
    p.stop(); // a first stop, as at any change of the host's setup
    p.start(48000, 256);
    for (int block = 0; block < 600; ++block) { // 6 s: the instrument comes, and with it its latency
        if (handler.restarts.exchange(0) != 0) {
            late += block >= 400;
            p.stop();
            p.start(48000, 256);
        }
        Vst::AudioBusBuffers bi, bo;
        bi.numChannels = bo.numChannels = 2;
        bi.channelBuffers32 = pi;
        bo.channelBuffers32 = po;
        Vst::ProcessData d;
        d.numSamples = 256;
        d.numInputs = p.component->getBusCount(Vst::kAudio, Vst::kInput);
        d.numOutputs = 1;
        d.inputs = &bi;
        d.outputs = &bo;
        if (p.processor->process(d) != kResultOk)
            fail("process() failed");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    p.stop();
    if (late != 0)
        fail("restarted " + std::to_string(late) + " times in 2 s, long after it was ready");
    std::printf("restarts: over\n");
}

/// what a careless host may do: refused or ignored
void hostile(Instance& p)
{
    Vst::String128 text {};
    Vst::ParamValue v = 0;
    for (const Vst::ParamID id : { 1u, 1999999u, 0x7fffffffu, 0xffffffffu }) {
        if (p.controller->getParamStringByValue(id, 0.5, text) == kResultOk || p.controller->getParamValueByString(id, text, v) == kResultOk)
            fail("a parameter that does not exist answers");
        p.controller->normalizedParamToPlain(id, 0.5);
        p.controller->setParamNormalized(id, 0.5);
    }
    const std::string whole = kept(p);
    for (const std::string& junk : { std::string("junk"), std::string(5000, 'x') }) {
        MemoryStream s((void*)junk.data(), (TSize)junk.size());
        if (p.component->setState(&s) == kResultOk)
            fail("junk passes for a session");
    }
    if (kept(p) != whole)
        fail("a session that was refused changed the plugin");
    p.start(48000, 256);
    std::vector<float> l(256), r(256);
    float* po[2] = { l.data(), r.data() };
    Vst::AudioBusBuffers bo;
    bo.numChannels = 2;
    bo.channelBuffers32 = po;
    Vst::ParameterChanges odd;
    int32 q = 0, point = 0;
    for (const Vst::ParamID id : { 1999999u, 0x7fffffffu })
        odd.addParameterData(id, q)->addPoint(0, 1.0, point);
    for (const int32 frames : { 0, 1, 256 })
        for (const int32 outputs : { 0, 1 }) {
            Vst::ProcessData d; // no events, no context, nowhere to put changes
            d.numSamples = frames;
            d.numOutputs = outputs;
            d.outputs = outputs != 0 ? &bo : nullptr;
            d.inputParameterChanges = &odd;
            if (p.processor->process(d) != kResultOk)
                fail("process() failed at " + std::to_string(frames) + " frames, " + std::to_string(outputs) + " outputs");
        }
    p.stop();
    if (kept(p) != whole)
        fail("the odd changes changed the session");
    if (IPlugView* const one = p.controller->createView(Vst::ViewType::kEditor)) { // asked for twice, given back twice
        IPlugView* const two = p.controller->createView(Vst::ViewType::kEditor);
        one->release();
        if (two != nullptr) {
            two->canResize();
            two->release();
        }
    }
    std::printf("hostile host: survived\n");
}

#ifdef PE_HOST_X11
/// a host with a window: one thread, its run loop by hand
struct WindowHost : X11Window, IPlugFrame, Linux::IRunLoop {
    Instance& p;
    Handler& handler;
    std::map<Linux::ITimerHandler*, uint64> timers;
    IPtr<IPlugView> view;
    bool playing = false, dead = false;
    int knob = -1; // CC 21's next position
    std::vector<float> l = std::vector<float>(512), r = l, silence = l;

    WindowHost(Instance& p, Handler& h)
        : p(p)
        , handler(h)
    {
    }
    tresult PLUGIN_API resizeView(IPlugView* v, ViewRect* s) override
    {
        XResizeWindow(d, w, (unsigned)s->getWidth(), (unsigned)s->getHeight());
        return v->onSize(s);
    }
    tresult PLUGIN_API registerEventHandler(Linux::IEventHandler*, Linux::FileDescriptor) override { return kResultOk; }
    tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler*) override { return kResultOk; }
    tresult PLUGIN_API registerTimer(Linux::ITimerHandler* t, Linux::TimerInterval ms) override
    {
        dead = dead || ms == 0; // no timer runs at 0 ms: one that has ended, which the plugin frees behind our back
        return timers[t] = ms, kResultOk;
    }
    tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler* t) override { return timers.erase(t) == 1 ? kResultOk : kInvalidArgument; }
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override
    {
        *obj = FUnknownPrivate::iidEqual(iid, Linux::IRunLoop::iid) ? (void*)(Linux::IRunLoop*)this
            : FUnknownPrivate::iidEqual(iid, IPlugFrame::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid) ? (void*)(IPlugFrame*)this : nullptr;
        return *obj != nullptr ? kResultOk : kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }

    void run(double seconds) override
    {
        for (int n = (int)(seconds / 0.01); n-- > 0; std::this_thread::sleep_for(std::chrono::milliseconds(10))) {
            for (const auto& [t, ms] : std::map<Linux::ITimerHandler*, uint64>(timers))
                if (timers.count(t) != 0)
                    t->onTimer();
            if (playing) {
                float *pi[2] = { silence.data(), silence.data() }, *po[2] = { l.data(), r.data() };
                Vst::AudioBusBuffers bi, bo;
                bi.numChannels = bo.numChannels = 2;
                bi.channelBuffers32 = pi;
                bo.channelBuffers32 = po;
                Vst::ParameterChanges in, out;
                FUnknownPtr<Vst::IMidiMapping> map(p.controller);
                if (Vst::ParamID id = 0; knob >= 0 && map && map->getMidiControllerAssignment(0, 0, 21, id) == kResultOk) {
                    int32 q = 0, point = 0;
                    in.addParameterData(id, q)->addPoint(0, knob / 127.0, point);
                }
                knob = -1;
                Vst::ProcessData d;
                d.numSamples = 512;
                d.numInputs = p.component->getBusCount(Vst::kAudio, Vst::kInput);
                d.numOutputs = 1;
                d.inputs = &bi;
                d.outputs = &bo;
                d.inputParameterChanges = &in;
                d.outputParameterChanges = &out;
                if (p.processor->process(d) != kResultOk)
                    fail("process() failed");
            }
            XSync(d, False);
        }
    }
    std::string rest() const // the timers' periods, the shortest first
    {
        std::set<uint64> ms;
        for (const auto& t : timers)
            ms.insert(t.second);
        std::string s;
        for (const uint64 m : ms)
            s += (s.empty() ? "" : " ") + std::to_string(m);
        return (s.empty() ? "none" : s) + (dead ? ", an ended one registered" : "");
    }
    /// the view into a window of its own; its size as the plugin says it
    std::string open()
    {
        ViewRect s;
        if (view == nullptr)
            view = owned(p.controller->createView(Vst::ViewType::kEditor));
        if (!view || view->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID) != kResultOk || view->getSize(&s) != kResultOk)
            fail("the window was not created");
        make((unsigned)s.getWidth(), (unsigned)s.getHeight());
        view->setFrame(this);
        if (view->attached((void*)w, kPlatformTypeX11EmbedWindowID) != kResultOk)
            fail("the window was not shown");
        return std::to_string(s.getWidth()) + "x" + std::to_string(s.getHeight());
    }
    /// out of the window; `keep`: the view stays, for another
    void close(bool keep)
    {
        view->setFrame(nullptr);
        view->removed();
        if (!keep)
            view = nullptr;
        unmake();
    }
    std::string edits() override { return std::exchange(handler.edits, {}); }
};

void windowed(Instance& p, Handler& handler, const std::string& prefix, int x, int y)
{
    WindowHost h(p, handler);
    const auto say = [&](const char* what, const std::string& more) { std::printf("%s: %s\n", what, more.c_str()); };
    const std::string first = h.open();
    h.run(3); // the instrument's name and the drawing settle
    say("opened", first + ", inside " + h.place() + ", timers " + h.rest());
    writeFile(prefix + "-1.ppm", h.picture());
    h.edits();
    h.click(x, y);
    say("a click, not active", h.answer());
    p.start(48000, 512);
    h.playing = true;
    h.run(1); // no double click
    h.edits();
    h.click(x - 60, y); // off the thumb, which a click only grabs
    say("a click, playing", h.answer());
    h.run(2); // a tip that comes is there
    const std::string still = h.picture();
    h.run(0.3);
    const bool quiet = h.picture() == still;
    h.knob = 100;
    h.until([&] { return h.picture() != still; }, 3);
    say("a MIDI knob", !quiet ? "the window moves by itself" : h.picture() != still ? "seen in the window" : "not seen");
    ViewRect s(0, 0, 1100, 800);
    h.view->checkSizeConstraint(&s);
    XResizeWindow(h.d, h.w, (unsigned)s.getWidth(), (unsigned)s.getHeight());
    h.view->onSize(&s);
    h.run(0.5);
    say("resized", h.place());
    writeFile(prefix + "-2.ppm", h.picture());
    h.close(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(200)); // what the wrapper runs without a run loop
    say("timers, out of its window", h.rest());
    h.open();
    h.run(1);
    say("in another window", h.child() != 0 ? "there" : "none");
    say("timers there", h.rest());
    h.edits();
    h.click(x - 90, y);
    say("a click there", h.answer());
    h.close(false);
    say("timers closed", h.rest());
    h.playing = false;
    p.stop();
    say("again", h.open());
    h.run(1);
    say("timers again", h.rest());
    writeFile(prefix + "-3.ppm", h.picture());
    h.close(false);
}
#endif

} // namespace

int main(int argc, char** argv)
try {
    std::setlocale(LC_ALL, ""); // as desktop hosts do: a session under a comma-decimal locale is a test
    if (argc < 3)
        fail("usage: vst3host <file.vst3> <class id or -> [--load f] [--save f] [--ids f] [--render events.txt out.wav seconds] "
             "[--set id=value] [--rate r] [--block n] [--settle s] [--no-input] [--beside other.vst3] [--hostile] [--leave] [--obey] [--window prefix --click x,y]");
    std::string load, save, ids, events, wav, other, window;
    bool input = true, odd = false, leave = false, obeys = false;
    int clickX = 0, clickY = 0;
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
        else if (o == "--no-input") input = false;
        else if (o == "--hostile") odd = true;
        else if (o == "--leave") leave = true;
        else if (o == "--obey") obeys = true;
        else if (o == "--beside") other = next();
        else if (o == "--window") window = next();
        else if (o == "--click") { if (std::sscanf(next().c_str(), "%d,%d", &clickX, &clickY) != 2) fail("--click x,y"); }
        else if (o == "--set") {
            const std::string t = next();
            const size_t eq = t.find('=');
            double v = 0;
            if (eq == std::string::npos || !readNumber(t.substr(eq + 1), v)) fail("--set: " + t);
            sets.emplace_back(paramId(t.substr(0, eq)), v);
        } else fail("unknown option " + o);
    }

    std::string error;
    Vst::HostApplication app;
    if (!other.empty()) {
        beside(argv[1], other, &app);
        return 0;
    }
    const auto module = VST3::Hosting::Module::create(argv[1], error);
    if (!module)
        fail(std::string(argv[1]) + ": " + error);
    const auto& factory = module->getFactory();
    factory.setHostContext(&app);
    Handler handler;
    {
        Instance p(factory, effect(factory, argv[2]), &app, handler);
        const auto &component = p.component;
        const auto &processor = p.processor;
        const auto &controller = p.controller;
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
            std::set<int32> controllerFlags;
            for (int32 i = 0; i < controller->getParameterCount(); ++i) {
                Vst::ParameterInfo info {};
                if (controller->getParameterInfo(i, info) != kResultOk)
                    fail("no parameter " + std::to_string(i));
                if (controllers.count(info.id) != 0) {
                    controllerFlags.insert(info.flags);
                    continue;
                }
                t << info.id << '\t' << Vst::StringConvert::convert(info.title) << '\t' << controller->normalizedParamToPlain(info.id, 0) << '\t'
                  << controller->normalizedParamToPlain(info.id, 1) << '\t' << controller->normalizedParamToPlain(info.id, info.defaultNormalizedValue)
                  << '\t' << info.stepCount << '\t' << info.flags;
                for (const double v : { 0.0, info.defaultNormalizedValue, 0.4, 1.0 }) {
                    Vst::String128 text {};
                    Vst::ParamValue back = -1;
                    controller->getParamStringByValue(info.id, v, text);
                    controller->getParamValueByString(info.id, text, back);
                    t << '\t' << Vst::StringConvert::convert(text) << '=' << back;
                }
                t << '\n';
            }
            t << "midi flags";
            for (const int32 f : controllerFlags)
                t << '\t' << f;
            t << '\n';
            FUnknownPtr<Vst::IUnitInfo> units(controller);
            t << "program lists\t" << (units ? units->getProgramListCount() : 0) << '\n';
            for (int32 i = 1; units && i < units->getUnitCount(); ++i) {
                Vst::UnitInfo u {};
                units->getUnitInfo(i, u);
                t << "unit\t" << Vst::StringConvert::convert(u.name) << '\n';
            }
            for (auto type : { Vst::kAudio, Vst::kEvent })
                for (auto dir : { Vst::kInput, Vst::kOutput })
                    for (int32 i = 0; i < component->getBusCount(type, dir); ++i) {
                        Vst::BusInfo bus {};
                        component->getBusInfo(type, dir, i, bus);
                        t << "bus\t" << type << '\t' << dir << '\t' << Vst::StringConvert::convert(bus.name) << '\t' << bus.channelCount << '\n';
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
            p.start(rate, n);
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
                        change(id, e.msg[2] / 127.0f, t); // as a float: many hosts keep them so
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
                d.numInputs = input ? component->getBusCount(Vst::kAudio, Vst::kInput) : 0;
                d.numOutputs = 1;
                d.inputs = input ? &bi : nullptr;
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
            p.stop();
            double db = 0;
            if (!peakDb(l, r, db))
                fail("the output is not finite");
            if (!writeWav(wav.c_str(), l, r, (uint32_t)rate))
                fail("cannot write " + wav);
            std::printf("%s: %.1f s, peak %.2f dBFS\n", wav.c_str(), seconds, db);
        }
        if (obeys)
            obey(p, handler);
        if (odd)
            hostile(p);
        if (!window.empty()) {
#ifdef PE_HOST_X11
            windowed(p, handler, window, clickX, clickY);
#else
            fail("--window: built without X11");
#endif
        }
        if (!save.empty() && !writeFile(save, p.save()))
            fail("cannot write " + save);
        if (leave) {
            p.start(rate, (uint32_t)block);
            std::exit(0);
        }
    }
    return 0;
} catch (const std::exception& e) {
    fail(e.what());
}
