#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSNumberFormatter *f = [[NSNumberFormatter alloc] init];
        [f setNumberStyle:NSNumberFormatterDecimalStyle];
        [f setLocale:[NSLocale localeWithLocaleIdentifier:@"en_US"]];
        [f setUsesGroupingSeparator:YES];
        [f setMinimumFractionDigits:2];
        [f setMaximumFractionDigits:2];
        NSNumber *v = [NSNumber numberWithDouble:1234.5];
        NSString *s = [f stringFromNumber:v];
        int us_ok = (s != nil && [s isEqualToString:@"1,234.50"] &&
                     [f minimumFractionDigits] == 2 &&
                     [f maximumFractionDigits] == 2 &&
                     [f usesGroupingSeparator] == 1);
        NSNumber *p = [f numberFromString:@"1,234.50"];
        int parse_ok = (p != nil && [p doubleValue] == 1234.5);

        [f setUsesGroupingSeparator:NO];
        NSString *s2 = [f stringFromNumber:v];
        int nogrp_ok = (s2 != nil && [s2 isEqualToString:@"1234.50"]);
        NSNumber *p2 = [f numberFromString:@"1234.50"];
        int parse2_ok = (p2 != nil && [p2 doubleValue] == 1234.5);

        [f setLocale:[NSLocale localeWithLocaleIdentifier:@"de_DE"]];
        [f setUsesGroupingSeparator:YES];
        NSString *s3 = [f stringFromNumber:v];
        NSNumber *p3 = [f numberFromString:@"1.234,50"];
        int de_ok = (s3 != nil && [s3 isEqualToString:@"1.234,50"] &&
                     p3 != nil && [p3 doubleValue] == 1234.5);

        [f setLocale:[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"]];
        [f setUsesGroupingSeparator:NO];
        [f setMinimumFractionDigits:0];
        [f setMaximumFractionDigits:0];
        NSNumber *r1 = [NSNumber numberWithDouble:1234.6];
        NSNumber *r2 = [NSNumber numberWithDouble:1234.4];
        NSString *s4 = [f stringFromNumber:r1];
        NSString *s5 = [f stringFromNumber:r2];
        int round_ok = (s4 != nil && [s4 isEqualToString:@"1235"] &&
                        s5 != nil && [s5 isEqualToString:@"1234"]);

        [f setMinimumFractionDigits:1];
        [f setMaximumFractionDigits:1];
        NSString *s6 = [f stringFromNumber:[NSNumber numberWithDouble:-12.5]];
        int neg_ok = (s6 != nil && [s6 isEqualToString:@"-12.5"]);

        [f setNumberStyle:NSNumberFormatterNoStyle];
        NSString *s7 = [f stringFromNumber:[NSNumber numberWithLongLong:42]];
        int nostyle_ok = (s7 != nil && [s7 isEqualToString:@"42"]);
        [f setNumberStyle:NSNumberFormatterPercentStyle];
        int pct_ok = ([f stringFromNumber:v] == nil);
        [f setNumberStyle:NSNumberFormatterDecimalStyle];

        int bad_ok = ([f numberFromString:@"12x"] == nil &&
                      [f numberFromString:@"abc"] == nil &&
                      [f numberFromString:@""] == nil &&
                      [f stringFromNumber:
                          [NSNumber numberWithDouble:9007199254740992.0]]
                          == nil);

        if (us_ok && parse_ok && nogrp_ok && parse2_ok && de_ok && round_ok &&
            neg_ok && nostyle_ok && pct_ok && bad_ok)
            mb_pass("agent-h-numberformatter");
        else {
            mb_puts("dbg numberformatter us=");
            mb_puts((char[]){ '0' + (int)(us_ok != 0), 0 });
            mb_puts(" parse=");
            mb_puts((char[]){ '0' + (int)(parse_ok != 0), 0 });
            mb_puts(" nogrp=");
            mb_puts((char[]){ '0' + (int)(nogrp_ok != 0), 0 });
            mb_puts(" parse2=");
            mb_puts((char[]){ '0' + (int)(parse2_ok != 0), 0 });
            mb_puts(" de=");
            mb_puts((char[]){ '0' + (int)(de_ok != 0), 0 });
            mb_puts(" round=");
            mb_puts((char[]){ '0' + (int)(round_ok != 0), 0 });
            mb_puts(" neg=");
            mb_puts((char[]){ '0' + (int)(neg_ok != 0), 0 });
            mb_puts(" nostyle=");
            mb_puts((char[]){ '0' + (int)(nostyle_ok != 0), 0 });
            mb_puts(" pct=");
            mb_puts((char[]){ '0' + (int)(pct_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), '\n', 0 });
            mb_fail("agent-h-numberformatter", 1);
        }
    }
    return 0;
}
