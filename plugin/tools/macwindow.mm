#include "macwindow.hpp"

#import <AppKit/AppKit.h>
#import <AudioToolbox/AudioToolbox.h>
#import <AudioUnit/AUCocoaUIView.h>
#import <objc/runtime.h>

namespace pe::tool {
namespace {
int gDrawn = 0;
NSWindow* window(const MacWindow& m) { return (NSWindow*)m.w; }
NSView* child(const MacWindow& m)
{
    NSView* v = window(m).contentView.subviews.firstObject;
    while (v != nil && ![NSStringFromClass(v.class) containsString:@"aseview"])
        v = v.subviews.firstObject; // an AudioUnit's wrapper has a view of its own around it: none if that is empty
    return v;
}
} // namespace

MacWindow::MacWindow()
{
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    static IMP flush = nullptr;
    if (flush == nullptr) {
        const SEL name = @selector(flushBuffer);
        const Method m = class_getInstanceMethod(NSOpenGLContext.class, name);
        flush = method_getImplementation(m);
        method_setImplementation(m, imp_implementationWithBlock(^(id context) {
            ++gDrawn;
            ((void (*)(id, SEL))flush)(context, name);
        }));
    }
}

void MacWindow::make(unsigned width, unsigned height)
{
    NSWindow* const n = [[NSWindow alloc] initWithContentRect:NSMakeRect(60, 60, width, height)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
    n.releasedWhenClosed = NO;
    [n orderFrontRegardless];
    w = n;
}

void MacWindow::unmake()
{
    [window(*this) close];
    [window(*this) release];
    w = nullptr;
}

void MacWindow::size(unsigned width, unsigned height) { [window(*this) setContentSize:NSMakeSize(width, height)]; }
void* MacWindow::handle() const { return window(*this).contentView; }
void MacWindow::put(void* view) { [window(*this).contentView addSubview:(NSView*)view]; }
void MacWindow::take(void* view) { [(NSView*)view removeFromSuperview]; }

std::string MacWindow::place() const
{
    @autoreleasepool {
        NSView* const v = child(*this);
        return v == nil ? "none" : std::to_string((int)v.frame.size.width) + "x" + std::to_string((int)v.frame.size.height);
    }
}

void MacWindow::step(double seconds)
{
    @autoreleasepool {
        NSDate* const until = [NSDate dateWithTimeIntervalSinceNow:seconds];
        do {
            NSEvent* const e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
            if (e == nil)
                break;
            [NSApp sendEvent:e];
        } while (until.timeIntervalSinceNow > 0);
    }
}

void MacWindow::click(int x, int y)
{
    @autoreleasepool {
        NSView* const v = child(*this);
        if (v == nil)
            return;
        const NSPoint p = [v convertPoint:NSMakePoint(x, y) toView:nil]; // the view counts from its top
        const auto event = [&](NSEventType type) {
            return [NSEvent mouseEventWithType:type location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                windowNumber:v.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:type == NSEventTypeLeftMouseDown ? 1 : 0];
        };
        [v mouseMoved:event(NSEventTypeMouseMoved)];
        step(0.1);
        [v mouseDown:event(NSEventTypeLeftMouseDown)];
        step(0.1);
        [v mouseUp:event(NSEventTypeLeftMouseUp)];
        step(0.1);
    }
}

void MacWindow::move(int x, int y)
{
    @autoreleasepool {
        if (NSView* const v = child(*this); v != nil)
            [v mouseMoved:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:[v convertPoint:NSMakePoint(x, y) toView:nil] modifierFlags:0
                timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:v.window.windowNumber context:nil eventNumber:0 clickCount:0 pressure:0]];
    }
}

int MacWindow::drawn() { return gDrawn; }

int MacWindow::others() const
{
    int n = 0;
    @autoreleasepool {
        for (NSWindow* o in NSApp.windows)
            n += o != window(*this) && o.visible;
    }
    return n;
}

void MacWindow::closeOthers()
{
    @autoreleasepool {
        for (NSWindow* o in [[NSApp.windows copy] autorelease])
            if (o != window(*this) && o.visible)
                [o performClose:nil];
    }
}

void* audioUnitView(const AudioUnitCocoaViewInfo& info, void* unit, unsigned width, unsigned height)
{
    NSBundle* const b = [NSBundle bundleWithURL:(NSURL*)info.mCocoaAUViewBundleLocation];
    const Class c = [b classNamed:(NSString*)info.mCocoaAUViewClass[0]];
    if (c == nil)
        return nullptr;
    id<AUCocoaUIBase> const factory = [[[c alloc] init] autorelease];
    return [factory uiViewForAudioUnit:(AudioUnit)unit withSize:NSMakeSize(width, height)];
}

} // namespace pe::tool
