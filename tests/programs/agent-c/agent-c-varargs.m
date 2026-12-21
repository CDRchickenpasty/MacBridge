#import "objc_test.h"
#include "../arm64_test.h"

/* Stack-passed varargs for NSLog and stringWithFormat: Apple's ARM64
 * variadic ABI passes every variadic argument (integer, object, C string
 * and double) in 8-byte slots on the guest stack at the caller's SP. */

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

int main(void) {
    int ok = 1;
    @autoreleasepool {
        int i = 7;
        NSString *s = @"obj";
        const char *cs = "str";
        double d = 1.25;
        NSLog(@"nslog %d %@ %s %.2f end", i, s, cs, d);

        NSString *f1 = [NSString stringWithFormat:@"%d %@ %s %.2f",
                                                  9, @"obj", "str", 1.25];
        const char *u1 = [f1 UTF8String];
        if (!u1 || !str_eq(u1, "9 obj str 1.25")) ok = 0;
        if (![f1 isEqualToString:@"9 obj str 1.25"]) ok = 0;

        NSString *f2 = [NSString stringWithFormat:@"%@:%d:%.1f:%s",
                                                  @"a", 3, 2.5, "z"];
        const char *u2 = [f2 UTF8String];
        if (!u2 || !str_eq(u2, "a:3:2.5:z")) ok = 0;

        NSString *f3 = [NSString stringWithFormat:@"%d:%d:%.2f:%@:%s",
                                                  1, 2, 0.75, @"b", "c"];
        const char *u3 = [f3 UTF8String];
        if (!u3 || !str_eq(u3, "1:2:0.75:b:c")) ok = 0;

        NSString *f4 = [NSString stringWithFormat:@"%.3f", 3.5];
        const char *u4 = [f4 UTF8String];
        if (!u4 || !str_eq(u4, "3.500")) ok = 0;
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (ok && live == 0 && bal == 0)
        mb_puts("OK objc-varargs\n");
    else
        mb_fail("objc-varargs", 1);
    return 0;
}
