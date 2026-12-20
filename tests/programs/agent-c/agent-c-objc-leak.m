#import "objc_test.h"
#include "../arm64_test.h"

static int g_freed;
static int g_sum;

@interface LeakObj : NSObject {
    int _n;
}
- (void)setN:(int)n;
- (int)n;
- (void)dealloc;
@end

@implementation LeakObj
- (void)setN:(int)n { _n = n; }
- (int)n { return _n; }
- (void)dealloc { g_freed++; }
@end

int main(void) {
    long live0 = 0;
    @autoreleasepool {
        live0 = mb_objc_live_object_count();
        for (int i = 0; i < 32; i++) {
            LeakObj *o = [[LeakObj alloc] init];
            [o setN:i];
            g_sum += [o n];
            /* o is released at the end of this iteration; the next init
             * message send drains its dealloc hook. */
        }
        [NSObject class]; /* drain the final pending dealloc hook */
        long live1 = mb_objc_live_object_count();
        long balance = mb_objc_balance_error_count();
        if (live0 == 0 && live1 == 0 && g_freed == 32 && balance == 0 &&
            g_sum == 496)
            mb_puts("OK objc-leak\n");
        else
            mb_fail("objc-leak", 1);
    }
    return 0;
}
