#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        const char *base_c = getenv("MB_AGENT_H_TMP");
        if (!base_c) mb_fail("agent-h-file-ops", 1);
        NSString *base = [NSString stringWithUTF8String:base_c];
        if (!base) mb_fail("agent-h-file-ops", 2);
        NSFileManager *fm = [NSFileManager defaultManager];
        NSFileManager *fm2 = [NSFileManager defaultManager];
        int mgr_ok = (fm != nil && fm == fm2);

        NSString *work = [NSString stringWithFormat:@"%@/work", base];
        NSString *nested = [NSString stringWithFormat:@"%@/a/b", work];
        NSError *err = nil;
        (void)[fm removeItemAtPath:work error:&err];
        err = nil;
        BOOL made = [fm createDirectoryAtPath:nested
                  withIntermediateDirectories:YES
                                   attributes:nil
                                        error:&err];
        int dir_ok = (made && err == nil && [fm fileExistsAtPath:nested] &&
                      [fm fileExistsAtPath:work]);

        NSString *file1 = [NSString stringWithFormat:@"%@/data.txt", nested];
        NSString *file2 = [NSString stringWithFormat:@"%@/a.txt", nested];
        NSData *d1 = [NSData dataWithBytes:"hello-file" length:10];
        NSData *d2 = [NSData dataWithBytes:"second" length:6];
        err = nil;
        BOOL w1 = [d1 writeToFile:file1 atomically:YES];
        BOOL w2 = [d2 writeToFile:file2 atomically:NO];
        int write_ok = (w1 && w2 && [fm fileExistsAtPath:file1] &&
                        [fm fileExistsAtPath:file2]);

        NSData *back = [NSData dataWithContentsOfFile:file1];
        const unsigned char *bb = (const unsigned char *)[back bytes];
        int read_ok = (back != nil && [back length] == 10 && bb != nil &&
                       bb[0] == 'h' && bb[9] == 'e');

        err = nil;
        NSArray *items = [fm contentsOfDirectoryAtPath:nested error:&err];
        int list_ok = (items != nil && [items count] == 2 && err == nil);
        if (list_ok) {
            NSString *first = [items objectAtIndex:0];
            NSString *second = [items objectAtIndex:1];
            list_ok = ([first isEqualToString:@"a.txt"] &&
                       [second isEqualToString:@"data.txt"]);
        }

        err = nil;
        BOOL removed = [fm removeItemAtPath:work error:&err];
        int remove_ok = (removed && err == nil &&
                         ![fm fileExistsAtPath:work] &&
                         ![fm fileExistsAtPath:nested]);

        NSString *missing = [NSString stringWithFormat:@"%@/missing", base];
        err = nil;
        BOOL removed_missing = [fm removeItemAtPath:missing error:&err];
        int err_ok = (!removed_missing && err != nil);

        if (mgr_ok && dir_ok && write_ok && read_ok && list_ok &&
            remove_ok && err_ok)
            mb_pass("agent-h-file-ops");
        else {
            mb_puts("dbg file-ops mgr=");
            mb_puts((char[]){ '0' + (int)(mgr_ok != 0), 0 });
            mb_puts(" dir=");
            mb_puts((char[]){ '0' + (int)(dir_ok != 0), 0 });
            mb_puts(" write=");
            mb_puts((char[]){ '0' + (int)(write_ok != 0), 0 });
            mb_puts(" read=");
            mb_puts((char[]){ '0' + (int)(read_ok != 0), 0 });
            mb_puts(" list=");
            mb_puts((char[]){ '0' + (int)(list_ok != 0), 0 });
            mb_puts(" remove=");
            mb_puts((char[]){ '0' + (int)(remove_ok != 0), 0 });
            mb_puts(" err=");
            mb_puts((char[]){ '0' + (int)(err_ok != 0), '\n', 0 });
            mb_fail("agent-h-file-ops", 1);
        }
    }
    return 0;
}
