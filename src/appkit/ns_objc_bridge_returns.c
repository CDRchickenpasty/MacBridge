/*
 * ns_objc_bridge_returns.c — full-width return capture for guest IMPs
 * called from the host side of AppKit's ObjC bridge (DD-E4 a).
 *
 * Re-enters the ARM64 engine through a private synthetic RX trampoline
 * page (and an RW result slot) appended to a copy of the current image's
 * segments.  The trampoline calls the guest IMP and stores the full x0,
 * x1 and v0/d0 return registers into the result slot before returning to
 * MB_SHIM_RETURN_PC (the engine's sentinel).  No arm64.c edit is needed.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "ns_objc_bridge_returns.h"
#include "ns_appkit_internal.h"
#include "../mb_objc.h"
#include "../mb_cf.h"
#include "../shims.h"
#include "../dyld.h"
#include "../macho.h"
#include "../arm64.h"
#include "../objc_internal.h"

extern void *mb_appkit_get_link_ctx(void);

/* Setter registered in macho.c by apply_registration.py: mb_a64_run()
 * builds a fresh stack and replaces the process-wide stack bounds, so the
 * host adapter saves the caller's bounds and restores them after the
 * nested guest IMP returns.  Weak so a standalone D build still links. */
extern void mb_stack_set_bounds(uint64_t lo, uint64_t hi)
    __attribute__((weak));

#define MB_RET_PAGE 4096u
#define MB_STUB_PAGE 4096u

/* Guest ARM64 trampoline:
 *   stp x29,x30,[sp,#-16]!; sub sp,sp,#16; str x17,[sp]; mov x29,sp
 *   blr x16
 *   ldr x17,[sp]; add sp,sp,#16; ldp x29,x30,[sp],#16
 *   str x0,[x17]; str x1,[x17,#8]; str d0,[x17,#16]
 *   ret
 * x16 = guest IMP, x17 = result slot; original x0..x5 pass through. */
static const uint32_t g_imp_stub_code[] = {
    0xA9BF7BFDu, /* stp x29, x30, [sp, #-16]! */
    0xD10043FFu, /* sub sp, sp, #16 */
    0xF90003F1u, /* str x17, [sp] */
    0x910003FDu, /* mov x29, sp */
    0xD63F0200u, /* blr x16 */
    0xF94003F1u, /* ldr x17, [sp] */
    0x910043FFu, /* add sp, sp, #16 */
    0xA8C17BFDu, /* ldp x29, x30, [sp], #16 */
    0xF9000220u, /* str x0, [x17] */
    0xF9000621u, /* str x1, [x17, #8] */
    0xFD000A20u, /* str d0, [x17, #16] */
    0xD65F03C0u  /* ret */
};

int mb_appkit_guest_imp_call_available(void) {
    void *ctx = mb_appkit_get_link_ctx();
    return ctx != NULL;
}

int mb_appkit_guest_imp_call(uint64_t fn, uint64_t self, uint64_t selector,
                             uint64_t a2, uint64_t a3, uint64_t a4,
                             uint64_t a5, mb_appkit_imp_result_t *out) {
    static uint64_t g_outer_lo, g_outer_hi;
    if (out) memset(out, 0, sizeof(*out));
    if (!fn || !out) return 0;
    void *lctx_v = mb_appkit_get_link_ctx();
    if (!lctx_v) return 0;
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)lctx_v;
    if (!ctx->img) return 0;
    /* The first re-entry runs while the original outer guest stack bounds
     * are current; remember them because mb_a64_run() replaces the bounds
     * window on every nested call.  Prime the runtime's FP snapshot there. */
    uint64_t saved_lo = 0, saved_hi = 0;
    mb_stack_bounds(&saved_lo, &saved_hi);
    if (!g_outer_lo) {
        g_outer_lo = saved_lo;
        g_outer_hi = saved_hi;
        (void)mb_objc_fp_snapshot();
    }

    uint8_t *ret_page = (uint8_t *)mmap(NULL, MB_RET_PAGE,
                                        PROT_READ | PROT_WRITE,
                                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (ret_page == MAP_FAILED) return 0;
    uint8_t *stub_page = (uint8_t *)mmap(NULL, MB_STUB_PAGE,
                                         PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stub_page == MAP_FAILED) {
        munmap(ret_page, MB_RET_PAGE);
        return 0;
    }
    memcpy(stub_page, g_imp_stub_code, sizeof(g_imp_stub_code));
    if (mprotect(stub_page, MB_STUB_PAGE, PROT_READ | PROT_EXEC) != 0) {
        munmap(stub_page, MB_STUB_PAGE);
        munmap(ret_page, MB_RET_PAGE);
        return 0;
    }

    mb_image_t *src = ctx->img;
    size_t base_n = src->nsegs;
    int add_stack = g_outer_lo && g_outer_hi > g_outer_lo;
    size_t extra_segs = add_stack ? 3 : 2;
    mb_seg_map_t *segs = (mb_seg_map_t *)calloc(base_n + extra_segs,
                                                sizeof(*segs));
    if (!segs) {
        munmap(stub_page, MB_STUB_PAGE);
        munmap(ret_page, MB_RET_PAGE);
        return 0;
    }
    if (base_n && src->segs)
        memcpy(segs, src->segs, base_n * sizeof(*segs));
    mb_seg_map_t *rs = &segs[base_n];
    memset(rs, 0, sizeof(*rs));
    memcpy(rs->segname, "__MB_OBJC_RET", 14);
    rs->vmaddr = (uint64_t)(uintptr_t)ret_page;
    rs->vmsize = MB_RET_PAGE;
    rs->maxprot = 3;
    rs->initprot = 3;
    rs->mapped = 1;
    mb_seg_map_t *ss = &segs[base_n + 1];
    memset(ss, 0, sizeof(*ss));
    memcpy(ss->segname, "__MB_OBJC_STUB", 15);
    ss->vmaddr = (uint64_t)(uintptr_t)stub_page;
    ss->vmsize = MB_STUB_PAGE;
    ss->maxprot = 7;
    ss->initprot = 5;
    ss->mapped = 1;
    if (add_stack) {
        /* The outer guest stack holds the guest arena (ObjC objects) and the
         * FP snapshot; mb_a64_run() replaces the process-wide stack bounds
         * during re-entry, so keep the outer stack mapped as a segment. */
        mb_seg_map_t *os = &segs[base_n + 2];
        memset(os, 0, sizeof(*os));
        memcpy(os->segname, "__MB_OBJC_OSTK", 15);
        os->vmaddr = g_outer_lo;
        os->vmsize = g_outer_hi - g_outer_lo;
        os->maxprot = 3;
        os->initprot = 3;
        os->mapped = 1;
    }

    mb_image_t fake = *src;
    fake.segs = segs;
    fake.nsegs = base_n + extra_segs;
    fake.entry_kind = MB_ENTRY_UNIXTHREAD;
    fake.entry = (uint64_t)(uintptr_t)stub_page;
    memset(&fake.thread, 0, sizeof(fake.thread));
    fake.thread.x[0] = self;
    fake.thread.x[1] = selector;
    fake.thread.x[2] = a2;
    fake.thread.x[3] = a3;
    fake.thread.x[4] = a4;
    fake.thread.x[5] = a5;
    fake.thread.x[16] = fn;
    fake.thread.x[17] = (uint64_t)(uintptr_t)ret_page;
    fake.thread.x[30] = MB_SHIM_RETURN_PC;
    fake.thread.sp = 0;
    fake.thread.pc = (uint64_t)(uintptr_t)stub_page;
    fake.thread.cpsr = 0;

    mb_link_ctx_t fctx = *ctx;
    fctx.img = &fake;
    int exit_code = 0;
    char err[256] = {0};
    int rc = mb_a64_run(&fctx, 0, NULL, NULL, 0, &exit_code, err, sizeof(err));
    /* Resume the suspended guest engine on its own stack bounds. */
    if (saved_lo && mb_stack_set_bounds)
        mb_stack_set_bounds(saved_lo, saved_hi);
    if (rc == MB_OK) {
        volatile uint64_t *slot = (volatile uint64_t *)(uintptr_t)ret_page;
        out->x0 = slot[0];
        out->x1 = slot[1];
        double v = 0.0;
        memcpy(&v, ret_page + 16, sizeof(v));
        out->v0 = v;
        out->ok = 1;
    } else {
        fprintf(stderr, "mb-appkit: guest IMP 0x%llx failed: %s\n",
                (unsigned long long)fn, err[0] ? err : "engine error");
    }
    if (mb_guest_exit_requested) CFRunLoopStop(CFRunLoopGetCurrent());
    free(segs);
    munmap(stub_page, MB_STUB_PAGE);
    munmap(ret_page, MB_RET_PAGE);
    return rc == MB_OK;
}

int mb_appkit_guest_imp_call_typed(uint64_t fn, uint64_t self,
                                   uint64_t selector, uint64_t a2,
                                   uint64_t a3, uint64_t a4, uint64_t a5,
                                   mb_appkit_imp_return_kind_t kind,
                                   mb_appkit_imp_result_t *out) {
    (void)kind; /* x0/x1/v0 are all captured; kind selects the accessor */
    return mb_appkit_guest_imp_call(fn, self, selector, a2, a3, a4, a5, out);
}

int mb_appkit_bridge_send_result(void *obj, const char *selector,
                                 uint64_t arg1, uint64_t arg2,
                                 mb_appkit_imp_return_kind_t kind,
                                 mb_appkit_imp_result_t *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!obj || !selector || !out) return 0;
    mb_objc_runtime_init();
    void *sel = sel_registerName(selector);
    mb_lookup_out_t lo;
    memset(&lo, 0, sizeof(lo));
    uint64_t found = mb_objc_lookup_imp((uint64_t)(uintptr_t)obj,
                                         (uint64_t)(uintptr_t)sel,
                                         (uint64_t)(uintptr_t)&lo);
    if (!found || lo.kind == MB_IMP_NONE || lo.kind == MB_IMP_HOOK) return 0;
    if (lo.kind == MB_IMP_GUEST) {
        if (!mb_appkit_guest_imp_call(lo.imp, lo.self, lo.sel,
                                      arg1, arg2, 0, 0, out))
            return 0;
        return 1;
    }
    typedef uint64_t (*fn6_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                               uint64_t, uint64_t);
    typedef double (*fnd_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                            uint64_t, uint64_t);
    if (kind == MB_APPKIT_RET_DOUBLE || lo.kind == MB_IMP_HOST_DOUBLE) {
        fnd_t fn;
        memcpy(&fn, &lo.imp, sizeof(fn));
        out->v0 = fn(lo.self, lo.sel, arg1, arg2, 0, 0);
        if (lo.kind == MB_IMP_HOST_DOUBLE) {
            out->ok = 1;
            return 1;
        }
    }
    fn6_t fn;
    memcpy(&fn, &lo.imp, sizeof(fn));
    out->x0 = fn(lo.self, lo.sel, arg1, arg2, 0, 0);
    out->ok = 1;
    return 1;
}
