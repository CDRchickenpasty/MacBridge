#import "objc_test.h"
#include "../arm64_test.h"

/* NSMethodSignature / NSInvocation subset: signature construction from a
 * clang method type encoding, argument introspection, invoking a guest
 * method with integer arguments and returning the x0 result, target /
 * selector accessors and retainArguments. */

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == *b;
}

@interface Adder : NSObject
- (int)add:(int)a with:(int)b;
- (int)ping;
@end
@implementation Adder
- (int)add:(int)a with:(int)b { return a + b; }
- (int)ping { return 3; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        Adder *a = [[Adder alloc] init];
        SEL sel = @selector(add:with:);
        NSMethodSignature *sig =
            [Adder instanceMethodSignatureForSelector:sel];
        if (!sig) FAIL(1);
        else {
            if ([sig numberOfArguments] != 4) FAIL(2);
            if (!str_eq([sig methodReturnType], "i")) FAIL(3);
            if ([sig methodReturnLength] != 4) FAIL(4);
            if (!str_eq([sig getArgumentTypeAtIndex:0], "@")) FAIL(5);
            if (!str_eq([sig getArgumentTypeAtIndex:1], ":")) FAIL(6);
            if (!str_eq([sig getArgumentTypeAtIndex:2], "i")) FAIL(7);
            if (!str_eq([sig getArgumentTypeAtIndex:3], "i")) FAIL(8);
            if ([sig getArgumentTypeAtIndex:9] != nil) FAIL(9);
        }

        NSInvocation *inv = sig ? [NSInvocation invocationWithMethodSignature:sig]
                                : nil;
        if (!inv) FAIL(10);
        else {
            int x = 5, y = 7, r = 0;
            [inv setTarget:a];
            [inv setSelector:sel];
            if ([inv target] != a) FAIL(11);
            if (!str_eq((const char *)[inv selector], "add:with:")) FAIL(12);
            if ([inv methodSignature] != sig) FAIL(13);
            [inv setArgument:&x atIndex:2];
            [inv setArgument:&y atIndex:3];
            [inv invoke];
            [inv getReturnValue:&r];
            if (r != 12) FAIL(14);
            r = 0;
            [inv invokeWithTarget:a];
            [inv getReturnValue:&r];
            if (r != 12) FAIL(15);
            [inv setReturnValue:&x];
            r = 0;
            [inv getReturnValue:&r];
            if (r != 5) FAIL(16);
            [inv retainArguments];
            if ([inv argumentsRetained] != 1) FAIL(17);
            int got = 0;
            x = 0;
            [inv getArgument:&got atIndex:2];
            if (got != 5) FAIL(18);
        }

        NSMethodSignature *sig2 = [a methodSignatureForSelector:sel];
        if (!sig2) FAIL(19);
        else {
            if ([sig2 numberOfArguments] != 4) FAIL(20);
            if (!str_eq([sig2 methodReturnType], "i")) FAIL(21);
        }
        if ([a methodSignatureForSelector:@selector(noSuchThing:)] != nil)
            FAIL(22);

        /* performSelector: (result ignored: ping returns int, not id) */
        [a performSelector:@selector(ping)];
        if ([a ping] != 3) FAIL(23);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-invocation\n");
    else
        mb_fail("objc-invocation", fail ? fail : 99);
    return 0;
}
