#import "AppKit.h"
#include "../arm64_test.h"

/* Non-empty __objc_classlist: the loader installs AppKit's ObjC bridge
 * (NSString bridging / objc_msgSend) for ObjC images, as in ObjCApp. */
@interface DAppKitMarker : NSObject
@end
@implementation DAppKitMarker
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        int app_ok = app != nil;
        [NSApplication sharedApplication]; /* idempotent singleton */
        NSWindow *w = [[NSWindow alloc]
            initWithContentRect:NSMakeRect(100, 100, 320, 200)
                      styleMask:(NSWindowStyleMaskTitled |
                                 NSWindowStyleMaskClosable |
                                 NSWindowStyleMaskMiniaturizable)
                        backing:NSBackingStoreBuffered
                          defer:NO];
        int w_ok = w != nil;
        [w setTitle:@"D AppKit"];
        NSString *title = [w title];
        int t_ok = title != nil && [title isEqualToString:@"D AppKit"];
        NSTextField *label = [[NSTextField alloc]
            initWithFrame:NSMakeRect(20, 20, 200, 24)];
        int l_ok = label != nil;
        NSString *text = [NSString stringWithFormat:@"Hello %@", @"World"];
        [label setStringValue:text];
        int s_ok = [[label stringValue] isEqualToString:text];
        NSView *cv = [w contentView];
        if (cv) [cv addSubview:label];
        int cv_ok = cv != nil && [label superview] == cv;
        [w makeKeyAndOrderFront:nil];
        int v_ok = [w isVisible] != 0;
        NSTextField *label2 = [NSTextField labelWithString:text];
        int l2_ok = label2 != nil &&
                    [[label2 stringValue] isEqualToString:text];
        [w orderOut:nil];
        int o_ok = [w isVisible] == 0;
        if (app_ok && w_ok && t_ok && l_ok && s_ok && cv_ok && v_ok &&
            l2_ok && o_ok) {
            mb_puts("OK agent-d-appkit-dispatch\n");
        } else {
            mb_puts("agent-d-appkit-dispatch failure");
            mb_puts(app_ok ? " app" : " !app");
            mb_puts(w_ok ? " w" : " !w");
            mb_puts(t_ok ? " title" : " !title");
            mb_puts(l_ok ? " label" : " !label");
            mb_puts(s_ok ? " str" : " !str");
            mb_puts(cv_ok ? " cv" : " !cv");
            mb_puts(v_ok ? " vis" : " !vis");
            mb_puts(l2_ok ? " l2" : " !l2");
            mb_puts(o_ok ? " out" : " !out");
            mb_puts("\n");
            mb_fail("agent-d-appkit-dispatch", 1);
        }
    }
    return 0;
}
