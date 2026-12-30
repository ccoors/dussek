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

} // namespace pe::host
