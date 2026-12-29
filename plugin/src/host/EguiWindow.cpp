// The window in egui (plugin/window), a trial of the header and the Sound tab (PE_EGUI): in place of Window.cpp and
// PianoUI.cpp. This side knows the instruments, the parameters and their words; the window draws rows.
#include "Format.hpp"
#include "Instruments.hpp"
#include "Layout.hpp"
#include "Params.hpp"
#include "PluginTarget.hpp"
#include "Ports.hpp"
#include "Window.h"
#include "host/Window.hpp"

#include <chrono>
#include <cstring>
#include <deque>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

namespace pe::host {

namespace {
constexpr uint32_t kLeastWidth = 460, kLeastHeight = 320;

class EguiWindow final : public Window {
public:
    EguiWindow(WindowOwner& owner, uintptr_t parent, double scale)
        : fOwner(owner)
        , fParent(parent)
        , fScale(scale)
        , fCatalog(sharedCatalog(owner.resources().c_str()))
        , fChoice(choose(*fCatalog, "", kKind))
    {
        for (uint32_t i = 0; i < kParamCount; ++i)
            fValues[i] = defaultOf(kKind, i);
        make();
    }
    ~EguiWindow() override
    {
        stopTimer();
        if (fWindow != nullptr) {
            take(); // the last edits
            pe_window_close(fWindow);
        }
    }
    bool good() const { return fWindow != nullptr; }

    void parameterChanged(uint32_t host, float value) override
    {
        const uint32_t i = toInternal(kKind, host);
        if (i >= kParamCount)
            return; // the diagnostics: not in the trial
        fValues[i] = value;
        fDirty = true;
    }
    void stateChanged(const char* key, const char* value) override
    {
        if (std::strcmp(key, "instrument") == 0) {
            fChoice = choose(*fCatalog, value != nullptr ? value : "", kKind);
            fDirty = true;
        }
    }
    void scaleChanged(double scale) override
    {
        fScale = scale;
        pe_window_scale(fWindow, scale);
    }
    void idle() override
    {
        take();
        uint32_t w = 0, h = 0;
        if (pe_window_asks_size(fWindow, &w, &h))
            fOwner.requestSize({ w, h });
        if (fDirty)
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
    uintptr_t handle() const override { return pe_window_handle(fWindow); }

#ifdef _WIN32
    void startTimer(uint32_t ms) override
    {
        SetTimer((HWND)handle(), (UINT_PTR)this, ms, [](HWND, UINT, UINT_PTR self, DWORD) { ((EguiWindow*)self)->fOwner.idle(); });
    }
    void stopTimer() override { KillTimer((HWND)handle(), (UINT_PTR)this); }
#else
    void startTimer(uint32_t) override { } // X11: the host's; macOS: not in the trial
    void stopTimer() override { }
#endif

    void setVisible(bool visible) override
    {
        if (visible && !pe_window_is_open(fWindow)) { // baseview's window is gone once the player has closed it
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
        const PeWindowSetup s = { PE_PLUGIN_NAME, fParent, fScale, PE_UI_DEFAULT_WIDTH, PE_UI_DEFAULT_HEIGHT, kLeastWidth, kLeastHeight,
            [](uint32_t id, float value, char* out, size_t size) { std::snprintf(out, size, "%s", formatValue(id, value).c_str()); } };
        fWindow = pe_window_open(&s);
        if (fWindow == nullptr)
            return;
        send();
        if (fParent != 0)
            pe_window_show(fWindow, true); // a host shows and hides its own around it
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

    void set(uint32_t i, float v)
    {
        fValues[i] = v;
        fDirty = true;
        if (const uint32_t h = toHost(kKind, i); h != kNoPort)
            fOwner.setParameterValue(h, v);
    }
    void gesture(uint32_t i, bool begins)
    {
        if (const uint32_t h = i < kParamCount ? toHost(kKind, i) : kNoPort; h != kNoPort)
            fOwner.editParameter(h, begins);
    }
    /// what the player did
    void take()
    {
        for (PeEdit e; pe_window_next(fWindow, &e);) {
            if (e.id == kInstrumentRow) {
                const auto menu = fCatalog->menu(kKind);
                if (e.kind == PE_EDIT_VALUE && e.value >= 0 && e.value < (float)menu.size()) {
                    fChoice = choose(*fCatalog, menu[(size_t)e.value]->id, kKind);
                    fOwner.setState("felt", ""); // the bends were the old one's
                    fOwner.setState("instrument", fChoice.id.c_str());
                    fDirty = true;
                }
                continue;
            }
            if (e.id >= kParamCount)
                continue;
            float v = 0;
            switch (e.kind) {
            case PE_EDIT_BEGIN: gesture(e.id, true); break;
            case PE_EDIT_END: gesture(e.id, false); break;
            case PE_EDIT_TEXT:
                if (parseValue(e.id, e.text, v)) {
                    gesture(e.id, true);
                    set(e.id, v);
                    gesture(e.id, false);
                }
                break;
            case PE_EDIT_VALUE:
                if (const uint32_t other = exclusiveStop(e.id); e.value >= 0.5f && other < kParamCount && fValues[other] >= 0.5f) {
                    gesture(other, true);
                    set(other, 0);
                    gesture(other, false);
                }
                set(e.id, e.id == kBrassMute ? (float)muteKind(entry(), (uint32_t)e.value) : e.value);
                break;
            }
        }
    }

    const InstrumentEntry& entry() const { return fChoice.entry != nullptr ? *fChoice.entry : noInstrument(); }

    /// all the rows there are now
    void send()
    {
        fDirty = false;
        const InstrumentEntry& e = entry();
        UiContext c;
        c.inst = fChoice.entry;
        c.micPosition = (uint32_t)fValues[kMicPosition];
        c.prep = (uint32_t)fValues[kPrepMode];
        c.brassMute = effectiveMute(e, (uint32_t)fValues[kBrassMute]);
        c.virtualPlayer = fValues[kVirtualPlayer] >= 0.5f;
        c.plugin = kKind;
        std::vector<PeRow> rows;
        std::deque<std::string> words; // what the rows point into, until they are handed over
        std::deque<std::vector<const char*>> lists;

        const auto menu = fCatalog->menu(kKind);
        auto& names = lists.emplace_back();
        auto& groups = lists.emplace_back();
        int now = -1;
        for (size_t i = 0; i < menu.size(); ++i) {
            names.push_back(menu[i]->name.c_str());
            groups.push_back(menu[i]->group.c_str());
            if (menu[i] == fChoice.entry)
                now = (int)i;
        }
        rows.push_back({ kInstrumentRow, PE_ROW_MENU, PE_ROW_HEADER, "Instrument", "", (float)now, 0, 0, 0, true, names.data(), groups.data(),
            (uint32_t)menu.size() });

        const auto add = [&](uint32_t p, uint32_t place) {
            if (p >= kParamCount || !hasPort(kKind, p) || !paramVisible(p, c))
                return;
            const ParamInfo& i = paramInfo(p);
            PeRow r { p, PE_ROW_SLIDER, place, displayName(p, e), displayDescription(p, e), fValues[p], i.min, i.max, defaultOf(kKind, p), i.integer,
                nullptr, nullptr, 0 };
            if (r.tip == nullptr)
                r.tip = "";
            if (i.boolean) {
                r.kind = PE_ROW_SWITCH;
            } else if (const uint32_t n = p == kMallet ? entryMallets(e) : p == kBrassMute ? entryMutes(e) : paramLabelCount(p); n > 0) {
                r.kind = PE_ROW_MENU;
                auto& l = lists.emplace_back();
                for (uint32_t k = 0; k < n; ++k)
                    l.push_back(words.emplace_back(p == kMallet ? malletLabel(e, k) : p == kBrassMute ? muteLabel(e, k) : labelOf(kKind, p, k)).c_str());
                r.labels = l.data();
                r.count = n;
                if (p == kMallet)
                    r.value = (float)effectiveMallet(e, (uint32_t)fValues[p]);
                else if (p == kBrassMute)
                    r.value = (float)c.brassMute;
            }
            rows.push_back(r);
        };
        for (const uint32_t p : headerParams())
            add(p, PE_ROW_HEADER);
        for (const TabGroup& g : tabGroups(kTabSound))
            for (const uint32_t p : g.params)
                add(p, PE_ROW_TAB);
        pe_window_rows(fWindow, rows.data(), rows.size());
    }

    WindowOwner& fOwner;
    const uintptr_t fParent;
    double fScale;
    CatalogPtr fCatalog;
    Choice fChoice;
    float fValues[kParamCount];
    PeWindow* fWindow = nullptr;
    bool fDirty = false, fVisible = false, fQuit = false;
};
} // namespace

WindowSize Window::defaultSize() { return { PE_UI_DEFAULT_WIDTH, PE_UI_DEFAULT_HEIGHT }; }

std::unique_ptr<Window> Window::open(WindowOwner& owner, uintptr_t parent, double scale)
{
    auto w = std::make_unique<EguiWindow>(owner, parent, scale);
    return w->good() ? std::move(w) : nullptr;
}

} // namespace pe::host
