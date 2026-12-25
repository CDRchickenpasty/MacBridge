#import "objc_test.h"
#include "../arm64_test.h"

/* NSNotificationQueue and queued block observers (DC4.6): posting styles
 * PostNow (synchronous), PostASAP / PostWhenIdle (pending until the main
 * dispatch queue is pumped), coalescing OnName (mask 1) and OnSender/
 * name+object (mask 2), dequeueNotificationsMatching:coalesceMask:,
 * -enqueueNotification:, and addObserverForName:object:queue:usingBlock:
 * with the main dispatch queue (delivery deferred until the pump). */

#define NSPostWhenIdle 1UL
#define NSPostASAP 2UL
#define NSPostNow 3UL
#define CoalesceOnName 1UL
#define CoalesceOnObject 2UL

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        NSNotificationCenter *c = [NSNotificationCenter defaultCenter];
        NSNotificationQueue *q = [NSNotificationQueue defaultQueue];
        if (!q) FAIL(1);

        __block int nqHits = 0;
        __block int lastSerial = 0;
        __block int nq2Hits = 0;
        __block int blkHits = 0;
        id tok1 = [c addObserverForName:@"NQ1"
                                 object:nil
                                  queue:nil
                             usingBlock:^(NSNotification *note) {
            (void)note;
            nqHits = nqHits + 1;
        }];
        id tok2 = [c addObserverForName:@"NQ1"
                                 object:nil
                                  queue:nil
                             usingBlock:^(NSNotification *note) {
            NSNumber *n = (NSNumber *)[note object];
            lastSerial = [n intValue];
        }];
        id tok3 = [c addObserverForName:@"NQ2"
                                 object:nil
                                  queue:nil
                             usingBlock:^(NSNotification *note) {
            (void)note;
            nq2Hits = nq2Hits + 1;
        }];
        if (!tok1 || !tok2 || !tok3) FAIL(2);

        /* PostNow posts synchronously on the posting thread */
        NSNotification *n1 = [NSNotification notificationWithName:@"NQ1"
            object:[NSNumber numberWithInt:1]];
        [q enqueueNotification:n1
                   postingStyle:NSPostNow
                   coalesceMask:0
                       forModes:nil];
        if (nqHits != 1) FAIL(3);
        if (lastSerial != 1) FAIL(4);

        /* PostASAP queues until the main queue is pumped */
        NSNotification *n2 = [NSNotification notificationWithName:@"NQ1"
            object:[NSNumber numberWithInt:2]];
        [q enqueueNotification:n2
                   postingStyle:NSPostASAP
                   coalesceMask:0
                       forModes:nil];
        if (nqHits != 1) FAIL(5);
        int pumped = mb_dispatch_main_queue_pump();
        if (pumped < 1) FAIL(6);
        if (nqHits != 2) FAIL(7);
        if (lastSerial != 2) FAIL(8);

        /* PostWhenIdle queues as well */
        NSNotification *n3 = [NSNotification notificationWithName:@"NQ1"
            object:[NSNumber numberWithInt:3]];
        [q enqueueNotification:n3
                   postingStyle:NSPostWhenIdle
                   coalesceMask:0
                       forModes:nil];
        if (nqHits != 2) FAIL(9);
        (void)mb_dispatch_main_queue_pump();
        if (nqHits != 3) FAIL(10);
        if (lastSerial != 3) FAIL(11);

        /* coalescing OnName: only the newest pending notification of that
         * name survives */
        NSNotification *n4 = [NSNotification notificationWithName:@"NQ1"
            object:[NSNumber numberWithInt:4]];
        NSNotification *n5 = [NSNotification notificationWithName:@"NQ1"
            object:[NSNumber numberWithInt:5]];
        NSNotification *n6 = [NSNotification notificationWithName:@"NQ1"
            object:[NSNumber numberWithInt:6]];
        [q enqueueNotification:n4
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnName
                       forModes:nil];
        [q enqueueNotification:n5
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnName
                       forModes:nil];
        [q enqueueNotification:n6
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnName
                       forModes:nil];
        if (nqHits != 3) FAIL(12);
        (void)mb_dispatch_main_queue_pump();
        if (nqHits != 4) FAIL(13);
        if (lastSerial != 6) FAIL(14);

        /* coalescing on name+object: same name with different objects both
         * survive; an earlier pending entry with the same object is
         * coalesced away */
        NSObject *oa = [[NSObject alloc] init];
        NSObject *ob = [[NSObject alloc] init];
        NSNotification *na1 = [NSNotification notificationWithName:@"NQ2"
            object:oa];
        NSNotification *nb1 = [NSNotification notificationWithName:@"NQ2"
            object:ob];
        NSNotification *na2 = [NSNotification notificationWithName:@"NQ2"
            object:oa];
        [q enqueueNotification:na1
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnObject
                       forModes:nil];
        [q enqueueNotification:nb1
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnObject
                       forModes:nil];
        [q enqueueNotification:na2
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnObject
                       forModes:nil];
        if (nq2Hits != 0) FAIL(15);
        (void)mb_dispatch_main_queue_pump();
        if (nq2Hits != 2) FAIL(16);

        /* dequeueNotificationsMatching:coalesceMask: drops pending entries */
        NSNotification *na3 = [NSNotification notificationWithName:@"NQ2"
            object:oa];
        [q enqueueNotification:na3
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnObject
                       forModes:nil];
        [q dequeueNotificationsMatching:na3 coalesceMask:CoalesceOnObject];
        (void)mb_dispatch_main_queue_pump();
        if (nq2Hits != 2) FAIL(17);
        [q enqueueNotification:na3
                   postingStyle:NSPostASAP
                   coalesceMask:CoalesceOnObject
                       forModes:nil];
        (void)mb_dispatch_main_queue_pump();
        if (nq2Hits != 3) FAIL(18);

        /* the one-argument enqueueNotification: queues (PostASAP) */
        NSNotification *n7 = [NSNotification notificationWithName:@"NQ1"
            object:[NSNumber numberWithInt:7]];
        [q enqueueNotification:n7];
        if (nqHits != 4) FAIL(19);
        (void)mb_dispatch_main_queue_pump();
        if (nqHits != 5) FAIL(20);
        if (lastSerial != 7) FAIL(21);

        /* block observer with the main queue: delivery is deferred until
         * the pump */
        void *mainq = dispatch_get_main_queue();
        if (!mainq) FAIL(22);
        id tokQ = [c addObserverForName:@"NQ3"
                                 object:nil
                                  queue:(__bridge id)mainq
                             usingBlock:^(NSNotification *note) {
            (void)note;
            blkHits = blkHits + 1;
        }];
        if (!tokQ) FAIL(23);
        [c postNotificationName:@"NQ3" object:nil];
        if (blkHits != 0) FAIL(24);
        (void)mb_dispatch_main_queue_pump();
        if (blkHits != 1) FAIL(25);
        [c postNotificationName:@"NQ3" object:nil];
        (void)mb_dispatch_main_queue_pump();
        if (blkHits != 2) FAIL(26);
        [c removeObserver:tokQ];
        [c postNotificationName:@"NQ3" object:nil];
        (void)mb_dispatch_main_queue_pump();
        if (blkHits != 2) FAIL(27);

        [c removeObserver:tok1];
        [c removeObserver:tok2];
        [c removeObserver:tok3];
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-notification-queue\n");
    else
        mb_fail("objc-notification-queue", fail ? fail : 99);
    return 0;
}
