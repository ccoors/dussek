// Offline AudioUnit host for the tests (macOS): an installed AudioUnit's session (kAudioUnitProperty_ClassInfo),
// as a binary property list (the numbers as they are; --xml: as text), and its parameters.
//   austate <type> <subtype> <manufacturer> [--load f] [--preset n] [--save f] [--xml f] [--ids f] [--presets f]
#include "hostcommon.hpp"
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
    std::string load, save, xml, ids, presets, preset;
    for (int i = 4; i + 1 < argc; i += 2) {
        const std::string o = argv[i];
        (o == "--load" ? load : o == "--save" ? save : o == "--xml" ? xml : o == "--ids" ? ids : o == "--presets" ? presets : o == "--preset" ? preset : (fail("unknown option " + o), ids)) = argv[i + 1];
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
    AudioComponentInstanceDispose(u);
    return 0;
}
