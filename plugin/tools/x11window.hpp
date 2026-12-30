#pragma once
// A host's window on X11, for the test hosts with a plugin's window in it (claphost, lv2host): made, clicked in,
// pictured. The host's own loop is run().
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace pe::tool {

struct X11Window {
    Display* const d = XOpenDisplay(nullptr);
    ::Window w = 0;

    X11Window()
    {
        if (d == nullptr) {
            std::fprintf(stderr, "no X11 display\n");
            std::exit(1);
        }
    }
    X11Window(const X11Window&) = delete;
    virtual ~X11Window() { XCloseDisplay(d); }
    /// the host's loop for a while
    virtual void run(double seconds) = 0;
    /// what the plugin's window did to the parameters since the last call
    virtual std::string edits() = 0;
    /// the loop until `there`, at most `limit` seconds: the window draws and answers on a thread of its own, late on a busy machine
    template <typename There>
    bool until(There there, double limit = 8)
    {
        for (double t = 0; t < limit && !there(); t += 0.1)
            run(0.1);
        return there();
    }
    /// a click's edits, to the gesture's end
    std::string answer()
    {
        std::string s;
        until([&] { return (s += edits()).find(" end ") != std::string::npos; });
        run(0.1); // nothing may follow
        return s + edits();
    }

    void make(unsigned width, unsigned height)
    {
        w = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, width, height, 0, 0, 0);
        XMapWindow(d, w);
        XSync(d, False);
    }
    void size(unsigned width, unsigned height) { XResizeWindow(d, w, width, height); }
    void step()
    {
        XSync(d, False);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    void unmake()
    {
        XDestroyWindow(d, w);
        XSync(d, False);
    }
    /// the plugin's window in it (0: none)
    ::Window child() const
    {
        ::Window root, parent, *kids = nullptr, first = 0;
        unsigned n = 0;
        if (XQueryTree(d, w, &root, &parent, &kids, &n) != 0 && n > 0)
            first = kids[0];
        if (kids != nullptr)
            XFree(kids);
        return first;
    }
    std::string place() const
    {
        XWindowAttributes a {};
        const ::Window c = child();
        return c != 0 && XGetWindowAttributes(d, c, &a) ? std::to_string(a.width) + "x" + std::to_string(a.height) : std::string("none");
    }
    /// the shown top window of this name: whether it stays above this one
    std::string named(const std::string& title) const
    {
        ::Window root, parent, *kids = nullptr, over = 0;
        unsigned n = 0;
        std::string found = "none";
        XQueryTree(d, DefaultRootWindow(d), &root, &parent, &kids, &n);
        for (unsigned i = 0; i < n; ++i) {
            Atom type = 0;
            int format = 0;
            unsigned long count = 0, rest = 0;
            unsigned char* name = nullptr;
            XWindowAttributes a {};
            if (XGetWindowProperty(d, kids[i], XInternAtom(d, "_NET_WM_NAME", False), 0, 256, False, AnyPropertyType, &type, &format, &count, &rest, &name) != Success || name == nullptr)
                continue;
            if (title == (const char*)name && XGetWindowAttributes(d, kids[i], &a) && a.map_state == IsViewable)
                found = XGetTransientForHint(d, kids[i], &over) && over == w ? "above the host's" : "shown";
            XFree(name);
        }
        if (kids != nullptr)
            XFree(kids);
        return found;
    }
    void click(int x, int y)
    {
        const auto now = [] { return (Time)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        XEvent e {};
        e.xmotion = { MotionNotify, 0, True, d, child(), DefaultRootWindow(d), None, now(), x, y, x, y, 0, NotifyNormal, True };
        XSendEvent(d, child(), True, PointerMotionMask, &e);
        run(0.1);
        for (const int type : { ButtonPress, ButtonRelease }) {
            e = {};
            e.xbutton = { type, 0, True, d, child(), DefaultRootWindow(d), None, now(), x, y, x, y, type == ButtonRelease ? Button1Mask : 0u, Button1, True };
            XSendEvent(d, child(), True, type == ButtonPress ? ButtonPressMask : ButtonReleaseMask, &e);
            run(0.1);
        }
    }
    /// the window as a PPM
    std::string picture() const
    {
        XWindowAttributes a {};
        XGetWindowAttributes(d, w, &a);
        XImage* const im = XGetImage(d, w, 0, 0, a.width, a.height, AllPlanes, ZPixmap);
        if (im == nullptr)
            return {};
        std::string s = "P6 " + std::to_string(a.width) + " " + std::to_string(a.height) + " 255\n";
        for (int y = 0; y < a.height; ++y)
            for (int x = 0; x < a.width; ++x) {
                const unsigned long c = XGetPixel(im, x, y);
                for (const int shift : { 16, 8, 0 })
                    s.push_back((char)(c >> shift));
            }
        XDestroyImage(im);
        return s;
    }
};

} // namespace pe::tool
