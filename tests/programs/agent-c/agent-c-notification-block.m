#import "objc_test.h"
#include "../arm64_test.h"

/* Block-based notification observations (addObserverForName:object:queue:
 * usingBlock: with the returned token and removeObserver:token) and
 * NSNotificationQueue synchronous enqueue. */

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        NSNotificationCenter *c = [NSNotificationCenter defaultCenter];
        __block int hits = 0;
        __block int name_ok = 0;
        id token = [c addObserverForName:@"Blk"
                                  object:nil
                                   queue:nil
                              usingBlock:^(NSNotification *note) {
            hits = hits + 1;
            name_ok = [[note name] isEqualToString:@"Blk"];
        }];
        if (!token) FAIL(1);
        if (hits != 0) FAIL(2);

        [c postNotificationName:@"Blk" object:nil];
        if (hits != 1) FAIL(3);
        if (name_ok != 1) FAIL(4);

        [c postNotificationName:@"Other" object:nil];
        if (hits != 1) FAIL(5);

        [c removeObserver:token];
        [c postNotificationName:@"Blk" object:nil];
        if (hits != 1) FAIL(6);

        /* NSNotificationQueue posts synchronously on the posting thread */
        __block int qhits = 0;
        id qtoken = [c addObserverForName:@"Q"
                                   object:nil
                                    queue:nil
                               usingBlock:^(NSNotification *note) {
            (void)note;
            qhits = qhits + 1;
        }];
        if (!qtoken) FAIL(7);
        NSNotificationQueue *q = [NSNotificationQueue defaultQueue];
        if (!q) FAIL(8);
        NSNotification *qn = [NSNotification notificationWithName:@"Q"
                                                           object:nil
                                                         userInfo:nil];
        if (!qn) FAIL(9);
        [q enqueueNotification:qn
                   postingStyle:0
                   coalesceMask:0
                       forModes:nil];
        if (qhits != 1) FAIL(10);
        [c removeObserver:qtoken];
        [q enqueueNotification:qn
                   postingStyle:0
                   coalesceMask:0
                       forModes:nil];
        if (qhits != 1) FAIL(11);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-notification-block\n");
    else
        mb_fail("objc-notification-block", fail ? fail : 99);
    return 0;
}
