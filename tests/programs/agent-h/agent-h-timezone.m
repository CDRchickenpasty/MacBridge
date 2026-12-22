#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSTimeZone *utc = [NSTimeZone timeZoneWithName:@"UTC"];
        int utc_ok = (utc != nil && [utc secondsFromGMT] == 0 &&
                      [[utc name] isEqualToString:@"GMT"] &&
                      [utc isDaylightSavingTime] == 0);

        NSTimeZone *ist = [NSTimeZone timeZoneWithName:@"GMT+0530"];
        int ist_ok = (ist != nil && [ist secondsFromGMT] == 19800 &&
                      [[ist name] isEqualToString:@"GMT+0530"] &&
                      [ist isDaylightSavingTime] == 0);

        NSTimeZone *ist2 = [NSTimeZone timeZoneForSecondsFromGMT:19800];
        int eq_ok = (ist2 != nil && [ist2 secondsFromGMT] == 19800 &&
                     [ist2 isEqualToTimeZone:ist] &&
                     [[ist2 name] isEqualToString:@"GMT+0530"]);

        NSTimeZone *west = [NSTimeZone timeZoneWithName:@"GMT-0330"];
        int west_ok = (west != nil && [west secondsFromGMT] == -12600 &&
                       [[west name] isEqualToString:@"GMT-0330"] &&
                       [west isEqualToTimeZone:ist] == 0);

        NSTimeZone *colon = [NSTimeZone timeZoneWithName:@"UTC+05:30"];
        int colon_ok = (colon != nil && [colon secondsFromGMT] == 19800 &&
                        [colon isEqualToTimeZone:ist]);

        int bad_ok = ([NSTimeZone timeZoneWithName:@"Mars/Olympus"] == nil &&
                      [NSTimeZone timeZoneWithName:@"GMT+2500"] == nil &&
                      [NSTimeZone timeZoneWithName:@"GMT+0560"] == nil &&
                      [NSTimeZone timeZoneForSecondsFromGMT:999999] == nil);

        NSTimeZone *sys = [NSTimeZone systemTimeZone];
        NSTimeZone *loc = [NSTimeZone localTimeZone];
        int sys_ok = (sys != nil && loc != nil &&
                      [sys isEqualToTimeZone:sys] &&
                      [sys isEqualToTimeZone:loc]);

        if (utc_ok && ist_ok && eq_ok && west_ok && colon_ok && bad_ok && sys_ok)
            mb_pass("agent-h-timezone");
        else {
            mb_puts("dbg timezone utc=");
            mb_puts((char[]){ '0' + (int)(utc_ok != 0), 0 });
            mb_puts(" ist=");
            mb_puts((char[]){ '0' + (int)(ist_ok != 0), 0 });
            mb_puts(" eq=");
            mb_puts((char[]){ '0' + (int)(eq_ok != 0), 0 });
            mb_puts(" west=");
            mb_puts((char[]){ '0' + (int)(west_ok != 0), 0 });
            mb_puts(" colon=");
            mb_puts((char[]){ '0' + (int)(colon_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), 0 });
            mb_puts(" sys=");
            mb_puts((char[]){ '0' + (int)(sys_ok != 0), '\n', 0 });
            mb_fail("agent-h-timezone", 1);
        }
    }
    return 0;
}
