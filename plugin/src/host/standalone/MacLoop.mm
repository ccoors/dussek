// macOS: the standalone's events. A window of ours runs in a loop of ours (Window.cpp's run()), so NSApp's own is not run:
// its events are taken and handed on here, and a request to quit ends that loop, which saves the session.
#include "host/standalone/MacLoop.hpp"

#import <AppKit/AppKit.h>

@interface PeAppDelegate : NSObject <NSApplicationDelegate>
@property BOOL quit;
@end

@implementation PeAppDelegate
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)app
{
    self.quit = YES;
    return NSTerminateCancel; // by our own way out
}
@end

namespace pe::host {

bool macEvents(double seconds)
{
    static PeAppDelegate* gDelegate = nil;
    @autoreleasepool {
        NSApplication* const app = [NSApplication sharedApplication];
        if (gDelegate == nil) {
            gDelegate = [[PeAppDelegate alloc] init];
            app.delegate = gDelegate;
            [app setActivationPolicy:NSApplicationActivationPolicyRegular];
            NSString* const name = NSProcessInfo.processInfo.processName;
            NSMenu* const bar = [[NSMenu alloc] init];
            NSMenuItem* const first = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""];
            NSMenu* const menu = [[NSMenu alloc] init];
            [menu addItemWithTitle:[@"Hide " stringByAppendingString:name] action:@selector(hide:) keyEquivalent:@"h"];
            [menu addItemWithTitle:[@"Quit " stringByAppendingString:name] action:@selector(terminate:) keyEquivalent:@"q"];
            first.submenu = menu;
            NSMenuItem* const second = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""];
            NSMenu* const window = [[NSMenu alloc] initWithTitle:@"Window"];
            [window addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
            [window addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
            NSMenuItem* const full = [window addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
            full.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
            second.submenu = window;
            app.mainMenu = bar;
            [app finishLaunching];
            [app activateIgnoringOtherApps:YES];
        }
        NSDate* const until = [NSDate dateWithTimeIntervalSinceNow:seconds];
        do {
            NSEvent* const e = [app nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
            if (e == nil)
                break;
            [app sendEvent:e];
            [app updateWindows];
        } while (until.timeIntervalSinceNow > 0);
    }
    return !gDelegate.quit;
}

bool macFullScreen(uintptr_t view)
{
    return (((NSView*)view).window.styleMask & NSWindowStyleMaskFullScreen) != 0;
}

void macKeepOnScreen(uintptr_t view)
{
    @autoreleasepool {
        NSWindow* const w = ((NSView*)view).window;
        NSScreen* const s = w.screen != nil ? w.screen : NSScreen.mainScreen;
        if (w == nil || s == nil || macFullScreen(view))
            return;
        const NSRect room = s.visibleFrame;
        NSRect f = w.frame;
        const CGFloat top = NSMaxY(f); // what stays, as far as it can
        f.size.width = MIN(f.size.width, room.size.width);
        f.size.height = MIN(f.size.height, room.size.height);
        f.origin.x = MAX(room.origin.x, MIN(f.origin.x, NSMaxX(room) - f.size.width));
        f.origin.y = MAX(room.origin.y, MIN(top, NSMaxY(room)) - f.size.height);
        if (!NSEqualRects(f, w.frame))
            [w setFrame:f display:YES];
    }
}

} // namespace pe::host
