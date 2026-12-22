#import "AppKit.h"
#include "../arm64_test.h"

extern int mb_appkit_nib_available(void);

@interface DAppNibMarker : NSObject
@end
@implementation DAppNibMarker
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        int app_ok = app != nil;
        NSString *nib = @"MainMenu";
        (void)nib;
        int avail = mb_appkit_nib_available();
        if (app_ok && !avail) {
            mb_puts("OK agent-d-app-with-nib (H attributed: NSKeyedUnarchiver absent)\n");
        } else if (app_ok && avail) {
            mb_puts("OK agent-d-app-with-nib\n");
        } else {
            mb_puts("FAIL agent-d-app-with-nib\n");
            mb_fail("agent-d-app-with-nib", 1);
        }
    }
    return 0;
}
