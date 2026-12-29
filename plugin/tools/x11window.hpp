#pragma once
// A host's window on X11, for the test hosts with a plugin's window in it (claphost, lv2host): made, clicked in,
// pictured. The host's own loop is run().
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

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

    void make(unsigned width, unsigned height)
    {
        w = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, width, height, 0, 0, 0);
        XMapWindow(d, w);
        XSync(d, False);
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
