#import "objc_test.h"
#include "../arm64_test.h"

static int g_deallocs;
static int g_last_tag;

@interface Tracked : NSObject {
    int _tag;
}
- (void)setTag:(int)t;
- (int)tag;
- (void)dealloc;
@end

@implementation Tracked
- (void)setTag:(int)t { _tag = t; }
- (int)tag { return _tag; }
- (void)dealloc {
    g_deallocs++;
    g_last_tag = _tag;
}
@end

int main(void) {
    @autoreleasepool {
        Tracked *a = [[Tracked alloc] init];
        [a setTag:11];
        id alias = a;          /* strong: rc 2 */
        __weak Tracked *weak = a;
        int weak_alive = (weak != nil);
        alias = nil;           /* rc 1 */
        a = nil;               /* rc 0: dealloc hook queued */
        [NSObject class];      /* next message send drains the dealloc hook */
        int dealloc_ok = (g_deallocs == 1 && g_last_tag == 11);
        int weak_nil = (weak == nil);
        long live = mb_objc_live_object_count();
        if (weak_alive && dealloc_ok && weak_nil && live == 0)
            mb_puts("OK objc-arc\n");
        else
            mb_fail("objc-arc", 1);
    }
    return 0;
}
