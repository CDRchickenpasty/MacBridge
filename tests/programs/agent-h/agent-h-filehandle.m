#import "foundation_io_test.h"
#include "../arm64_test.h"

static int fh_bytes_eq(NSData *d, const char *s, NSUInteger n) {
    if (!d || [d length] != n) return 0;
    const unsigned char *b = (const unsigned char *)[d bytes];
    if (!b) return 0;
    for (NSUInteger i = 0; i < n; i++)
        if (b[i] != (unsigned char)s[i]) return 0;
    return 1;
}

int main(void) {
    @autoreleasepool {
        const char *tmp_c = getenv("MB_AGENT_H_TMP");
        if (!tmp_c) mb_fail("agent-h-filehandle", 1);
        NSString *tmp = [NSString stringWithUTF8String:tmp_c];
        NSString *path = [NSString stringWithFormat:@"%@/agent-h-fh.bin", tmp];

        NSData *payload = [NSData dataWithBytes:"hello world" length:11];
        NSFileHandle *w = [NSFileHandle fileHandleForWritingAtPath:path];
        int write_ok = (w != nil && [w fileDescriptor] >= 0);
        if (write_ok) {
            [w writeData:payload];
            write_ok = ([w offsetInFile] == 11);
            [w closeFile];
            write_ok = write_ok && ([w fileDescriptor] < 0);
        }

        NSFileHandle *r = [NSFileHandle fileHandleForReadingAtPath:path];
        NSData *p1 = nil;
        int read_ok = (r != nil && [r fileDescriptor] >= 0);
        if (read_ok) {
            p1 = [r readDataOfLength:5];
            read_ok = (fh_bytes_eq(p1, "hello", 5) &&
                       [r offsetInFile] == 5);
        }
        if (read_ok) {
            [r seekToFileOffset:6];
            NSData *p2 = [r readDataToEndOfFile];
            read_ok = (fh_bytes_eq(p2, "world", 5) &&
                       [r offsetInFile] == 11);
            NSData *p3 = [r readDataOfLength:4];
            read_ok = read_ok && p3 != nil && [p3 length] == 0;
        }
        if (r) [r closeFile];

        NSString *missing = [NSString stringWithFormat:@"%@/agent-h-no-fh", tmp];
        NSFileHandle *m = [NSFileHandle fileHandleForReadingAtPath:missing];
        int miss_ok = (m == nil);

        if (write_ok && read_ok && miss_ok)
            mb_pass("agent-h-filehandle");
        else {
            mb_puts("dbg filehandle write=");
            mb_puts((char[]){ '0' + (int)(write_ok != 0), 0 });
            mb_puts(" read=");
            mb_puts((char[]){ '0' + (int)(read_ok != 0), 0 });
            mb_puts(" missing=");
            mb_puts((char[]){ '0' + (int)(miss_ok != 0), '\n', 0 });
            mb_fail("agent-h-filehandle", 1);
        }
    }
    return 0;
}
