/*
 * agent-g-throw-across-frames.m — a throw inside nested helper frames is
 * caught by an outer @try.  The helpers carry @autoreleasepool cleanups, so
 * phase 2 runs their cleanup landing pads and resumes through _Unwind_Resume.
 */
#import "../agent-c/objc_test.h"
#include "../arm64_test.h"

__attribute__((noinline)) static void throw_now(NSException *e) { @throw e; }

__attribute__((noinline)) static void with_pool(NSException *e) {
    @autoreleasepool {
        throw_now(e);
    }
}

__attribute__((noinline)) static void middle(NSException *e) {
    @autoreleasepool {
        with_pool(e);
    }
}

int main(void) {
    int got = 0;
    NSException *e = [NSException exceptionWithName:@"Across"
                                             reason:@"frames"
                                           userInfo:nil];
    @try {
        middle(e);
    } @catch (NSException *caught) {
        got = (caught == e) && [[caught name] isEqualToString:@"Across"];
    }
    if (got)
        mb_puts("OK agent-g-throw-across-frames\n");
    else
        mb_fail("throw-across-frames", 1);
    return 0;
}
