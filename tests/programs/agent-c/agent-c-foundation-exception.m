#import "objc_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSString *name = @"TestException";
        NSString *reason = @"a test reason";
        NSException *e = [NSException exceptionWithName:name
                                                 reason:reason
                                               userInfo:nil];
        int ok_name = [[e name] isEqualToString:name];
        int ok_reason = [[e reason] isEqualToString:reason];
        int ok_ui = ([e userInfo] == nil);
        int ok = (ok_name && ok_reason && ok_ui);
        if (!ok) {
            mb_puts("dbgexc name=");
            mb_puts((char[]){ '0' + (ok_name != 0), 0 });
            mb_puts(" reason=");
            mb_puts((char[]){ '0' + (ok_reason != 0), 0 });
            mb_puts(" ui=");
            mb_puts((char[]){ '0' + (ok_ui != 0), '\n', 0 });
        }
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
        else {
            mb_puts("dbgexc ok=");
            mb_puts((char[]){ '0' + (int)(ok != 0), 0 });
            mb_puts(" eok=");
            mb_puts((char[]){ '0' + (int)(eok != 0), '\n', 0 });
            mb_fail("foundation-exception", 1);
        }
    }
    return 0;
}
