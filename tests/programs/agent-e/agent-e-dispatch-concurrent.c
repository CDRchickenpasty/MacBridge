/*
 * agent-e-dispatch-concurrent.c — concurrent queue jobs executing in
 * parallel (peak active count >= 2) with group completion.
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

static volatile int g_flags[4];
static volatile int g_active, g_peak;
static ae_pthread_mutex_t g_m;
static volatile int g_bflags[4];
static volatile int g_bactive, g_bpeak;
static ae_pthread_mutex_t g_bm;

static void cjob_f(void *ctx) {
    int i = (int)(long)ctx;
    if (pthread_mutex_lock(&g_m) == 0) {
        g_active++;
        if (g_active > g_peak) g_peak = g_active;
        (void)pthread_mutex_unlock(&g_m);
    }
    usleep(80000);
    if (pthread_mutex_lock(&g_m) == 0) {
        g_active--;
        (void)pthread_mutex_unlock(&g_m);
    }
    g_flags[i] = 1;
}

int ae_main(void) {
    int ok = 1;
    (void)pthread_mutex_init(&g_m, 0);
    (void)pthread_mutex_init(&g_bm, 0);
    dispatch_queue_t q = dispatch_queue_create("agent-e.concurrent",
                                                DISPATCH_QUEUE_CONCURRENT);
    if (!q) mb_fail("dispatch-concurrent", 10);
    dispatch_group_t g = dispatch_group_create();
    if (!g) mb_fail("dispatch-concurrent", 11);
    g_active = 0; g_peak = 0;
    for (int i = 0; i < 4; i++) g_flags[i] = 0;
    for (int i = 0; i < 4; i++)
        dispatch_group_async_f(g, q, (void *)(long)i, cjob_f);
    long wr = dispatch_group_wait(g, dispatch_time(DISPATCH_TIME_NOW,
                                                   2000000000LL));
    if (wr != 0) ok = 0;
    for (int i = 0; i < 4; i++)
        if (!g_flags[i]) ok = 0;
    if (g_peak < 2) ok = 0;

#if AE_HAVE_BLOCKS
    dispatch_queue_t q2 = dispatch_queue_create("agent-e.concurrent.blk",
                                                 DISPATCH_QUEUE_CONCURRENT);
    dispatch_group_t g2 = dispatch_group_create();
    if (!q2 || !g2) {
        ok = 0;
    } else {
        g_bactive = 0; g_bpeak = 0;
        for (int i = 0; i < 4; i++) g_bflags[i] = 0;
        for (int i = 0; i < 4; i++) {
            dispatch_group_async(g2, q2, ^{
                int idx = i;
                if (pthread_mutex_lock(&g_bm) == 0) {
                    g_bactive++;
                    if (g_bactive > g_bpeak) g_bpeak = g_bactive;
                    (void)pthread_mutex_unlock(&g_bm);
                }
                usleep(80000);
                if (pthread_mutex_lock(&g_bm) == 0) {
                    g_bactive--;
                    (void)pthread_mutex_unlock(&g_bm);
                }
                g_bflags[idx] = 1;
            });
        }
        if (dispatch_group_wait(g2, dispatch_time(DISPATCH_TIME_NOW,
                                                  2000000000LL)) != 0)
            ok = 0;
        for (int i = 0; i < 4; i++)
            if (!g_bflags[i]) ok = 0;
        if (g_bpeak < 2) ok = 0;
    }
#endif
    mb_puts("ATTRIB agent-e-dispatch-concurrent " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-concurrent\n");
        return 0;
    }
    mb_fail("dispatch-concurrent", 12);
    return 0;
}
