/*
 * agent-e-dispatch-semaphore-group.c — semaphore counts/timeouts, group
 * enter/leave/wait, group notify (f and block) and group async.
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

static volatile int g_notify_f;
static volatile int g_notify_b;
static volatile int g_group_b;

static void signal_fn(void *ctx) {
    dispatch_semaphore_t s = (dispatch_semaphore_t)ctx;
    usleep(30000);
    if (s) (void)dispatch_semaphore_signal(s);
}

static void leave_fn(void *ctx) {
    dispatch_group_t g = (dispatch_group_t)ctx;
    usleep(20000);
    dispatch_group_leave(g);
}

static void notify_f(void *ctx) {
    (void)ctx;
    g_notify_f = 1;
}

static void noop_fn(void *ctx) { (void)ctx; }

int ae_main(void) {
    int ok = 1;
    dispatch_queue_t q = dispatch_get_global_queue(0, 0);
    if (!q) mb_fail("dispatch-semaphore-group", 10);

    /* semaphore: counted acquire, NOW timeout, blocking wait */
    dispatch_semaphore_t s = dispatch_semaphore_create(2);
    if (!s) mb_fail("dispatch-semaphore-group", 11);
    if (dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) != 0) ok = 0;
    if (dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) != 0) ok = 0;
    if (dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) == 0) ok = 0;
    (void)dispatch_semaphore_signal(s);
    if (dispatch_semaphore_wait(s, DISPATCH_TIME_NOW) != 0) ok = 0;

    dispatch_semaphore_t s2 = dispatch_semaphore_create(0);
    if (!s2) mb_fail("dispatch-semaphore-group", 12);
    unsigned long long t0 = mach_absolute_time();
    dispatch_async_f(q, (void *)s2, signal_fn);
    if (dispatch_semaphore_wait(s2, dispatch_time(DISPATCH_TIME_NOW,
                                                  2000000000LL)) != 0)
        ok = 0;
    unsigned long long t1 = mach_absolute_time();
    if (t1 - t0 < 20000000ULL) ok = 0;

    /* group: pending count, wait NOW timeout, async leave, wait forever */
    dispatch_group_t g = dispatch_group_create();
    if (!g) mb_fail("dispatch-semaphore-group", 13);
    dispatch_group_enter(g);
    dispatch_group_enter(g);
    dispatch_group_leave(g);
    if (dispatch_group_wait(g, DISPATCH_TIME_NOW) == 0) ok = 0;
    dispatch_async_f(q, (void *)g, leave_fn);
    if (dispatch_group_wait(g, dispatch_time(DISPATCH_TIME_NOW,
                                             2000000000LL)) != 0)
        ok = 0;

    /* notify_f: runs when the last leave happens; q is global/concurrent,
     * so wait on a serial queue barrier to observe completion. */
    dispatch_queue_t sq = dispatch_queue_create("agent-e.group-serial",
                                                 DISPATCH_QUEUE_SERIAL);
    if (!sq) mb_fail("dispatch-semaphore-group", 14);
    dispatch_group_t g2 = dispatch_group_create();
    if (!g2) mb_fail("dispatch-semaphore-group", 15);
    g_notify_f = 0;
    dispatch_group_enter(g2);
    dispatch_group_notify_f(g2, sq, 0, notify_f);
    dispatch_group_leave(g2);
    dispatch_sync_f(sq, 0, noop_fn);
    if (!g_notify_f) ok = 0;

#if AE_HAVE_BLOCKS
    g_group_b = 0;
    dispatch_group_t g3 = dispatch_group_create();
    if (!g3) {
        ok = 0;
    } else {
        dispatch_group_async(g3, sq, ^{ g_group_b++; });
        if (dispatch_group_wait(g3, dispatch_time(DISPATCH_TIME_NOW,
                                                  2000000000LL)) != 0)
            ok = 0;
        if (g_group_b != 1) ok = 0;
    }
    g_notify_b = 0;
    dispatch_group_t g4 = dispatch_group_create();
    if (!g4) {
        ok = 0;
    } else {
        dispatch_group_enter(g4);
        dispatch_group_notify(g4, sq, ^{ g_notify_b = 1; });
        dispatch_group_leave(g4);
        dispatch_sync_f(sq, 0, noop_fn);
        if (!g_notify_b) ok = 0;
    }
#endif
    mb_puts("ATTRIB agent-e-dispatch-semaphore-group " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-semaphore-group\n");
        return 0;
    }
    mb_fail("dispatch-semaphore-group", 16);
    return 0;
}
