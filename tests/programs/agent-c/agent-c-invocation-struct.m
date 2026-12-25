#import "objc_test.h"
#include "../arm64_test.h"

/* NSInvocation struct and object extension (DC4.3 a): a 16-byte non-HFA
 * struct (NSRange-like two-word struct) argument and return through the
 * guest-call bridge (x0/x1), get/setArgument and get/setReturnValue for the
 * struct, object-argument retention with retainArguments, and object
 * return retention by the invocation (the returned object's retain count
 * grows while the invocation holds it). */

typedef struct _NSRange { unsigned long location; unsigned long length; } NSRange;

@interface RangeCalc : NSObject
- (NSRange)shiftRange:(NSRange)r by:(NSUInteger)n;
- (id)identity:(id)x;
@end
@implementation RangeCalc
- (NSRange)shiftRange:(NSRange)r by:(NSUInteger)n {
    NSRange out = { r.location + n, r.length };
    return out;
}
- (id)identity:(id)x { return x; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        RangeCalc *c = [[RangeCalc alloc] init];

        /* 16-byte struct argument and return */
        SEL sShift = @selector(shiftRange:by:);
        NSMethodSignature *sig =
            [RangeCalc instanceMethodSignatureForSelector:sShift];
        if (!sig) FAIL(1);
        else {
            if ([sig numberOfArguments] != 4) FAIL(2);
            if (strncmp([sig methodReturnType], "{_NSRange=", 10) != 0)
                FAIL(3);
            if ([sig methodReturnLength] != 16) FAIL(4);
            if (strncmp([sig getArgumentTypeAtIndex:2], "{_NSRange=", 10) != 0)
                FAIL(5);
            if (strcmp([sig getArgumentTypeAtIndex:3], "Q") != 0) FAIL(6);
        }
        NSInvocation *inv = sig ? [NSInvocation invocationWithMethodSignature:sig]
                                : nil;
        if (!inv) FAIL(7);
        else {
            NSRange r = { 10, 20 };
            NSUInteger n = 5;
            NSRange out = { 0, 0 };
            [inv setTarget:c];
            [inv setSelector:sShift];
            [inv setArgument:&r atIndex:2];
            [inv setArgument:&n atIndex:3];
            [inv invoke];
            [inv getReturnValue:&out];
            if (out.location != 15 || out.length != 20) FAIL(8);
            NSRange got = { 0, 0 };
            [inv getArgument:&got atIndex:2];
            if (got.location != 10 || got.length != 20) FAIL(9);
            NSRange override_v = { 7, 8 };
            [inv setReturnValue:&override_v];
            [inv getReturnValue:&out];
            if (out.location != 7 || out.length != 8) FAIL(10);
            out.location = out.length = 0;
            [inv invokeWithTarget:c];
            [inv getReturnValue:&out];
            if (out.location != 15 || out.length != 20) FAIL(11);
        }

        /* object return retention: the invocation retains the object a
         * guest method returns until the invocation is destroyed */
        SEL sId = @selector(identity:);
        NSMethodSignature *sigId =
            [RangeCalc instanceMethodSignatureForSelector:sId];
        if (!sigId) FAIL(12);
        else {
            if (strcmp([sigId methodReturnType], "@") != 0) FAIL(13);
            if (strcmp([sigId getArgumentTypeAtIndex:2], "@") != 0) FAIL(14);
        }
        NSObject *obj = [[NSObject alloc] init];
        if (!obj) FAIL(15);
        else {
            long rc0 = mb_objc_refcount((__bridge void *)obj);
            if (rc0 < 1) FAIL(16);
            NSInvocation *inv2 = sigId
                ? [NSInvocation invocationWithMethodSignature:sigId] : nil;
            if (!inv2) FAIL(17);
            else {
                void *pv = (__bridge void *)obj;
                [inv2 setTarget:c];
                [inv2 setSelector:sId];
                [inv2 setArgument:&pv atIndex:2];
                [inv2 invoke];
                void *raw = 0;
                [inv2 getReturnValue:&raw];
                if (raw != pv) FAIL(18);
                long rc1 = mb_objc_refcount((__bridge void *)obj);
                if (!(rc1 > rc0)) FAIL(19);

                /* retainArguments retains the object argument (and target) */
                NSInvocation *inv3 = [NSInvocation
                    invocationWithMethodSignature:sigId];
                if (!inv3) FAIL(20);
                else {
                    long rca = mb_objc_refcount((__bridge void *)obj);
                    [inv3 setTarget:c];
                    [inv3 setSelector:sId];
                    [inv3 setArgument:&pv atIndex:2];
                    [inv3 retainArguments];
                    if ([inv3 argumentsRetained] != 1) FAIL(21);
                    long rcb = mb_objc_refcount((__bridge void *)obj);
                    if (rcb != rca + 1) FAIL(22);
                    [inv3 invoke];
                    void *raw2 = 0;
                    [inv3 getReturnValue:&raw2];
                    if (raw2 != pv) FAIL(23);
                    long rcc = mb_objc_refcount((__bridge void *)obj);
                    if (!(rcc > rcb)) FAIL(24);
                    void *ga = 0;
                    [inv3 getArgument:&ga atIndex:2];
                    if (ga != pv) FAIL(25);
                }
            }
        }
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-invocation-struct\n");
    else
        mb_fail("objc-invocation-struct", fail ? fail : 99);
    return 0;
}
