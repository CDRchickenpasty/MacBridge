/*
 * agent-e-dispatch-once.c — dispatch_once_f / dispatch_once across
 * concurrent guest workers: exactly one execution.
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

static dispatch_once_t g_once_pred;
static dispatch_once_t g_once_pred_b;
static volatile int g_once_count;
static volatile int g_once_tag;
static volatile int g_once_b;

static void once_body(void *ctx) {
    (void)ctx;
    usleep(50000);
    g_once_count++;
    g_once_tag = 0x5a;
}

static void once_racer(void *ctx) {
    dispatch_once_f(&g_once_pred, ctx, once_body);
}

int ae_main(void) {
    int ok = 1;
    dispatch_queue_t q = dispatch_get_global_queue(0, 0);
    if (!q) mb_fail("dispatch-once", 10);
    dispatch_group_t g = dispatch_group_create();
    if (!g) mb_fail("dispatch-once", 11);
    g_once_count = 0;
    g_once_tag = 0;
    for (int i = 0; i < 4; i++)
        dispatch_group_async_f(g, q, (void *)(long)i, once_racer);
    if (dispatch_group_wait(g, dispatch_time(DISPATCH_TIME_NOW,
                                             2000000000LL)) != 0)
        ok = 0;
    if (g_once_count != 1 || g_once_tag != 0x5a) ok = 0;
    /* A second call must be a no-op. */
    dispatch_once_f(&g_once_pred, 0, once_body);
    if (g_once_count != 1) ok = 0;

#if AE_HAVE_BLOCKS
    dispatch_group_t g2 = dispatch_group_create();
    if (!g2) {
        ok = 0;
    } else {
        g_once_b = 0;
        for (int i = 0; i < 4; i++) {
            dispatch_group_async(g2, q, ^{
                dispatch_once(&g_once_pred_b, ^{
                    usleep(50000);
                    g_once_b++;
                });
            });
        }
        if (dispatch_group_wait(g2, dispatch_time(DISPATCH_TIME_NOW,
                                                  2000000000LL)) != 0)
            ok = 0;
        if (g_once_b != 1) ok = 0;
    }
#endif
    mb_puts("ATTRIB agent-e-dispatch-once " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-once\n");
        return 0;
    }
    mb_fail("dispatch-once", 12);
    return 0;
}
