#import "objc_test.h"
#include "../arm64_test.h"

/* NSFastEnumeration: for (id x in coll) drives
 * countByEnumeratingWithState:objects:count: on NSArray/NSMutableArray and
 * NSDictionary (keys); batches are copied into the guest arena. */

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        NSNumber *n1 = [NSNumber numberWithInt:11];
        NSNumber *n2 = [NSNumber numberWithInt:22];
        NSNumber *n3 = [NSNumber numberWithInt:33];
        NSArray *arr = [NSArray arrayWithObjects:n1, n2, n3, nil];
        int sum = 0, count = 0;
        for (NSNumber *x in arr) {
            sum += [x intValue];
            count++;
        }
        if (count != 3 || sum != 66) FAIL(1);

        NSMutableArray *marr = [NSMutableArray array];
        [marr addObject:n1];
        [marr addObject:n2];
        int msum = 0, mcount = 0;
        for (id x in marr) {
            msum += [(NSNumber *)x intValue];
            mcount++;
        }
        if (mcount != 2 || msum != 33) FAIL(2);

        NSMutableDictionary *d = [NSMutableDictionary dictionary];
        [d setObject:n1 forKey:@"a"];
        [d setObject:n2 forKey:@"b"];
        int kcount = 0, keysOk = 0;
        for (NSString *k in d) {
            kcount++;
            if ([k isEqualToString:@"a"] || [k isEqualToString:@"b"])
                keysOk++;
        }
        if (kcount != 2 || keysOk != 2) FAIL(3);

        NSArray *empty = [NSArray array];
        int ec = 0;
        for (id x in empty) {
            (void)x;
            ec++;
        }
        if (ec != 0) FAIL(4);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-fastenum\n");
    else
        mb_fail("objc-fastenum", fail ? fail : 99);
    return 0;
}
