#import "foundation_io_test.h"
#include "../arm64_test.h"

static int lproj_bytes_eq(NSData *d, const char *s, NSUInteger n) {
    if (!d || [d length] != n) return 0;
    const unsigned char *b = (const unsigned char *)[d bytes];
    if (!b) return 0;
    for (NSUInteger i = 0; i < n; i++)
        if (b[i] != (unsigned char)s[i]) return 0;
    return 1;
}

int main(void) {
    @autoreleasepool {
        const char *base_c = getenv("MB_BUNDLE_PATH");
        if (!base_c) mb_fail("agent-h-bundle-lproj", 1);
        NSString *base = [NSString stringWithUTF8String:base_c];
        NSBundle *b = [NSBundle mainBundle];

        NSString *loc = [b pathForResource:@"agent-h-loc" ofType:@"txt"];
        NSString *loc_exp = [NSString stringWithFormat:
            @"%@/Contents/Resources/en.lproj/agent-h-loc.txt", base];
        int loc_ok = (loc != nil && [loc isEqualToString:loc_exp]);
        NSData *ld = loc ? [NSData dataWithContentsOfFile:loc] : nil;
        int loc_data_ok = lproj_bytes_eq(ld, "localized-data", 14);

        NSString *plain = [b pathForResource:@"agent-h-plain" ofType:@"txt"];
        NSString *plain_exp = [NSString stringWithFormat:
            @"%@/Contents/Resources/agent-h-plain.txt", base];
        int plain_ok = (plain != nil && [plain isEqualToString:plain_exp]);
        NSData *pd = plain ? [NSData dataWithContentsOfFile:plain] : nil;
        int plain_data_ok = lproj_bytes_eq(pd, "plain-only", 10);

        NSString *sub = [b pathForResource:@"agent-h-sub"
                                    ofType:@"txt"
                               inDirectory:@"sub"];
        NSString *sub_exp = [NSString stringWithFormat:
            @"%@/Contents/Resources/sub/agent-h-sub.txt", base];
        int sub_ok = (sub != nil && [sub isEqualToString:sub_exp]);
        NSData *sd = sub ? [NSData dataWithContentsOfFile:sub] : nil;
        int sub_data_ok = lproj_bytes_eq(sd, "sub-data", 8);

        NSString *subloc = [b pathForResource:@"agent-h-subloc"
                                       ofType:@"txt"
                                  inDirectory:@"sub"];
        NSString *subloc_exp = [NSString stringWithFormat:
            @"%@/Contents/Resources/sub/en.lproj/agent-h-subloc.txt", base];
        int subloc_ok = (subloc != nil &&
                         [subloc isEqualToString:subloc_exp]);
        NSData *sld = subloc ? [NSData dataWithContentsOfFile:subloc] : nil;
        int subloc_data_ok = lproj_bytes_eq(sld, "sublocalized-data", 17);

        NSString *none = [b pathForResource:@"agent-h-sub" ofType:@"txt"];
        int dir_nil_ok = (none == nil);
        NSString *missing = [b pathForResource:@"no-such-lproj"
                                        ofType:@"txt"
                                   inDirectory:@"sub"];
        int missing_ok = (missing == nil);
        NSString *dotdot = [b pathForResource:@"agent-h-sub"
                                       ofType:@"txt"
                                  inDirectory:@"../Resources"];
        int dotdot_ok = (dotdot == nil);
        NSString *absdir = [b pathForResource:@"agent-h-sub"
                                       ofType:@"txt"
                                  inDirectory:@"/sub"];
        int abs_ok = (absdir == nil);

        if (loc_ok && loc_data_ok && plain_ok && plain_data_ok && sub_ok &&
            sub_data_ok && subloc_ok && subloc_data_ok && dir_nil_ok &&
            missing_ok && dotdot_ok && abs_ok)
            mb_pass("agent-h-bundle-lproj");
        else {
            mb_puts("dbg bundle-lproj loc=");
            mb_puts((char[]){ '0' + (int)(loc_ok != 0), 0 });
            mb_puts(" locdata=");
            mb_puts((char[]){ '0' + (int)(loc_data_ok != 0), 0 });
            mb_puts(" plain=");
            mb_puts((char[]){ '0' + (int)(plain_ok != 0), 0 });
            mb_puts(" plaindata=");
            mb_puts((char[]){ '0' + (int)(plain_data_ok != 0), 0 });
            mb_puts(" sub=");
            mb_puts((char[]){ '0' + (int)(sub_ok != 0), 0 });
            mb_puts(" subdata=");
            mb_puts((char[]){ '0' + (int)(sub_data_ok != 0), 0 });
            mb_puts(" subloc=");
            mb_puts((char[]){ '0' + (int)(subloc_ok != 0), 0 });
            mb_puts(" sublocdata=");
            mb_puts((char[]){ '0' + (int)(subloc_data_ok != 0), 0 });
            mb_puts(" dirnil=");
            mb_puts((char[]){ '0' + (int)(dir_nil_ok != 0), 0 });
            mb_puts(" missing=");
            mb_puts((char[]){ '0' + (int)(missing_ok != 0), 0 });
            mb_puts(" dotdot=");
            mb_puts((char[]){ '0' + (int)(dotdot_ok != 0), 0 });
            mb_puts(" abs=");
            mb_puts((char[]){ '0' + (int)(abs_ok != 0), '\n', 0 });
            mb_fail("agent-h-bundle-lproj", 1);
        }
    }
    return 0;
}
