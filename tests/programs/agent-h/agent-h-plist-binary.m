#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSDate *stamp = [NSDate dateWithTimeIntervalSince1970:1700000000.0];
        NSDictionary *input = @{
            @"name": @"MacBridge",
            @"count": [NSNumber numberWithLongLong:-42],
            @"ok": [NSNumber numberWithBool:YES],
            @"ratio": [NSNumber numberWithDouble:2.25],
            @"when": stamp,
            @"items": @[@"a", @"b"],
            @"blob": [NSData dataWithBytes:"xyz" length:3]
        };

        NSError *err = nil;
        NSData *data = [NSPropertyListSerialization
            dataWithPropertyList:input
                          format:NSPropertyListBinaryFormat_v1_0
                         options:0
                           error:&err];
        const unsigned char *bytes = (const unsigned char *)[data bytes];
        int emit_ok = (data != nil && err == nil && [data length] > 40 &&
                       bytes != nil && bytes[0] == 'b' && bytes[1] == 'p' &&
                       bytes[2] == 'l' && bytes[3] == 'i' && bytes[4] == 's' &&
                       bytes[5] == 't' && bytes[6] == '0' && bytes[7] == '0');

        NSUInteger fmt = 0;
        NSError *perr = nil;
        id parsed = [NSPropertyListSerialization
            propertyListWithData:data
                         options:0
                          format:&fmt
                           error:&perr];
        int parse_ok = (parsed != nil && perr == nil &&
                        fmt == NSPropertyListBinaryFormat_v1_0 &&
                        [parsed isKindOfClass:[NSDictionary class]]);
        if (parse_ok) {
            NSDictionary *pd = (NSDictionary *)parsed;
            NSString *name = (NSString *)[pd objectForKey:@"name"];
            NSNumber *count = (NSNumber *)[pd objectForKey:@"count"];
            NSNumber *okv = (NSNumber *)[pd objectForKey:@"ok"];
            NSNumber *ratio = (NSNumber *)[pd objectForKey:@"ratio"];
            NSDate *when = (NSDate *)[pd objectForKey:@"when"];
            NSArray *items = (NSArray *)[pd objectForKey:@"items"];
            NSData *outblob = (NSData *)[pd objectForKey:@"blob"];
            const unsigned char *ob = (const unsigned char *)[outblob bytes];
            parse_ok = (name != nil && [name isEqualToString:@"MacBridge"] &&
                        count != nil && [count longLongValue] == -42 &&
                        okv != nil && [okv boolValue] == 1 &&
                        ratio != nil && [ratio doubleValue] == 2.25 &&
                        when != nil &&
                        [when isEqual:stamp] &&
                        items != nil && [items count] == 2 &&
                        [[items objectAtIndex:0] isEqualToString:@"a"] &&
                        outblob != nil && [outblob length] == 3 && ob != nil &&
                        ob[1] == 'y');
        }

        NSData *trunc = [NSData dataWithBytes:[data bytes]
                                      length:[data length] - 20];
        NSError *terr = nil;
        NSUInteger tfmt = 0;
        id tparsed = [NSPropertyListSerialization
            propertyListWithData:trunc
                         options:0
                          format:&tfmt
                           error:&terr];
        int trunc_ok = (tparsed == nil && terr != nil);

        if (emit_ok && parse_ok && trunc_ok)
            mb_pass("agent-h-plist-binary");
        else {
            mb_puts("dbg plist-binary emit=");
            mb_puts((char[]){ '0' + (int)(emit_ok != 0), 0 });
            mb_puts(" parse=");
            mb_puts((char[]){ '0' + (int)(parse_ok != 0), 0 });
            mb_puts(" trunc=");
            mb_puts((char[]){ '0' + (int)(trunc_ok != 0), '\n', 0 });
            mb_fail("agent-h-plist-binary", 1);
        }
    }
    return 0;
}
