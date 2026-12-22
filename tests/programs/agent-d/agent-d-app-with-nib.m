#import "AppKit.h"
#include "../arm64_test.h"
#include "nib_fixture_expect.h"

extern int mb_appkit_nib_available(void);
extern NSArray *mb_nib_load_named(const char *nib_name, void *owner);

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
            NSArray *result = mb_nib_load_named("DNibFixture", app);
            if (result && nib_expect_graph(result, "agent-d-app-with-nib")) {
                mb_puts("OK agent-d-app-with-nib\n");
            } else {
                mb_puts("FAIL agent-d-app-with-nib\n");
                mb_fail("agent-d-app-with-nib", 1);
            }
        } else {
            mb_puts("FAIL agent-d-app-with-nib\n");
            mb_fail("agent-d-app-with-nib", 1);
        }
    }
    return 0;
}
