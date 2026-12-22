#import "objc_test.h"
#include "../arm64_test.h"

/* Struct @property synthesis (DC3.6 minimal): a 16-byte non-FP struct
 * property declared @dynamic is synthesized at class registration; the
 * getter is a guest trampoline returning the two words in x0/x1 and the
 * setter receives them in x2/x3. */

typedef struct {
    unsigned long location;
    unsigned long length;
} SPRange;

@interface SPBox : NSObject {
    SPRange _range;
}
@property (nonatomic, assign) SPRange range;
@end
@implementation SPBox
@dynamic range;
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        SPBox *b = [[SPBox alloc] init];
        SPRange z = b.range;
        if (z.location != 0 || z.length != 0) FAIL(1);
        SPRange set;
        set.location = 11;
        set.length = 22;
        b.range = set;
        SPRange got = b.range;
        if (got.location != 11 || got.length != 22) FAIL(2);
        SPRange set2;
        set2.location = 33;
        set2.length = 44;
        b.range = set2;
        got = b.range;
        if (got.location != 33 || got.length != 44) FAIL(3);
        if (set.location != 11 || set.length != 22) FAIL(4);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-struct-property\n");
    else
        mb_fail("objc-struct-property", fail ? fail : 99);
    return 0;
}
