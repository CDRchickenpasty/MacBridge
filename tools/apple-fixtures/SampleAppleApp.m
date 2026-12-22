#import <AppKit/AppKit.h>

@interface AppDelegate : NSObject <NSApplicationDelegate>
@property (strong) NSWindow *window;
@end

@implementation AppDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    (void)note;
    self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 360, 200)
                                             styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable)
                                               backing:NSBackingStoreBuffered
                                                 defer:NO];
    [self.window setTitle:@"Apple Build Sample"];
    NSTextField *label = [[NSTextField alloc] initWithFrame:NSMakeRect(20, 80, 300, 24)];
    [label setStringValue:@"Hello from Apple clang + ld"];
    [[self.window contentView] addSubview:label];
    [self.window makeKeyAndOrderFront:nil];
    [NSTimer scheduledTimerWithTimeInterval:3.0
                                     target:self
                                   selector:@selector(finish:)
                                   userInfo:nil
                                    repeats:NO];
}

- (void)finish:(NSTimer *)timer {
    (void)timer;
    [[NSApplication sharedApplication] terminate:nil];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {
    (void)sender;
    return YES;
}
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        NS_VALID_UNTIL_END_OF_SCOPE AppDelegate *delegate = [[AppDelegate alloc] init];
        [app setDelegate:delegate];
        [app run];
    }
    return 0;
}
