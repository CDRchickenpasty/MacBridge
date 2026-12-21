#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSDate *now = [NSDate date];
        double tn = [now timeIntervalSince1970];
        int now_ok = (now != nil && tn > 1000000000.0 && tn < 4000000000.0);
        NSString *nd = [now description];
        const char *nds = [nd UTF8String];
        int desc_ok = (nd != nil && nds != NULL &&
                       nds[0] >= '2' && nds[0] <= '2' &&
                       [nd length] == 25);

        NSDate *epoch = [NSDate dateWithTimeIntervalSince1970:0.0];
        double te = [epoch timeIntervalSince1970];
        NSString *ed = [epoch description];
        int epoch_ok = (epoch != nil && te == 0.0 &&
                        [ed isEqualToString:@"1970-01-01 00:00:00 +0000"]);

        NSDate *known = [NSDate dateWithTimeIntervalSince1970:1700000000.0];
        double tk = [known timeIntervalSince1970];
        NSString *kd = [known description];
        int known_ok = (known != nil && tk == 1700000000.0 &&
                        [kd isEqualToString:@"2023-11-14 22:13:20 +0000"]);

        NSDate *frac = [NSDate dateWithTimeIntervalSince1970:1.5];
        double tf = [frac timeIntervalSince1970];
        int frac_ok = (frac != nil && tf == 1.5);

        int eq_ok = ([known isEqual:known] == 1 &&
                     [epoch isEqual:known] == 0);

        if (now_ok && desc_ok && epoch_ok && known_ok && frac_ok && eq_ok)
            mb_pass("agent-h-date");
        else {
            mb_puts("dbg date now=");
            mb_puts((char[]){ '0' + (int)(now_ok != 0), 0 });
            mb_puts(" desc=");
            mb_puts((char[]){ '0' + (int)(desc_ok != 0), 0 });
            mb_puts(" epoch=");
            mb_puts((char[]){ '0' + (int)(epoch_ok != 0), 0 });
            mb_puts(" known=");
            mb_puts((char[]){ '0' + (int)(known_ok != 0), 0 });
            mb_puts(" frac=");
            mb_puts((char[]){ '0' + (int)(frac_ok != 0), 0 });
            mb_puts(" eq=");
            mb_puts((char[]){ '0' + (int)(eq_ok != 0), '\n', 0 });
            mb_fail("agent-h-date", 1);
        }
    }
    return 0;
}
