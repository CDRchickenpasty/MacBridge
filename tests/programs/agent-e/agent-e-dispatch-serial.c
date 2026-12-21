/*
 * agent-e-dispatch-serial.c — FIFO serial queue ordering for async_f,
 * sync_f and (when libclosure is present) captured block variants.
 * Prints "OK agent-e-dispatch-serial".
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

static volatile int g_order[8];
static volatile int g_n;
static volatile int g_border[8];
static volatile int g_bn;

static void order_fn(void *ctx) {
    int v = (int)(long)ctx;
    if (g_n < 8) g_order[g_n] = v;
    g_n++;
}

static void noop_fn(void *ctx) { (void)ctx; }

int ae_main(void) {
    int ok = 1;
    if (mb_dispatch_test_blocks_available() != AE_HAVE_BLOCKS) ok = 0;
    dispatch_queue_t q = dispatch_queue_create("agent-e.serial",
                                                DISPATCH_QUEUE_SERIAL);
    if (!q) mb_fail("dispatch-serial", 10);
    g_n = 0;
    for (int i = 0; i < 4; i++)
        dispatch_async_f(q, (void *)(long)i, order_fn);
    dispatch_sync_f(q, (void *)(long)4, order_fn);
    if (g_n != 5) ok = 0;
    for (int i = 0; i < 5; i++)
        if (g_order[i] != i) ok = 0;

    dispatch_queue_t gq = dispatch_get_global_queue(0, 0);
    if (!gq) ok = 0;
    if (gq && dispatch_get_main_queue() == 0) ok = 0;

#if AE_HAVE_BLOCKS
    dispatch_queue_t q2 = dispatch_queue_create("agent-e.serial.blk",
                                                 DISPATCH_QUEUE_SERIAL);
    if (!q2) {
        ok = 0;
    } else {
        int base = 100;
        g_bn = 0;
        dispatch_async(q2, ^{
            int v = base + 1;
            if (g_bn < 8) g_border[g_bn] = v;
            g_bn++;
        });
        dispatch_sync_f(q2, 0, noop_fn);
        if (g_bn != 1 || g_border[0] != 101) ok = 0;
    }
#endif
    mb_puts("ATTRIB agent-e-dispatch-serial " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-serial\n");
        return 0;
    }
    mb_fail("dispatch-serial", 11);
    return 0;
}
