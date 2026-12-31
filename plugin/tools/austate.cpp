// Offline AudioUnit host for the tests (macOS): an installed AudioUnit's session (kAudioUnitProperty_ClassInfo),
// as a binary property list (the numbers as they are; --xml: as text), and its parameters.
//   austate <type> <subtype> <manufacturer> [--load f] [--preset n] [--save f] [--xml f] [--ids f] [--presets f]
//   --window x,y --moves id: opens its view, clicks there, and says what the parameter was before and after, and
//   the same for the view opened twice more (60 pixels to the left each)
#include "hostcommon.hpp"
#include "macwindow.hpp"
#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>
#include <locale>

using namespace pe::tool;

namespace {
[[noreturn]] void fail(const std::string& what, OSStatus e = 0)
{
    std::fprintf(stderr, "austate: %s (%d)\n", what.c_str(), (int)e);
    std::exit(1);
}
OSType code(const char* t)
{
    if (std::strlen(t) != 4)
        fail(std::string("not a four-character code: ") + t);
    return (OSType)((uint8_t)t[0] << 24 | (uint8_t)t[1] << 16 | (uint8_t)t[2] << 8 | (uint8_t)t[3]);
}
std::string text(CFStringRef s)
{
    char b[1024] = {};
    return s != nullptr && CFStringGetCString(s, b, sizeof(b), kCFStringEncodingUTF8) ? b : "";
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 4)
        fail("usage: austate <type> <subtype> <manufacturer> [--load f] [--preset n] [--save f] [--ids f] [--presets f]");
    std::string load, save, xml, ids, presets, preset, window, moves;
    for (int i = 4; i + 1 < argc; i += 2) {
        const std::string o = argv[i];
        (o == "--load" ? load : o == "--save" ? save : o == "--xml" ? xml : o == "--ids" ? ids : o == "--presets" ? presets : o == "--preset" ? preset : o == "--window" ? window : o == "--moves" ? moves : (fail("unknown option " + o), ids)) = argv[i + 1];
    }
    const AudioComponentDescription d { code(argv[1]), code(argv[2]), code(argv[3]), 0, 0 };
    const AudioComponent c = AudioComponentFindNext(nullptr, &d);
    if (c == nullptr)
        fail("no such AudioUnit");
    AudioUnit u = nullptr;
    if (const OSStatus e = AudioComponentInstanceNew(c, &u); e != noErr)
        fail("it does not open", e);
    if (!ids.empty()) {
        UInt32 size = 0;
        Boolean writable = false;
        AudioUnitGetPropertyInfo(u, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, &size, &writable);
        std::vector<AudioUnitParameterID> list(size / sizeof(AudioUnitParameterID));
        AudioUnitGetProperty(u, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, list.data(), &size);
        std::ostringstream t;
        t.imbue(std::locale::classic());
        for (const AudioUnitParameterID id : list) {
            AudioUnitParameterInfo p {};
            size = sizeof(p);
            if (const OSStatus e = AudioUnitGetProperty(u, kAudioUnitProperty_ParameterInfo, kAudioUnitScope_Global, id, &p, &size); e != noErr)
                fail("no parameter " + std::to_string(id), e);
            t << id << '\t' << text(p.cfNameString) << '\t' << p.minValue << '\t' << p.maxValue << '\t' << p.defaultValue << '\t' << p.unit
              << '\t' << p.flags << '\n';
        }
        if (!writeFile(ids, t.str()))
            fail("cannot write " + ids);
    }
    if (!presets.empty() || !preset.empty()) {
        CFArrayRef list = nullptr;
        UInt32 size = sizeof(list);
        if (const OSStatus e = AudioUnitGetProperty(u, kAudioUnitProperty_FactoryPresets, kAudioUnitScope_Global, 0, &list, &size); e != noErr || list == nullptr)
            fail("no factory presets", e);
        std::string t;
        for (CFIndex i = 0; i < CFArrayGetCount(list); ++i) {
            const auto* const p = (const AUPreset*)CFArrayGetValueAtIndex(list, i);
            t += std::to_string(p->presetNumber) + '\t' + text(p->presetName) + '\n';
            if (preset == std::to_string(p->presetNumber))
                if (const OSStatus e = AudioUnitSetProperty(u, kAudioUnitProperty_PresentPreset, kAudioUnitScope_Global, 0, p, sizeof(*p)); e != noErr)
                    fail("the AudioUnit refused preset " + preset, e);
        }
        if (!presets.empty() && !writeFile(presets, t))
            fail("cannot write " + presets);
    }
    if (!load.empty()) {
        std::string bytes;
        if (!readFile(load, bytes) || bytes.empty())
            fail("cannot read " + load);
        const CFDataRef data = CFDataCreate(nullptr, (const UInt8*)bytes.data(), (CFIndex)bytes.size());
        CFPropertyListRef list = CFPropertyListCreateWithData(nullptr, data, kCFPropertyListImmutable, nullptr, nullptr);
        if (list == nullptr)
            fail("no property list: " + load);
        if (const OSStatus e = AudioUnitSetProperty(u, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &list, sizeof(list)); e != noErr)
            fail("the AudioUnit refused " + load, e);
        CFRelease(list);
        CFRelease(data);
    }
    for (const auto& [path, format] : { std::pair(save, kCFPropertyListBinaryFormat_v1_0), std::pair(xml, kCFPropertyListXMLFormat_v1_0) }) {
        if (path.empty())
            continue;
        CFPropertyListRef list = nullptr;
        UInt32 size = sizeof(list);
        if (const OSStatus e = AudioUnitGetProperty(u, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &list, &size); e != noErr || list == nullptr)
            fail("the AudioUnit saved nothing", e);
        const CFDataRef data = CFPropertyListCreateData(nullptr, list, format, 0, nullptr);
        if (data == nullptr || !writeFile(path, std::string((const char*)CFDataGetBytePtr(data), (size_t)CFDataGetLength(data))))
            fail("cannot write " + path);
        CFRelease(data);
        CFRelease(list);
    }
    if (!window.empty()) {
        int x = 0, y = 0;
        if (std::sscanf(window.c_str(), "%d,%d", &x, &y) != 2)
            fail("--window x,y");
        const auto id = (AudioUnitParameterID)std::stoul(moves);
        MacWindow w;
        if (const OSStatus e = AudioUnitInitialize(u); e != noErr)
            fail("it does not start", e);
        double time = 0;
        const auto run = [&](double seconds) { // the host's loop: its events, and a block after them
            for (double t = 0; t < seconds; t += 0.01) {
                w.step();
                struct { AudioBufferList list; AudioBuffer second; } b {};
                b.list.mNumberBuffers = 2;
                AudioTimeStamp at {};
                at.mSampleTime = time;
                at.mFlags = kAudioTimeStampSampleTimeValid;
                AudioUnitRenderActionFlags flags = 0;
                std::vector<float> l(512), r(512);
                b.list.mBuffers[0] = { 1, 512 * sizeof(float), l.data() };
                b.second = { 1, 512 * sizeof(float), r.data() };
                if (const OSStatus e = AudioUnitRender(u, &flags, &at, 0, 512, &b.list); e != noErr)
                    fail("it does not render", e);
                time += 512;
            }
        };
        const auto value = [&] {
            AudioUnitParameterValue v = -1;
            AudioUnitGetParameter(u, id, kAudioUnitScope_Global, 0, &v);
            return v;
        };
        const auto session = [&] {
            CFPropertyListRef list = nullptr;
            UInt32 size = sizeof(list);
            if (AudioUnitGetProperty(u, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &list, &size) != noErr || list == nullptr)
                fail("the AudioUnit saved nothing");
            return list;
        };
        // "again": the first view is kept, its window only closed; "removed": the second was taken out of its window
        for (const std::string what : { "opened", "again", "removed" }) {
            AudioUnitCocoaViewInfo info {};
            UInt32 size = sizeof(info);
            if (const OSStatus e = AudioUnitGetProperty(u, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, &info, &size); e != noErr)
                fail("it has no view", e);
            w.make(1024, 700);
            void* const view = audioUnitView(info, u, 1024, 700);
            if (view == nullptr)
                fail("its view was not made");
            w.put(view);
            run(3);
            const float before = value();
            const CFPropertyListRef was = session();
            w.click(x, y);
            run(1);
            const CFPropertyListRef is = session();
            std::printf("%s: %s, %g to %g, the session %s\n", what.c_str(), w.place().c_str(), before, value(), CFEqual(was, is) ? "the same" : "changed");
            CFRelease(was);
            CFRelease(is);
            x -= 60;
            if (what != "removed") {
                w.follows(what == "opened"); // the view stretches with what is around it; or the host leaves it alone
                if (what == "again") { // and has made its window the view's size
                    w.size(1024, 724);
                    run(0.5);
                }
                std::printf("its window: %s\n", w.room().c_str());
                w.size(700, 500);
                run(0.5);
                std::printf("%s: %s\n", what == "opened" ? "smaller" : "smaller, left alone", w.place().c_str());
                w.size(1024, what == "again" ? 724 : 700); // the session keeps the size
                run(0.5);
            }
            if (what == "again")
                w.take(view);
            w.unmake();
            run(0.3);
        }
        AudioUnitUninitialize(u);
    }
    AudioComponentInstanceDispose(u);
    return 0;
}
