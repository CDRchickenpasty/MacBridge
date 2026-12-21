#import "AppKit.h"

static id g_delegate_keep;

@interface MyDelegate : NSObject <NSApplicationDelegate> {
    NSWindow *_window;
}
@property (strong) NSWindow *window;
@end

@implementation MyDelegate
@dynamic window;

- (NSWindow *)window { return _window; }
- (void)setWindow:(NSWindow *)window { _window = window; }

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    g_delegate_keep = self;
    NSWindow *w = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(100, 100, 480, 320)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable |
                             NSWindowStyleMaskMiniaturizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    self.window = w;
    if (!w) return;
    [w setTitle:@"ObjCApp"];
    NSTextField *label = [[NSTextField alloc]
        initWithFrame:NSMakeRect(20, 20, 200, 24)];
    NSString *text = [NSString stringWithFormat:@"Hello %@", @"World"];
    [label setStringValue:text];
    NSView *cv = [w contentView];
    if (cv) [cv addSubview:label];
    [w makeKeyAndOrderFront:nil];
}

- (NSApplicationTerminateReply)applicationShouldTerminate:
    (NSApplication *)sender {
    (void)sender;
    return NSTerminateNow;
}

- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification;
    [self.window orderOut:nil];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:
    (NSApplication *)sender {
    (void)sender;
    return YES;
}
@end

int main(int argc, const char **argv) {
    return NSApplicationMain(argc, argv);
}
