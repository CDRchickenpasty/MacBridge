#import "objc_test.h"
#include "../arm64_test.h"

static char g_order[16];
static int g_n;
static void rec(char c) {
    if (g_n < 15) g_order[g_n++] = c;
    g_order[g_n] = 0;
}
static int g_base_load, g_child_load, g_base_init, g_child_init;

@interface LoadBase : NSObject
+ (void)load;
+ (void)initialize;
+ (int)ping;
@end

@implementation LoadBase
+ (void)load { rec('L'); g_base_load = 1; }
+ (void)initialize { rec('b'); g_base_init = 1; }
+ (int)ping { return 1; }
@end

@interface LoadChild : LoadBase
+ (void)load;
+ (void)initialize;
+ (int)ping;
@end

@implementation LoadChild
+ (void)load { rec('l'); g_child_load = 1; }
+ (void)initialize { rec('c'); g_child_init = 1; }
+ (int)ping { return [super ping] + 1; }
@end

int main(void) {
    @autoreleasepool {
        int r = [LoadChild ping]; /* first ObjC call: +load, +initialize, then ping */
        int order_ok = (g_n == 4 && g_order[0] == 'L' && g_order[1] == 'l' &&
                        g_order[2] == 'b' && g_order[3] == 'c');
        if (r == 2 && g_base_load && g_child_load && g_base_init &&
            g_child_init && order_ok)
            mb_puts("OK objc-load-init\n");
        else {
            mb_puts("dbgld r=");
            mb_puts((char[]){ (char)('0' + (r % 10)), 0 });
            mb_puts(" n=");
            mb_puts((char[]){ (char)('0' + (g_n % 10)), 0 });
            mb_puts(" order=");
            mb_puts(g_order);
            mb_puts("\n");
            mb_fail("objc-load-init", 1);
        }
    }
    return 0;
}
