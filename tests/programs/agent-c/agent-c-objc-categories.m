#import "objc_test.h"
#include "../arm64_test.h"

static char g_order[16];
static int g_n;
static void rec(char c) {
    if (g_n < 15) g_order[g_n++] = c;
    g_order[g_n] = 0;
}

@interface CatTarget : NSObject
- (int)base;
- (int)extra;
+ (int)cbase;
+ (int)cextra;
+ (void)load;
@end

@implementation CatTarget
- (int)base { return 1; }
- (int)extra { return 0; }
+ (int)cbase { return 10; }
+ (int)cextra { return 0; }
+ (void)load { rec('C'); }
@end

@interface CatTarget (Extra)
- (int)base;
- (int)extra;
+ (int)cextra;
+ (void)load;
@end

@implementation CatTarget (Extra)
- (int)base { return 2; }
- (int)extra { return 3; }
+ (int)cextra { return 20; }
+ (void)load { rec('K'); }
@end

int main(void) {
    @autoreleasepool {
        CatTarget *t = [[CatTarget alloc] init]; /* first ObjC call: +loads */
        int b = [t base];
        int e = [t extra];
        int cb = [CatTarget cbase];
        int ce = [CatTarget cextra];
        int order_ok = (g_n == 2 && g_order[0] == 'C' && g_order[1] == 'K');
        if (b == 2 && e == 3 && cb == 10 && ce == 20 && order_ok)
            mb_puts("OK objc-categories\n");
        else {
            mb_puts("dbgcat b=");
            mb_puts((char[]){ (char)('0' + (b % 10)), 0 });
            mb_puts(" e=");
            mb_puts((char[]){ (char)('0' + (e % 10)), 0 });
            mb_puts(" cb=");
            mb_puts((char[]){ (char)('0' + (cb % 10)), 0 });
            mb_puts(" ce=");
            mb_puts((char[]){ (char)('0' + (ce % 10)), 0 });
            mb_puts(" order=");
            mb_puts(g_order);
            mb_puts("\n");
            mb_fail("objc-categories", 1);
        }
    }
    return 0;
}
