// The window: WindowModel (what is shown, what an edit does) and the crate that draws it in egui (plugin/window).
#include "Catalog.hpp"
#include "Format.hpp"
#include "GlCheck.hpp"
#include "PluginTarget.hpp"
#include "TelemetryClient.hpp"
#include "UiState.hpp"
#include "Paths.hpp"
#include "Window.h"
#include PE_WINDOW_ICON
#include "WindowModel.hpp"
#include "host/Window.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#ifdef PE_STANDALONE_UI
#include "host/standalone/MacLoop.hpp"
#endif
#endif

namespace pe::host {

namespace {
constexpr uint32_t kWidth = 1024, kHeight = 700; // as it opens at 100 %
constexpr uint32_t kLeastWidth = 460, kLeastHeight = 320; // at any zoom: what it enlarges scrolls
#if defined(PE_WRAPPED_AU)
constexpr uint32_t kBottom = 24; // GarageBand puts its own resize target over the bottom center of an AudioUnit's view
#else
constexpr uint32_t kBottom = 0;
#endif
#if defined(PE_STANDALONE_UI)
constexpr bool kStandalone = true;
#else
constexpr bool kStandalone = false;
#endif

/// this plugin's file, or the standalone's program
std::string binary() { return kStandalone ? executablePath() : thisFile(); }

uint64_t nowMs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

ModelSetup setup(const std::string& resources, const std::string& ui)
{
    setMessagesPlugin(kKind); // the catalog's lines name this plugin
    ModelSetup s = ModelSetup::of(kKind, kStandalone, binary(), resources);
    s.ui = ui;
    return s;
}

class EguiWindow final : public Window, private WindowPort {
public:
    EguiWindow(WindowOwner& owner, uintptr_t parent, double scale, const std::string& ui)
        : fOwner(owner)
        , fParent(parent)
        , fScale(scale)
        , fModel(owner, *this, setup(owner.resources(), ui))
        , fOpening(parent != 0 ? Window::openingSize(ui) : WindowSize {})
        , fZoom(fModel.zoom())
    {
        make();
    }
    ~EguiWindow() override
    {
        stopTimer();
        if (fWindow != nullptr)
            take(); // the last edits
        fModel.close();
        if (fWindow != nullptr)
            pe_window_close(fWindow);
    }
    bool good() const { return fWindow != nullptr; }

    void parameterChanged(uint32_t index, float value) override { fModel.parameterChanged(index, value); }
    void stateChanged(const char* key, const char* value) override { fModel.stateChanged(key, value); }
    void scaleChanged(double scale) override
    {
        fScale = scale;
        const WindowSize before = size();
        pe_window_scale(fWindow, scale);
        const WindowSize s = size();
        if (fParent != 0 && (s.width != before.width || s.height != before.height) && !fOwner.requestSize(s))
            setSize(before); // no room: it scrolls
    }
    void idle() override
    {
        take();
        fModel.idle(nowMs());
        played();
        uint32_t w = 0, h = 0;
        if (pe_window_asks_size(fWindow, &w, &h) && fParent != 0)
            fOwner.requestSize({ w, h });
        const WindowSize now = size();
        if (now.height != fSeen)
            fResize.hostResized(fSeen = now.height, nowMs());
        send();
    }

    WindowSize size() const override { return measured().size; }
    WindowSize minimumSize() const override
    {
        const double k = scale();
        return { (uint32_t)(kLeastWidth * k), (uint32_t)(kLeastHeight * k) };
    }
    void setSize(WindowSize s) override { pe_window_resize(fWindow, s.width, s.height); }
    double scale() const override { return measured().scale; }
    uintptr_t handle() const override { return fWindow != nullptr ? pe_window_handle(fWindow) : 0; }

#ifdef _WIN32
    void startTimer(uint32_t ms) override
    {
        SetTimer((HWND)handle(), (UINT_PTR)this, ms, [](HWND, UINT, UINT_PTR self, DWORD) { ((EguiWindow*)self)->fOwner.idle(); });
    }
    void stopTimer() override { KillTimer((HWND)handle(), (UINT_PTR)this); }
#elif defined(__APPLE__)
    void startTimer(uint32_t ms) override
    {
        stopTimer();
        CFRunLoopTimerContext context = { 0, this, nullptr, nullptr, nullptr };
        fTimer = CFRunLoopTimerCreate(nullptr, CFAbsoluteTimeGetCurrent() + ms / 1000.0, ms / 1000.0, 0, 0,
            [](CFRunLoopTimerRef, void* self) { ((EguiWindow*)self)->fOwner.idle(); }, &context);
        CFRunLoopAddTimer(CFRunLoopGetMain(), fTimer, kCFRunLoopCommonModes); // also while a menu or a drag has the loop
    }
    void stopTimer() override
    {
        if (fTimer == nullptr)
            return;
        CFRunLoopTimerInvalidate(fTimer);
        CFRelease(fTimer);
        fTimer = nullptr;
    }
#else
    void startTimer(uint32_t) override { } // X11: the host's
    void stopTimer() override { }
#endif

    void setVisible(bool visible) override
    {
        if (visible && !pe_window_is_open(fWindow)) { // baseview's window is gone once the player has closed it
            take(); // its last ones: a key it was closed on
            pe_window_close(fWindow);
            make();
        } else if (!visible) {
            take(); // what it held when the player closed it
        }
        pe_window_show(fWindow, visible);
        fVisible = visible;
    }
    bool visible() const override { return fVisible && pe_window_is_open(fWindow); }
    void setTitle(const char* title) override
    {
        fTitle = title;
        pe_window_title(fWindow, title);
    }
    void setTransient(uintptr_t window) override
    {
        fTransient = window;
        pe_window_owner(fWindow, window);
    }

    void run() override
    {
        pe_window_show(fWindow, true);
        while (!fQuit && pe_window_is_open(fWindow)) {
#ifdef _WIN32
            for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
#endif
            fOwner.idle();
            idle();
#if defined(__APPLE__) && defined(PE_STANDALONE_UI)
            if (!macEvents(0.016))
                break; // Quit
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
#endif
        }
    }
    void quit() override { fQuit = true; }

private:
    void make()
    {
#ifdef _WIN32
        // the plugin stays loaded from here on: a screen reader keeps what it was given of the window
        static const char here = 0;
        HMODULE module = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, &here, &module);
#endif
        const double k = fZoom / 100.0;
        const auto at = [k](uint32_t x) { return (uint32_t)std::lround(x * k); };
        WindowSize first = { at(kWidth), at(kHeight + kBottom) };
#ifdef __APPLE__
        if (fParent != 0)
            first = fOpening; // as the host was told
#endif
        const PeWindowSetup s = { fTitle.c_str(), PE_PLUGIN_BRAND "-" PE_PLUGIN_NAME, kStandalone, kPeWindowIcon, std::size(kPeWindowIcon), fParent,
            fScale, first.width, first.height, kLeastWidth, kLeastHeight, kBottom, WindowModel::ids(),
            [](uint32_t id, float value, char* out, size_t size) { std::snprintf(out, size, "%s", id < kParamCount ? formatValue(id, value).c_str() : ""); },
            reader() };
        fWindow = pe_window_open(&s);
        if (fWindow == nullptr)
            return;
        if (fTransient != 0)
            pe_window_owner(fWindow, fTransient);
        fSeen = size().height;
        fFresh = true;
        send();
        if (fParent != 0)
            pe_window_show(fWindow, true); // a host shows and hides its own around it
    }

    /// for the panels, on the window's thread: a client of its own
    PeReader reader()
    {
        using T = TelemetryClient;
        return { &fPanel,
            [](void* t, uint32_t token) {
                if (token == 0)
                    ((T*)t)->close();
                else if (((T*)t)->open(token))
                    ((T*)t)->setEnabled(true);
                return ((T*)t)->isOpen();
            },
            [](void* t, PeTelemetryFrame* out) { return ((T*)t)->pollFrame(*out); },
            [](void* t, float* stereo, size_t frames) { return ((T*)t)->pollAudio(stereo, frames); },
            [](void* t) { return ((T*)t)->dropped(); } };
    }

    struct Measured {
        WindowSize size;
        double scale;
    };
    Measured measured() const
    {
        Measured m { {}, 1.0 };
        pe_window_size(fWindow, &m.size.width, &m.size.height, &m.scale);
        return m;
    }

    void take()
    {
        for (PeEdit e; pe_window_next(fWindow, &e);)
            fModel.take(e);
    }
    void send()
    {
        const WindowModel::Changes c = fModel.changes();
        if (!c.items && !c.scene && !fFresh)
            return;
        const Snapshot s = fModel.snapshot();
        fNotes.open(s.scene.token, false);
        if (c.items || fFresh)
            pe_window_items(fWindow, s.items.data(), s.items.size());
        pe_window_scene(fWindow, &s.scene);
        fFresh = false;
    }

    /// the notes for Touch's curve
    void played()
    {
        uint8_t v[64];
        for (size_t n; (n = fNotes.pollNotes(v, sizeof v)) > 0;)
            pe_window_played(fWindow, v, n);
    }

    // ---- what the model asks of the window
    void note(const std::string& title, const std::string& body, uint32_t item, uint32_t ms) override
    {
        pe_window_note(fWindow, title.c_str(), body.c_str(), item, ms);
    }
    void copy(const std::string& text) override { pe_window_copy(fWindow, text.c_str()); }
    void browse(uint32_t id, const std::string& title, const std::string& folder) override
    {
        pe_window_browse(fWindow, id, title.c_str(), folder.c_str());
    }
    void zoomed(int percent) override
    {
#if defined(__APPLE__) && defined(PE_STANDALONE_UI)
        if (macFullScreen(pe_window_handle(fWindow))) { // it fills the screen at any zoom
            fZoom = percent;
            return;
        }
#endif
        const uint64_t now = nowMs();
        const WindowSize least = minimumSize();
        WindowSize here = size();
        if (fAsOpened) { // a host gave it this much: another zoom goes from what it wanted
            const double k = scale(), z = fZoom / 100.0; // an AudioUnit's view is made before it is on a screen: not known then
            const auto at = [k](double x) { return (uint32_t)std::lround(x * k); };
            fZoomedOff = { { at(kWidth * z), at((kHeight + kBottom) * z) }, { at(fOpening.width), at(fOpening.height) } };
            fAsOpened = false;
        }
        fZoomedOff.from(here.width, here.height);
        const uint32_t width = fResize.pending(now) ? fAsked : here.width; // the host may not have answered the last one yet
        fAsked = std::max(least.width, (uint32_t)std::lround(width * (double)percent / fZoom));
        const WindowSize s = { fAsked, fResize.zoomed(here.height, fZoom, percent, least.height, now) };
        fZoom = percent;
        if (fParent == 0 || fOwner.requestSize(s)) {
            setSize(s);
#if defined(__APPLE__) && defined(PE_STANDALONE_UI)
            macKeepOnScreen(pe_window_handle(fWindow));
#else
            if (fParent == 0)
                keepNativeWindowOnScreen(pe_window_handle(fWindow));
#endif
            const WindowSize got = size();
            fZoomedOff = fParent == 0 ? ZoomedOff { { s.width, s.height }, { got.width, got.height } } : ZoomedOff {};
        } else
            fResize = {}; // refused: as large as it was
    }

    WindowOwner& fOwner;
    const uintptr_t fParent;
    double fScale;
    std::string fTitle = PE_PLUGIN_NAME;
    uintptr_t fTransient = 0;
    WindowModel fModel;
    const WindowSize fOpening; // in a host
    int fZoom;
    WindowResizeTracker fResize;
    ZoomedOff fZoomedOff;
    bool fAsOpened = fParent != 0; // no other zoom picked yet
    uint32_t fAsked = 0, fSeen = 0; // the width asked for last; the height the window had last
    PeWindow* fWindow = nullptr;
#ifdef __APPLE__
    CFRunLoopTimerRef fTimer = nullptr;
#endif
    TelemetryClient fNotes, fPanel;
    bool fFresh = true, fVisible = false, fQuit = false;
};
} // namespace

WindowSize Window::defaultSize() { return { kWidth, kHeight + kBottom }; }

WindowSize Window::openingSize(const std::string& ui)
{
    WindowSize s = defaultSize();
#ifdef __APPLE__ // points; elsewhere the screen's scale is not known yet
    const int zoom = openingZoom(dataDirs().config, ui);
    const CGSize screen = CGDisplayBounds(CGMainDisplayID()).size;
    // the menu bar, the Dock and the host's own frame around it
    const double w = std::min(s.width * zoom / 100.0, screen.width - 60), h = std::min(s.height * zoom / 100.0, screen.height - 220);
    s = { std::max(s.width, (uint32_t)w), std::max(s.height, (uint32_t)std::max(h, 0.0)) };
#endif
    return s;
}

std::unique_ptr<Window> Window::open(WindowOwner& owner, uintptr_t parent, double scale, const std::string& ui)
{
    auto w = std::make_unique<EguiWindow>(owner, parent, scale, ui);
    if (w->good())
        return w;
    reportMissingOpenGl(kKind);
    return nullptr;
}

} // namespace pe::host
