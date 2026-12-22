#import "AppKit.h"
#include "../arm64_test.h"

/* Full NSApplicationDelegate protocol callbacks through the ObjC bridge.
 * Closing the last visible window inside the run loop terminates:
 *   applicationShouldTerminateAfterLastWindowClosed: -> YES
 *   applicationShouldTerminate: -> NSTerminateNow
 *   applicationWillTerminate: verifies every callback ran and prints OK.
 */

@interface DFullDelegate : NSObject <NSApplicationDelegate> {
@public
    int will_finish;
    int did_finish;
    int should_terminate;
    int will_terminate;
    int after_last_window;
}
@end
@implementation DFullDelegate
- (instancetype)init {
    self = [super init];
    if (self) {
        will_finish = 0;
        did_finish = 0;
        should_terminate = 0;
        will_terminate = 0;
        after_last_window = 0;
    }
    return self;
}
- (void)applicationWillFinishLaunching:(NSNotification *)notification {
    (void)notification;
    will_finish = 1;
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    did_finish = 1;
    NSWindow *w = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(40, 40, 240, 160)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    if (!w) {
        [[NSApplication sharedApplication] terminate:nil];
        return;
    }
    [w setTitle:@"Delegate"];
    [w makeKeyAndOrderFront:nil];
    /* Closing the last visible window runs the close-button termination
     * flow while the application is running. */
    [w close];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:
    (NSApplication *)sender {
    (void)sender;
    after_last_window = 1;
    return YES;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:
    (NSApplication *)sender {
    (void)sender;
    should_terminate = 1;
    return NSTerminateNow;
}
- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification;
    will_terminate = 1;
    int ok = will_finish == 1 && did_finish == 1 &&
             after_last_window == 1 && should_terminate == 1;
    if (!will_finish) mb_puts("!willFinishLaunching\n");
    if (!did_finish) mb_puts("!didFinishLaunching\n");
    if (!after_last_window) mb_puts("!shouldTerminateAfterLastWindowClosed\n");
    if (!should_terminate) mb_puts("!shouldTerminate\n");
    if (ok) {
        mb_puts("OK agent-d-delegate-full\n");
    } else {
        mb_puts("FAIL agent-d-delegate-full\n");
        mb_fail("agent-d-delegate-full", 1);
    }
}
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        if (!app) mb_fail("agent-d-delegate-full", 2);
        DFullDelegate *del = [[DFullDelegate alloc] init];
        if (!del) mb_fail("agent-d-delegate-full", 3);
        [app setDelegate:del];
        [app run];
    }
    return 0;
}
