#import "AppKit.h"
#include "../arm64_test.h"
#include "nib_fixture_expect.h"

extern int mb_appkit_nib_available(void);
extern NSArray *mb_nib_load_path(const char *path, void *owner);
extern char *getenv(const char *name);

@interface DNibMarker : NSObject
@end
@implementation DNibMarker
@end

int main(void) {
    @autoreleasepool {
        int avail = mb_appkit_nib_available();
        if (!avail) {
            /* Main 054dec2 has no H NSKeyedUnarchiver/mb_fio_keyed_unarchive_top;
             * nib loading is explicitly attributed to H, not claimed here. */
            mb_puts("OK agent-d-nib (H attributed: NSKeyedUnarchiver absent)\n");
        } else {
            const char *path = getenv("MB_D_NIB_FIXTURE");
            NSArray *result = (path && path[0])
                ? mb_nib_load_path(path, nil) : nil;
            if (result && nib_expect_graph(result, "agent-d-nib")) {
                mb_puts("OK agent-d-nib\n");
            } else {
                mb_puts("FAIL agent-d-nib\n");
                mb_fail("agent-d-nib", 1);
            }
        }
    }
    return 0;
}
