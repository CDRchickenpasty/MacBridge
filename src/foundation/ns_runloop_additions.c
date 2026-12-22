/*
 * ns_runloop_additions.c — the single new NSRunLoop selector added by
 * agent H (Wave 3; DH3.5): -addTimer:forMode:.  C's existing NSRunLoop
 * methods are untouched; the mode argument is accepted and the timer is
 * scheduled in the default run loop mode (documented).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5

static int g_runloop_added;

static u64 nsl_add_timer(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!P(self) || !P(a2)) return 0;
    if (object_getClass(P(a2)) != NSTimer_class()) return 0;
    (void)mb_h_io_timer_schedule(P(a2));
    return 0;
}

static const mb_host_method_t *runloop_addition_methods(void) {
    static const mb_host_method_t m[] = {
        {"addTimer:forMode:", "v32@0:8@16@24", (void *)nsl_add_timer},
        {NULL, NULL, NULL}
    };
    return m;
}

void mb_h_io_register_nsrunloop_additions(void) {
    if (g_runloop_added) return;
    void *cls = (void *)mb_foundation_nsrunloop_class();
    if (!cls) return;
    mb_h_io_add_methods(cls, 0, runloop_addition_methods());
    g_runloop_added = 1;
}
