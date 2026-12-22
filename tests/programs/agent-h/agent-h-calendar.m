#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSCalendar *cal = [NSCalendar currentCalendar];
        NSTimeZone *utc = [NSTimeZone timeZoneWithName:@"UTC"];
        int base_ok = (cal != nil && [cal timeZone] != nil && utc != nil);
        if (cal) [cal setTimeZone:utc];
        int tz_ok = (cal != nil && [cal timeZone] != nil &&
                     [[cal timeZone] secondsFromGMT] == 0);

        NSUInteger units = NSCalendarUnitYear | NSCalendarUnitMonth |
                           NSCalendarUnitDay | NSCalendarUnitHour |
                           NSCalendarUnitMinute | NSCalendarUnitSecond |
                           NSCalendarUnitWeekday;
        NSDate *d = [NSDate dateWithTimeIntervalSince1970:1700000000.0];
        NSDateComponents *c = [cal components:units fromDate:d];
        int comp_ok = (c != nil && [c year] == 2023 && [c month] == 11 &&
                       [c day] == 14 && [c hour] == 22 && [c minute] == 13 &&
                       [c second] == 20 && [c weekday] == 3);
        NSDate *d2 = [cal dateFromComponents:c];
        int back_ok = (d2 != nil && [d2 timeIntervalSince1970] == 1700000000.0);

        NSDateComponents *lc = [[NSDateComponents alloc] init];
        [lc setYear:2024];
        [lc setMonth:2];
        [lc setDay:29];
        [lc setHour:0];
        [lc setMinute:0];
        [lc setSecond:0];
        NSDate *ld = [cal dateFromComponents:lc];
        NSDateComponents *lc2 = ld ? [cal components:units fromDate:ld] : nil;
        int leap_ok = (ld != nil && lc2 != nil && [lc2 year] == 2024 &&
                       [lc2 month] == 2 && [lc2 day] == 29 &&
                       [lc2 hour] == 0 && [lc2 weekday] == 5);

        NSDateComponents *bad = [[NSDateComponents alloc] init];
        [bad setYear:2023];
        [bad setMonth:2];
        [bad setDay:29];
        int bad_ok = ([cal dateFromComponents:bad] == nil);
        NSDateComponents *bad2 = [[NSDateComponents alloc] init];
        [bad2 setYear:2024];
        [bad2 setMonth:13];
        [bad2 setDay:1];
        int bad2_ok = ([cal dateFromComponents:bad2] == nil);
        NSDateComponents *bad3 = [[NSDateComponents alloc] init];
        [bad3 setYear:2024];
        [bad3 setMonth:1];
        [bad3 setDay:1];
        [bad3 setHour:24];
        int bad3_ok = ([cal dateFromComponents:bad3] == nil);

        int id_ok = ([NSCalendar calendarWithIdentifier:@"gregorian"] != nil &&
                     [NSCalendar calendarWithIdentifier:@"buddhist"] == nil);

        [cal setTimeZone:[NSTimeZone timeZoneWithName:@"GMT+0530"]];
        NSDateComponents *c2 = [cal components:units fromDate:d];
        int offset_ok = (c2 != nil && [c2 year] == 2023 && [c2 month] == 11 &&
                         [c2 day] == 15 && [c2 hour] == 3 &&
                         [c2 minute] == 43 && [c2 second] == 20 &&
                         [c2 weekday] == 4);

        if (base_ok && tz_ok && comp_ok && back_ok && leap_ok && bad_ok &&
            bad2_ok && bad3_ok && id_ok && offset_ok)
            mb_pass("agent-h-calendar");
        else {
            mb_puts("dbg calendar base=");
            mb_puts((char[]){ '0' + (int)(base_ok != 0), 0 });
            mb_puts(" tz=");
            mb_puts((char[]){ '0' + (int)(tz_ok != 0), 0 });
            mb_puts(" comp=");
            mb_puts((char[]){ '0' + (int)(comp_ok != 0), 0 });
            mb_puts(" back=");
            mb_puts((char[]){ '0' + (int)(back_ok != 0), 0 });
            mb_puts(" leap=");
            mb_puts((char[]){ '0' + (int)(leap_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), 0 });
            mb_puts(" bad2=");
            mb_puts((char[]){ '0' + (int)(bad2_ok != 0), 0 });
            mb_puts(" bad3=");
            mb_puts((char[]){ '0' + (int)(bad3_ok != 0), 0 });
            mb_puts(" id=");
            mb_puts((char[]){ '0' + (int)(id_ok != 0), 0 });
            mb_puts(" offset=");
            mb_puts((char[]){ '0' + (int)(offset_ok != 0), '\n', 0 });
            mb_fail("agent-h-calendar", 1);
        }
    }
    return 0;
}
