// A session of DPF's AudioUnit (0.6.0 and before), as the text our CLAP reads: a dictionary of the program, the states
// and the parameters, the last two lists of dictionaries with one entry each. Called by the wrapper's RestoreState
// (patches/clap-wrapper/09-audiounit-session.patch).
#include "../SessionText.hpp"
#include <CoreFoundation/CoreFoundation.h>

namespace {

std::string text(CFTypeRef v)
{
    if (v == nullptr || CFGetTypeID(v) != CFStringGetTypeID())
        return {};
    const CFStringRef s = (CFStringRef)v;
    std::string out((size_t)CFStringGetMaximumSizeForEncoding(CFStringGetLength(s), kCFStringEncodingUTF8) + 1, '\0');
    if (!CFStringGetCString(s, out.data(), (CFIndex)out.size(), kCFStringEncodingUTF8))
        return {};
    out.resize(out.find('\0'));
    return out;
}

/// f(key, value) for every entry of the list `name`
template <typename F> void each(CFDictionaryRef data, CFStringRef name, F&& f)
{
    const CFTypeRef list = CFDictionaryGetValue(data, name);
    if (list == nullptr || CFGetTypeID(list) != CFArrayGetTypeID())
        return;
    for (CFIndex i = 0; i < CFArrayGetCount((CFArrayRef)list); ++i) {
        const CFTypeRef entry = CFArrayGetValueAtIndex((CFArrayRef)list, i);
        if (entry == nullptr || CFGetTypeID(entry) != CFDictionaryGetTypeID() || CFDictionaryGetCount((CFDictionaryRef)entry) != 1)
            continue;
        const void *key = nullptr, *value = nullptr;
        CFDictionaryGetKeysAndValues((CFDictionaryRef)entry, &key, &value);
        f(text(key), value);
    }
}

} // namespace

/// false: nothing of ours in it
bool pe_old_au_session(CFDictionaryRef data, std::string& out)
{
    pe::host::SessionText s;
    if (const CFTypeRef n = CFDictionaryGetValue(data, CFSTR("program")); n != nullptr && CFGetTypeID(n) == CFNumberGetTypeID()) {
        SInt32 program = 0;
        if (CFNumberGetValue((CFNumberRef)n, kCFNumberSInt32Type, &program))
            s.program = program;
    }
    each(data, CFSTR("states"), [&](const std::string& key, CFTypeRef v) { s.states.emplace_back(key, text(v)); });
    each(data, CFSTR("params"), [&](const std::string& key, CFTypeRef v) {
        // read as a double: a value a host wrote as text and back need not be a float exactly
        double value = 0;
        if (v != nullptr && CFGetTypeID(v) == CFNumberGetTypeID() && (CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType, &value), true))
            s.params.emplace_back(key, pe::host::formatValue((float)value));
    });
    out = formatSession(s);
    return !s.states.empty() || !s.params.empty();
}
