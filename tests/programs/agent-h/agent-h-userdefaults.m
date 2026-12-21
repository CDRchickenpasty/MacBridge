#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        const char *dir_c = getenv("MB_USERDEFAULTS_DIR");
        if (!dir_c) mb_fail("agent-h-userdefaults", 1);
        NSString *dir = [NSString stringWithUTF8String:dir_c];
        NSString *path = [NSString stringWithFormat:@"%@/NSUserDefaults.plist",
                                                    dir];
        NSFileManager *fm = [NSFileManager defaultManager];
        NSError *rm_err = nil;
        (void)[fm removeItemAtPath:path error:&rm_err];

        NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
        NSUserDefaults *d2 = [NSUserDefaults standardUserDefaults];
        int single_ok = (d != nil && d == d2);

        [d setObject:@"value" forKey:@"k"];
        int str_ok = ([[d stringForKey:@"k"] isEqualToString:@"value"] &&
                      [[d objectForKey:@"k"] isEqualToString:@"value"]);
        [d setObject:[NSNumber numberWithLongLong:42] forKey:@"n"];
        int int_ok = ([d integerForKey:@"n"] == 42);
        [d setObject:[NSNumber numberWithBool:YES] forKey:@"b"];
        int bool_ok = ([d boolForKey:@"b"] == 1);
        [d setObject:[NSNumber numberWithDouble:2.5] forKey:@"f"];
        int dbl_ok = ([d doubleForKey:@"f"] == 2.5);

        NSDictionary *reg = @{
            @"fallback": @"def",
            @"regint": [NSNumber numberWithLongLong:9]
        };
        [d registerDefaults:reg];
        int reg_ok = ([[d stringForKey:@"fallback"] isEqualToString:@"def"] &&
                      [d integerForKey:@"regint"] == 9);
        [d setObject:@"override" forKey:@"fallback"];
        int override_ok = ([[d objectForKey:@"fallback"]
                            isEqualToString:@"override"]);
        [d removeObjectForKey:@"fallback"];
        int fall_again = ([[d objectForKey:@"fallback"]
                           isEqualToString:@"def"]);
        [d removeObjectForKey:@"k"];
        int remove_ok = ([d objectForKey:@"k"] == nil);

        [d setObject:@"persist" forKey:@"persist"];
        BOOL sync = [d synchronize];
        int sync_ok = (sync && [fm fileExistsAtPath:path]);

        NSData *fileData = [NSData dataWithContentsOfFile:path];
        NSError *perr = nil;
        NSUInteger fmt = 0;
        id parsed = [NSPropertyListSerialization
            propertyListWithData:fileData
                         options:0
                          format:&fmt
                           error:&perr];
        int persist_ok = (parsed != nil && perr == nil &&
                          [parsed isKindOfClass:[NSDictionary class]]);
        if (persist_ok) {
            NSDictionary *pd = (NSDictionary *)parsed;
            NSString *persist = (NSString *)[pd objectForKey:@"persist"];
            persist_ok = (persist != nil &&
                          [persist isEqualToString:@"persist"] &&
                          fmt == NSPropertyListXMLFormat_v1_0);
        }

        if (single_ok && str_ok && int_ok && bool_ok && dbl_ok && reg_ok &&
            override_ok && fall_again && remove_ok && sync_ok && persist_ok)
            mb_pass("agent-h-userdefaults");
        else {
            mb_puts("dbg userdefaults single=");
            mb_puts((char[]){ '0' + (int)(single_ok != 0), 0 });
            mb_puts(" str=");
            mb_puts((char[]){ '0' + (int)(str_ok != 0), 0 });
            mb_puts(" int=");
            mb_puts((char[]){ '0' + (int)(int_ok != 0), 0 });
            mb_puts(" bool=");
            mb_puts((char[]){ '0' + (int)(bool_ok != 0), 0 });
            mb_puts(" dbl=");
            mb_puts((char[]){ '0' + (int)(dbl_ok != 0), 0 });
            mb_puts(" reg=");
            mb_puts((char[]){ '0' + (int)(reg_ok != 0), 0 });
            mb_puts(" over=");
            mb_puts((char[]){ '0' + (int)(override_ok != 0), 0 });
            mb_puts(" fall=");
            mb_puts((char[]){ '0' + (int)(fall_again != 0), 0 });
            mb_puts(" remove=");
            mb_puts((char[]){ '0' + (int)(remove_ok != 0), 0 });
            mb_puts(" sync=");
            mb_puts((char[]){ '0' + (int)(sync_ok != 0), 0 });
            mb_puts(" persist=");
            mb_puts((char[]){ '0' + (int)(persist_ok != 0), '\n', 0 });
            mb_fail("agent-h-userdefaults", 1);
        }
    }
    return 0;
}
