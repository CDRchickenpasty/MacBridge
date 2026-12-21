#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSData *blob = [NSData dataWithBytes:"xyz" length:3];
        NSDictionary *input = @{
            @"name": @"MacBridge",
            @"count": [NSNumber numberWithLongLong:7],
            @"enabled": [NSNumber numberWithBool:YES],
            @"ratio": [NSNumber numberWithDouble:1.5],
            @"items": @[@"a", @"b"],
            @"blob": blob
        };

        NSError *err = nil;
        NSData *data = [NSPropertyListSerialization
            dataWithPropertyList:input
                          format:NSPropertyListXMLFormat_v1_0
                         options:0
                           error:&err];
        const unsigned char *bytes = (const unsigned char *)[data bytes];
        int emit_ok = (data != nil && err == nil && [data length] > 16 &&
                       bytes != nil && bytes[0] == '<' && bytes[1] == '?');

        NSUInteger fmt = 0;
        NSError *perr = nil;
        id parsed = [NSPropertyListSerialization
            propertyListWithData:data
                         options:0
                          format:&fmt
                           error:&perr];
        int parse_ok = (parsed != nil && perr == nil &&
                        fmt == NSPropertyListXMLFormat_v1_0 &&
                        [parsed isKindOfClass:[NSDictionary class]]);
        if (parse_ok) {
            NSDictionary *pd = (NSDictionary *)parsed;
            NSString *name = (NSString *)[pd objectForKey:@"name"];
            NSNumber *count = (NSNumber *)[pd objectForKey:@"count"];
            NSNumber *enabled = (NSNumber *)[pd objectForKey:@"enabled"];
            NSNumber *ratio = (NSNumber *)[pd objectForKey:@"ratio"];
            NSArray *items = (NSArray *)[pd objectForKey:@"items"];
            NSData *outblob = (NSData *)[pd objectForKey:@"blob"];
            const unsigned char *ob = (const unsigned char *)[outblob bytes];
            parse_ok = (name != nil && [name isEqualToString:@"MacBridge"] &&
                        count != nil && [count longLongValue] == 7 &&
                        enabled != nil && [enabled boolValue] == 1 &&
                        ratio != nil && [ratio doubleValue] == 1.5 &&
                        items != nil && [items count] == 2 &&
                        [[items objectAtIndex:1] isEqualToString:@"b"] &&
                        outblob != nil && [outblob length] == 3 && ob != nil &&
                        ob[0] == 'x' && ob[2] == 'z');
        }

        static const char badxml[] =
            "<plist><dict><key>x</key></dict></plist>";
        NSData *bad = [NSData dataWithBytes:badxml length:sizeof(badxml) - 1];
        NSError *berr = nil;
        NSUInteger bfmt = 0;
        id badparsed = [NSPropertyListSerialization
            propertyListWithData:bad
                         options:0
                          format:&bfmt
                           error:&berr];
        int bad_ok = (badparsed == nil && berr != nil);

        int valid_ok = ([NSPropertyListSerialization propertyList:input
                                                isValidForFormat:NSPropertyListXMLFormat_v1_0] &&
                        ![NSPropertyListSerialization propertyList:input
                                                isValidForFormat:1234]);

        if (emit_ok && parse_ok && bad_ok && valid_ok)
            mb_pass("agent-h-plist-xml");
        else {
            mb_puts("dbg plist-xml emit=");
            mb_puts((char[]){ '0' + (int)(emit_ok != 0), 0 });
            mb_puts(" parse=");
            mb_puts((char[]){ '0' + (int)(parse_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), 0 });
            mb_puts(" valid=");
            mb_puts((char[]){ '0' + (int)(valid_ok != 0), '\n', 0 });
            mb_fail("agent-h-plist-xml", 1);
        }
    }
    return 0;
}
