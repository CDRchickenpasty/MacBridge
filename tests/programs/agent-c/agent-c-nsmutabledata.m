#import "objc_test.h"
#include "../arm64_test.h"

/* NSMutableData (DC4.4): dataWithLength: / dataWithCapacity: /
 * dataWithBytes:length: on the NSMutableData class, mutableBytes,
 * appendBytes:length:, appendData:, setLength: growing (zero-filled) and
 * shrinking, byte access through the inherited NSData length/bytes/isEqual:,
 * and buffer growth across appends. */

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        NSMutableData *d = [NSMutableData dataWithLength:4];
        if (!d) FAIL(1);
        if (![d isKindOfClass:[NSMutableData class]]) FAIL(2);
        if (![d isKindOfClass:[NSData class]]) FAIL(3);
        if ([d length] != 4) FAIL(4);
        const unsigned char *b = (const unsigned char *)[d bytes];
        if (!b) FAIL(5);
        else if (b[0] != 0 || b[3] != 0) FAIL(6);

        unsigned char *mb = (unsigned char *)[d mutableBytes];
        if (!mb) FAIL(7);
        else {
            mb[0] = 'A';
            mb[1] = 'B';
        }
        b = (const unsigned char *)[d bytes];
        if (!b || b[0] != 'A' || b[1] != 'B') FAIL(8);

        [d appendBytes:"CD" length:2];
        if ([d length] != 6) FAIL(9);
        b = (const unsigned char *)[d bytes];
        if (!b || b[2] != 0 || b[4] != 'C' || b[5] != 'D') FAIL(10);

        NSData *more = [NSData dataWithBytes:"EF" length:2];
        [d appendData:more];
        if ([d length] != 8) FAIL(11);
        b = (const unsigned char *)[d bytes];
        if (!b || b[0] != 'A' || b[5] != 'D' || b[6] != 'E' || b[7] != 'F')
            FAIL(12);

        [d setLength:12];
        if ([d length] != 12) FAIL(13);
        b = (const unsigned char *)[d bytes];
        if (!b || b[0] != 'A' || b[7] != 'F' || b[8] != 0 || b[11] != 0)
            FAIL(14);

        [d setLength:3];
        if ([d length] != 3) FAIL(15);
        b = (const unsigned char *)[d bytes];
        if (!b || b[0] != 'A' || b[1] != 'B' || b[2] != 0) FAIL(16);

        NSMutableData *cap = [NSMutableData dataWithCapacity:16];
        if (!cap) FAIL(17);
        else {
            if ([cap length] != 0) FAIL(18);
            if (![cap isKindOfClass:[NSMutableData class]]) FAIL(19);
            if (![cap mutableBytes]) FAIL(20);
        }

        NSMutableData *from = [NSMutableData dataWithBytes:"xyz" length:3];
        if (!from) FAIL(21);
        else {
            if ([from length] != 3) FAIL(22);
            if (![from isKindOfClass:[NSMutableData class]]) FAIL(23);
            const unsigned char *fb = (const unsigned char *)[from bytes];
            if (!fb || fb[0] != 'x' || fb[2] != 'z') FAIL(24);
            NSData *same = [NSData dataWithBytes:"xyz" length:3];
            if (![from isEqual:same]) FAIL(25);
        }

        /* growth across multiple appends keeps the previous contents */
        NSMutableData *g = [NSMutableData dataWithLength:0];
        if (!g) FAIL(26);
        else {
            unsigned char buf[20];
            for (int i = 0; i < 20; i++) buf[i] = (unsigned char)(i + 1);
            [g appendBytes:buf length:5];
            [g appendBytes:buf + 5 length:15];
            if ([g length] != 20) FAIL(27);
            const unsigned char *gb = (const unsigned char *)[g bytes];
            int good = gb != 0;
            if (gb)
                for (int i = 0; i < 20; i++)
                    if (gb[i] != (unsigned char)(i + 1)) good = 0;
            if (!good) FAIL(28);
        }
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-nsmutabledata\n");
    else
        mb_fail("objc-nsmutabledata", fail ? fail : 99);
    return 0;
}
