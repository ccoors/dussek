#pragma once
// A host's window on macOS, for the test hosts with a plugin's window in it (claphost, austate): made, clicked in, its
// events handed on. The counterpart of x11window.hpp, without pictures.
#include <string>

struct AudioUnitCocoaViewInfo;

namespace pe::tool {

struct MacWindow {
    void* w = nullptr; // NSWindow

    MacWindow();
    MacWindow(const MacWindow&) = delete;
    virtual ~MacWindow() = default;
    void make(unsigned width, unsigned height);
    void unmake();
    void size(unsigned width, unsigned height);
    /// whether what stands in the window is sized with it (REAPER: not)
    void follows(bool on);
    /// what a plugin's view goes into (NSView)
    void* handle() const;
    void put(void* view);
    void take(void* view); // as a host does when it closes
    /// the plugin's view, "none" without one
    std::string place() const;
    std::string room() const; // the window's inside, and the screen
    /// the program's events, the timers and the drawing, for a while
    void step(double seconds = 0.01);
    /// in the plugin's view, from its upper left
    void click(int x, int y);
    /// a quick second click; keys to who has the keyboard: a character each, \r: Return
    void doubleClick(int x, int y);
    void type(const std::string& keys);
    /// from now on this program is one that takes every key for itself before its windows see it, as REAPER does; before
    /// the plugin's window is made
    static void takesKeys();
    /// a key by its place, sent as the system does: through the program
    void press(unsigned short code, const std::string& writes, bool option = false);
    /// the keys the program took so
    static int taken();
    /// what a screen reader finds in the plugin's text field, "none" without one
    std::string reads();
    /// what the keyboard layout makes of Option+E, then E: each time the text's length, its first character and the state left
    static std::string layoutSays();
    /// the mouse comes there and stays
    void move(int x, int y);
    /// pictures drawn so far, by every OpenGL window of the program
    static int drawn();
    /// the shown windows that are not this one: a plugin's own
    int others() const;
    /// the close button of these
    void closeOthers();
};

/// the view an AudioUnit's Cocoa factory makes (NSView), nullptr: none. `unit`: the AudioUnit
void* audioUnitView(const AudioUnitCocoaViewInfo& info, void* unit, unsigned width, unsigned height);

} // namespace pe::tool
