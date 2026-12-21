/*
 * agent-g-throw-single.m — @throw and @catch(id) in the same frame.
 */
#import "../agent-c/objc_test.h"
#include "../arm64_test.h"

int main(void) {
    int caught = 0;
    NSException *e = [NSException exceptionWithName:@"Single"
                                             reason:@"same-frame"
                                           userInfo:nil];
    @try {
        @throw e;
    } @catch (id caught_obj) {
        caught = (caught_obj == e);
    }
    if (caught)
        mb_puts("OK agent-g-throw-single\n");
    else
        mb_fail("throw-single", 1);
    return 0;
}
