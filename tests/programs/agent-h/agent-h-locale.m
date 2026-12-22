#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSLocale *us = [NSLocale localeWithLocaleIdentifier:@"en_US"];
        int us_ok = (us != nil &&
                     [[us localeIdentifier] isEqualToString:@"en_US"] &&
                     [[us objectForKey:@"NSLocaleLanguageCode"]
                         isEqualToString:@"en"] &&
                     [[us objectForKey:@"NSLocaleCountryCode"]
                         isEqualToString:@"US"] &&
                     [[us objectForKey:@"NSLocaleDecimalSeparator"]
                         isEqualToString:@"."] &&
                     [[us objectForKey:@"NSLocaleGroupingSeparator"]
                         isEqualToString:@","] &&
                     [[us objectForKey:@"NSLocaleCurrencyCode"]
                         isEqualToString:@"USD"]);

        NSLocale *posix = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        int posix_ok = (posix != nil &&
                        [[posix localeIdentifier]
                            isEqualToString:@"en_US_POSIX"] &&
                        [[posix objectForKey:@"NSLocaleDecimalSeparator"]
                            isEqualToString:@"."]);

        NSLocale *de = [NSLocale localeWithLocaleIdentifier:@"de_DE"];
        int de_ok = (de != nil &&
                     [[de objectForKey:@"NSLocaleDecimalSeparator"]
                         isEqualToString:@","] &&
                     [[de objectForKey:@"NSLocaleGroupingSeparator"]
                         isEqualToString:@"."] &&
                     [[de objectForKey:@"NSLocaleLanguageCode"]
                         isEqualToString:@"de"] &&
                     [[de objectForKey:@"NSLocaleCountryCode"]
                         isEqualToString:@"DE"]);

        NSLocale *gb = [NSLocale localeWithLocaleIdentifier:@"en_GB"];
        int gb_ok = (gb != nil &&
                     [[gb objectForKey:@"NSLocaleCountryCode"]
                         isEqualToString:@"GB"]);

        NSLocale *xx = [NSLocale localeWithLocaleIdentifier:@"xx_YY"];
        int fallback_ok = (xx != nil &&
                           [[xx localeIdentifier] isEqualToString:@"xx_YY"] &&
                           [[xx objectForKey:@"NSLocaleLanguageCode"]
                               isEqualToString:@"xx"] &&
                           [[xx objectForKey:@"NSLocaleCountryCode"]
                               isEqualToString:@"YY"] &&
                           [[xx objectForKey:@"NSLocaleDecimalSeparator"]
                               isEqualToString:@"."] &&
                           [xx objectForKey:@"NoSuchLocaleKey"] == nil);

        NSLocale *cur = [NSLocale currentLocale];
        int current_ok = (cur != nil && [cur localeIdentifier] != nil);
        NSLocale *bad = [NSLocale localeWithLocaleIdentifier:@"bad id"];
        int bad_ok = (bad == nil);

        if (us_ok && posix_ok && de_ok && gb_ok && fallback_ok && current_ok &&
            bad_ok)
            mb_pass("agent-h-locale");
        else {
            mb_puts("dbg locale us=");
            mb_puts((char[]){ '0' + (int)(us_ok != 0), 0 });
            mb_puts(" posix=");
            mb_puts((char[]){ '0' + (int)(posix_ok != 0), 0 });
            mb_puts(" de=");
            mb_puts((char[]){ '0' + (int)(de_ok != 0), 0 });
            mb_puts(" gb=");
            mb_puts((char[]){ '0' + (int)(gb_ok != 0), 0 });
            mb_puts(" fallback=");
            mb_puts((char[]){ '0' + (int)(fallback_ok != 0), 0 });
            mb_puts(" current=");
            mb_puts((char[]){ '0' + (int)(current_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), '\n', 0 });
            mb_fail("agent-h-locale", 1);
        }
    }
    return 0;
}
