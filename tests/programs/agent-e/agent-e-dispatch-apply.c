/*
 * agent-e-dispatch-apply.c — dispatch_apply_f / dispatch_apply runs every
 * iteration and executes iterations in parallel (peak active count >= 2).
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

#define AE_APPLY_N 8

static volatile int g_slots[AE_APPLY_N];
static volatile int g_active, g_peak;
static ae_pthread_mutex_t g_m;
static volatile int g_bslots[AE_APPLY_N];
static volatile int g_bactive, g_bpeak;
static ae_pthread_mutex_t g_bm;

static void apply_fn(void *ctx, ae_size index) {
    (void)ctx;
    if (index >= AE_APPLY_N) return;
    if (pthread_mutex_lock(&g_m) == 0) {
        g_active++;
        if (g_active > g_peak) g_peak = g_active;
        (void)pthread_mutex_unlock(&g_m);
    }
    usleep(50000);
    if (pthread_mutex_lock(&g_m) == 0) {
        g_active--;
        (void)pthread_mutex_unlock(&g_m);
    }
    g_slots[index] = (int)index + 1;
}

int ae_main(void) {
    int ok = 1;
    (void)pthread_mutex_init(&g_m, 0);
    (void)pthread_mutex_init(&g_bm, 0);
    dispatch_queue_t q = dispatch_queue_create("agent-e.apply",
                                                DISPATCH_QUEUE_CONCURRENT);
    if (!q) mb_fail("dispatch-apply", 10);
    g_active = 0; g_peak = 0;
    for (int i = 0; i < AE_APPLY_N; i++) g_slots[i] = 0;
    dispatch_apply_f(AE_APPLY_N, q, 0, apply_fn);
    for (int i = 0; i < AE_APPLY_N; i++)
        if (g_slots[i] != i + 1) ok = 0;
    if (g_peak < 2) ok = 0;

#if AE_HAVE_BLOCKS
    dispatch_queue_t q2 = dispatch_queue_create("agent-e.apply.blk",
                                                 DISPATCH_QUEUE_CONCURRENT);
    if (!q2) {
        ok = 0;
    } else {
        g_bactive = 0; g_bpeak = 0;
        for (int i = 0; i < AE_APPLY_N; i++) g_bslots[i] = 0;
        dispatch_apply(AE_APPLY_N, q2, ^(ae_size index) {
            if (index >= AE_APPLY_N) return;
            if (pthread_mutex_lock(&g_bm) == 0) {
                g_bactive++;
                if (g_bactive > g_bpeak) g_bpeak = g_bactive;
                (void)pthread_mutex_unlock(&g_bm);
            }
            usleep(50000);
            if (pthread_mutex_lock(&g_bm) == 0) {
                g_bactive--;
                (void)pthread_mutex_unlock(&g_bm);
            }
            g_bslots[index] = (int)index + 1;
        });
        for (int i = 0; i < AE_APPLY_N; i++)
            if (g_bslots[i] != i + 1) ok = 0;
        if (g_bpeak < 2) ok = 0;
    }
#endif
    mb_puts("ATTRIB agent-e-dispatch-apply " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-apply\n");
        return 0;
    }
    mb_fail("dispatch-apply", 11);
    return 0;
}
