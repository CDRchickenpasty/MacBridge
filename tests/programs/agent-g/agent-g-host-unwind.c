/*
 * agent-g-host-unwind.c — host-side unit tests for the ARM64 unwinder.
 *
 * Builds handcrafted .eh_frame CIE/FDE records, an LSDA with a catch-all
 * handler and compact-unwind __unwind_info pages, then checks CFA/RA
 * restoration, LSDA call-site selection, remember/restore state, register
 * rules, expressions and the _Unwind_RaiseException phase1/phase2 path.
 *
 * Output lines have the form "RESULT host <name> PASS|FAIL".
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../../../src/mb_unwind.h"

static int g_fail;

static void check(const char *name, int cond) {
    printf("RESULT host %s %s\n", name, cond ? "PASS" : "FAIL");
    if (!cond) g_fail++;
}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }

static size_t put_uleb(uint8_t *p, uint64_t v) {
    size_t n = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7f);
        v >>= 7;
        if (v) b |= 0x80;
        p[n++] = b;
    } while (v);
    return n;
}

static size_t put_sleb(uint8_t *p, int64_t v) {
    size_t n = 0;
    int more = 1;
    while (more) {
        uint8_t b = (uint8_t)(v & 0x7f);
        v >>= 7;
        if ((v == 0 && !(b & 0x40)) || (v == -1 && (b & 0x40))) more = 0;
        else b |= 0x80;
        p[n++] = b;
    }
    return n;
}

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
    size_t cie_off;
    int has_lsda;
    int has_pers;
} eh_t;

static int eh_begin(eh_t *e, uint8_t *buf, size_t cap, const char *aug,
                    uintptr_t personality) {
    memset(e, 0, sizeof(*e));
    e->buf = buf;
    e->cap = cap;
    e->cie_off = 0;
    e->has_lsda = strchr(aug, 'L') != NULL;
    e->has_pers = strchr(aug, 'P') != NULL;
    if (cap < 64) return 0;
    put32(buf + 0, 0); /* length placeholder */
    size_t p = 4;
    put32(buf + p, 0); p += 4; /* CIE id */
    buf[p++] = 1;              /* version */
    size_t a = strlen(aug) + 1;
    memcpy(buf + p, aug, a); p += a;
    p += put_uleb(buf + p, 1);           /* code alignment */
    p += put_sleb(buf + p, -8);           /* data alignment */
    buf[p++] = 30;                        /* return address register */
    if (aug[0] == 'z') {
        uint8_t ad[16];
        size_t an = 0;
        for (const char *c = aug + 1; *c; c++) {
            if (*c == 'P') {
                ad[an++] = 0x00; /* absptr */
                put64(ad + an, (uint64_t)personality);
                an += 8;
            } else if (*c == 'L') {
                ad[an++] = 0x00; /* absptr */
            } else if (*c == 'R') {
                ad[an++] = 0x00; /* absptr */
            }
        }
        p += put_uleb(buf + p, an);
        memcpy(buf + p, ad, an); p += an;
    }
    size_t content = p - 4;
    put32(buf + 0, (uint32_t)content);
    e->len = p;
    return 1;
}

static int eh_add_fde(eh_t *e, uint32_t pc_start, uint32_t range,
                      uintptr_t lsda, const uint8_t *cfi, size_t cfi_len) {
    if (e->len + 64 + cfi_len > e->cap) return 0;
    size_t start = e->len;
    put32(e->buf + start, 0);
    size_t p = start + 4;
    size_t cie_ptr_field = p;
    put32(e->buf + p, 0); p += 4;
    put32(e->buf + (size_t)(cie_ptr_field), (uint32_t)(cie_ptr_field - e->cie_off));
    put64(e->buf + p, (uint64_t)pc_start); p += 8;
    put64(e->buf + p, (uint64_t)range); p += 8;
    if (e->has_lsda) {
        p += put_uleb(e->buf + p, 8);
        put64(e->buf + p, (uint64_t)lsda); p += 8;
    } else {
        /* The augmentation string starts with 'z' in all tests. */
        p += put_uleb(e->buf + p, 0);
    }
    if (cfi_len) { memcpy(e->buf + p, cfi, cfi_len); p += cfi_len; }
    uint32_t content = (uint32_t)(p - (start + 4));
    put32(e->buf + start, content);
    e->len = p;
    return 1;
}

/* Standard frame CFI: CFA=sp+16, x29 at CFA-16, x30 at CFA-8. */
static const uint8_t g_cfi_frame[] = {
    0x0c, 31, 16,      /* DW_CFA_def_cfa sp, 16 */
    0x80 | 29, 2,      /* DW_CFA_offset x29, 2 */
    0x80 | 30, 1       /* DW_CFA_offset x30, 1 */
};

static void init_stack(uint64_t *stack, size_t n) {
    memset(stack, 0, n * sizeof(stack[0]));
}

static void test_dwarf_frame_step(void) {
    uint8_t eh[512];
    eh_t e;
    uint64_t stack[64];
    init_stack(stack, 64);
    uintptr_t sp0 = (uintptr_t)&stack[8];
    uint64_t fp_saved = 0x12345678ULL;
    uint64_t ra_saved = 0x500000ULL;
    stack[8] = fp_saved;
    stack[9] = ra_saved;
    eh_begin(&e, eh, sizeof(eh), "zR", 0);
    eh_add_fde(&e, 0x400000u, 0x40u, 0, g_cfi_frame, sizeof(g_cfi_frame));
    mb_unwind_test_reset();
    mb_unwind_test_add_eh_frame(eh, e.len);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x400000u + 0x20u;
    st.x[30] = st.pc;
    st.x[29] = 0xaaaaULL;
    st.sp = sp0;
    int ok = mb_unwind_step_state(&st);
    check("dwarf-frame-step", ok == 1);
    check("dwarf-frame-sp", st.sp == sp0 + 16);
    check("dwarf-frame-pc", st.pc == ra_saved && st.x[30] == ra_saved);
    check("dwarf-frame-fp", st.x[29] == fp_saved);
}

static void test_dwarf_advance_boundary(void) {
    uint8_t eh[512];
    eh_t e;
    uint64_t stack[64];
    init_stack(stack, 64);
    uintptr_t fp = (uintptr_t)&stack[20];
    uint64_t old_fp = 0x1111ULL, old_ra = 0x600001ULL;
    uint64_t new_fp = 0x2222ULL, new_ra = 0x600002ULL;
    stack[20] = old_fp; stack[21] = old_ra;  /* CFA = fp+16 */
    stack[22] = new_fp; stack[23] = new_ra;  /* CFA = fp+32 */
    uint8_t cfi[] = {
        0x0c, 29, 16,        /* def_cfa x29, 16 */
        0x80 | 29, 2,
        0x80 | 30, 1,
        0x44,                /* advance_loc 4 * 1 */
        0x0e, 32             /* def_cfa_offset 32 */
    };
    eh_begin(&e, eh, sizeof(eh), "zR", 0);
    eh_add_fde(&e, 0x500000u, 0x40u, 0, cfi, sizeof(cfi));
    mb_unwind_test_reset();
    mb_unwind_test_add_eh_frame(eh, e.len);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x500000u + 3u; /* site offset 2: before the advance */
    st.x[30] = st.pc;
    st.x[29] = fp;
    st.sp = (uintptr_t)&stack[0];
    int ok1 = mb_unwind_step_state(&st);
    check("dwarf-advance-before", ok1 == 1 && st.pc == old_ra &&
                                       st.sp == fp + 16 && st.x[29] == old_fp);
    memset(&st, 0, sizeof(st));
    st.pc = 0x500000u + 9u; /* site offset 8: after the advance */
    st.x[30] = st.pc;
    st.x[29] = fp;
    st.sp = (uintptr_t)&stack[0];
    int ok2 = mb_unwind_step_state(&st);
    check("dwarf-advance-after", ok2 == 1 && st.pc == new_ra &&
                                      st.sp == fp + 32 && st.x[29] == new_fp);
}

static void test_dwarf_remember_state(void) {
    uint8_t eh[512];
    eh_t e;
    uint64_t stack[64];
    init_stack(stack, 64);
    uintptr_t sp0 = (uintptr_t)&stack[8];
    stack[8] = 0x7777ULL;
    stack[9] = 0x600100ULL;
    uint8_t cfi[] = {
        0x0c, 31, 16,
        0x11, 29, 2,          /* offset_extended_sf x29, 2 * -8 */
        0x11, 30, 1,          /* offset_extended_sf x30, 1 * -8 */
        0x0a,                 /* remember_state */
        0x0e, 32,             /* def_cfa_offset 32 */
        0x0b                  /* restore_state */
    };
    eh_begin(&e, eh, sizeof(eh), "zR", 0);
    eh_add_fde(&e, 0x600000u, 0x40u, 0, cfi, sizeof(cfi));
    mb_unwind_test_reset();
    mb_unwind_test_add_eh_frame(eh, e.len);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x600000u + 0x10u;
    st.x[30] = st.pc;
    st.sp = sp0;
    int ok = mb_unwind_step_state(&st);
    check("dwarf-remember-state", ok == 1 && st.sp == sp0 + 16 &&
                                       st.pc == 0x600100ULL &&
                                       st.x[29] == 0x7777ULL);
}

static void test_dwarf_register_rule(void) {
    uint8_t eh[512];
    eh_t e;
    uint64_t stack[32];
    init_stack(stack, 32);
    uint8_t cfi[] = {
        0x0c, 31, 16,
        0x09, 30, 29          /* DW_CFA_register x30 = x29 */
    };
    eh_begin(&e, eh, sizeof(eh), "zR", 0);
    eh_add_fde(&e, 0x700000u, 0x40u, 0, cfi, sizeof(cfi));
    mb_unwind_test_reset();
    mb_unwind_test_add_eh_frame(eh, e.len);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    uintptr_t sp0 = (uintptr_t)&stack[8];
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x700000u + 0x10u;
    st.x[30] = st.pc;
    st.x[29] = 0x700777u;
    st.sp = sp0;
    int ok = mb_unwind_step_state(&st);
    check("dwarf-register-rule", ok == 1 && st.pc == 0x700777u &&
                                      st.x[30] == 0x700777u &&
                                      st.sp == sp0 + 16);
}

static void test_dwarf_cfa_expression(void) {
    uint8_t eh[512];
    eh_t e;
    uint64_t stack[64];
    init_stack(stack, 64);
    uintptr_t sp0 = (uintptr_t)&stack[8];
    stack[8] = 0x8888ULL;
    stack[9] = 0x700100ULL;
    uint8_t cfi[] = {
        0x0f, 2, 0x8f, 16,    /* def_cfa_expression: breg31 + 16 */
        0x80 | 29, 2,
        0x80 | 30, 1
    };
    eh_begin(&e, eh, sizeof(eh), "zR", 0);
    eh_add_fde(&e, 0x780000u, 0x40u, 0, cfi, sizeof(cfi));
    mb_unwind_test_reset();
    mb_unwind_test_add_eh_frame(eh, e.len);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x780000u + 0x10u;
    st.x[30] = st.pc;
    st.sp = sp0;
    int ok = mb_unwind_step_state(&st);
    check("dwarf-cfa-expression", ok == 1 && st.sp == sp0 + 16 &&
                                       st.pc == 0x700100ULL &&
                                       st.x[29] == 0x8888ULL);
}

static void test_unwind_raise_lsda(void) {
    /* CIE with a personality and an LSDA; FDE covers 0x800000..0x800080;
     * the LSDA call site [0,0x20) jumps to func+0x40 with action 1 whose
     * action record chain is cleanup (ttype 0) -> catch-all (ttype 1). */
    uint8_t lsda[32];
    memset(lsda, 0, sizeof(lsda));
    lsda[0] = 0xff;           /* lpStartEncoding = omit */
    lsda[1] = 0x03;           /* ttypeEncoding = udata4 */
    /* classInfo = byte 3 + offset; type entry (0) at byte 16, classInfo at 20 */
    lsda[2] = 20 - 3;         /* classInfoOffset = 17 */
    lsda[3] = 0x01;           /* callSiteEncoding = uleb128 */
    lsda[4] = 4;              /* call site table length */
    lsda[5] = 0;              /* start = 0 */
    lsda[6] = 0x20;           /* length = 0x20 */
    lsda[7] = 0x40;           /* landingPad = 0x40 */
    lsda[8] = 1;              /* actionEntry = 1 */
    lsda[9] = 0;              /* action 1: ttype 0 (cleanup) */
    lsda[10] = 1;             /* offset to next action record (from +1) */
    lsda[11] = 1;             /* action 2: ttype 1 (catch-all) */
    lsda[12] = 0;             /* no further actions */
    /* type entry 1 at bytes 16..19 is zero => catch(...) */
    uint8_t eh[512];
    eh_t e;
    eh_begin(&e, eh, sizeof(eh), "zPLR",
             (uintptr_t)&__objc_personality_v0);
    eh_add_fde(&e, 0x800000u, 0x80u, (uintptr_t)lsda, g_cfi_frame,
               sizeof(g_cfi_frame));
    mb_unwind_test_reset();
    mb_unwind_test_add_eh_frame(eh, e.len);
    mb_unwind_test_add_memory(lsda, sizeof(lsda));
    mb_unwind_state_t root;
    memset(&root, 0, sizeof(root));
    root.pc = 0x800000u + 0x20u;
    root.x[30] = root.pc;
    root.sp = (uintptr_t)0x12340000u;
    root.x[29] = 0x2222ULL;
    struct _Unwind_Exception exc;
    memset(&exc, 0, sizeof(exc));
    exc.exception_class = 0x1234ULL;
    mb_unwind_set_current(&root);
    _Unwind_Reason_Code rc = _Unwind_RaiseException(&exc);
    int redir = mb_unwind_take_redirect();
    mb_unwind_set_current(NULL);
    check("raise-lsda-return", rc == _URC_NO_REASON);
    check("raise-lsda-redirect", redir == 1);
    check("raise-lsda-landing-pad", root.pc == 0x800040u);
    check("raise-lsda-selector", root.x[1] == 1);
    check("raise-lsda-exc-ptr", root.x[0] == (uint64_t)(uintptr_t)&exc);
    check("raise-lsda-sp", root.sp == 0x12340000u);
}

static uint8_t *build_compact_ui(uint8_t *buf, size_t size, uint32_t encoding,
                                 uint32_t func_off, uint32_t next_off) {
    memset(buf, 0, size);
    /* header: version, common off/count, pers off/count, index off/count */
    put32(buf + 0, 1);
    put32(buf + 4, 0x1c);
    put32(buf + 8, 1);
    put32(buf + 12, 0x20);
    put32(buf + 16, 0);
    put32(buf + 20, 0x20);
    put32(buf + 24, 2);
    put32(buf + 0x1c, encoding);
    /* index entry 0: functionOffset, second-level page, lsda array start */
    put32(buf + 0x20, func_off);
    put32(buf + 0x24, 0x38);
    put32(buf + 0x28, 0x48);
    /* index entry 1: sentinel */
    put32(buf + 0x2c, next_off);
    put32(buf + 0x30, 0);
    put32(buf + 0x34, 0x48);
    /* compressed second-level page at 0x38 */
    put32(buf + 0x38, 3);          /* kind */
    memcpy(buf + 0x3c, &(uint16_t){12}, 2); /* entryPageOffset */
    memcpy(buf + 0x3e, &(uint16_t){1}, 2);  /* entryCount */
    memcpy(buf + 0x40, &(uint16_t){0}, 2);  /* encodingsPageOffset */
    memcpy(buf + 0x42, &(uint16_t){0}, 2);  /* encodingsCount */
    put32(buf + 0x44, 0);          /* entry: enc index 0, func offset 0 */
    return buf;
}

static void test_compact_frame(void) {
    uint8_t ui[128];
    build_compact_ui(ui, sizeof(ui), 0x04000000u, 0x1000u, 0x2000u);
    uint64_t stack[64];
    init_stack(stack, 64);
    uintptr_t fp = (uintptr_t)&stack[20];
    uint64_t saved_fp = 0x3333ULL, ra = 0x900001ULL;
    stack[20] = saved_fp;
    stack[21] = ra;
    mb_unwind_test_reset();
    mb_unwind_test_add_unwind_info(ui, sizeof(ui), 0x10000000u);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x10000000u + 0x1000u + 0x20u;
    st.x[30] = st.pc;
    st.x[29] = fp;
    st.sp = (uintptr_t)&stack[0];
    int ok = mb_unwind_step_state(&st);
    check("compact-frame-step", ok == 1 && st.pc == ra &&
                                    st.x[30] == ra &&
                                    st.x[29] == saved_fp &&
                                    st.sp == fp + 16);
}

static void test_compact_frame_pairs(void) {
    uint8_t ui[128];
    build_compact_ui(ui, sizeof(ui), 0x04000001u, 0x1000u, 0x2000u);
    uint64_t stack[64];
    init_stack(stack, 64);
    uintptr_t fp = (uintptr_t)&stack[20];
    uint64_t saved_fp = 0x4444ULL, ra = 0x900002ULL;
    stack[20] = saved_fp;
    stack[21] = ra;
    stack[19] = 0x1919ULL; /* CFA-24: x19 */
    stack[18] = 0x2020ULL; /* CFA-32: x20 */
    mb_unwind_test_reset();
    mb_unwind_test_add_unwind_info(ui, sizeof(ui), 0x10000000u);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x10000000u + 0x1000u + 0x20u;
    st.x[30] = st.pc;
    st.x[29] = fp;
    st.x[19] = 0x1111ULL;
    st.x[20] = 0x2222ULL;
    st.sp = (uintptr_t)&stack[0];
    int ok = mb_unwind_step_state(&st);
    check("compact-frame-pairs", ok == 1 && st.pc == ra &&
                                     st.x[29] == saved_fp &&
                                     st.x[19] == 0x1919ULL &&
                                     st.x[20] == 0x2020ULL);
}

static void test_compact_frameless(void) {
    uint8_t ui[128];
    /* frameless, stack size 16 bytes: (0x1000 >> 12) * 16 = 16 */
    build_compact_ui(ui, sizeof(ui), 0x02001000u, 0x1000u, 0x2000u);
    uint64_t stack[64];
    init_stack(stack, 64);
    mb_unwind_test_reset();
    mb_unwind_test_add_unwind_info(ui, sizeof(ui), 0x10000000u);
    mb_unwind_test_add_memory(stack, sizeof(stack));
    mb_unwind_state_t st;
    memset(&st, 0, sizeof(st));
    st.pc = 0x10000000u + 0x1000u + 0x20u;
    st.x[30] = 0x900003ULL;
    st.sp = (uintptr_t)&stack[8];
    int ok = mb_unwind_step_state(&st);
    check("compact-frameless", ok == 1 && st.pc == 0x900003ULL &&
                                   st.sp == (uintptr_t)&stack[8] + 16);
}

int main(void) {
    test_dwarf_frame_step();
    test_dwarf_advance_boundary();
    test_dwarf_remember_state();
    test_dwarf_register_rule();
    test_dwarf_cfa_expression();
    test_unwind_raise_lsda();
    test_compact_frame();
    test_compact_frame_pairs();
    test_compact_frameless();
    return g_fail ? 1 : 0;
}
