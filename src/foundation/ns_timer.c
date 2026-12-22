/*
 * ns_timer.c — NSTimer on agent D's public CFRunLoopTimer API (agent H,
 * Wave 3; DH3.5).  Timer callbacks re-enter the guest target/selector
 * through mb_foundation_io_call_guest(); scheduling uses
 * CFRunLoopTimerCreate/CFRunLoopAddTimer/CFRunLoopTimerInvalidate on
 * CFRunLoopGetCurrent() with the default mode.  Only the host-side CF
 * API is used (D's guest FP/7-arg ABI gap is documented).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"
#include "../mb_cf.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

typedef struct {
    mb_class_t *isa;
    void *target;
    uint64_t sel;
    void *user_info;
    double interval;
    double fire_date; /* CFAbsoluteTime (2001 epoch) */
    void *cf_timer;
    int64_t repeats;
    int64_t valid;
    int64_t scheduled;
    int64_t fired_once;
} timer_obj_t;

static mb_class_t *g_timer_cls;

static mb_class_t *timer_cls(void) {
    if (!g_timer_cls) mb_h_io_register_timer();
    return g_timer_cls;
}

static int timer_valid_obj(void *obj) {
    return obj && object_getClass(obj) == (void *)timer_cls();
}

static void timer_release_refs(timer_obj_t *t) {
    if (!t) return;
    if (t->target) { objc_release(t->target); t->target = NULL; }
    if (t->user_info) { objc_release(t->user_info); t->user_info = NULL; }
}

static void timer_disable(timer_obj_t *t) {
    if (!t) return;
    t->valid = 0;
    if (t->cf_timer) {
        CFRunLoopTimerInvalidate((CFRunLoopTimerRef)(uintptr_t)t->cf_timer);
        t->cf_timer = NULL;
    }
    t->scheduled = 0;
    timer_release_refs(t);
}

static void timer_invoke_target(timer_obj_t *t) {
    if (!t || !t->target || !t->sel) return;
    void *cls = object_getClass(t->target);
    void *sel = (void *)(uintptr_t)t->sel;
    void *m = class_getInstanceMethod(cls, sel);
    if (!m) return;
    void *imp = method_getImplementation(m);
    if (!imp) return;
    if (mb_objc_is_host_class((mb_class_t *)cls))
        (void)mb_h_io_invoke(imp, t->target, sel, U(t), 0, 0, 0);
    else
        (void)mb_foundation_io_call_guest((uint64_t)(uintptr_t)imp,
                                          U(t->target), t->sel, U(t), 0, NULL);
}

static void timer_callout(CFRunLoopTimerRef cf, void *info) {
    (void)cf;
    timer_obj_t *t = (timer_obj_t *)info;
    if (!t || object_getClass(t) != (void *)timer_cls()) return;
    if (!t->valid) return;
    t->fired_once = 1;
    timer_invoke_target(t);
    if (!t->repeats) {
        t->valid = 0;
        t->cf_timer = NULL; /* D's run loop invalidates one-shot timers */
        t->scheduled = 0;
        timer_release_refs(t);
    }
}

static void *hio_timer_create(void *cls, double interval, void *target,
                              void *sel, void *user_info, int repeats) {
    if (!cls) cls = timer_cls();
    if (!cls) return NULL;
    if (!isfinite(interval) || interval < 0.0) return NULL;
    void *obj = mb_objc_alloc_raw((mb_class_t *)cls, 0);
    if (!obj) return NULL;
    timer_obj_t *t = (timer_obj_t *)obj;
    t->target = target;
    t->sel = U(sel);
    t->user_info = user_info;
    t->interval = interval;
    t->fire_date = CFAbsoluteTimeGetCurrent() + interval;
    t->cf_timer = NULL;
    t->repeats = repeats ? 1 : 0;
    t->valid = 1;
    t->scheduled = 0;
    t->fired_once = 0;
    if (target) objc_retain(target);
    if (user_info) objc_retain(user_info);
    return obj;
}

int mb_h_io_timer_schedule(void *obj) {
    if (!timer_valid_obj(obj)) return 0;
    timer_obj_t *t = (timer_obj_t *)obj;
    if (!t->valid) return 0;
    if (t->scheduled && t->cf_timer) return 1;
    CFRunLoopTimerContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.version = 0;
    ctx.info = t;
    double fire = CFAbsoluteTimeGetCurrent() + t->interval;
    double repeat = t->repeats ? t->interval : 0.0;
    CFRunLoopTimerRef cf = CFRunLoopTimerCreate(
        NULL, (CFAbsoluteTime)fire, (CFTimeInterval)repeat, 0, 0,
        timer_callout, &ctx);
    if (!cf) return 0;
    t->fire_date = fire;
    t->cf_timer = (void *)(uintptr_t)cf;
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    CFRunLoopAddTimer(rl, cf, kCFRunLoopDefaultMode);
    t->scheduled = 1;
    return 1;
}

static double timer_fp_interval(void) {
    if (!mb_objc_fp_snapshot()) return 0.0;
    return mb_objc_fp_snapshot()->d[0];
}

static u64 timer_class_timer(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = timer_cls();
    double iv = timer_fp_interval();
    void *t = hio_timer_create(cls, iv, P(a2), P(a3), P(a4), (int)(a5 & 0xFF));
    return t ? U(objc_autorelease(t)) : 0;
}

static u64 timer_class_scheduled(ARGS6) {
    (void)sel;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = timer_cls();
    double iv = timer_fp_interval();
    void *t = hio_timer_create(cls, iv, P(a2), P(a3), P(a4), (int)(a5 & 0xFF));
    if (!t) return 0;
    if (!mb_h_io_timer_schedule(t)) {
        timer_disable((timer_obj_t *)t);
        return 0;
    }
    return U(objc_autorelease(t));
}

static u64 timer_fire(ARGS6) {
    UNUSED6;
    if (!timer_valid_obj(P(self))) return 0;
    timer_obj_t *t = (timer_obj_t *)P(self);
    if (!t->valid) return 0;
    t->fired_once = 1;
    timer_invoke_target(t);
    if (!t->repeats) timer_disable(t);
    return 0;
}

static u64 timer_invalidate(ARGS6) {
    UNUSED6;
    if (!timer_valid_obj(P(self))) return 0;
    timer_disable((timer_obj_t *)P(self));
    return 0;
}

static u64 timer_is_valid(ARGS6) {
    UNUSED6;
    if (!timer_valid_obj(P(self))) return 0;
    return ((timer_obj_t *)P(self))->valid ? 1 : 0;
}

static u64 timer_time_interval(ARGS6) {
    UNUSED6;
    if (!timer_valid_obj(P(self))) return 0;
    double d = ((timer_obj_t *)P(self))->interval;
    uint64_t bits = 0;
    memcpy(&bits, &d, sizeof(bits));
    return bits;
}

static u64 timer_user_info(ARGS6) {
    UNUSED6;
    if (!timer_valid_obj(P(self))) return 0;
    return U(((timer_obj_t *)P(self))->user_info);
}

static const mb_host_method_t *timer_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"fire", "v16@0:8", (void *)timer_fire},
        {"invalidate", "v16@0:8", (void *)timer_invalidate},
        {"isValid", "c16@0:8", (void *)timer_is_valid},
        {"timeInterval", "d16@0:8", (void *)timer_time_interval},
        {"userInfo", "@16@0:8", (void *)timer_user_info},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *timer_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"timerWithTimeInterval:target:selector:userInfo:repeats:",
         "@56@0:8d16@24:32@40c48", (void *)timer_class_timer},
        {"scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:",
         "@56@0:8d16@24:32@40c48", (void *)timer_class_scheduled},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_timer(void) {
    if (g_timer_cls) return g_timer_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_timer_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSTimer", (void *)super, 96, timer_instance_methods(),
        timer_class_methods());
    return g_timer_cls;
}

void *NSTimer_class(void) {
    return (void *)mb_h_io_register_timer();
}
