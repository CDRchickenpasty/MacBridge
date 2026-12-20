#import "objc_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSString *name = @"TestException";
        NSString *reason = @"a test reason";
        NSException *e = [NSException exceptionWithName:name
                                                 reason:reason
                                               userInfo:nil];
        int ok = ([[e name] isEqualToString:name] &&
                  [[e reason] isEqualToString:reason] &&
                  [e userInfo] == nil);
        @try {
            if (!ok)
                @throw e;
        } @catch (id caught) {
            (void)caught;
            ok = 0;
        }
        NSError *err = [NSError errorWithDomain:@"TestDomain"
                                           code:7
                                       userInfo:nil];
        int eok = ([[err domain] isEqualToString:@"TestDomain"] &&
                   [err code] == 7 &&
                   [err userInfo] == nil);
        if (ok && eok)
            mb_puts("OK foundation-exception\n");
        else
            mb_fail("foundation-exception", 1);
    }
    return 0;
}
