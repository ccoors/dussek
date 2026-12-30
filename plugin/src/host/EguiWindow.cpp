// The window: WindowModel (what is shown, what an edit does) behind the egui window (plugin/window), in place of
// Window.cpp and PianoUI.cpp (PE_EGUI).
#include "Catalog.hpp"
#include "Format.hpp"
#include "PluginTarget.hpp"
#include "TelemetryClient.hpp"
#include "Paths.hpp"
#include "Window.h"
#include "WindowModel.hpp"
#include "host/Window.hpp"

#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace pe::host {

namespace {
constexpr uint32_t kLeastWidth = 460, kLeastHeight = 320;
#if defined(PE_STANDALONE_UI)
constexpr bool kStandalone = true;
#else
constexpr bool kStandalone = false;
#endif

const char gHere = 0; // in this file: which one it is

/// this plugin's file, or the standalone's program
std::string binary()
{
#if defined(PE_STANDALONE_UI)
    return executablePath();
#elif defined(_WIN32)
    HMODULE module = nullptr;
    char name[MAX_PATH] = "";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, &gHere, &module))
        GetModuleFileNameA(module, name, sizeof(name));
    return name;
#else
    Dl_info info {};
    char full[PATH_MAX] = "";
    if (dladdr(&gHere, &info) == 0 || info.dli_fname == nullptr)
        return {};
    return realpath(info.dli_fname, full) != nullptr ? full : info.dli_fname;
#endif
}

uint64_t nowMs()
{
    return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

ModelSetup setup(const std::string& resources)
{
    setMessagesPlugin(kKind); // the catalog's lines name this plugin
    return ModelSetup::of(kKind, kStandalone, binary(), resources);
}

class EguiWindow final : public Window, private WindowPort {
public:
    EguiWindow(WindowOwner& owner, uintptr_t parent, double scale)
        : fOwner(owner)
        , fParent(parent)
        , fScale(scale)
        , fModel(owner, *this, setup(owner.resources()))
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
        pe_window_scale(fWindow, scale);
    }
    void idle() override
    {
        take();
        fModel.idle(nowMs());
        played();
        uint32_t w = 0, h = 0;
        if (pe_window_asks_size(fWindow, &w, &h))
            fOwner.requestSize({ w, h });
        send();
    }

    WindowSize size() const override { return measured().size; }
    WindowSize minimumSize() const override
    {
        const double k = scale() * fZoom / 100.0;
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
#else
    void startTimer(uint32_t) override { } // X11: the host's; macOS: not yet
    void stopTimer() override { }
#endif

    void setVisible(bool visible) override
    {
        if (visible && !pe_window_is_open(fWindow)) { // baseview's window is gone once the player has closed it
            take(); // its last ones: a key it was closed on
            pe_window_close(fWindow);
            make();
        }
        pe_window_show(fWindow, visible);
        fVisible = visible;
    }
    bool visible() const override { return fVisible && pe_window_is_open(fWindow); }
    void setTitle(const char*) override { } // baseview takes one when it makes the window, none later
    void setTransient(uintptr_t) override { } // nor does it have this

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
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }
    void quit() override { fQuit = true; }

private:
    void make()
    {
        const double k = fZoom / 100.0;
        const auto at = [k](uint32_t x) { return (uint32_t)std::lround(x * k); };
        const PeWindowSetup s = { PE_PLUGIN_NAME, fParent, fScale, at(PE_UI_DEFAULT_WIDTH), at(PE_UI_DEFAULT_HEIGHT), at(kLeastWidth),
            at(kLeastHeight), WindowModel::ids(),
            [](uint32_t id, float value, char* out, size_t size) { std::snprintf(out, size, "%s", id < kParamCount ? formatValue(id, value).c_str() : ""); },
            reader() };
        fWindow = pe_window_open(&s);
        if (fWindow == nullptr)
            return;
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
        Measured m {};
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
        const double k = (double)percent / fZoom;
        fZoom = percent;
        const WindowSize now = size();
        const WindowSize s = { (uint32_t)std::lround(now.width * k), (uint32_t)std::lround(now.height * k) };
        if (fParent == 0 || fOwner.requestSize(s))
            setSize(s);
    }

    WindowOwner& fOwner;
    const uintptr_t fParent;
    double fScale;
    WindowModel fModel;
    int fZoom;
    PeWindow* fWindow = nullptr;
    TelemetryClient fNotes, fPanel;
    bool fFresh = true, fVisible = false, fQuit = false;
};
} // namespace

WindowSize Window::defaultSize() { return { PE_UI_DEFAULT_WIDTH, PE_UI_DEFAULT_HEIGHT }; }

std::unique_ptr<Window> Window::open(WindowOwner& owner, uintptr_t parent, double scale)
{
    auto w = std::make_unique<EguiWindow>(owner, parent, scale);
    return w->good() ? std::move(w) : nullptr;
}

} // namespace pe::host
