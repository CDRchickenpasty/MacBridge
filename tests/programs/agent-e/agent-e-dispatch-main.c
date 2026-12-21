/*
 * agent-e-dispatch-main.c — main queue drained by the exported pump hook
 * and by dispatch_main (plus the block variant when libclosure is present).
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

static volatile int g_main_1;
static volatile int g_main_2;
static volatile int g_main_3;
static volatile int g_main_b;

static void flag1_fn(void *ctx) {
    (void)ctx;
    g_main_1 = 1;
}

static void flag2_fn(void *ctx) {
    (void)ctx;
    g_main_2 = 1;
}

static void flag3_fn(void *ctx) {
    (void)ctx;
    g_main_3 = 1;
}

int ae_main(void) {
    int ok = 1;
    dispatch_queue_t mq = dispatch_get_main_queue();
    if (!mq) mb_fail("dispatch-main", 10);

    g_main_1 = 0;
    dispatch_async_f(mq, 0, flag1_fn);
    int pumped = mb_dispatch_main_queue_pump();
    if (pumped != 1 || !g_main_1) ok = 0;

    g_main_2 = 0;
    g_main_3 = 0;
    dispatch_async_f(mq, 0, flag2_fn);
    dispatch_async_f(mq, 0, flag3_fn);
    dispatch_main();
    if (!g_main_2 || !g_main_3) ok = 0;

#if AE_HAVE_BLOCKS
    g_main_b = 0;
    dispatch_async(mq, ^{ g_main_b = 1; });
    dispatch_main();
    if (!g_main_b) ok = 0;
#endif
    mb_puts("ATTRIB agent-e-dispatch-main " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-main\n");
        return 0;
    }
    mb_fail("dispatch-main", 11);
    return 0;
}
