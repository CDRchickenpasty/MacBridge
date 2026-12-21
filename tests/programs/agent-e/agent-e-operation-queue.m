/*
 * agent-e-operation-queue.m — NSOperation / NSOperationQueue minimal
 * Objective-C API: addOperation: (bare operation), addOperationWithBlock:,
 * blockOperationWithBlock:, wait, maxConcurrentOperationCount, suspend/
 * resume and mainQueue.  Block portions compile only when libclosure is
 * present (AE_HAVE_BLOCKS).
 */
#import "agent_e_test.h"
#include "../arm64_test.h"

static volatile int g_op_blocks;
static volatile int g_op_order[4];
static volatile int g_op_order_n;

int ae_main(void) {
    int ok = 1;
    NSOperationQueue *q = [[NSOperationQueue alloc] init];
    if (!q) mb_fail("operation-queue", 10);
    [q setMaxConcurrentOperationCount:1];
    if ([q maxConcurrentOperationCount] != 1) ok = 0;
    [q suspend];
    [q resume];

    NSOperation *bare = [[NSOperation alloc] init];
    if (!bare) {
        ok = 0;
    } else {
        [q addOperation:bare];
    }
    [q waitUntilAllOperationsAreFinished];
    if ([q operationCount] != 0) ok = 0;
    if (mb_dispatch_test_nsop_completed() < 1) ok = 0;

#if AE_HAVE_BLOCKS
    long before = mb_dispatch_test_nsop_completed();
    g_op_blocks = 0;
    [q addOperationWithBlock:^{ g_op_blocks++; }];
    [q addOperationWithBlock:^{ g_op_blocks += 10; }];
    [q waitUntilAllOperationsAreFinished];
    if (g_op_blocks != 11) ok = 0;
    if (mb_dispatch_test_nsop_completed() != before + 2) ok = 0;

    g_op_order_n = 0;
    NSOperation *op = [NSOperation blockOperationWithBlock:^{
        if (g_op_order_n < 4) g_op_order[g_op_order_n] = 1;
        g_op_order_n++;
    }];
    if (!op) {
        ok = 0;
    } else {
        [q addOperation:op];
        [q addOperationWithBlock:^{
            if (g_op_order_n < 4) g_op_order[g_op_order_n] = 2;
            g_op_order_n++;
        }];
        [q waitUntilAllOperationsAreFinished];
        if (g_op_order_n != 2 || g_op_order[0] != 1 || g_op_order[1] != 2)
            ok = 0;
    }
#endif

    NSOperationQueue *mq = [NSOperationQueue mainQueue];
    if (!mq) ok = 0;

    mb_puts("ATTRIB agent-e-operation-queue " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-operation-queue\n");
        return 0;
    }
    mb_fail("operation-queue", 11);
    return 0;
}
