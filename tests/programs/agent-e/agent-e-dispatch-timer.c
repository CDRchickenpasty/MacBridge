/*
 * agent-e-dispatch-timer.c — timer source firing and cancellation, with the
 * _f handler (+ context) and, when libclosure is present, a block handler.
 */
#include "agent_e_test.h"
#include "../arm64_test.h"

static dispatch_source_t g_timer_src;
static dispatch_semaphore_t g_timer_sem;
static volatile int g_timer_count;
static volatile int g_timer_ctx_value;

static dispatch_source_t g_timer_src_b;
static dispatch_semaphore_t g_timer_sem_b;
static volatile int g_timer_b_count;

static void timer_fn(void *ctx) {
    int *p = (int *)ctx;
    if (p) (*p)++;
    g_timer_count++;
    if (g_timer_count == 3) {
        dispatch_source_cancel(g_timer_src);
        if (g_timer_sem) (void)dispatch_semaphore_signal(g_timer_sem);
    }
}

int ae_main(void) {
    int ok = 1;
    dispatch_queue_t q = dispatch_get_global_queue(0, 0);
    if (!q) mb_fail("dispatch-timer", 10);
    g_timer_sem = dispatch_semaphore_create(0);
    if (!g_timer_sem) mb_fail("dispatch-timer", 11);
    g_timer_src = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, q);
    if (!g_timer_src) mb_fail("dispatch-timer", 12);
    g_timer_ctx_value = 0;
    dispatch_set_context(g_timer_src, &g_timer_ctx_value);
    if (dispatch_get_context(g_timer_src) != &g_timer_ctx_value) ok = 0;
    dispatch_source_set_event_handler_f(g_timer_src, timer_fn);
    dispatch_source_set_timer(g_timer_src,
                              dispatch_time(DISPATCH_TIME_NOW, 20000000LL),
                              50000000ULL, 0);
    dispatch_resume(g_timer_src);
    if (dispatch_semaphore_wait(g_timer_sem,
                                dispatch_time(DISPATCH_TIME_NOW,
                                              2000000000LL)) != 0)
        ok = 0;
    if (g_timer_count != 3 || g_timer_ctx_value != 3) ok = 0;
    if (!dispatch_source_testcancel(g_timer_src)) ok = 0;
    usleep(100000);
    if (g_timer_count != 3) ok = 0;
    dispatch_source_cancel(g_timer_src);

#if AE_HAVE_BLOCKS
    g_timer_sem_b = dispatch_semaphore_create(0);
    if (!g_timer_sem_b) {
        ok = 0;
    } else {
        g_timer_src_b = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0,
                                               0, q);
        if (!g_timer_src_b) {
            ok = 0;
        } else {
            g_timer_b_count = 0;
            dispatch_source_set_event_handler(g_timer_src_b, ^{
                g_timer_b_count++;
                if (g_timer_b_count == 2) {
                    dispatch_source_cancel(g_timer_src_b);
                    if (g_timer_sem_b)
                        (void)dispatch_semaphore_signal(g_timer_sem_b);
                }
            });
            dispatch_source_set_timer(g_timer_src_b,
                                      dispatch_time(DISPATCH_TIME_NOW,
                                                    10000000LL),
                                      20000000ULL, 0);
            dispatch_resume(g_timer_src_b);
            if (dispatch_semaphore_wait(g_timer_sem_b,
                                        dispatch_time(DISPATCH_TIME_NOW,
                                                      2000000000LL)) != 0)
                ok = 0;
            if (g_timer_b_count != 2) ok = 0;
            usleep(60000);
            if (g_timer_b_count != 2) ok = 0;
            dispatch_source_cancel(g_timer_src_b);
        }
    }
#endif
    mb_puts("ATTRIB agent-e-dispatch-timer " AE_BLOCKS_MODE "\n");
    if (ok) {
        mb_puts("OK agent-e-dispatch-timer\n");
        return 0;
    }
    mb_fail("dispatch-timer", 13);
    return 0;
}
