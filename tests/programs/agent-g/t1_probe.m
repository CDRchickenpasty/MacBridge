/*
 * t1_probe.m — T1 inventory probe: what clang emits for @try/@catch/@throw
 * on arm64-apple-macos11 (zero-cost EH, LSDA, personality calls).
 */
#import "../agent-c/objc_test.h"
#include "../arm64_test.h"

__attribute__((noinline)) static void throw_now(NSException *e) { @throw e; }

__attribute__((noinline)) static int catch_here(void) {
    @try {
        NSException *e = [NSException exceptionWithName:@"Probe"
                                                 reason:@"r"
                                               userInfo:nil];
        throw_now(e);
    } @catch (NSException *e) {
        return [[e name] isEqualToString:@"Probe"];
    }
    return 0;
}

int main(void) {
    int ok = catch_here();
    @try {
        if (ok)
            @throw [NSException exceptionWithName:@"Probe"
                                           reason:@"r"
                                         userInfo:nil];
    } @catch (id caught) {
        ok = (caught != nil);
    }
    if (ok)
        mb_puts("OK t1\n");
    else
        mb_fail("t1", 1);
    return 0;
}
