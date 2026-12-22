#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSDateFormatter *f = [[NSDateFormatter alloc] init];
        [f setLocale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]];
        [f setTimeZone:[NSTimeZone timeZoneWithName:@"UTC"]];
        int props_ok = (f != nil && [f locale] != nil && [f timeZone] != nil &&
                        [f calendar] != nil);

        [f setDateFormat:@"yyyy-MM-dd HH:mm:ss"];
        int pat_ok = ([[f dateFormat] isEqualToString:@"yyyy-MM-dd HH:mm:ss"]);
        NSDate *d = [NSDate dateWithTimeIntervalSince1970:1700000000.0];
        NSString *s = [f stringFromDate:d];
        int fmt_ok = (s != nil && [s isEqualToString:@"2023-11-14 22:13:20"]);
        NSDate *p = [f dateFromString:s];
        int parse_ok = (p != nil &&
                        [p timeIntervalSince1970] == 1700000000.0);

        [f setDateFormat:@"MMM d, yyyy"];
        NSString *s2 = [f stringFromDate:d];
        NSDate *p2 = [f dateFromString:@"Nov 14, 2023"];
        int named_ok = (s2 != nil && [s2 isEqualToString:@"Nov 14, 2023"] &&
                        p2 != nil && [f stringFromDate:p2] != nil &&
                        [[f stringFromDate:p2] isEqualToString:@"Nov 14, 2023"]);

        [f setDateFormat:@"yyyy-MM-dd HH:mm:ss.SSS"];
        NSDate *d3 = [NSDate dateWithTimeIntervalSince1970:1700000000.25];
        NSString *s3 = [f stringFromDate:d3];
        NSDate *p3 = [f dateFromString:@"2023-11-14 22:13:20.250"];
        int frac_ok = (s3 != nil &&
                       [s3 isEqualToString:@"2023-11-14 22:13:20.250"] &&
                       p3 != nil && [p3 timeIntervalSince1970] == 1700000000.25);

        [f setDateFormat:@"yyyy/MM/dd 'at' HH:mm"];
        NSDate *p4 = [f dateFromString:@"2024/02/29 at 12:34"];
        int lit_ok = (p4 != nil &&
                      [[f stringFromDate:p4]
                          isEqualToString:@"2024/02/29 at 12:34"]);

        [f setDateFormat:@"yyyy-MM-dd HH:mm:ss z"];
        NSString *s5 = [f stringFromDate:d];
        int tzname_ok = (s5 != nil && [s5 isEqualToString:
            @"2023-11-14 22:13:20 GMT"]);

        [f setTimeZone:[NSTimeZone timeZoneWithName:@"GMT+0530"]];
        [f setDateFormat:@"yyyy-MM-dd HH:mm:ss"];
        NSString *s6 = [f stringFromDate:d];
        NSDate *p6 = [f dateFromString:@"2023-11-15 03:43:20"];
        int tz_ok = (s6 != nil &&
                     [s6 isEqualToString:@"2023-11-15 03:43:20"] &&
                     p6 != nil && [p6 timeIntervalSince1970] == 1700000000.0);

        [f setTimeZone:[NSTimeZone timeZoneWithName:@"UTC"]];
        [f setDateFormat:@"yyyy-MM-dd HH:mm:ss Z"];
        NSString *s7 = [f stringFromDate:d];
        int z_ok = (s7 != nil &&
                    [s7 isEqualToString:@"2023-11-14 22:13:20 +0000"]);

        [f setDateFormat:@"yyyy-QQ"];
        int bad_ok = ([f stringFromDate:d] == nil &&
                      [f dateFromString:@"2023-01"] == nil);
        [f setDateFormat:@"yyyy-MM-dd"];
        int trailing_ok = ([f dateFromString:@"2024-01-01x"] == nil &&
                           [f dateFromString:@"2024-02-30"] == nil);

        if (props_ok && pat_ok && fmt_ok && parse_ok && named_ok && frac_ok &&
            lit_ok && tzname_ok && tz_ok && z_ok && bad_ok && trailing_ok)
            mb_pass("agent-h-dateformatter");
        else {
            mb_puts("dbg dateformatter props=");
            mb_puts((char[]){ '0' + (int)(props_ok != 0), 0 });
            mb_puts(" pat=");
            mb_puts((char[]){ '0' + (int)(pat_ok != 0), 0 });
            mb_puts(" fmt=");
            mb_puts((char[]){ '0' + (int)(fmt_ok != 0), 0 });
            mb_puts(" parse=");
            mb_puts((char[]){ '0' + (int)(parse_ok != 0), 0 });
            mb_puts(" named=");
            mb_puts((char[]){ '0' + (int)(named_ok != 0), 0 });
            mb_puts(" frac=");
            mb_puts((char[]){ '0' + (int)(frac_ok != 0), 0 });
            mb_puts(" lit=");
            mb_puts((char[]){ '0' + (int)(lit_ok != 0), 0 });
            mb_puts(" tzname=");
            mb_puts((char[]){ '0' + (int)(tzname_ok != 0), 0 });
            mb_puts(" tz=");
            mb_puts((char[]){ '0' + (int)(tz_ok != 0), 0 });
            mb_puts(" z=");
            mb_puts((char[]){ '0' + (int)(z_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), 0 });
            mb_puts(" trailing=");
            mb_puts((char[]){ '0' + (int)(trailing_ok != 0), '\n', 0 });
            mb_fail("agent-h-dateformatter", 1);
        }
    }
    return 0;
}
