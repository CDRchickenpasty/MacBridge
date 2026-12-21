#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSError *err = nil;
        NSRegularExpression *re = [NSRegularExpression
            regularExpressionWithPattern:@"[0-9]+"
                                 options:0
                                   error:&err];
        int build_ok = (re != nil && err == nil);
        NSUInteger full = 0, sub = 0;
        if (build_ok) {
            full = [re numberOfMatchesInString:@"a1b22c333"
                                       options:0
                                         range:NSMakeRange(0, 9)];
            sub = [re numberOfMatchesInString:@"a1b22c333"
                                      options:0
                                        range:NSMakeRange(2, 4)];
        }

        NSError *cierr = nil;
        NSRegularExpression *ci = [NSRegularExpression
            regularExpressionWithPattern:@"abc"
                                 options:NSRegularExpressionCaseInsensitive
                                   error:&cierr];
        NSUInteger cin = 0;
        if (ci != nil && cierr == nil)
            cin = [ci numberOfMatchesInString:@"Abcabc"
                                      options:0
                                        range:NSMakeRange(0, 6)];

        NSError *berr = nil;
        NSRegularExpression *bad = [NSRegularExpression
            regularExpressionWithPattern:@"("
                                 options:0
                                   error:&berr];
        NSError *oerr = nil;
        NSRegularExpression *unsupported = [NSRegularExpression
            regularExpressionWithPattern:@"a"
                                 options:NSRegularExpressionAllowCommentsAndWhitespace
                                   error:&oerr];
        int error_ok = (bad == nil && berr != nil && unsupported == nil &&
                        oerr != nil);
        int zero_ok = (build_ok &&
                       [re numberOfMatchesInString:@"abc"
                                          options:0
                                            range:NSMakeRange(0, 3)] == 0);

        if (build_ok && full == 3 && sub == 1 && ci != nil && cierr == nil &&
            cin == 2 && error_ok && zero_ok)
            mb_pass("agent-h-regex");
        else {
            mb_puts("dbg regex build=");
            mb_puts((char[]){ '0' + (int)(build_ok != 0), 0 });
            mb_puts(" full=");
            mb_puts((char[]){ '0' + (int)(full == 3), 0 });
            mb_puts(" sub=");
            mb_puts((char[]){ '0' + (int)(sub == 1), 0 });
            mb_puts(" ci=");
            mb_puts((char[]){ '0' + (int)(cin == 2), 0 });
            mb_puts(" err=");
            mb_puts((char[]){ '0' + (int)(error_ok != 0), 0 });
            mb_puts(" zero=");
            mb_puts((char[]){ '0' + (int)(zero_ok != 0), '\n', 0 });
            mb_fail("agent-h-regex", 1);
        }
    }
    return 0;
}
