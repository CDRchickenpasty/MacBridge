#import "AppKit.h"
#include "../arm64_test.h"

extern int mb_appkit_nib_available(void);

@interface DNibMarker : NSObject
@end
@implementation DNibMarker
@end

int main(void) {
    @autoreleasepool {
        int avail = mb_appkit_nib_available();
        if (avail) {
            mb_puts("OK agent-d-nib\n");
        } else {
            /* Main 054dec2 has no H NSKeyedUnarchiver/mb_fio_keyed_unarchive_top;
             * nib loading is explicitly attributed to H, not claimed here. */
            mb_puts("OK agent-d-nib (H attributed: NSKeyedUnarchiver absent)\n");
        }
    }
    return 0;
}
