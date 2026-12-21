/*
 * agent-g-nested-rethrow.m — an inner @catch rethrows with @throw; and the
 * outer @try in the caller catches the same exception object.
 */
#import "../agent-c/objc_test.h"
#include "../arm64_test.h"

__attribute__((noinline)) static int inner_rethrow(NSException *e) {
    @try {
        @throw e;
    } @catch (NSException *inner) {
        if (inner != e) return 0;
        @throw;
    }
    return -1;
}

int main(void) {
    int got = 0;
    NSException *e = [NSException exceptionWithName:@"Nested"
                                             reason:@"rethrow"
                                           userInfo:nil];
    @try {
        inner_rethrow(e);
    } @catch (NSException *outer) {
        got = (outer == e) && [[outer name] isEqualToString:@"Nested"];
    }
    if (got)
        mb_puts("OK agent-g-nested-rethrow\n");
    else
        mb_fail("nested-rethrow", 1);
    return 0;
}
