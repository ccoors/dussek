// The standalone's main. `dussek render INSTRUMENT IN.mid OUT.wav [options]` renders a MIDI file as midi2wav does (pe_cli, the
// engine's code), then exits; `dussek list` prints the instruments the standalone finds (exit 1: none); anything else
// starts the program, on a JACK server if one runs, else on the system's own audio.
#include "Catalog.hpp"
#include "Paths.hpp"
#include "PluginTarget.hpp"
#include "dussek.h"
#include "host/standalone/Standalone.hpp"

#include <csignal>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace {

#ifdef _WIN32
/// the window draws at the screen's scale itself: else Windows draws it at 100 % and enlarges the picture. Before any window; the
/// newest way this Windows knows (per monitor, 10 1703 and 1607; one scale for all screens)
void drawAtTheScreensScale()
{
    const HMODULE user = GetModuleHandleW(L"user32.dll");
    using Set = BOOL(WINAPI*)(HANDLE);
    const auto set = user != nullptr ? (Set)(void*)GetProcAddress(user, "SetProcessDpiAwarenessContext") : nullptr;
    const auto perMonitor = [set](LONG_PTR context) { return set != nullptr && set((HANDLE)context); };
    if (!perMonitor(-4) && !perMonitor(-3)) // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2, .._AWARE
        SetProcessDPIAware();
}

/// a window program started from a console has no standard output (a pipe or a file it keeps): it prints into that
/// console; C's stdio and the handles the engine (Rust) writes through
void attachConsole()
{
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if ((out == nullptr || out == INVALID_HANDLE_VALUE || GetFileType(out) == FILE_TYPE_UNKNOWN)
        && AttachConsole(ATTACH_PARENT_PROCESS)) {
        const HANDLE con = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
            OPEN_EXISTING, 0, nullptr);
        if (con != INVALID_HANDLE_VALUE) {
            SetStdHandle(STD_OUTPUT_HANDLE, con);
            SetStdHandle(STD_ERROR_HANDLE, con);
        }
        (void)std::freopen("CONOUT$", "w", stdout);
        (void)std::freopen("CONOUT$", "w", stderr);
    }
}
#endif

/// true: a command, and done; `code`: the program's
bool command(int argc, char** argv, int& code)
{
    if (argc < 2)
        return false;
    const bool list = std::strcmp(argv[1], "list") == 0;
    if (!list && std::strcmp(argv[1], "render") != 0)
        return false;
#ifdef _WIN32
    attachConsole();
#endif
    pe::setMessagesPlugin(pe::kKind);
    if (list) {
        const std::string res = pe::host::standaloneResources();
        const pe::Catalog c = pe::Catalog::scan(pe::Catalog::searchPaths(res.empty() ? nullptr : res.c_str()));
        std::fputs(pe::listingText(c, pe::kKind).c_str(), stdout);
        code = c.menu(pe::kKind).empty() ? 1 : 0;
    } else if (const std::string other = argc > 2 ? pe::otherPluginsFolder(argv[2], pe::kKind) : std::string();
               !other.empty()) {
        std::fprintf(stderr, "%s: %s is a %s instrument: render it with %s\n", pe::identity(pe::kKind).executable, argv[2],
            other.c_str(), other == pe::identity(pe::PluginKind::Winds).name ? pe::identity(pe::PluginKind::Winds).executable
                                                                             : pe::identity(pe::PluginKind::Keys).executable);
        code = 2;
    } else {
        code = pe_cli(argc - 1, argv + 1);
    }
    std::fflush(stdout);
    return true;
}

volatile std::sig_atomic_t gStop = 0;

void stopOnSignals()
{
#ifdef _WIN32
    SetConsoleCtrlHandler([](DWORD kind) -> BOOL { return kind == CTRL_C_EVENT ? (gStop = 1, TRUE) : FALSE; }, TRUE);
#else
    struct sigaction a {};
    a.sa_handler = [](int) { gStop = 1; };
    a.sa_flags = SA_RESTART;
    sigemptyset(&a.sa_mask);
    sigaction(SIGINT, &a, nullptr);
    sigaction(SIGTERM, &a, nullptr);
#endif
}

/// why it does not start: on standard error, and where a program is started without one, in a window of the system's
void complain(const std::string& why)
{
    const std::string text = std::string(pe::identity(pe::kKind).name) + " cannot start: " + why;
    std::fprintf(stderr, "%s\n", text.c_str());
#if defined(_WIN32) && defined(PE_STANDALONE_UI)
    MessageBoxA(nullptr, text.c_str(), pe::identity(pe::kKind).name, MB_ICONERROR);
#elif defined(__APPLE__)
    const CFStringRef title = CFStringCreateWithCString(nullptr, pe::identity(pe::kKind).name, kCFStringEncodingUTF8);
    const CFStringRef message = CFStringCreateWithCString(nullptr, text.c_str(), kCFStringEncodingUTF8);
    CFUserNotificationDisplayAlert(0, kCFUserNotificationCautionAlertLevel, nullptr, nullptr, nullptr, title, message, nullptr, nullptr, nullptr, nullptr);
    CFRelease(message);
    CFRelease(title);
#endif
}

} // namespace

int main(int argc, char** argv)
{
    int code = 0;
    if (command(argc, argv, code))
        return code;
    stopOnSignals();
#ifdef _WIN32
    drawAtTheScreensScale();
    attachConsole();
    OleInitialize(nullptr); // the file dialog's, and WASAPI's
#endif
    const char* const name = pe::identity(pe::kKind).name;
    std::string error;
    {
        std::unique_ptr<pe::host::AudioDriver> driver = pe::host::openJack(name);
        if (driver == nullptr) {
            std::fprintf(stderr, "%s: no JACK server, playing on the system's own audio\n", name);
            driver = pe::host::openNative(name, error);
        }
        const bool good = driver != nullptr && pe::host::Standalone(*driver, [] { return gStop != 0; }).run(error);
        if (!good) {
            complain(error);
            code = 1;
        }
    }
#ifdef _WIN32
    OleUninitialize();
#endif
    return code;
}
