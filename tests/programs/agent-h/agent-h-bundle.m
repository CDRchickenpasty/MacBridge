#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        const char *base_c = getenv("MB_BUNDLE_PATH");
        if (!base_c) mb_fail("agent-h-bundle", 1);
        NSString *base = [NSString stringWithUTF8String:base_c];
        NSBundle *b = [NSBundle mainBundle];
        NSBundle *b2 = [NSBundle mainBundle];
        NSString *bp = [b bundlePath];
        int path_ok = (b != nil && b == b2 && bp != nil &&
                       [bp isEqualToString:base]);

        NSString *res = [b pathForResource:@"agent-h-resource" ofType:@"txt"];
        NSString *expect = [NSString stringWithFormat:
            @"%@/Contents/Resources/agent-h-resource.txt", base];
        int res_ok = (res != nil && [res isEqualToString:expect]);
        NSData *rd = nil;
        if (res) rd = [NSData dataWithContentsOfFile:res];
        const unsigned char *rb = (const unsigned char *)[rd bytes];
        int bytes_ok = (rd != nil && [rd length] == 13 && rb != nil &&
                        rb[0] == 'r' && rb[12] == 'a');

        NSString *plain = [b pathForResource:@"plain" ofType:@"txt"];
        NSString *plain_expect = [NSString stringWithFormat:@"%@/plain.txt",
                                                           base];
        int plain_ok = (plain != nil &&
                        [plain isEqualToString:plain_expect]);

        NSString *missing = [b pathForResource:@"no-such-resource"
                                        ofType:@"txt"];
        int missing_ok = (missing == nil);

        NSURL *url = [NSURL fileURLWithPath:expect];
        int url_ok = (url != nil && [[url path] isEqualToString:expect] &&
                      [url isFileURL] == 1);

        if (path_ok && res_ok && bytes_ok && plain_ok && missing_ok && url_ok)
            mb_pass("agent-h-bundle");
        else {
            mb_puts("dbg bundle path=");
            mb_puts((char[]){ '0' + (int)(path_ok != 0), 0 });
            mb_puts(" res=");
            mb_puts((char[]){ '0' + (int)(res_ok != 0), 0 });
            mb_puts(" bytes=");
            mb_puts((char[]){ '0' + (int)(bytes_ok != 0), 0 });
            mb_puts(" plain=");
            mb_puts((char[]){ '0' + (int)(plain_ok != 0), 0 });
            mb_puts(" missing=");
            mb_puts((char[]){ '0' + (int)(missing_ok != 0), 0 });
            mb_puts(" url=");
            mb_puts((char[]){ '0' + (int)(url_ok != 0), '\n', 0 });
            mb_fail("agent-h-bundle", 1);
        }
    }
    return 0;
}
