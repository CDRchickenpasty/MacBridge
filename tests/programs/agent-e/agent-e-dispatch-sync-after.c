/*
 * agent-e-dispatch-sync-after.c — dispatch_sync from a different (main)
 * thread serialises behind queued async work, and dispatch_after fires no
 * earlier than its deadline.
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

static volatile int g_slow_done;
static volatile int g_seq;
static volatile int g_after_flag;
static volatile int g_after_b_flag;
static dispatch_semaphore_t g_after_sem_b;

static void slow_fn(void *ctx) {
    (void)ctx;
    usleep(50000);
    g_slow_done = 1;
    g_seq = g_seq * 10 + 1;
}

static void sync_fn(void *ctx) {
    (void)ctx;
    if (g_slow_done) g_seq = g_seq * 10 + 2;
}

static void after_f(void *ctx) {
    dispatch_semaphore_t s = (dispatch_semaphore_t)ctx;
    g_after_flag = 1;
    if (s) (void)dispatch_semaphore_signal(s);
}

int ae_main(void) {
    int ok = 1;
    dispatch_queue_t q = dispatch_queue_create("agent-e.sync",
                                                DISPATCH_QUEUE_SERIAL);
    if (!q) mb_fail("dispatch-sync-after", 10);
    g_slow_done = 0;
    g_seq = 0;
    dispatch_async_f(q, 0, slow_fn);
    dispatch_sync_f(q, 0, sync_fn);
    if (!g_slow_done || g_seq != 12) ok = 0;

    dispatch_semaphore_t s = dispatch_semaphore_create(0);
    if (!s) mb_fail("dispatch-sync-after", 11);
    g_after_flag = 0;
    unsigned long long t0 = mach_absolute_time();
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 30000000LL), q,
                     (void *)s, after_f);
    long wr = dispatch_semaphore_wait(s, dispatch_time(DISPATCH_TIME_NOW,
                                                       2000000000LL));
    unsigned long long t1 = mach_absolute_time();
    if (wr != 0 || !g_after_flag) ok = 0;
    if (t1 - t0 < 20000000ULL) ok = 0;

#if AE_HAVE_BLOCKS
    g_after_sem_b = dispatch_semaphore_create(0);
    g_after_b_flag = 0;
    if (!g_after_sem_b) {
        ok = 0;
    } else {
        t0 = mach_absolute_time();
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20000000LL), q, ^{
            g_after_b_flag = 1;
            if (g_after_sem_b)
                (void)dispatch_semaphore_signal(g_after_sem_b);
        });
        wr = dispatch_semaphore_wait(g_after_sem_b,
                                     dispatch_time(DISPATCH_TIME_NOW,
                                                   2000000000LL));
        t1 = mach_absolute_time();
        if (wr != 0 || !g_after_b_flag) ok = 0;
        if (t1 - t0 < 10000000ULL) ok = 0;
    }
#endif
    mb_puts("ATTRIB agent-e-dispatch-sync-after " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-sync-after\n");
        return 0;
    }
    mb_fail("dispatch-sync-after", 12);
    return 0;
}
