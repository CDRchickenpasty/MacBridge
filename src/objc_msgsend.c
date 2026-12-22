/*
 * objc_msgsend.c — message dispatch and the hook protocol used by the
 * guest ARM64 objc_msgSend stub.
 *
 * The stub passes receiver/sel/out; the host fills the out structure with
 * the IMP, its calling kind, the FP snapshot pointer and the actual
 * receiver/selector to call with.  Hooks (+load, +initialize, dealloc) are
 * returned as kind MB_IMP_HOOK; the stub runs the guest hook IMP, calls
 * mb_objc_hook_done and retries.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

static mb_fp_snapshot_t g_fp_snapshot_host;

/* Caller SP of the message send currently being dispatched, captured from
 * the stub's scratch struct (out->reserved) before it is cleared.  Apple's
 * ARM64 variadic ABI passes variadic arguments on the guest stack at the
 * caller's SP; variadic host IMPs (stringWithFormat:) read the slots there.
 * Thread-local so each guest thread's host call sees its own value. */
#if defined(__GNUC__) || defined(__clang__)
static __thread uint64_t g_objc_vararg_sp;
#else
static uint64_t g_objc_vararg_sp;
#endif
uint64_t mb_objc_vararg_stack(void) { return g_objc_vararg_sp; }

typedef struct {
    void *self;
    mb_class_t *cls;
} mb_objc_super_t;

/* The guest stub writes d0-d7 before calling a host IMP, so the snapshot
 * must live in guest-accessible memory (the guest stack is accepted by
 * mem_ok; a host address is not). The stack bottom is far below the live
 * guest frames for these single-threaded tests. */
mb_fp_snapshot_t *mb_objc_fp_snapshot(void) {
    static uint64_t guest_fp;
    if (!guest_fp) {
        uint64_t lo = 0, hi = 0;
        mb_stack_bounds(&lo, &hi);
        if (lo && hi > lo + 0x200)
            guest_fp = (lo + 0x100 + 15) & ~(uint64_t)15;
    }
    if (guest_fp) return (mb_fp_snapshot_t *)(uintptr_t)guest_fp;
    return &g_fp_snapshot_host;
}

static uint64_t mb_dispatch_at(mb_class_t *start, uint64_t self,
                               uint64_t sel, mb_lookup_out_t *out) {
    const char *name = (const char *)(uintptr_t)sel;
    mb_method_entry_t *m = mb_objc_lookup_method_entry(start, name);
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "objc: send %s -> %s kind=%d\n",
                name ? name : "?", m ? m->name : "(nil)",
                m ? m->imp_kind : -1);
    if (out) {
        out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
        out->self = self;
        out->sel = sel;
    }
    if (!m) {
        if (self && mb_objc_proxy_class()) {
            mb_class_t *rcls = *(mb_class_t **)(uintptr_t)self;
            mb_class_t *pcls = mb_objc_proxy_class();
            int is_proxy = 0;
            for (mb_class_t *c = rcls; c; c = c->superclass)
                if (c == pcls) { is_proxy = 1; break; }
            if (is_proxy &&
                mb_objc_lookup_method_entry(rcls, "forwardInvocation:")) {
                if (out) {
                    out->imp = (uint64_t)(uintptr_t)mb_objc_proxy_forward_imp();
                    out->kind = MB_IMP_HOST_NORMAL;
                    out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
                    out->self = self;
                    out->sel = sel;
                }
                return 1;
            }
        }
        if (out) { out->imp = 0; out->kind = MB_IMP_NONE; }
        return 0;
    }
    if (out) {
        out->imp = (uint64_t)(uintptr_t)m->imp;
        out->kind = (uint64_t)m->imp_kind;
    }
    return 1;
}

uint64_t mb_objc_lookup_imp(uint64_t receiver, uint64_t sel, uint64_t out_addr) {
    mb_lookup_out_t *out = (mb_lookup_out_t *)(uintptr_t)out_addr;
    uint64_t caller_sp = out ? out->reserved : 0;
    if (caller_sp) g_objc_vararg_sp = caller_sp;
    if (out) memset(out, 0, sizeof(*out));
    mb_objc_runtime_init();
    if (!receiver || !sel) {
        if (out) {
            out->kind = MB_IMP_NONE;
            out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
            out->self = receiver;
            out->sel = sel;
        }
        return 0;
    }
    if (mb_objc_try_hook(out)) return 0;
    mb_class_t *rcls = *(mb_class_t **)(uintptr_t)receiver;
    if (!rcls) {
        if (out) { out->kind = MB_IMP_NONE; out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot(); out->self = receiver; out->sel = sel; }
        return 0;
    }
    if (mb_objc_prepare_initialize(receiver, out)) return 0;
    if (mb_objc_try_hook(out)) return 0;
    return mb_dispatch_at(rcls, receiver, sel, out);
}

uint64_t mb_objc_lookup_super2_imp(uint64_t super_addr, uint64_t sel,
                                   uint64_t out_addr) {
    mb_lookup_out_t *out = (mb_lookup_out_t *)(uintptr_t)out_addr;
    uint64_t caller_sp = out ? out->reserved : 0;
    if (caller_sp) g_objc_vararg_sp = caller_sp;
    if (out) memset(out, 0, sizeof(*out));
    mb_objc_runtime_init();
    mb_objc_super_t *sup = (mb_objc_super_t *)(uintptr_t)super_addr;
    if (!sup || !sel) {
        if (out) { out->kind = MB_IMP_NONE; out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot(); }
        return 0;
    }
    if (mb_objc_try_hook(out)) return 0;
    if (mb_objc_prepare_initialize((uint64_t)(uintptr_t)sup->self, out))
        return 0;
    if (mb_objc_try_hook(out)) return 0;
    /* objc_msgSendSuper2 may receive either the current class (Apple's
     * runtime subtracts one level) or already the superclass, depending on
     * the compiler version. Detect which one was passed. */
    mb_class_t *start = sup->cls;
    if (start && sup->self) {
        mb_class_t *cur = *(mb_class_t **)sup->self;
        if (cur == start)
            start = start->superclass;
        else if (!(cur && cur->superclass == start))
            start = start->superclass;
    }
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "objc: super2 self=%p cls=%p -> start=%p sel=%s\n",
                sup->self, (void *)sup->cls, (void *)start,
                sel ? (const char *)(uintptr_t)sel : "(null)");
    return mb_dispatch_at(start, (uint64_t)(uintptr_t)sup->self, sel, out);
}

uint64_t mb_objc_lookup_super_imp(uint64_t super_addr, uint64_t sel,
                                  uint64_t out_addr) {
    mb_lookup_out_t *out = (mb_lookup_out_t *)(uintptr_t)out_addr;
    uint64_t caller_sp = out ? out->reserved : 0;
    if (caller_sp) g_objc_vararg_sp = caller_sp;
    if (out) memset(out, 0, sizeof(*out));
    mb_objc_runtime_init();
    mb_objc_super_t *sup = (mb_objc_super_t *)(uintptr_t)super_addr;
    if (!sup || !sel) {
        if (out) { out->kind = MB_IMP_NONE; out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot(); }
        return 0;
    }
    if (mb_objc_try_hook(out)) return 0;
    if (mb_objc_prepare_initialize((uint64_t)(uintptr_t)sup->self, out))
        return 0;
    if (mb_objc_try_hook(out)) return 0;
    mb_class_t *start = sup->cls;
    return mb_dispatch_at(start, (uint64_t)(uintptr_t)sup->self, sel, out);
}

/* Host fallback entry points for binaries that do not link the ARM64 stub.
 * They dispatch host methods (integer/pointer ABI) and return nil for
 * guest-defined IMPs, which must run through the guest stub. */
static uint64_t mb_host_dispatch_host_only(uint64_t receiver, uint64_t sel,
                                           uint64_t a2, uint64_t a3,
                                           uint64_t a4, uint64_t a5) {
    mb_lookup_out_t out;
    memset(&out, 0, sizeof(out));
    uint64_t r = 0;
    if (receiver) {
        mb_class_t *rcls = *(mb_class_t **)(uintptr_t)receiver;
        if (rcls) r = mb_objc_lookup_imp(receiver, sel, (uint64_t)(uintptr_t)&out);
    }
    if (!r) {
        r = mb_objc_lookup_imp(receiver, sel, (uint64_t)(uintptr_t)&out);
    }
    if (!r || out.kind == MB_IMP_NONE || out.kind == MB_IMP_HOOK) return 0;
    if (out.kind == MB_IMP_GUEST) return 0;
    typedef uint64_t (*fn6_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                              uint64_t, uint64_t);
    fn6_t fn;
    memcpy(&fn, &out.imp, sizeof(fn));
    return fn(out.self, out.sel, a2, a3, a4, a5);
}

uint64_t mb_objc_msgSend_host(void *self, void *op, ...) {
    uint64_t a2 = 0, a3 = 0, a4 = 0, a5 = 0;
    (void)a2; (void)a3; (void)a4; (void)a5;
    return mb_host_dispatch_host_only((uint64_t)(uintptr_t)self,
                                      (uint64_t)(uintptr_t)op, a2, a3, a4, a5);
}
