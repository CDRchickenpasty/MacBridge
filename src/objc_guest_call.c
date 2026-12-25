/*
 * objc_guest_call.c — re-enter the ARM64 engine from host ObjC code
 * (KVC/KVO/notifications/invocation/proxy) and capture full x0/x1/v0
 * results.
 *
 * A guest IMP cannot be called from host C directly (the guest is ARM64
 * code interpreted by the engine), so it runs through a private synthetic
 * RX trampoline page (and an RW result slot) appended to a copy of the
 * current image's segments, like agent D's AppKit bridge.
 *
 * Nested calls: mb_a64_run() calls mb_build_stack(), which replaces the
 * process-wide stack window on every call.  The caller's stack must stay
 * acceptable to mem_ok() when the inner call returns, so every stack seen
 * by a guest call is appended as a segment to the main image (whose segs
 * are the base of every fake image) and to every active fake image.
 *
 * The trampoline also loads d0 from the result slot (+24) before calling
 * the guest IMP, so a caller can pass one floating-point argument (used
 * by KVO's generated double setters); x0, x1 and the returned d0 are
 * stored into the result slot.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "objc_internal.h"
#include "arm64.h"
#include "macho.h"
#include "dyld.h"
#include "shims.h"

/* Agent D's AppKit bridge records the running link context (NULL when no
 * guest is running). */
extern void *mb_appkit_get_link_ctx(void);

#define MB_GCALL_MAX_DEPTH 8
#define MB_GCALL_MAX_STACKS 32
#define MB_GCALL_PAGE 4096u

typedef struct {
    uint64_t vmaddr;
    uint64_t vmsize;
} mb_gcall_stack_t;

static mb_gcall_stack_t g_stacks[MB_GCALL_MAX_STACKS];
static int g_nstacks;
static mb_image_t *g_active[MB_GCALL_MAX_DEPTH];
static int g_nactive;
static int g_outer_primed;

/* Guest ARM64 trampoline (Wave 4: d0..d3 in, v0..v3 out):
 *   stp x29,x30,[sp,#-16]!; sub sp,sp,#16; str x17,[sp]; mov x29,sp
 *   ldr d0,[x17,#48]; ldr d1,[x17,#56]; ldr d2,[x17,#64]; ldr d3,[x17,#72]
 *   blr x16
 *   ldr x17,[sp]; add sp,sp,#16; ldp x29,x30,[sp],#16
 *   str x0,[x17]; str x1,[x17,#8]
 *   str d0,[x17,#16]; str d1,[x17,#24]; str d2,[x17,#32]; str d3,[x17,#40]
 *   ret
 * x16 = guest IMP, x17 = result slot (+0 x0, +8 x1, +16 d0..+40 d3 result,
 * +48 d0..+72 d3 argument); x0..x5 pass through. */
static const uint32_t g_call_stub_code[] = {
    0xA9BF7BFDu, /* stp x29, x30, [sp, #-16]! */
    0xD10043FFu, /* sub sp, sp, #16 */
    0xF90003F1u, /* str x17, [sp] */
    0x910003FDu, /* mov x29, sp */
    0xFD401A20u, /* ldr d0, [x17, #48] */
    0xFD401E21u, /* ldr d1, [x17, #56] */
    0xFD402222u, /* ldr d2, [x17, #64] */
    0xFD402623u, /* ldr d3, [x17, #72] */
    0xD63F0200u, /* blr x16 */
    0xF94003F1u, /* ldr x17, [sp] */
    0x910043FFu, /* add sp, sp, #16 */
    0xA8C17BFDu, /* ldp x29, x30, [sp], #16 */
    0xF9000220u, /* str x0, [x17] */
    0xF9000621u, /* str x1, [x17, #8] */
    0xFD000A20u, /* str d0, [x17, #16] */
    0xFD000E21u, /* str d1, [x17, #24] */
    0xFD001222u, /* str d2, [x17, #32] */
    0xFD001623u, /* str d3, [x17, #40] */
    0xD65F03C0u  /* ret */
};

static void mb_gcall_name(char dst[17], const char *src) {
    size_t n = strlen(src);
    if (n > 16) n = 16;
    memset(dst, 0, 17);
    memcpy(dst, src, n);
}

/* Append a mapped segment to img->segs unless [va, va+sz) is covered. */
int mb_objc_add_image_segment(void *addr, size_t size, int prot,
                              const char *name) {
    if (!addr || !size) return -1;
    void *lctx_v = mb_appkit_get_link_ctx();
    mb_link_ctx_t *ctx = lctx_v ? (mb_link_ctx_t *)lctx_v : NULL;
    mb_image_t *img = ctx && ctx->img ? ctx->img
                                      : (mb_image_t *)mb_objc_bootstrap_image();
    if (!img) img = (mb_image_t *)mb_objc_registration_image();
    if (!img) return -1;
    uint64_t va = (uint64_t)(uintptr_t)addr;
    uint64_t sz = (uint64_t)size;
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (va >= s->vmaddr && va + sz <= s->vmaddr + s->vmsize) return 0;
    }
    if (img->nsegs >= 256) return -1;
    mb_seg_map_t *ns = (mb_seg_map_t *)realloc(img->segs,
                                               (img->nsegs + 1) * sizeof(*ns));
    if (!ns) return -1;
    img->segs = ns;
    mb_seg_map_t *s = &ns[img->nsegs];
    memset(s, 0, sizeof(*s));
    mb_gcall_name(s->segname, name ? name : "__MB_OBJC");
    s->vmaddr = va;
    s->vmsize = sz;
    s->maxprot = (uint32_t)(prot | 3);
    s->initprot = (uint32_t)prot;
    s->mapped = 1;
    img->nsegs++;
    return 0;
}

static void mb_gcall_note_stack(uint64_t lo, uint64_t hi) {
    if (!lo || hi <= lo) return;
    for (int i = 0; i < g_nstacks; i++)
        if (g_stacks[i].vmaddr == lo && g_stacks[i].vmsize == hi - lo) return;
    if (g_nstacks < MB_GCALL_MAX_STACKS) {
        g_stacks[g_nstacks].vmaddr = lo;
        g_stacks[g_nstacks].vmsize = hi - lo;
        g_nstacks++;
    }
}

/* Make every active image (the main image and each fake image of a guest
 * call in progress) accept every stack seen so far for mem_ok(). */
static void mb_gcall_cover_stacks(mb_link_ctx_t *ctx) {
    for (int s = 0; s < g_nstacks; s++) {
        if (ctx && ctx->img)
            mb_objc_add_image_segment((void *)(uintptr_t)g_stacks[s].vmaddr,
                                      (size_t)g_stacks[s].vmsize, 3,
                                      "__MB_OBJC_OSTK");
        for (int i = 0; i < g_nactive; i++) {
            mb_image_t *img = g_active[i];
            if (!img) continue;
            uint64_t va = g_stacks[s].vmaddr, sz = g_stacks[s].vmsize;
            int covered = 0;
            for (size_t j = 0; j < img->nsegs; j++) {
                mb_seg_map_t *sg = &img->segs[j];
                if (va >= sg->vmaddr && va + sz <= sg->vmaddr + sg->vmsize) {
                    covered = 1;
                    break;
                }
            }
            if (covered) continue;
            if (img->nsegs >= 256) continue;
            mb_seg_map_t *ns = (mb_seg_map_t *)realloc(
                img->segs, (img->nsegs + 1) * sizeof(*ns));
            if (!ns) continue;
            img->segs = ns;
            mb_seg_map_t *sg = &ns[img->nsegs];
            memset(sg, 0, sizeof(*sg));
            mb_gcall_name(sg->segname, "__MB_OBJC_OSTK");
            sg->vmaddr = va;
            sg->vmsize = sz;
            sg->maxprot = 3;
            sg->initprot = 3;
            sg->mapped = 1;
            img->nsegs++;
        }
    }
}

int mb_objc_guest_call_v(uint64_t fn, const uint64_t gp[6],
                         const uint64_t fp[4], mb_objc_call_result_t *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!fn || !out || !gp) return 0;
    void *lctx_v = mb_appkit_get_link_ctx();
    if (!lctx_v) return 0;
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)lctx_v;
    if (!ctx->img) return 0;
    if (!g_outer_primed) {
        g_outer_primed = 1;
        (void)mb_objc_fp_snapshot();
    }

    uint8_t *ret_page = (uint8_t *)mmap(NULL, MB_GCALL_PAGE,
                                        PROT_READ | PROT_WRITE,
                                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (ret_page == MAP_FAILED) return 0;
    uint8_t *stub_page = (uint8_t *)mmap(NULL, MB_GCALL_PAGE,
                                         PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stub_page == MAP_FAILED) {
        munmap(ret_page, MB_GCALL_PAGE);
        return 0;
    }
    memcpy(stub_page, g_call_stub_code, sizeof(g_call_stub_code));
    if (mprotect(stub_page, MB_GCALL_PAGE, PROT_READ | PROT_EXEC) != 0) {
        munmap(stub_page, MB_GCALL_PAGE);
        munmap(ret_page, MB_GCALL_PAGE);
        return 0;
    }

    uint64_t cur_lo = 0, cur_hi = 0;
    mb_stack_bounds(&cur_lo, &cur_hi);
    mb_objc_lock();
    mb_gcall_note_stack(cur_lo, cur_hi);
    mb_gcall_cover_stacks(ctx);
    mb_objc_unlock();

    mb_image_t *src = ctx->img;
    size_t base_n = src->nsegs;
    size_t extra = 2;
    mb_seg_map_t *segs = (mb_seg_map_t *)calloc(base_n + extra, sizeof(*segs));
    if (!segs) {
        munmap(stub_page, MB_GCALL_PAGE);
        munmap(ret_page, MB_GCALL_PAGE);
        return 0;
    }
    if (base_n && src->segs)
        memcpy(segs, src->segs, base_n * sizeof(*segs));
    mb_seg_map_t *rs = &segs[base_n];
    memset(rs, 0, sizeof(*rs));
    mb_gcall_name(rs->segname, "__MB_OBJC_RET");
    rs->vmaddr = (uint64_t)(uintptr_t)ret_page;
    rs->vmsize = MB_GCALL_PAGE;
    rs->maxprot = 3;
    rs->initprot = 3;
    rs->mapped = 1;
    mb_seg_map_t *ss = &segs[base_n + 1];
    memset(ss, 0, sizeof(*ss));
    mb_gcall_name(ss->segname, "__MB_OBJC_STUB");
    ss->vmaddr = (uint64_t)(uintptr_t)stub_page;
    ss->vmsize = MB_GCALL_PAGE;
    ss->maxprot = 7;
    ss->initprot = 5;
    ss->mapped = 1;

    mb_image_t fake = *src;
    fake.segs = segs;
    fake.nsegs = base_n + extra;
    fake.entry_kind = MB_ENTRY_UNIXTHREAD;
    fake.entry = (uint64_t)(uintptr_t)stub_page;
    memset(&fake.thread, 0, sizeof(fake.thread));
    for (int i = 0; i < 6; i++) fake.thread.x[i] = gp[i];
    fake.thread.x[16] = fn;
    fake.thread.x[17] = (uint64_t)(uintptr_t)ret_page;
    fake.thread.x[30] = MB_SHIM_RETURN_PC;
    fake.thread.sp = 0;
    fake.thread.pc = (uint64_t)(uintptr_t)stub_page;
    fake.thread.cpsr = 0;

    /* d0..d3 arguments for the guest callee (double/HFA setter values). */
    for (int i = 0; i < 4; i++) {
        uint64_t bits = fp ? fp[i] : 0;
        memcpy(ret_page + 48 + (size_t)i * 8, &bits, sizeof(bits));
    }

    mb_objc_lock();
    if (g_nactive < MB_GCALL_MAX_DEPTH) g_active[g_nactive++] = &fake;
    mb_objc_unlock();

    mb_link_ctx_t fctx = *ctx;
    fctx.img = &fake;
    int exit_code = 0;
    char err[256] = {0};
    int rc = mb_a64_run(&fctx, 0, NULL, NULL, 0, &exit_code, err, sizeof(err));

    mb_objc_lock();
    for (int i = 0; i < g_nactive; i++) {
        if (g_active[i] == &fake) {
            for (int j = i + 1; j < g_nactive; j++)
                g_active[j - 1] = g_active[j];
            g_nactive--;
            break;
        }
    }
    mb_objc_unlock();

    if (rc == MB_OK) {
        volatile uint64_t *slot = (volatile uint64_t *)(uintptr_t)ret_page;
        out->x0 = slot[0];
        out->x1 = slot[1];
        for (int i = 0; i < 4; i++) {
            double v = 0.0;
            memcpy(&v, ret_page + 16 + (size_t)i * 8, sizeof(v));
            out->v[i] = v;
        }
        out->v0 = out->v[0];
        out->ok = 1;
    } else {
        fprintf(stderr, "mb-objc: guest call 0x%llx failed: %s\n",
                (unsigned long long)fn, err[0] ? err : "engine error");
    }
    /* A nested guest call made while this image was active reallocs the
     * segment array (mb_gcall_cover_stacks adds the caller stack as an
     * OSTK segment to every active image), so free the current pointer,
     * not the original allocation (which realloc already released). */
    free(fake.segs ? fake.segs : segs);
    munmap(stub_page, MB_GCALL_PAGE);
    munmap(ret_page, MB_GCALL_PAGE);
    return rc == MB_OK;
}

int mb_objc_guest_call(uint64_t fn, uint64_t x0, uint64_t x1, uint64_t x2,
                       uint64_t x3, uint64_t x4, uint64_t x5, uint64_t d0,
                       mb_objc_call_result_t *out) {
    uint64_t gp[6] = { x0, x1, x2, x3, x4, x5 };
    uint64_t fp[4] = { d0, 0, 0, 0 };
    return mb_objc_guest_call_v(fn, gp, fp, out);
}

int mb_objc_call_entry(void *imp, int imp_kind, uint64_t self, uint64_t sel,
                       uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                       uint64_t d0, mb_objc_call_result_t *out) {
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (!imp) return 0;
    if (imp_kind == MB_IMP_GUEST) {
        if (!mb_objc_guest_call((uint64_t)(uintptr_t)imp, self, sel, a2, a3,
                                a4, a5, d0, &r))
            return 0;
        r.ok = 1;
    } else if (imp_kind == MB_IMP_NONE || imp_kind == MB_IMP_HOOK) {
        return 0;
    } else {
        typedef uint64_t (*fn6_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                                   uint64_t, uint64_t);
        fn6_t fn;
        memcpy(&fn, &imp, sizeof(fn));
        r.x0 = fn(self, sel, a2, a3, a4, a5);
        r.x1 = 0;
        if (imp_kind == MB_IMP_HOST_DOUBLE) {
            double d = 0.0;
            memcpy(&d, &r.x0, sizeof(d));
            r.v0 = d;
            r.v[0] = d;
        } else if (imp_kind == MB_IMP_HOST_FLOAT) {
            uint32_t bits = (uint32_t)r.x0;
            float f = 0.0f;
            memcpy(&f, &bits, sizeof(f));
            r.v0 = (double)f;
            r.v[0] = r.v0;
        }
        r.ok = 1;
    }
    if (out) *out = r;
    return 1;
}

int mb_objc_send_result(void *target, void *sel, uint64_t a2, uint64_t a3,
                        uint64_t a4, uint64_t a5, mb_objc_call_result_t *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!target || !sel) return 0;
    mb_class_t *cls = *(mb_class_t **)target;
    if (!cls) return 0;
    mb_class_t *start = mb_objc_is_meta_class(cls) ? cls : cls;
    mb_method_entry_t *m =
        mb_objc_lookup_method_entry(start, (const char *)sel);
    if (!m) return 0;
    if (m->imp_kind == MB_IMP_HOOK || m->imp_kind == MB_IMP_NONE) return 0;
    if (!mb_objc_call_entry(m->imp, m->imp_kind, (uint64_t)(uintptr_t)target,
                            (uint64_t)(uintptr_t)sel, a2, a3, a4, a5, 0, out))
        return 0;
    out->ok = 1;
    return 1;
}

/* True when an IMP address lies in a segment of the main image (guest code). */
int mb_objc_imp_is_guest_code(const void *imp) {
    if (!imp) return 0;
    void *lctx_v = mb_appkit_get_link_ctx();
    mb_link_ctx_t *ctx = lctx_v ? (mb_link_ctx_t *)lctx_v : NULL;
    mb_image_t *img = ctx ? ctx->img : (mb_image_t *)mb_objc_bootstrap_image();
    if (!img) return 0;
    uint64_t a = (uint64_t)(uintptr_t)imp;
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (a >= s->vmaddr && a + 4 <= s->vmaddr + s->vmsize) {
            /* only executable segments hold code */
            if (s->initprot & 4) return 1;
        }
    }
    return 0;
}

/* IMP kind for a non-guest IMP from its type encoding (mirrors the
 * runtime's table); guest code addresses are classified by the caller. */
int mb_objc_imp_kind_for(const void *imp, const char *types) {
    if (imp && mb_objc_imp_is_guest_code(imp)) return MB_IMP_GUEST;
    if (!types) return MB_IMP_HOST_NORMAL;
    while (*types == 'r' || *types == 'n' || *types == 'N' ||
           *types == 'o' || *types == 'O' || *types == 'R' || *types == 'V')
        types++;
    while (*types >= '0' && *types <= '9') types++;
    if (*types == 'd') return MB_IMP_HOST_DOUBLE;
    if (*types == 'f') return MB_IMP_HOST_FLOAT;
    return MB_IMP_HOST_NORMAL;
}

/* --------------------------------------------------- struct getter trampoline */

/* Host helper called by the trampoline: returns the address of a 16-byte
 * guest-arena slot holding the struct value (objc_properties.c). */
extern void *mb_objc_prop_struct_get(void *self, void *sel);

static uint64_t mb_objc_struct_get_slot(uint64_t self, uint64_t sel,
                                        uint64_t a2, uint64_t a3,
                                        uint64_t a4, uint64_t a5) {
    (void)a2; (void)a3; (void)a4; (void)a5;
    return (uint64_t)(uintptr_t)mb_objc_prop_struct_get((void *)(uintptr_t)self,
                                                        (void *)(uintptr_t)sel);
}

/* Guest trampoline returning a 16-byte composite in x0/x1:
 *   stp x29,x30,[sp,#-16]!
 *   ldr x16, [pc, #0xfc]    ; host helper address stored at page+0x100
 *                           ; (the ldr is at page+4, so pc+0xfc = page+0x100)
 *   blr x16                 ; x0 = result slot pointer (guest arena)
 *   mov x9, x0
 *   ldr x1, [x9, #8]
 *   ldr x0, [x9]
 *   ldp x29,x30,[sp],#16
 *   ret
 */
static const uint32_t g_struct_get_code[] = {
    0xA9BF7BFDu, /* stp x29, x30, [sp, #-16]! */
    0x580007F0u, /* ldr x16, [pc, #0xfc] -> literal at page+0x100 */
    0xD63F0200u, /* blr x16 */
    0xAA0003E9u, /* mov x9, x0 */
    0xF9400521u, /* ldr x1, [x9, #8] */
    0xF9400120u, /* ldr x0, [x9] */
    0xA8C17BFDu, /* ldp x29, x30, [sp], #16 */
    0xD65F03C0u  /* ret */
};

void *mb_objc_struct_get_trampoline(void) {
    static uint8_t *page;
    if (page) return page;
    uint8_t *p = (uint8_t *)mmap(NULL, MB_GCALL_PAGE,
                                  PROT_READ | PROT_WRITE,
                                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objcdbg struct-get trampoline: mmap failed\n");
        return NULL;
    }
    memset(p, 0, MB_GCALL_PAGE);
    memcpy(p, g_struct_get_code, sizeof(g_struct_get_code));
    uint64_t helper = (uint64_t)(uintptr_t)&mb_objc_struct_get_slot;
    memcpy(p + 0x100, &helper, sizeof(helper));
    if (mprotect(p, MB_GCALL_PAGE, PROT_READ | PROT_EXEC) != 0) {
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objcdbg struct-get trampoline: mprotect failed\n");
        munmap(p, MB_GCALL_PAGE);
        return NULL;
    }
    int arc = mb_objc_add_image_segment(p, MB_GCALL_PAGE, 5, "__MB_OBJC_TRAMP");
    if (arc != 0) {
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objcdbg struct-get trampoline: add segment rc=%d\n",
                    arc);
        munmap(p, MB_GCALL_PAGE);
        return NULL;
    }
    page = p;
    return page;
}

/* ------------------------------------------------------ HFA getter trampoline */

/* DC4.1 (a): the geometry HFA property getter is a guest IMP that loads
 * d0..d3 from a 32-byte guest-arena slot filled by the host helper
 * mb_objc_prop_hfa_get (objc_properties.c).  The caller reads the HFA
 * result from v0..v3 (CGPoint/CGSize d0..d1, CGRect d0..d3). */
extern void *mb_objc_prop_hfa_get(void *self, void *sel);

static uint64_t mb_objc_hfa_get_slot(uint64_t self, uint64_t sel,
                                      uint64_t a2, uint64_t a3,
                                      uint64_t a4, uint64_t a5) {
    (void)a2; (void)a3; (void)a4; (void)a5;
    return (uint64_t)(uintptr_t)mb_objc_prop_hfa_get((void *)(uintptr_t)self,
                                                      (void *)(uintptr_t)sel);
}

/* Guest trampoline returning an HFA geometry struct in d0..d3:
 *   stp x29,x30,[sp,#-16]!
 *   ldr x16, [pc, #0xfc]    ; host helper address stored at page+0x100
 *   blr x16                 ; x0 = result slot pointer (guest arena)
 *   mov x9, x0
 *   ldr d0, [x9]
 *   ldr d1, [x9, #8]
 *   ldr d2, [x9, #16]
 *   ldr d3, [x9, #24]
 *   ldp x29,x30,[sp],#16
 *   ret
 */
static const uint32_t g_hfa_get_code[] = {
    0xA9BF7BFDu, /* stp x29, x30, [sp, #-16]! */
    0x580007F0u, /* ldr x16, [pc, #0xfc] -> literal at page+0x100 */
    0xD63F0200u, /* blr x16 */
    0xAA0003E9u, /* mov x9, x0 */
    0xFD400120u, /* ldr d0, [x9] */
    0xFD400521u, /* ldr d1, [x9, #8] */
    0xFD400922u, /* ldr d2, [x9, #16] */
    0xFD400D23u, /* ldr d3, [x9, #24] */
    0xA8C17BFDu, /* ldp x29, x30, [sp], #16 */
    0xD65F03C0u  /* ret */
};

void *mb_objc_hfa_get_trampoline(void) {
    static uint8_t *page;
    if (page) return page;
    uint8_t *p = (uint8_t *)mmap(NULL, MB_GCALL_PAGE,
                                  PROT_READ | PROT_WRITE,
                                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    memset(p, 0, MB_GCALL_PAGE);
    memcpy(p, g_hfa_get_code, sizeof(g_hfa_get_code));
    uint64_t helper = (uint64_t)(uintptr_t)&mb_objc_hfa_get_slot;
    memcpy(p + 0x100, &helper, sizeof(helper));
    if (mprotect(p, MB_GCALL_PAGE, PROT_READ | PROT_EXEC) != 0) {
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objcdbg hfa-get trampoline: mprotect failed\n");
        munmap(p, MB_GCALL_PAGE);
        return NULL;
    }
    int arc = mb_objc_add_image_segment(p, MB_GCALL_PAGE, 5, "__MB_OBJC_TRAMP");
    if (arc != 0) {
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objcdbg hfa-get trampoline: add segment rc=%d\n",
                    arc);
        munmap(p, MB_GCALL_PAGE);
        return NULL;
    }
    page = p;
    return page;
}

/* ------------------------------------------------ generic host-call trampoline */

/* A guest stub page that calls one host function with x0 and returns.
 * Used to schedule host work on E's dispatch queues through
 * mb_dispatch_async_f (notification queue flush / queued block delivery):
 * dispatch runs the page as guest code, the page calls the host function
 * (x0 = the dispatch context) and returns.  One page per distinct
 * host_fn (up to 4). */
static void *g_htramp_fn[4];
static uint8_t *g_htramp_page[4];
static int g_nhtramp;

static const uint32_t g_host_call_code[] = {
    0xA9BF7BFDu, /* stp x29, x30, [sp, #-16]! */
    0x580007F0u, /* ldr x16, [pc, #0xfc] -> literal at page+0x100 */
    0xD63F0200u, /* blr x16 */
    0xA8C17BFDu, /* ldp x29, x30, [sp], #16 */
    0xD65F03C0u  /* ret */
};

void *mb_objc_host_trampoline(void *host_fn) {
    if (!host_fn) return NULL;
    for (int i = 0; i < g_nhtramp; i++)
        if (g_htramp_fn[i] == host_fn) return g_htramp_page[i];
    if (g_nhtramp >= 4) return NULL;
    uint8_t *p = (uint8_t *)mmap(NULL, MB_GCALL_PAGE,
                                  PROT_READ | PROT_WRITE,
                                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    memset(p, 0, MB_GCALL_PAGE);
    memcpy(p, g_host_call_code, sizeof(g_host_call_code));
    uint64_t fn = (uint64_t)(uintptr_t)host_fn;
    memcpy(p + 0x100, &fn, sizeof(fn));
    if (mprotect(p, MB_GCALL_PAGE, PROT_READ | PROT_EXEC) != 0) {
        munmap(p, MB_GCALL_PAGE);
        return NULL;
    }
    if (mb_objc_add_image_segment(p, MB_GCALL_PAGE, 5, "__MB_OBJC_TRAMP") != 0) {
        munmap(p, MB_GCALL_PAGE);
        return NULL;
    }
    g_htramp_fn[g_nhtramp] = host_fn;
    g_htramp_page[g_nhtramp] = p;
    g_nhtramp++;
    return p;
}
