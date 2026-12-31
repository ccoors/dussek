#pragma once
// The plugin's window in a host's (or on its own: floating, or the standalone's) (Window.cpp).
// A plugin format opens one and is its WindowOwner. Main thread; sizes in pixels.
#include <cstdint>
#include <memory>
#include <string>

namespace pe::host {

struct WindowSize {
    uint32_t width, height;
};

/// what the window asks of the plugin format around it
class WindowOwner {
public:
    virtual ~WindowOwner() = default;
    virtual void editParameter(uint32_t index, bool begin) = 0; // a gesture's ends
    virtual void setParameterValue(uint32_t index, float value) = 0;
    virtual void setState(const char* key, const char* value) = 0;
    virtual void sendNote(uint8_t channel, uint8_t key, uint8_t velocity) = 0; // velocity 0: released
    virtual bool requestSize(WindowSize size) = 0; // the host makes room; false: it does not
    virtual double sampleRate() const = 0;
    virtual std::string resources() const = 0;
    virtual void idle() = 0; // the window's own timer (startTimer)
};

class Window {
public:
    /// `parent`: the host's window, 0 for a floating one. `scale`: the host's, 0 for the desktop's.
    /// nullptr: no window can be made. `owner` outlives it.
    /// `ui`: the plugin's UI state, whose zoom it opens at; empty: the last one picked.
    static std::unique_ptr<Window> open(WindowOwner& owner, uintptr_t parent, double scale, const std::string& ui = {});
    static WindowSize defaultSize(); // at a scale of 1
    /// what a host is told before the window is there, at a scale of 1: with the zoom; macOS: as far as the screen has room
    static WindowSize openingSize(const std::string& ui);
    virtual ~Window() = default;

    virtual void parameterChanged(uint32_t index, float value) = 0;
    virtual void stateChanged(const char* key, const char* value) = 0;
    virtual void scaleChanged(double scale) = 0;
    virtual void idle() = 0; // events, drawing, the file browser: about 60 times a second

    virtual WindowSize size() const = 0;
    virtual WindowSize minimumSize() const = 0;
    virtual void setSize(WindowSize size) = 0; // the host's decision, not asked back
    virtual double scale() const = 0;

    /// calls the owner's idle() by the system's own timer (macOS, Windows: their events come through the host's loop)
    virtual void startTimer(uint32_t ms) = 0;
    virtual void stopTimer() = 0;

    virtual uintptr_t handle() const = 0; // the system's own: an X11 window, an NSView, an HWND

    // ---- floating
    virtual void setVisible(bool visible) = 0;
    virtual bool visible() const = 0;
    virtual void setTitle(const char* title) = 0;
    virtual void setTransient(uintptr_t window) = 0;

    // ---- the standalone's (PE_STANDALONE_UI): the program's loop
    /// shows the window until it is closed or quit(); the owner's idle() about 30 times a second
    virtual void run() = 0;
    virtual void quit() = 0;
};

} // namespace pe::host
