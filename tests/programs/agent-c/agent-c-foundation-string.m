#import "objc_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSString *lit = @"hello";
        int len = (int)[lit length];
        const char *u = [lit UTF8String];
        int lit_ok = (len == 5 && u && u[0] == 'h' && u[4] == 'o');
        NSString *fmt = [NSString stringWithFormat:@"%s:%d:%@", "n", 42, @"x"];
        const char *fs = [fmt UTF8String];
        int fmt_ok = (fs && fs[0] == 'n' && fs[1] == ':' && fs[2] == '4' &&
                      fs[3] == '2' && fs[4] == ':' && fs[5] == 'x' &&
                      fs[6] == 0);
        NSString *cmp = [NSString stringWithUTF8String:"n:42:x"];
        int eq_ok = [fmt isEqualToString:cmp];
        NSString *app = [lit stringByAppendingString:@"!"];
        const char *as = [app UTF8String];
        int app_ok = ((int)[app length] == 6 && as && as[5] == '!');
        int ne_ok = ([lit isEqualToString:@"hello"] == 1 &&
                     [lit isEqualToString:@"world"] == 0);
        if (lit_ok && fmt_ok && eq_ok && app_ok && ne_ok)
            mb_puts("OK foundation-string\n");
        else {
            mb_puts("dbgfstr lit=");
            mb_puts((char[]){ '0' + (int)(lit_ok != 0), 0 });
            mb_puts(" fmt=");
            mb_puts((char[]){ '0' + (int)(fmt_ok != 0), 0 });
            mb_puts(" eq=");
            mb_puts((char[]){ '0' + (int)(eq_ok != 0), 0 });
            mb_puts(" app=");
            mb_puts((char[]){ '0' + (int)(app_ok != 0), 0 });
            mb_puts(" ne=");
            mb_puts((char[]){ '0' + (int)(ne_ok != 0), '\n', 0 });
            mb_fail("foundation-string", 1);
        }
    }
    return 0;
}
