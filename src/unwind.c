/*
 * unwind.c — ARM64 DWARF / compact-unwind stack walker and the Itanium
 * C++ ABI _Unwind_* entry points for MacBridge guest code.
 *
 * The primary guest binaries on arm64-apple-macos11 are built with clang,
 * which emits compact unwind rows in __TEXT,__unwind_info and the LSDA in
 * __TEXT,__gcc_except_tab.  Binaries that carry DWARF CFI in
 * __TEXT,__eh_frame (and dynamically registered frames used by the host
 * unit tests) take the DWARF CIE/FDE path.  Both paths produce the same
 * unwinding information: a function range, an LSDA pointer, a personality
 * pointer and a register rule set.
 *
 * Frame model: a frame's pc is the return address at the call site inside
 * that frame; personality code uses pc-1 to locate the call site in the
 * LSDA (the usual Itanium convention).  Stepping restores the caller's
 * registers from the CFA and saved-register rules, sets pc to the restored
 * return address and sets SP to the CFA.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "mb_unwind.h"
#include "macho.h"
#include "mb_dyld.h"

/* ----------------------------------------------------------- DWARF constants */

#define MB_EH_PE_absptr   0x00
#define MB_EH_PE_uleb128  0x01
#define MB_EH_PE_udata2   0x02
#define MB_EH_PE_udata4   0x03
#define MB_EH_PE_udata8   0x04
#define MB_EH_PE_sleb128  0x09
#define MB_EH_PE_sdata2   0x0a
#define MB_EH_PE_sdata4   0x0b
#define MB_EH_PE_sdata8   0x0c
#define MB_EH_PE_pcrel    0x10
#define MB_EH_PE_textrel  0x20
#define MB_EH_PE_datarel  0x30
#define MB_EH_PE_funcrel  0x40
#define MB_EH_PE_aligned  0x50
#define MB_EH_PE_indirect 0x80
#define MB_EH_PE_omit     0xff

#define MB_CFA_nop                     0x00
#define MB_CFA_set_loc                 0x01
#define MB_CFA_advance_loc1            0x02
#define MB_CFA_advance_loc2            0x03
#define MB_CFA_advance_loc4            0x04
#define MB_CFA_offset_extended         0x05
#define MB_CFA_restore_extended        0x06
#define MB_CFA_undefined               0x07
#define MB_CFA_same_value              0x08
#define MB_CFA_register                0x09
#define MB_CFA_remember_state          0x0a
#define MB_CFA_restore_state           0x0b
#define MB_CFA_def_cfa                 0x0c
#define MB_CFA_def_cfa_register        0x0d
#define MB_CFA_def_cfa_offset          0x0e
#define MB_CFA_def_cfa_expression      0x0f
#define MB_CFA_expression              0x10
#define MB_CFA_offset_extended_sf       0x11
#define MB_CFA_def_cfa_sf              0x12
#define MB_CFA_def_cfa_offset_sf       0x13
#define MB_CFA_val_offset              0x14
#define MB_CFA_val_offset_sf           0x15
#define MB_CFA_val_expression          0x16
#define MB_CFA_GNU_args_size           0x2e
#define MB_CFA_AARCH64_negate_ra_state 0x2d
#define MB_CFA_GNU_negative_offset_ext 0x2f

#define MB_UW_REG_SP   31
#define MB_UW_REG_PC   32
#define MB_UW_REG_V0   64
#define MB_UW_REG_V31  95
#define MB_UW_NREGS    98

/* ------------------------------------------------------------ test spans */

typedef struct {
    const uint8_t *base;
    size_t size;
} mb_span_t;

typedef struct {
    const uint8_t *data;
    size_t size;
    uintptr_t base;
} mb_ui_span_t;

typedef struct {
    uintptr_t base;
    size_t size;
} mb_mem_span_t;

#define MB_TEST_MAX 16
static mb_span_t g_test_eh[MB_TEST_MAX];
static size_t g_test_neh;
static mb_ui_span_t g_test_ui[MB_TEST_MAX];
static size_t g_test_nui;
static mb_mem_span_t g_test_mem[MB_TEST_MAX];
static size_t g_test_nmem;

/* ------------------------------------------------------------- engine state */

static _Thread_local mb_unwind_state_t *g_cur_state;
static _Thread_local int g_redirect;

void mb_unwind_set_current(mb_unwind_state_t *state) { g_cur_state = state; }
int mb_unwind_take_redirect(void) {
    int r = g_redirect;
    g_redirect = 0;
    return r;
}

static void install_context(const mb_unwind_state_t *state) {
    if (g_cur_state) *g_cur_state = *state;
    g_redirect = 1;
}

/* --------------------------------------------------------------- safe reads */

static int mem_readable(uintptr_t addr, size_t len) {
    if (len == 0) return 1;
    if (addr == 0 || addr > UINTPTR_MAX - len) return 0;
    for (size_t i = 0; i < g_test_nmem; i++) {
        uintptr_t b = g_test_mem[i].base;
        size_t s = g_test_mem[i].size;
        if (addr >= b && addr + len <= b + s) return 1;
    }
    uint64_t lo = 0, hi = 0;
    mb_stack_bounds(&lo, &hi);
    if (lo && hi > lo && addr >= lo && addr + len <= hi) return 1;
    size_t n = mb_dyld_image_count();
    for (size_t i = 0; i < n; i++) {
        mb_image_t *img = mb_dyld_image_at(i);
        if (img && mb_addr_in_image(img, addr, len)) return 1;
    }
    mb_image_t *main_img = mb_dyld_main_image();
    if (main_img && mb_addr_in_image(main_img, addr, len)) return 1;
    return 0;
}

int mb_unwind_mem_read(uintptr_t addr, void *dst, size_t len) {
    if (len == 0) return 1;
    if (!dst || !mem_readable(addr, len)) return 0;
    memcpy(dst, (const void *)addr, len);
    return 1;
}

static int rd8(uintptr_t a, uint8_t *v) { return mb_unwind_mem_read(a, v, 1); }
static int rd16(uintptr_t a, uint16_t *v) { return mb_unwind_mem_read(a, v, 2); }
static int rd32(uintptr_t a, uint32_t *v) { return mb_unwind_mem_read(a, v, 4); }
static int rd64(uintptr_t a, uint64_t *v) { return mb_unwind_mem_read(a, v, 8); }

int mb_unwind_uleb_read(uintptr_t *p, uint64_t *out) {
    uint64_t result = 0;
    unsigned shift = 0;
    for (int i = 0; i < 10; i++) {
        uint8_t b;
        if (!rd8(*p, &b)) return 0;
        (*p)++;
        result |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            if (out) *out = result;
            return 1;
        }
        shift += 7;
    }
    return 0;
}

int mb_unwind_sleb_read(uintptr_t *p, int64_t *out) {
    uint64_t result = 0;
    unsigned shift = 0;
    uint8_t b = 0;
    for (int i = 0; i < 10; i++) {
        if (!rd8(*p, &b)) return 0;
        (*p)++;
        result |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) {
            if (shift < 64 && (b & 0x40)) result |= ~(uint64_t)0 << shift;
            if (out) *out = (int64_t)result;
            return 1;
        }
    }
    return 0;
}

int mb_unwind_encoded_read(uintptr_t *p, uint8_t enc, uintptr_t *out) {
    if (enc == MB_EH_PE_omit) {
        if (out) *out = 0;
        return 1;
    }
    uintptr_t field = *p;
    uint64_t uval = 0;
    int64_t sval = 0;
    int is_signed = 0;
    switch (enc & 0x0f) {
    case MB_EH_PE_absptr:
    case MB_EH_PE_udata8:
        if (!rd64(*p, &uval)) return 0;
        *p += 8;
        break;
    case MB_EH_PE_sdata8:
        if (!mb_unwind_mem_read(*p, &sval, 8)) return 0;
        is_signed = 1;
        *p += 8;
        break;
    case MB_EH_PE_udata2: {
        uint16_t v;
        if (!rd16(*p, &v)) return 0;
        uval = v;
        *p += 2;
        break;
    }
    case MB_EH_PE_sdata2: {
        int16_t v;
        if (!mb_unwind_mem_read(*p, &v, 2)) return 0;
        sval = v;
        is_signed = 1;
        *p += 2;
        break;
    }
    case MB_EH_PE_udata4: {
        uint32_t v;
        if (!rd32(*p, &v)) return 0;
        uval = v;
        *p += 4;
        break;
    }
    case MB_EH_PE_sdata4: {
        int32_t v;
        if (!mb_unwind_mem_read(*p, &v, 4)) return 0;
        sval = v;
        is_signed = 1;
        *p += 4;
        break;
    }
    case MB_EH_PE_uleb128:
        if (!mb_unwind_uleb_read(p, &uval)) return 0;
        break;
    case MB_EH_PE_sleb128:
        if (!mb_unwind_sleb_read(p, &sval)) return 0;
        is_signed = 1;
        break;
    default:
        return 0;
    }
    uintptr_t result = is_signed ? (uintptr_t)sval : (uintptr_t)uval;
    if (result) {
        switch (enc & 0x70) {
        case 0x00: break;
        case MB_EH_PE_pcrel: result += field; break;
        case MB_EH_PE_textrel:
        case MB_EH_PE_datarel:
        case MB_EH_PE_funcrel:
            /* No section base is available to the generic reader; the
             * callers on ARM64 Darwin use pcrel/absptr. */
            break;
        default: return 0;
        }
        if (enc & MB_EH_PE_indirect) {
            uint64_t v;
            if (!rd64(result, &v)) return 0;
            result = (uintptr_t)v;
        }
    }
    if (out) *out = result;
    return 1;
}

/* ------------------------------------------------------------ rule storage */

enum {
    MB_RULE_NONE = 0,
    MB_RULE_CFA_OFFSET,
    MB_RULE_REGISTER,
    MB_RULE_UNDEFINED,
    MB_RULE_EXPRESSION,     /* value is at address from expression */
    MB_RULE_VAL_OFFSET,     /* value is CFA + offset */
    MB_RULE_IS_EXPRESSION,  /* register value is the expression result */
};

typedef struct {
    int64_t value;
    const uint8_t *expr; /* points at the ULEB length prefix */
    uint32_t expr_len;   /* bytes after the length prefix (informational) */
    uint8_t kind;
} mb_rule_t;

typedef struct {
    int has_cfa;
    uint8_t cfa_reg;
    int64_t cfa_off;
    const uint8_t *cfa_expr;
    uint32_t cfa_expr_len;
    uint8_t ra_reg;
    mb_rule_t rules[MB_UW_NREGS];
} mb_rules_t;

typedef struct {
    const uint8_t *insts;
    const uint8_t *insts_end;
    uintptr_t personality;
    uint32_t code_align;
    int64_t data_align;
    uint8_t ptr_enc;
    uint8_t lsda_enc;
    uint8_t ra_reg;
    int fdes_have_aug;
} mb_cie_t;

typedef struct {
    mb_unwind_proc_info_t pub;
    const uint8_t *fde_insts;
    const uint8_t *fde_insts_end;
    const uint8_t *cie_insts;
    const uint8_t *cie_insts_end;
    uintptr_t fde_pc_start;
    uint32_t code_align;
    int64_t data_align;
    uint8_t ra_reg;
    int has_fde;
} mb_proc_full_t;

/* ------------------------------------------------------- DWARF expression */

static int expr_push(uint64_t *st, int *sp, uint64_t v) {
    if (*sp >= 32) return 0;
    st[(*sp)++] = v;
    return 1;
}

static int expr_eval(const uint8_t *expr, const mb_unwind_state_t *regs,
                     uint64_t cfa, uint64_t *out) {
    const uint8_t *p = expr;
    if (!expr) return 0;
    uint64_t len = 0;
    unsigned shift = 0;
    int got = 0;
    for (int i = 0; i < 10; i++) {
        uint8_t b = *p++;
        len |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) { got = 1; break; }
    }
    if (!got) return 0;
    if (len > 0x100000u) return 0;
    const uint8_t *end = p + (size_t)len;
    uint64_t st[32];
    int sp = 0;
    st[sp++] = cfa;
    while (p < end) {
        uint8_t op = *p++;
        uint64_t val = 0, v2 = 0;
        int64_t sv = 0;
        switch (op) {
        case 0x03: /* DW_OP_addr */
            if (p + 8 > end) return 0;
            memcpy(&val, p, 8); p += 8;
            if (!expr_push(st, &sp, val)) return 0;
            break;
        case 0x06: /* DW_OP_deref */
            if (sp < 1) return 0;
            if (!rd64(st[sp - 1], &val)) return 0;
            st[sp - 1] = val;
            break;
        case 0x08: case 0x09: /* const1u/s */
            if (p >= end) return 0;
            val = *p++;
            if (op == 0x09) sv = (int8_t)(uint8_t)val;
            if (!expr_push(st, &sp, op == 0x09 ? (uint64_t)sv : val)) return 0;
            break;
        case 0x0a: case 0x0b: /* const2u/s */
            if (p + 2 > end) return 0;
            { uint16_t u; memcpy(&u, p, 2); p += 2;
              val = u; sv = (int16_t)u; }
            if (!expr_push(st, &sp, op == 0x0b ? (uint64_t)sv : val)) return 0;
            break;
        case 0x0c: case 0x0d: /* const4u/s */
            if (p + 4 > end) return 0;
            { uint32_t u; memcpy(&u, p, 4); p += 4;
              val = u; sv = (int32_t)u; }
            if (!expr_push(st, &sp, op == 0x0d ? (uint64_t)sv : val)) return 0;
            break;
        case 0x0e: case 0x0f: /* const8u/s */
            if (p + 8 > end) return 0;
            memcpy(&val, p, 8); p += 8;
            if (!expr_push(st, &sp, val)) return 0;
            break;
        case 0x10: { /* constu */
            uint64_t v = 0; unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                v |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (!expr_push(st, &sp, v)) return 0;
            break;
        }
        case 0x11: { /* consts */
            uint64_t v = 0; unsigned sh = 0; uint8_t b = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                b = *p++;
                v |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (sh < 64 && (b & 0x40)) v |= ~(uint64_t)0 << sh;
            if (!expr_push(st, &sp, v)) return 0;
            break;
        }
        case 0x12: /* dup */
            if (sp < 1 || sp >= 32) return 0;
            st[sp] = st[sp - 1]; sp++;
            break;
        case 0x13: /* drop */
            if (sp < 1) return 0;
            sp--;
            break;
        case 0x14: /* over */
            if (sp < 2 || sp >= 32) return 0;
            st[sp] = st[sp - 2]; sp++;
            break;
        case 0x15: { /* pick */
            if (p >= end) return 0;
            uint8_t idx = *p++;
            if ((int)idx >= sp || sp >= 32) return 0;
            st[sp] = st[sp - 1 - idx]; sp++;
            break;
        }
        case 0x16: /* swap */
            if (sp < 2) return 0;
            val = st[sp - 1]; st[sp - 1] = st[sp - 2]; st[sp - 2] = val;
            break;
        case 0x17: /* rot */
            if (sp < 3) return 0;
            val = st[sp - 1]; st[sp - 1] = st[sp - 2];
            st[sp - 2] = st[sp - 3]; st[sp - 3] = val;
            break;
        case 0x19: /* abs */
            if (sp < 1) return 0;
            if ((int64_t)st[sp - 1] < 0) st[sp - 1] = (uint64_t)(-(int64_t)st[sp - 1]);
            break;
        case 0x1a: /* and */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] &= v2;
            break;
        case 0x1b: /* div (signed) */
            if (sp < 2) return 0;
            v2 = st[--sp];
            if ((int64_t)v2 == 0) return 0;
            st[sp - 1] = (uint64_t)((int64_t)st[sp - 1] / (int64_t)v2);
            break;
        case 0x1c: /* minus */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] -= v2;
            break;
        case 0x1d: /* mod (signed) */
            if (sp < 2) return 0;
            v2 = st[--sp];
            if ((int64_t)v2 == 0) return 0;
            st[sp - 1] = (uint64_t)((int64_t)st[sp - 1] % (int64_t)v2);
            break;
        case 0x1e: /* mul */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] *= v2;
            break;
        case 0x1f: /* neg */
            if (sp < 1) return 0;
            st[sp - 1] = (uint64_t)(-(int64_t)st[sp - 1]);
            break;
        case 0x20: /* not */
            if (sp < 1) return 0;
            st[sp - 1] = ~st[sp - 1];
            break;
        case 0x21: /* or */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] |= v2;
            break;
        case 0x22: /* plus */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] += v2;
            break;
        case 0x23: { /* plus_uconst */
            uint64_t v = 0; unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                v |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok || sp < 1) return 0;
            st[sp - 1] += v;
            break;
        }
        case 0x24: /* shl */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] <<= (v2 & 63);
            break;
        case 0x25: /* shr */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] >>= (v2 & 63);
            break;
        case 0x26: /* shra */
            if (sp < 2) return 0;
            v2 = st[--sp];
            st[sp - 1] = (uint64_t)((int64_t)st[sp - 1] >> (v2 & 63));
            break;
        case 0x27: /* xor */
            if (sp < 2) return 0;
            v2 = st[--sp]; st[sp - 1] ^= v2;
            break;
        case 0x28: { /* bra */
            if (p + 2 > end) return 0;
            int16_t off;
            memcpy(&off, p, 2); p += 2;
            if (sp < 1) return 0;
            val = st[--sp];
            if (val) p += off;
            if (p < expr || p > end) return 0;
            break;
        }
        case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e:
            if (sp < 2) return 0;
            v2 = st[--sp];
            switch (op) {
            case 0x29: st[sp - 1] = (st[sp - 1] == v2); break;
            case 0x2a: st[sp - 1] = (st[sp - 1] >= v2); break;
            case 0x2b: st[sp - 1] = (st[sp - 1] > v2); break;
            case 0x2c: st[sp - 1] = (st[sp - 1] <= v2); break;
            case 0x2d: st[sp - 1] = (st[sp - 1] < v2); break;
            case 0x2e: st[sp - 1] = (st[sp - 1] != v2); break;
            }
            break;
        case 0x2f: { /* skip */
            if (p + 2 > end) return 0;
            int16_t off;
            memcpy(&off, p, 2); p += 2;
            p += off;
            if (p < expr || p > end) return 0;
            break;
        }
        case 0x18: /* xderef: same deref as host address space */
            if (sp < 1 || !rd64(st[sp - 1], &val)) return 0;
            st[sp - 1] = val;
            break;
        case 0x90: { /* regx */
            uint64_t reg = 0; unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                reg |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (reg <= 30) val = regs->x[reg];
            else if (reg == 31) val = regs->sp;
            else if (reg == 32) val = regs->pc;
            else if (reg >= MB_UW_REG_V0 && reg <= MB_UW_REG_V31)
                val = regs->v[reg - MB_UW_REG_V0][0];
            else val = 0;
            if (!expr_push(st, &sp, val)) return 0;
            break;
        }
        case 0x92: { /* bregx */
            uint64_t reg = 0; unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                reg |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            int64_t off = 0; unsigned sh2 = 0; uint8_t b2 = 0; int ok2 = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                b2 = *p++;
                off |= (int64_t)(b2 & 0x7f) << sh2; sh2 += 7;
                if (!(b2 & 0x80)) { ok2 = 1; break; }
            }
            if (!ok || !ok2) return 0;
            if (sh2 < 64 && (b2 & 0x40)) off |= (int64_t)(~((uint64_t)0) << sh2);
            if (reg <= 30) val = regs->x[reg];
            else if (reg == 31) val = regs->sp;
            else if (reg == 32) val = regs->pc;
            else if (reg >= MB_UW_REG_V0 && reg <= MB_UW_REG_V31)
                val = regs->v[reg - MB_UW_REG_V0][0];
            else val = 0;
            val += (uint64_t)off;
            if (!expr_push(st, &sp, val)) return 0;
            break;
        }
        case 0x91: { /* fbreg */
            uint64_t off = 0; unsigned sh2 = 0; uint8_t b2 = 0; int ok2 = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                b2 = *p++;
                off |= (uint64_t)(b2 & 0x7f) << sh2; sh2 += 7;
                if (!(b2 & 0x80)) { ok2 = 1; break; }
            }
            if (!ok2) return 0;
            if (sh2 < 64 && (b2 & 0x40)) off |= ~(uint64_t)0 << sh2;
            if (!expr_push(st, &sp, cfa + (uint64_t)off)) return 0;
            break;
        }
        case 0x94: { /* deref_size */
            if (p >= end || sp < 1) return 0;
            uint8_t sz = *p++;
            val = st[sp - 1];
            if (sz == 1) { uint8_t v; if (!rd8(val, &v)) return 0; st[sp - 1] = v; }
            else if (sz == 2) { uint16_t v; if (!rd16(val, &v)) return 0; st[sp - 1] = v; }
            else if (sz == 4) { uint32_t v; if (!rd32(val, &v)) return 0; st[sp - 1] = v; }
            else if (sz == 8) { uint64_t v; if (!rd64(val, &v)) return 0; st[sp - 1] = v; }
            else return 0;
            break;
        }
        case 0x96: /* nop */
            break;
        default:
            if (op >= 0x30 && op <= 0x4f) { /* lit0..lit31 */
                if (sp >= 32) return 0;
                st[sp++] = (uint64_t)(op - 0x30);
            } else if (op >= 0x50 && op <= 0x6f) { /* reg0..reg31 */
                uint64_t reg = op - 0x50;
                if (reg <= 30) val = regs->x[reg];
                else if (reg == 31) val = regs->sp;
                else val = regs->pc;
                if (!expr_push(st, &sp, val)) return 0;
            } else if (op >= 0x70 && op <= 0x8f) { /* breg0..breg31 */
                uint64_t reg = op - 0x70;
                int64_t off = 0; unsigned sh2 = 0; uint8_t b2 = 0; int ok2 = 0;
                for (int i = 0; i < 10 && p < end; i++) {
                    b2 = *p++;
                    off |= (int64_t)(b2 & 0x7f) << sh2; sh2 += 7;
                    if (!(b2 & 0x80)) { ok2 = 1; break; }
                }
                if (!ok2) return 0;
                if (sh2 < 64 && (b2 & 0x40)) off |= (int64_t)(~((uint64_t)0) << sh2);
                if (reg <= 30) val = regs->x[reg];
                else if (reg == 31) val = regs->sp;
                else val = regs->pc;
                val += (uint64_t)off;
                if (!expr_push(st, &sp, val)) return 0;
            } else {
                return 0;
            }
            break;
        }
    }
    if (p != end) return 0;
    if (sp < 1) return 0;
    if (out) *out = st[sp - 1];
    return 1;
}

/* --------------------------------------------------------- CFI execution */

static int ptr_enc_read(const uint8_t **pp, const uint8_t *end, uint8_t enc,
                        uintptr_t *out);

static int cfi_set_rule(mb_rules_t *r, uint64_t reg, uint8_t kind,
                        int64_t value, const uint8_t *expr, uint32_t expr_len) {
    if (reg >= MB_UW_NREGS) return 0;
    r->rules[reg].kind = kind;
    r->rules[reg].value = value;
    r->rules[reg].expr = expr;
    r->rules[reg].expr_len = expr_len;
    return 1;
}

static void cfi_restore_rule(mb_rules_t *r, const mb_rules_t *base, uint64_t reg) {
    if (reg >= MB_UW_NREGS) return;
    if (base) r->rules[reg] = base->rules[reg];
    else {
        r->rules[reg].kind = MB_RULE_NONE;
        r->rules[reg].value = 0;
        r->rules[reg].expr = NULL;
        r->rules[reg].expr_len = 0;
    }
}

static int cfi_exec(const mb_cie_t *cie, const uint8_t *p,
                    const uint8_t *end, uintptr_t fde_pc_start,
                    uint64_t pcoffset, uint8_t ptr_enc, mb_rules_t *rules,
                    const mb_rules_t *base_rules) {
    mb_rules_t stack[4];
    int depth = 0;
    uint64_t code_offset = 0;
    while (p < end && code_offset < pcoffset) {
        uint8_t op = *p++;
        uint64_t reg = 0, off = 0;
        int64_t soff = 0;
        if ((op & 0xc0) == 0x40) { /* advance_loc */
            code_offset += (uint64_t)(op & 0x3f) * cie->code_align;
            continue;
        }
        if ((op & 0xc0) == 0x80) { /* offset */
            reg = op & 0x3f;
            uint64_t v = 0;
            unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                v |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            off = v;
            if (!cfi_set_rule(rules, reg, MB_RULE_CFA_OFFSET,
                              (int64_t)off * cie->data_align, NULL, 0))
                return 0;
            continue;
        }
        if ((op & 0xc0) == 0xc0) { /* restore */
            cfi_restore_rule(rules, base_rules, op & 0x3f);
            continue;
        }
        switch (op) {
        case MB_CFA_nop:
            break;
        case MB_CFA_set_loc: {
            uintptr_t addr = (uintptr_t)p;
            uintptr_t v = 0;
            if (!ptr_enc_read((const uint8_t **)&addr, end, ptr_enc, &v))
                return 0;
            p = (const uint8_t *)addr;
            if (fde_pc_start && v >= fde_pc_start) code_offset = v - fde_pc_start;
            else code_offset = v;
            break;
        }
        case MB_CFA_advance_loc1:
            if (p >= end) return 0;
            code_offset += (uint64_t)(*p++) * cie->code_align;
            break;
        case MB_CFA_advance_loc2: {
            if (p + 2 > end) return 0;
            uint16_t v; memcpy(&v, p, 2); p += 2;
            code_offset += (uint64_t)v * cie->code_align;
            break;
        }
        case MB_CFA_advance_loc4: {
            if (p + 4 > end) return 0;
            uint32_t v; memcpy(&v, p, 4); p += 4;
            code_offset += (uint64_t)v * cie->code_align;
            break;
        }
        case MB_CFA_offset_extended:
        case MB_CFA_offset_extended_sf: {
            unsigned sh = 0; int ok = 0;
            off = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            reg = off;
            off = 0; sh = 0; ok = 0;
            {
                uint8_t b = 0;
                for (int i = 0; i < 10 && p < end; i++) {
                    b = *p++;
                    off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                    if (!(b & 0x80)) { ok = 1; break; }
                }
                if (!ok) return 0;
                if (op == MB_CFA_offset_extended_sf) {
                    if (sh < 64 && (b & 0x40)) off |= ~(uint64_t)0 << sh;
                    soff = (int64_t)off;
                } else {
                    soff = (int64_t)off;
                }
            }
            if (!cfi_set_rule(rules, reg, MB_RULE_CFA_OFFSET,
                              soff * cie->data_align, NULL, 0))
                return 0;
            break;
        }
        case MB_CFA_restore_extended: {
            unsigned sh = 0; int ok = 0;
            off = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            cfi_restore_rule(rules, base_rules, off);
            break;
        }
        case MB_CFA_undefined:
        case MB_CFA_same_value: {
            unsigned sh = 0; int ok = 0;
            off = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (!cfi_set_rule(rules, off,
                              op == MB_CFA_undefined ? MB_RULE_UNDEFINED
                                                     : MB_RULE_NONE,
                              0, NULL, 0))
                return 0;
            break;
        }
        case MB_CFA_register: {
            uint64_t reg2 = 0;
            unsigned sh = 0; int ok = 0;
            off = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            sh = 0; ok = 0; reg2 = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                reg2 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (!cfi_set_rule(rules, off, MB_RULE_REGISTER,
                              (int64_t)reg2, NULL, 0))
                return 0;
            break;
        }
        case MB_CFA_remember_state:
            if (depth >= 4) return 0;
            stack[depth++] = *rules;
            break;
        case MB_CFA_restore_state:
            if (depth <= 0) return 0;
            *rules = stack[--depth];
            break;
        case MB_CFA_def_cfa:
        case MB_CFA_def_cfa_sf: {
            uint64_t r2 = 0, o2 = 0;
            unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                r2 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            sh = 0; ok = 0; o2 = 0;
            {
                uint8_t b = 0;
                for (int i = 0; i < 10 && p < end; i++) {
                    b = *p++;
                    o2 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                    if (!(b & 0x80)) { ok = 1; break; }
                }
                if (!ok) return 0;
                if (op == MB_CFA_def_cfa_sf && sh < 64 && (b & 0x40))
                    o2 |= ~(uint64_t)0 << sh;
            }
            if (r2 >= MB_UW_NREGS) return 0;
            rules->has_cfa = 1;
            rules->cfa_reg = (uint8_t)r2;
            rules->cfa_off = op == MB_CFA_def_cfa_sf
                                 ? (int64_t)o2 * cie->data_align
                                 : (int64_t)o2;
            rules->cfa_expr = NULL;
            rules->cfa_expr_len = 0;
            break;
        }
        case MB_CFA_def_cfa_register: {
            unsigned sh = 0; int ok = 0;
            off = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (off >= MB_UW_NREGS) return 0;
            if (rules->has_cfa) rules->cfa_reg = (uint8_t)off;
            break;
        }
        case MB_CFA_def_cfa_offset:
        case MB_CFA_def_cfa_offset_sf: {
            unsigned sh = 0; int ok = 0;
            uint8_t b = 0;
            off = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                b = *p++;
                off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (op == MB_CFA_def_cfa_offset_sf) {
                if (sh < 64 && (b & 0x40)) off |= ~(uint64_t)0 << sh;
                if (rules->has_cfa)
                    rules->cfa_off = (int64_t)off * cie->data_align;
            } else if (rules->has_cfa) {
                rules->cfa_off = (int64_t)off;
            }
            break;
        }
        case MB_CFA_def_cfa_expression: {
            uint64_t n = 0, o = 0;
            unsigned sh = 0; int ok = 0;
            /* expr_eval() takes a pointer at the ULEB length prefix. */
            const uint8_t *expr0 = p;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                o |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            n = o;
            if (n > (uint64_t)(end - p)) return 0;
            rules->has_cfa = 1;
            rules->cfa_reg = 0;
            rules->cfa_off = 0;
            rules->cfa_expr = expr0;
            rules->cfa_expr_len = (uint32_t)n;
            p += n;
            break;
        }
        case MB_CFA_expression:
        case MB_CFA_val_expression: {
            uint64_t o1 = 0;
            unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                o1 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            reg = o1;
            uint64_t n = 0;
            /* expr_eval() takes a pointer at the ULEB length prefix. */
            const uint8_t *expr0 = p;
            sh = 0; ok = 0; o1 = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                o1 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            n = o1;
            if (n > (uint64_t)(end - p)) return 0;
            if (!cfi_set_rule(rules, reg,
                              op == MB_CFA_expression ? MB_RULE_EXPRESSION
                                                      : MB_RULE_IS_EXPRESSION,
                              0, expr0, (uint32_t)n))
                return 0;
            p += n;
            break;
        }
        case MB_CFA_val_offset:
        case MB_CFA_val_offset_sf: {
            uint64_t o1 = 0, o2 = 0;
            unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                o1 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            reg = o1;
            sh = 0; ok = 0; o2 = 0;
            {
                uint8_t b = 0;
                for (int i = 0; i < 10 && p < end; i++) {
                    b = *p++;
                    o2 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                    if (!(b & 0x80)) { ok = 1; break; }
                }
                if (!ok) return 0;
                if (op == MB_CFA_val_offset_sf && sh < 64 && (b & 0x40))
                    o2 |= ~(uint64_t)0 << sh;
            }
            if (!cfi_set_rule(rules, reg, MB_RULE_VAL_OFFSET,
                              (int64_t)o2 * cie->data_align, NULL, 0))
                return 0;
            break;
        }
        case MB_CFA_GNU_args_size: {
            unsigned sh = 0; int ok = 0;
            off = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                off |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            break;
        }
        case MB_CFA_GNU_negative_offset_ext: {
            uint64_t o1 = 0, o2 = 0;
            unsigned sh = 0; int ok = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                o1 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            reg = o1;
            sh = 0; ok = 0; o2 = 0;
            for (int i = 0; i < 10 && p < end; i++) {
                uint8_t b = *p++;
                o2 |= (uint64_t)(b & 0x7f) << sh; sh += 7;
                if (!(b & 0x80)) { ok = 1; break; }
            }
            if (!ok) return 0;
            if (!cfi_set_rule(rules, reg, MB_RULE_CFA_OFFSET,
                              -(int64_t)o2 * cie->data_align, NULL, 0))
                return 0;
            break;
        }
        case MB_CFA_AARCH64_negate_ra_state:
            /* The guest runs plain arm64 (no pointer authentication);
             * the pseudo-register toggle has no effect on unwinding. */
            break;
        default:
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------- DWARF FDE lookup */

static int span_u32(const uint8_t *base, size_t size, uintptr_t addr,
                    uint32_t *out) {
    if (addr < (uintptr_t)base) return 0;
    size_t off = (size_t)(addr - (uintptr_t)base);
    if (off > size || size - off < 4) return 0;
    memcpy(out, base + off, 4);
    return 1;
}

static int span_u64(const uint8_t *base, size_t size, uintptr_t addr,
                    uint64_t *out) {
    if (addr < (uintptr_t)base) return 0;
    size_t off = (size_t)(addr - (uintptr_t)base);
    if (off > size || size - off < 8) return 0;
    memcpy(out, base + off, 8);
    return 1;
}

static int ptr_uleb(const uint8_t **pp, const uint8_t *end, uint64_t *out) {
    const uint8_t *p = *pp;
    uint64_t r = 0;
    unsigned sh = 0;
    for (int i = 0; i < 10 && p < end; i++) {
        uint8_t b = *p++;
        r |= (uint64_t)(b & 0x7f) << sh;
        if (!(b & 0x80)) { *pp = p; if (out) *out = r; return 1; }
        sh += 7;
    }
    return 0;
}

static int ptr_sleb(const uint8_t **pp, const uint8_t *end, int64_t *out) {
    const uint8_t *p = *pp;
    uint64_t r = 0;
    unsigned sh = 0;
    uint8_t b = 0;
    for (int i = 0; i < 10 && p < end; i++) {
        b = *p++;
        r |= (uint64_t)(b & 0x7f) << sh;
        sh += 7;
        if (!(b & 0x80)) {
            if (sh < 64 && (b & 0x40)) r |= ~(uint64_t)0 << sh;
            *pp = p;
            if (out) *out = (int64_t)r;
            return 1;
        }
    }
    return 0;
}

static int ptr_enc_read(const uint8_t **pp, const uint8_t *end, uint8_t enc,
                        uintptr_t *out) {
    if (enc == MB_EH_PE_omit) { if (out) *out = 0; return 1; }
    const uint8_t *p = *pp;
    uintptr_t field = (uintptr_t)p;
    uint64_t uval = 0;
    int64_t sval = 0;
    int is_signed = 0;
    switch (enc & 0x0f) {
    case MB_EH_PE_absptr: case MB_EH_PE_udata8:
        if (end - p < 8) return 0;
        memcpy(&uval, p, 8); p += 8;
        break;
    case MB_EH_PE_sdata8:
        if (end - p < 8) return 0;
        memcpy(&sval, p, 8); p += 8; is_signed = 1;
        break;
    case MB_EH_PE_udata2: {
        if (end - p < 2) return 0;
        uint16_t v; memcpy(&v, p, 2); p += 2; uval = v;
        break;
    }
    case MB_EH_PE_sdata2: {
        if (end - p < 2) return 0;
        int16_t v; memcpy(&v, p, 2); p += 2; sval = v; is_signed = 1;
        break;
    }
    case MB_EH_PE_udata4: {
        if (end - p < 4) return 0;
        uint32_t v; memcpy(&v, p, 4); p += 4; uval = v;
        break;
    }
    case MB_EH_PE_sdata4: {
        if (end - p < 4) return 0;
        int32_t v; memcpy(&v, p, 4); p += 4; sval = v; is_signed = 1;
        break;
    }
    case MB_EH_PE_uleb128:
        if (!ptr_uleb(&p, end, &uval)) return 0;
        break;
    case MB_EH_PE_sleb128:
        if (!ptr_sleb(&p, end, &sval)) return 0;
        is_signed = 1;
        break;
    default:
        return 0;
    }
    uintptr_t result = is_signed ? (uintptr_t)sval : (uintptr_t)uval;
    if (result) {
        switch (enc & 0x70) {
        case 0x00: break;
        case MB_EH_PE_pcrel: result += field; break;
        default: return 0;
        }
        if (enc & MB_EH_PE_indirect) {
            uint64_t v;
            if (!rd64(result, &v)) return 0;
            result = (uintptr_t)v;
        }
    }
    *pp = p;
    if (out) *out = result;
    return 1;
}

static int parse_cie_at(const uint8_t *base, size_t size, uintptr_t cie_addr,
                        mb_cie_t *cie) {
    memset(cie, 0, sizeof(*cie));
    cie->lsda_enc = MB_EH_PE_omit;
    uint32_t len32 = 0;
    if (!span_u32(base, size, cie_addr, &len32)) return 0;
    uintptr_t p = cie_addr + 4;
    uint64_t len = len32;
    if (len32 == 0xffffffffu) {
        if (!span_u64(base, size, p, &len)) return 0;
        p += 8;
    }
    if (len == 0) return 0;
    if (p < (uintptr_t)base || p > (uintptr_t)base + size) return 0;
    if (len > (uint64_t)((uintptr_t)base + size - p)) return 0;
    uintptr_t content_start = p;
    uintptr_t content_end = p + (uintptr_t)len;
    uint32_t id = 0;
    if (!span_u32(base, size, content_start, &id) || id != 0) return 0;
    const uint8_t *q = (const uint8_t *)(content_start + 4);
    const uint8_t *end = (const uint8_t *)content_end;
    if (q >= end) return 0;
    uint8_t version = *q++;
    if (version != 1 && version != 3 && version != 4) return 0;
    const char *aug = (const char *)q;
    while (q < end && *q) q++;
    if (q >= end) return 0;
    q++;
    uint64_t code_align = 0;
    int64_t data_align = 0;
    if (!ptr_uleb(&q, end, &code_align)) return 0;
    if (!ptr_sleb(&q, end, &data_align)) return 0;
    uint64_t ra = 0;
    if (version == 1) {
        if (q >= end) return 0;
        ra = *q++;
    } else if (!ptr_uleb(&q, end, &ra)) {
        return 0;
    }
    if (ra >= 255) return 0;
    cie->code_align = (uint32_t)code_align;
    cie->data_align = data_align;
    cie->ra_reg = (uint8_t)ra;
    cie->ptr_enc = MB_EH_PE_absptr;
    if (aug[0] == 'z') {
        uint64_t aug_len = 0;
        if (!ptr_uleb(&q, end, &aug_len)) return 0;
        if (aug_len > (uint64_t)(end - q)) return 0;
        const uint8_t *aug_end = q + (size_t)aug_len;
        cie->fdes_have_aug = 1;
        for (const char *a = aug; *a; a++) {
            switch (*a) {
            case 'z': break;
            case 'P': {
                if (q >= aug_end) return 0;
                uint8_t enc = *q++;
                uintptr_t val = 0;
                if (!ptr_enc_read(&q, aug_end, enc, &val)) return 0;
                cie->personality = val;
                break;
            }
            case 'L':
                if (q >= aug_end) return 0;
                cie->lsda_enc = *q++;
                break;
            case 'R':
                if (q >= aug_end) return 0;
                cie->ptr_enc = *q++;
                break;
            case 'S': break;
            default: break;
            }
        }
        q = aug_end;
    }
    cie->insts = q;
    cie->insts_end = end;
    return 1;
}

static int decode_fde_span(const mb_span_t *span, uintptr_t fde_addr,
                           mb_proc_full_t *out) {
    uint32_t len32 = 0;
    if (!span_u32(span->base, span->size, fde_addr, &len32)) return 0;
    uintptr_t p = fde_addr + 4;
    uint64_t len = len32;
    if (len32 == 0xffffffffu) {
        if (!span_u64(span->base, span->size, p, &len)) return 0;
        p += 8;
    }
    if (len == 0) return 0;
    if (p < (uintptr_t)span->base || p > (uintptr_t)span->base + span->size)
        return 0;
    if (len > (uint64_t)((uintptr_t)span->base + span->size - p)) return 0;
    uintptr_t content_start = p;
    uintptr_t content_end = p + (uintptr_t)len;
    uint32_t id = 0;
    if (!span_u32(span->base, span->size, content_start, &id)) return 0;
    if (id == 0) return 0; /* CIE */
    uintptr_t cie_addr = content_start - id;
    if (cie_addr < (uintptr_t)span->base ||
        cie_addr >= (uintptr_t)span->base + span->size)
        return 0;
    mb_cie_t cie;
    if (!parse_cie_at(span->base, span->size, cie_addr, &cie)) return 0;
    const uint8_t *q = (const uint8_t *)(content_start + 4);
    const uint8_t *end = (const uint8_t *)content_end;
    uintptr_t pc_start = 0, range = 0;
    if (!ptr_enc_read(&q, end, cie.ptr_enc, &pc_start)) return 0;
    if (!ptr_enc_read(&q, end, (uint8_t)(cie.ptr_enc & 0x0f), &range)) return 0;
    uintptr_t lsda = 0;
    if (cie.fdes_have_aug) {
        uint64_t aug_len = 0;
        if (!ptr_uleb(&q, end, &aug_len)) return 0;
        if (aug_len > (uint64_t)(end - q)) return 0;
        const uint8_t *aug_end = q + (size_t)aug_len;
        if (cie.lsda_enc != MB_EH_PE_omit) {
            const uint8_t *t = q;
            uintptr_t peek = 0;
            if (!ptr_enc_read(&t, aug_end, (uint8_t)(cie.lsda_enc & 0x0f),
                              &peek))
                return 0;
            if (peek != 0) {
                t = q;
                if (!ptr_enc_read(&t, aug_end, cie.lsda_enc, &lsda)) return 0;
            }
        }
        q = aug_end;
    }
    memset(out, 0, sizeof(*out));
    out->pub.start_ip = pc_start;
    out->pub.end_ip = (uintptr_t)(pc_start + range);
    out->pub.lsda = lsda;
    out->pub.personality = cie.personality;
    out->pub.encoding = 0;
    out->pub.fde = (const void *)fde_addr;
    out->pub.compact = 0;
    out->fde_insts = q;
    out->fde_insts_end = end;
    out->cie_insts = cie.insts;
    out->cie_insts_end = cie.insts_end;
    out->fde_pc_start = pc_start;
    out->code_align = cie.code_align;
    out->data_align = cie.data_align;
    out->ra_reg = cie.ra_reg;
    out->has_fde = 1;
    return 1;
}

static int dwarf_find_in_span(const mb_span_t *span, uintptr_t site,
                              uintptr_t hint_addr, mb_proc_full_t *out) {
    if (!span->base || span->size < 4) return 0;
    if (hint_addr) {
        mb_proc_full_t tmp;
        if (decode_fde_span(span, hint_addr, &tmp) &&
            site >= tmp.pub.start_ip && site < tmp.pub.end_ip) {
            *out = tmp;
            return 1;
        }
    }
    const uint8_t *base = span->base;
    const uint8_t *end = base + span->size;
    uintptr_t p = (uintptr_t)base;
    for (size_t iter = 0; iter < 100000; iter++) {
        if (p + 4 > (uintptr_t)end) break;
        uint32_t len32 = 0;
        if (!span_u32(base, span->size, p, &len32)) break;
        uintptr_t q = p + 4;
        uint64_t len = len32;
        if (len32 == 0xffffffffu) {
            if (q + 8 > (uintptr_t)end) break;
            if (!span_u64(base, span->size, q, &len)) break;
            q += 8;
        }
        if (len == 0) break; /* terminator */
        if (q < (uintptr_t)base || q > (uintptr_t)end) break;
        if (len > (uint64_t)((uintptr_t)end - q)) break;
        uintptr_t content_start = q;
        uintptr_t content_end = q + (uintptr_t)len;
        uint32_t id = 0;
        if (!span_u32(base, span->size, content_start, &id)) break;
        if (id != 0) {
            mb_proc_full_t tmp;
            if (decode_fde_span(span, p, &tmp) &&
                site >= tmp.pub.start_ip && site < tmp.pub.end_ip) {
                *out = tmp;
                return 1;
            }
        }
        p = content_end;
    }
    return 0;
}

/* ------------------------------------------------------- compact unwind */

static int ui32(const uint8_t *ui, size_t size, size_t off, uint32_t *out) {
    if (off > size || size - off < 4) return 0;
    memcpy(out, ui + off, 4);
    return 1;
}
static int ui16(const uint8_t *ui, size_t size, size_t off, uint16_t *out) {
    if (off > size || size - off < 2) return 0;
    memcpy(out, ui + off, 2);
    return 1;
}

static int compact_from_span(const uint8_t *ui, size_t size, uintptr_t base,
                             uintptr_t site, mb_proc_full_t *out,
                             int *use_dwarf, uint32_t *dwarf_off) {
    if (use_dwarf) *use_dwarf = 0;
    if (dwarf_off) *dwarf_off = 0;
    if (!ui || size < 28) return 0;
    uint32_t version, common_off, common_count, pers_off, pers_count;
    uint32_t index_off, index_count;
    if (!ui32(ui, size, 0, &version) || version != 1) return 0;
    if (!ui32(ui, size, 4, &common_off) || !ui32(ui, size, 8, &common_count))
        return 0;
    if (!ui32(ui, size, 12, &pers_off) || !ui32(ui, size, 16, &pers_count))
        return 0;
    if (!ui32(ui, size, 20, &index_off) || !ui32(ui, size, 24, &index_count))
        return 0;
    if (index_count == 0 || index_count > 1000000) return 0;
    if ((uint64_t)common_off + (uint64_t)common_count * 4 > size) return 0;
    if ((uint64_t)pers_off + (uint64_t)pers_count * 4 > size) return 0;
    if ((uint64_t)index_off + (uint64_t)index_count * 12 > size) return 0;
    if (base == 0 || site < base) return 0;
    uint64_t target = (uint64_t)(site - base);
    if (target > 0xffffffffULL) return 0;
    uint32_t target32 = (uint32_t)target;
    uint32_t low = 0, high = index_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        size_t off = index_off + (size_t)mid * 12;
        uint32_t foff = 0;
        if (!ui32(ui, size, off, &foff)) return 0;
        if (foff <= target32) low = mid + 1;
        else high = mid;
    }
    if (low == 0) return 0;
    uint32_t idx = low - 1;
    if (idx + 1 >= index_count) return 0;
    size_t ioff = index_off + (size_t)idx * 12;
    size_t noff = index_off + (size_t)(idx + 1) * 12;
    uint32_t first_func = 0, page_off = 0, lsda_start = 0;
    uint32_t next_func = 0, next_page = 0, lsda_end = 0;
    if (!ui32(ui, size, ioff, &first_func) ||
        !ui32(ui, size, ioff + 4, &page_off) ||
        !ui32(ui, size, ioff + 8, &lsda_start))
        return 0;
    if (!ui32(ui, size, noff, &next_func) ||
        !ui32(ui, size, noff + 4, &next_page) ||
        !ui32(ui, size, noff + 8, &lsda_end))
        return 0;
    (void)next_page;
    if (page_off == 0) return 0; /* sentinel entry */
    if (page_off + 4 > size) return 0;
    if (lsda_start > lsda_end || lsda_end > size) return 0;
    uint32_t kind = 0;
    if (!ui32(ui, size, page_off, &kind)) return 0;
    uint32_t range_start = 0, range_end = 0, encoding = 0;
    uint32_t func_start = 0;
    if (kind == 2) {
        uint16_t epo = 0, ec = 0;
        if (!ui16(ui, size, page_off + 4, &epo) ||
            !ui16(ui, size, page_off + 6, &ec))
            return 0;
        if (ec == 0) return 0;
        size_t tab = (size_t)page_off + epo;
        if (tab > size || (uint64_t)ec * 8 > size - tab) return 0;
        low = 0; high = ec;
        while (low < high) {
            uint32_t mid = low + (high - low) / 2;
            uint32_t foff = 0;
            if (!ui32(ui, size, tab + (size_t)mid * 8, &foff)) return 0;
            if (foff <= target32) low = mid + 1;
            else high = mid;
        }
        if (low == 0) return 0;
        uint32_t e = low - 1;
        uint32_t foff = 0, enc = 0;
        if (!ui32(ui, size, tab + (size_t)e * 8, &foff) ||
            !ui32(ui, size, tab + (size_t)e * 8 + 4, &enc))
            return 0;
        range_start = foff;
        range_end = (e + 1 < ec) ? 0 : 0;
        if (e + 1 < ec) {
            if (!ui32(ui, size, tab + (size_t)(e + 1) * 8, &range_end))
                return 0;
        } else {
            range_end = next_func;
        }
        encoding = enc;
        func_start = range_start;
        if (encoding & 0x80000000u) {
            uint32_t b = e;
            while (b > 0) {
                uint32_t pf = 0, pe = 0;
                if (!ui32(ui, size, tab + (size_t)(b - 1) * 8, &pf) ||
                    !ui32(ui, size, tab + (size_t)(b - 1) * 8 + 4, &pe))
                    return 0;
                b--;
                func_start = pf;
                if (!(pe & 0x80000000u)) break;
            }
        }
    } else if (kind == 3) {
        uint16_t epo = 0, ec = 0, enco = 0, encc = 0;
        if (!ui16(ui, size, page_off + 4, &epo) ||
            !ui16(ui, size, page_off + 6, &ec) ||
            !ui16(ui, size, page_off + 8, &enco) ||
            !ui16(ui, size, page_off + 10, &encc))
            return 0;
        if (ec == 0) return 0;
        size_t etab = (size_t)page_off + epo;
        if (etab > size || (uint64_t)ec * 4 > size - etab) return 0;
        if ((uint64_t)page_off + enco + (uint64_t)encc * 4 > size) return 0;
        if (target32 < first_func) return 0;
        uint32_t page_target = target32 - first_func;
        uint32_t last = (uint32_t)ec - 1;
        low = 0; high = ec;
        while (low < high) {
            uint32_t mid = low + (high - low) / 2;
            uint32_t entry = 0;
            if (!ui32(ui, size, etab + (size_t)mid * 4, &entry)) return 0;
            uint32_t foff = (entry & 0x00ffffffu);
            if (foff <= page_target) low = mid + 1;
            else high = mid;
        }
        if (low == 0) return 0;
        uint32_t e = low - 1;
        uint32_t entry = 0;
        if (!ui32(ui, size, etab + (size_t)e * 4, &entry)) return 0;
        uint32_t page_start = entry & 0x00ffffffu;
        range_start = first_func + page_start;
        if (e < last) {
            uint32_t nentry = 0;
            if (!ui32(ui, size, etab + (size_t)(e + 1) * 4, &nentry))
                return 0;
            range_end = first_func + (nentry & 0x00ffffffu);
        } else {
            range_end = next_func;
        }
        uint8_t enc_idx = (uint8_t)((entry >> 24) & 0xff);
        if ((uint32_t)enc_idx < common_count) {
            if (!ui32(ui, size, (size_t)common_off + (size_t)enc_idx * 4,
                      &encoding))
                return 0;
        } else {
            uint32_t li = (uint32_t)enc_idx - common_count;
            if (li >= encc) return 0;
            if (!ui32(ui, size, (size_t)page_off + enco + (size_t)li * 4,
                      &encoding))
                return 0;
        }
        func_start = range_start;
        if (encoding & 0x80000000u) {
            uint32_t b = e;
            while (b > 0) {
                uint32_t pentry = 0;
                if (!ui32(ui, size, etab + (size_t)(b - 1) * 4, &pentry))
                    return 0;
                b--;
                func_start = first_func + (pentry & 0x00ffffffu);
                uint8_t pi = (uint8_t)((pentry >> 24) & 0xff);
                uint32_t penc = 0;
                if ((uint32_t)pi < common_count) {
                    if (!ui32(ui, size,
                              (size_t)common_off + (size_t)pi * 4, &penc))
                        return 0;
                } else {
                    uint32_t pli = (uint32_t)pi - common_count;
                    if (pli >= encc) return 0;
                    if (!ui32(ui, size,
                              (size_t)page_off + enco + (size_t)pli * 4,
                              &penc))
                        return 0;
                }
                if (!(penc & 0x80000000u)) break;
            }
        }
    } else {
        return 0;
    }
    if (target32 < func_start || target32 >= range_end) return 0;
    uintptr_t lsda = 0;
    if (encoding & 0x40000000u) {
        size_t count = (size_t)(lsda_end - lsda_start) / 8;
        size_t tab = lsda_start;
        if ((uint64_t)lsda_start + (uint64_t)count * 8 > size) return 0;
        uint32_t want = func_start;
        size_t lo = 0, hi = count;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            uint32_t foff = 0;
            if (!ui32(ui, size, tab + mid * 8, &foff)) return 0;
            if (foff == want) {
                uint32_t loff = 0;
                if (!ui32(ui, size, tab + mid * 8 + 4, &loff)) return 0;
                lsda = base + loff;
                break;
            }
            if (foff < want) lo = mid + 1;
            else hi = mid;
        }
    }
    uintptr_t pers = 0;
    if (encoding & 0x30000000u) {
        uint32_t pidx = (encoding >> 28) & 3;
        if (pidx > 0) {
            pidx--;
            if (pidx < pers_count) {
                uint32_t delta = 0;
                if (ui32(ui, size, (size_t)pers_off + (size_t)pidx * 4,
                         &delta)) {
                    uint64_t slot = (uint64_t)base + delta;
                    uint64_t pv = 0;
                    if (rd64((uintptr_t)slot, &pv)) pers = (uintptr_t)pv;
                }
            }
        }
    }
    memset(out, 0, sizeof(*out));
    out->pub.start_ip = base + func_start;
    out->pub.end_ip = base + range_end;
    out->pub.lsda = lsda;
    out->pub.personality = pers;
    out->pub.encoding = encoding;
    out->pub.fde = NULL;
    out->pub.compact = 1;
    out->has_fde = 0;
    uint32_t mode = encoding & 0x0f000000u;
    if (mode == 0x03000000u) {
        if (use_dwarf) *use_dwarf = 1;
        if (dwarf_off) *dwarf_off = encoding & 0x00ffffffu;
    }
    return 1;
}

/* ------------------------------------------------- image section lookup */

typedef struct {
    const uint8_t *eh;
    size_t eh_size;
    const uint8_t *ui;
    size_t ui_size;
    uintptr_t base;
} mb_img_sections_t;

static int image_sections(mb_image_t *img, mb_img_sections_t *s) {
    memset(s, 0, sizeof(*s));
    if (!img) return 0;
    void *base = mb_dyld_image_base(img);
    s->base = (uintptr_t)base;
    if (!s->base) return 0;
    void *data = NULL;
    size_t sz = 0;
    if (mb_dyld_get_section(img, "__TEXT", "__eh_frame", &data, &sz) == 1 &&
        data && sz) {
        s->eh = (const uint8_t *)data;
        s->eh_size = sz;
    }
    data = NULL; sz = 0;
    if (mb_dyld_get_section(img, "__TEXT", "__unwind_info", &data, &sz) == 1 &&
        data && sz) {
        s->ui = (const uint8_t *)data;
        s->ui_size = sz;
    }
    return s->eh || s->ui;
}

static int image_find(mb_image_t *img, uintptr_t site, mb_proc_full_t *out) {
    mb_img_sections_t s;
    if (!image_sections(img, &s)) return 0;
    if (s.ui) {
        int use_dwarf = 0;
        uint32_t doff = 0;
        mb_proc_full_t tmp;
        if (compact_from_span(s.ui, s.ui_size, s.base, site, &tmp,
                              &use_dwarf, &doff)) {
            if (use_dwarf && s.eh) {
                mb_span_t span = { s.eh, s.eh_size };
                mb_proc_full_t fde;
                uintptr_t hint = (uintptr_t)(s.eh + (doff < s.eh_size ? doff : 0));
                if (dwarf_find_in_span(&span, site, hint, &fde)) {
                    *out = fde;
                    return 1;
                }
                if (dwarf_find_in_span(&span, site, 0, &fde)) {
                    *out = fde;
                    return 1;
                }
            }
            *out = tmp;
            return 1;
        }
    }
    if (s.eh) {
        mb_span_t span = { s.eh, s.eh_size };
        if (dwarf_find_in_span(&span, site, 0, out)) return 1;
    }
    return 0;
}

static int find_proc_full(uintptr_t site, mb_proc_full_t *out) {
    memset(out, 0, sizeof(*out));
    size_t n = mb_dyld_image_count();
    for (size_t i = 0; i < n; i++) {
        mb_image_t *img = mb_dyld_image_at(i);
        if (img && image_find(img, site, out)) return 1;
    }
    mb_image_t *main_img = mb_dyld_main_image();
    if (main_img) {
        int seen = 0;
        for (size_t i = 0; i < n; i++)
            if (mb_dyld_image_at(i) == main_img) seen = 1;
        if (!seen && image_find(main_img, site, out)) return 1;
    }
    for (size_t i = 0; i < g_test_nui; i++) {
        int use_dwarf = 0;
        uint32_t doff = 0;
        mb_proc_full_t tmp;
        if (compact_from_span(g_test_ui[i].data, g_test_ui[i].size,
                              g_test_ui[i].base, site, &tmp, &use_dwarf,
                              &doff)) {
            if (use_dwarf) {
                for (size_t j = 0; j < g_test_neh; j++) {
                    mb_span_t span = { g_test_eh[j].base, g_test_eh[j].size };
                    mb_proc_full_t fde;
                    if (dwarf_find_in_span(&span, site, 0, &fde)) {
                        *out = fde;
                        return 1;
                    }
                }
            }
            *out = tmp;
            return 1;
        }
    }
    for (size_t i = 0; i < g_test_neh; i++) {
        mb_span_t span = { g_test_eh[i].base, g_test_eh[i].size };
        if (dwarf_find_in_span(&span, site, 0, out)) return 1;
    }
    return 0;
}

int mb_unwind_find_proc(uintptr_t pc, mb_unwind_proc_info_t *info) {
    if (!info) return 0;
    mb_proc_full_t full;
    if (!find_proc_full(pc, &full)) {
        memset(info, 0, sizeof(*info));
        return 0;
    }
    *info = full.pub;
    return info->start_ip != 0;
}

/* --------------------------------------------------------------- stepping */

static int state_get_reg(const mb_unwind_state_t *st, uint64_t reg,
                         uint64_t *out) {
    if (reg <= 30) { *out = st->x[reg]; return 1; }
    if (reg == MB_UW_REG_SP) { *out = st->sp; return 1; }
    if (reg == MB_UW_REG_PC) { *out = st->pc; return 1; }
    if (reg >= MB_UW_REG_V0 && reg <= MB_UW_REG_V31) {
        *out = st->v[reg - MB_UW_REG_V0][0];
        return 1;
    }
    return 0;
}

static int state_set_reg(mb_unwind_state_t *st, uint64_t reg, uint64_t val) {
    if (reg <= 30) { st->x[reg] = val; return 1; }
    if (reg == MB_UW_REG_SP) { st->sp = val; return 1; }
    if (reg == MB_UW_REG_PC) { st->pc = val; return 1; }
    if (reg >= MB_UW_REG_V0 && reg <= MB_UW_REG_V31) {
        st->v[reg - MB_UW_REG_V0][0] = val;
        st->v[reg - MB_UW_REG_V0][1] = 0;
        return 1;
    }
    return 0;
}

static int apply_rule_to_state(const mb_rules_t *r, const mb_unwind_state_t *cur,
                               uint64_t cfa, mb_unwind_state_t *next,
                               uint64_t reg) {
    const mb_rule_t *rule = &r->rules[reg];
    if (reg >= MB_UW_REG_V0 && reg <= MB_UW_REG_V31) {
        size_t vi = (size_t)(reg - MB_UW_REG_V0);
        uint64_t lo = 0, hi = 0;
        switch (rule->kind) {
        case MB_RULE_CFA_OFFSET: {
            uint64_t a = cfa + (uint64_t)rule->value;
            if (!rd64(a, &lo) || !rd64(a + 8, &hi)) return 0;
            break;
        }
        case MB_RULE_REGISTER: {
            uint64_t src = (uint64_t)rule->value;
            if (src >= MB_UW_REG_V0 && src <= MB_UW_REG_V31) {
                lo = cur->v[src - MB_UW_REG_V0][0];
                hi = cur->v[src - MB_UW_REG_V0][1];
            } else {
                uint64_t v = 0;
                if (!state_get_reg(cur, src, &v)) return 0;
                lo = v; hi = 0;
            }
            break;
        }
        case MB_RULE_UNDEFINED:
            lo = 0; hi = 0;
            break;
        case MB_RULE_VAL_OFFSET:
            lo = cfa + (uint64_t)rule->value; hi = 0;
            break;
        case MB_RULE_IS_EXPRESSION: {
            uint64_t v = 0;
            if (!expr_eval(rule->expr, cur, cfa, &v)) return 0;
            lo = v; hi = 0;
            break;
        }
        case MB_RULE_EXPRESSION: {
            uint64_t a = 0;
            if (!expr_eval(rule->expr, cur, cfa, &a)) return 0;
            if (!rd64(a, &lo) || !rd64(a + 8, &hi)) return 0;
            break;
        }
        default:
            return 1;
        }
        next->v[vi][0] = lo;
        next->v[vi][1] = hi;
        return 1;
    }
    uint64_t val = 0;
    switch (rule->kind) {
    case MB_RULE_CFA_OFFSET: {
        uint64_t a = cfa + (uint64_t)rule->value;
        if (!rd64(a, &val)) return 0;
        break;
    }
    case MB_RULE_REGISTER: {
        uint64_t src = (uint64_t)rule->value;
        if (!state_get_reg(cur, src, &val)) val = 0;
        break;
    }
    case MB_RULE_UNDEFINED:
        val = 0;
        break;
    case MB_RULE_VAL_OFFSET:
        val = cfa + (uint64_t)rule->value;
        break;
    case MB_RULE_IS_EXPRESSION: {
        if (!expr_eval(rule->expr, cur, cfa, &val)) return 0;
        break;
    }
    case MB_RULE_EXPRESSION: {
        uint64_t a = 0;
        if (!expr_eval(rule->expr, cur, cfa, &a)) return 0;
        if (!rd64(a, &val)) return 0;
        break;
    }
    default:
        return 1; /* NONE: keep copied value */
    }
    return state_set_reg(next, reg, val);
}

static int cfi_build_rules(const mb_proc_full_t *proc, uintptr_t site,
                           mb_rules_t *rules) {
    mb_cie_t cie;
    memset(&cie, 0, sizeof(cie));
    cie.code_align = proc->code_align;
    cie.data_align = proc->data_align;
    cie.ra_reg = proc->ra_reg;
    cie.ptr_enc = MB_EH_PE_absptr;
    mb_rules_t cie_rules;
    memset(&cie_rules, 0, sizeof(cie_rules));
    cie_rules.ra_reg = proc->ra_reg;
    if (!cfi_exec(&cie, proc->cie_insts, proc->cie_insts_end, 0,
                  UINT64_MAX, 0, &cie_rules, NULL))
        return 0;
    *rules = cie_rules;
    if (site < proc->fde_pc_start) return 1;
    uint64_t pcoff = (uint64_t)(site - proc->fde_pc_start);
    if (!cfi_exec(&cie, proc->fde_insts, proc->fde_insts_end,
                  proc->fde_pc_start, pcoff, 0, rules, &cie_rules))
        return 0;
    return 1;
}

static int dwarf_step(const mb_proc_full_t *proc, const mb_rules_t *rules,
                      const mb_unwind_state_t *cur, mb_unwind_state_t *next) {
    (void)proc;
    if (!rules->has_cfa) return 0;
    uint64_t cfa = 0;
    if (rules->cfa_expr) {
        if (!expr_eval(rules->cfa_expr, cur, 0, &cfa)) return 0;
    } else {
        uint64_t base = 0;
        if (!state_get_reg(cur, rules->cfa_reg, &base)) return 0;
        cfa = base + (uint64_t)rules->cfa_off;
    }
    *next = *cur;
    next->sp = cfa;
    uint64_t ra = 0;
    int have_ra = 0;
    if (rules->ra_reg < MB_UW_NREGS &&
        rules->rules[rules->ra_reg].kind != MB_RULE_NONE) {
        if (!apply_rule_to_state(rules, cur, cfa, next, rules->ra_reg))
            return 0;
        have_ra = state_get_reg(next, rules->ra_reg, &ra);
    } else {
        have_ra = state_get_reg(cur, rules->ra_reg, &ra);
    }
    if (!have_ra) return 0;
    for (uint64_t reg = 0; reg < MB_UW_NREGS; reg++) {
        if (reg == rules->ra_reg) continue;
        if (rules->rules[reg].kind == MB_RULE_NONE) continue;
        if (!apply_rule_to_state(rules, cur, cfa, next, reg)) return 0;
    }
    next->pc = ra;
    if (rules->ra_reg == 30) next->x[30] = ra;
    return ra != 0;
}

static int compact_step(const mb_unwind_state_t *cur, uint32_t encoding,
                        mb_unwind_state_t *next) {
    uint32_t mode = encoding & 0x0f000000u;
    if (mode == 0x02000000u) { /* frameless */
        uint64_t stack_size =
            (uint64_t)((encoding & 0x00fff000u) >> 12) * 16;
        *next = *cur;
        next->sp = cur->sp + stack_size;
        next->pc = cur->x[30];
        next->x[30] = cur->x[30];
        return next->pc != 0;
    }
    if (mode == 0x04000000u || mode == 0x05000000u) { /* frame(-pauth) */
        uint64_t fp = cur->x[29];
        if (fp == 0) return 0;
        uint64_t saved_fp = 0, ra = 0;
        if (!rd64(fp, &saved_fp) || !rd64(fp + 8, &ra)) return 0;
        uint64_t cfa = fp + 16;
        *next = *cur;
        next->sp = cfa;
        next->x[29] = saved_fp;
        next->x[30] = ra;
        next->pc = ra;
        int pair = 1;
        static const int xpairs[5][2] = {
            {19, 20}, {21, 22}, {23, 24}, {25, 26}, {27, 28}
        };
        static const uint32_t xbits[5] = {
            0x1u, 0x2u, 0x4u, 0x8u, 0x10u
        };
        for (int i = 0; i < 5; i++) {
            if (encoding & xbits[i]) {
                int64_t off1 = -(int64_t)pair * 16 - 8;
                int64_t off2 = off1 - 8;
                uint64_t v1 = 0, v2 = 0;
                if (rd64((uintptr_t)((int64_t)cfa + off1), &v1) &&
                    rd64((uintptr_t)((int64_t)cfa + off2), &v2)) {
                    next->x[xpairs[i][0]] = v1;
                    next->x[xpairs[i][1]] = v2;
                }
                pair++;
            }
        }
        static const int dpairs[4][2] = {
            {8, 9}, {10, 11}, {12, 13}, {14, 15}
        };
        static const uint32_t dbits[4] = {
            0x100u, 0x200u, 0x400u, 0x800u
        };
        for (int i = 0; i < 4; i++) {
            if (encoding & dbits[i]) {
                int64_t off1 = -(int64_t)pair * 16 - 8;
                int64_t off2 = off1 - 8;
                uint64_t v1 = 0, v2 = 0;
                if (rd64((uintptr_t)((int64_t)cfa + off1), &v1) &&
                    rd64((uintptr_t)((int64_t)cfa + off2), &v2)) {
                    next->v[dpairs[i][0]][0] = v1;
                    next->v[dpairs[i][0]][1] = 0;
                    next->v[dpairs[i][1]][0] = v2;
                    next->v[dpairs[i][1]][1] = 0;
                }
                pair++;
            }
        }
        return ra != 0;
    }
    return 0;
}

/* The C dispatch stub in tests/programs/agent-c/objc_msgsend_stub.S saves the
 * caller's x30 at [sp+72] and the caller's SP at [sp+184] (sp+192).  A host
 * IMP such as -[NSException raise] that calls objc_exception_throw runs with
 * x30 inside that stub, so the stub's frame must be skipped to reach the
 * guest caller whose LSDA owns the message send. */
static int is_objc_stub_pc(uintptr_t pc) {
    static const char *names[] = {
        "_objc_msgSend", "_objc_msgSendSuper2", "_objc_msgSendSuper"
    };
    size_t n = mb_dyld_image_count();
    for (size_t i = 0; i < n; i++) {
        mb_image_t *img = mb_dyld_image_at(i);
        if (!img) continue;
        for (size_t j = 0; j < sizeof(names) / sizeof(names[0]); j++) {
            /* Per-image export lookup: mb_dyld_lookup_flat() would return the
             * host shim (ctx.lookup_shim) first, never the guest stub. */
            void *p = mb_dyld_lookup(img, names[j]);
            if (!p) continue;
            uintptr_t a = (uintptr_t)p;
            if (pc >= a && pc < a + 0x400) return 1;
        }
    }
    return 0;
}

static int stub_frame_step(const mb_unwind_state_t *cur,
                           mb_unwind_state_t *next) {
    if (!is_objc_stub_pc(cur->pc)) return 0;
    uint64_t sp = cur->sp;
    uint64_t orig_lr = 0;
    if (!rd64(sp + 72, &orig_lr)) return 0;
    /* The lookup helper clears the whole out struct, including the scratch
     * slot at [sp+184] that briefly held the caller SP, so the caller SP is
     * just the stub's frame size: sp + 192. */
    if (getenv("MB_UNWIND_DEBUG"))
        fprintf(stderr, "unwind: stub frame pc=%llx sp=%llx orig_lr=%llx\n",
                (unsigned long long)cur->pc, (unsigned long long)sp,
                (unsigned long long)orig_lr);
    if (orig_lr == 0 || is_objc_stub_pc(orig_lr)) return 0;
    *next = *cur;
    next->pc = orig_lr;
    next->x[30] = orig_lr;
    next->sp = sp + 192;
    return 1;
}

static int fallback_frame_step(const mb_unwind_state_t *cur,
                               mb_unwind_state_t *next) {
    uint64_t fp = cur->x[29];
    if (fp == 0 || (fp & 7)) return 0;
    uint64_t saved_fp = 0, ra = 0;
    if (!rd64(fp, &saved_fp) || !rd64(fp + 8, &ra)) return 0;
    if (ra == 0) return 0;
    *next = *cur;
    next->sp = fp + 16;
    next->x[29] = saved_fp;
    next->x[30] = ra;
    next->pc = ra;
    return 1;
}

/* --------------------------------------------------------------- cursor */

typedef struct {
    mb_unwind_state_t regs;
    mb_proc_full_t proc;
    mb_rules_t rules;
    int have_row;
    int loaded;
} mb_cursor_t;

static int cursor_load(mb_cursor_t *c) {
    c->loaded = 1;
    c->have_row = 0;
    memset(&c->proc, 0, sizeof(c->proc));
    if (c->regs.pc == 0) return 0;
    /* The guest objc_msgSend stub has no row of its own and the last row of
     * the page before it extends over the stub, so do not let that row claim
     * the stub frame (it would run the wrong personality for it). */
    if (is_objc_stub_pc(c->regs.pc)) return 0;
    uintptr_t site = c->regs.pc - 1;
    if (!find_proc_full(site, &c->proc)) return 0;
    if (c->proc.pub.compact) {
        uint32_t mode = (uint32_t)(c->proc.pub.encoding & 0x0f000000u);
        if (mode != 0x03000000u || !c->proc.has_fde) {
            c->have_row = 1;
            return 1;
        }
    }
    if (!c->proc.has_fde) return 0;
    if (!cfi_build_rules(&c->proc, site, &c->rules)) {
        c->have_row = 0;
        return 0;
    }
    c->have_row = 1;
    return 1;
}

static int cursor_step_state(mb_cursor_t *c, mb_unwind_state_t *next) {
    if (!c->loaded) cursor_load(c);
    /* A host IMP that calls objc_exception_throw through the guest dispatch
     * stub runs inside the stub's own frame.  That frame has no unwind row of
     * its own (it is an assembly stub) and its pc may even fall inside the
     * range of the last row before it, so recognise it first. */
    if (stub_frame_step(&c->regs, next)) return 1;
    if (c->have_row) {
        if (c->proc.pub.compact) {
            uint32_t mode = (uint32_t)(c->proc.pub.encoding & 0x0f000000u);
            if (mode == 0x02000000u || mode == 0x04000000u ||
                mode == 0x05000000u)
                return compact_step(&c->regs, (uint32_t)c->proc.pub.encoding,
                                    next);
        } else if (c->proc.has_fde) {
            return dwarf_step(&c->proc, &c->rules, &c->regs, next);
        }
    }
    return fallback_frame_step(&c->regs, next);
}

static void cursor_init_root(mb_cursor_t *c, const mb_unwind_state_t *root) {
    memset(c, 0, sizeof(*c));
    c->regs = *root;
    if (c->regs.pc == 0) c->regs.pc = c->regs.x[30];
}

int mb_unwind_step_state(mb_unwind_state_t *state) {
    if (!state) return 0;
    mb_cursor_t c;
    memset(&c, 0, sizeof(c));
    c.regs = *state;
    if (c.regs.pc == 0) c.regs.pc = c.regs.x[30];
    mb_unwind_state_t next;
    if (!cursor_step_state(&c, &next)) return 0;
    *state = next;
    return 1;
}

/* ------------------------------------------------------------ unwinding */

static int root_from_current(mb_cursor_t *c) {
    if (!g_cur_state) return 0;
    mb_unwind_state_t root = *g_cur_state;
    root.pc = root.x[30];
    cursor_init_root(c, &root);
    return 1;
}

static _Unwind_Reason_Code phase1_walk(const mb_unwind_state_t *root,
                                       struct _Unwind_Exception *exc) {
    mb_cursor_t c;
    cursor_init_root(&c, root);
    for (int depth = 0; depth < 512; depth++) {
        if (c.regs.pc == 0) break;
        cursor_load(&c);
        if (getenv("MB_UNWIND_DEBUG"))
            fprintf(stderr, "unwind: p1 pc=%llx sp=%llx pers=%llx row=%d\n",
                    (unsigned long long)c.regs.pc,
                    (unsigned long long)c.regs.sp,
                    (unsigned long long)c.proc.pub.personality,
                    c.have_row);
        if (c.proc.pub.personality) {
            _Unwind_Personality_Fn pers =
                (_Unwind_Personality_Fn)c.proc.pub.personality;
            _Unwind_Reason_Code r = pers(1, _UA_SEARCH_PHASE,
                                         exc->exception_class, exc,
                                         (struct _Unwind_Context *)&c);
            if (getenv("MB_UNWIND_DEBUG"))
                fprintf(stderr, "unwind: p1 pers rc=%d\n", (int)r);
            if (r == _URC_HANDLER_FOUND) {
                exc->private_2 = c.regs.sp;
                return _URC_NO_REASON;
            }
            if (r != _URC_CONTINUE_UNWIND) return _URC_FATAL_PHASE1_ERROR;
        }
        mb_unwind_state_t next;
        if (!cursor_step_state(&c, &next)) break;
        c.regs = next;
        c.loaded = 0;
    }
    return _URC_END_OF_STACK;
}

static _Unwind_Reason_Code phase2_walk(const mb_unwind_state_t *root,
                                       struct _Unwind_Exception *exc,
                                       int forced, _Unwind_Stop_Fn stop,
                                       void *stop_param) {
    mb_cursor_t c;
    cursor_init_root(&c, root);
    for (int depth = 0; depth < 512; depth++) {
        if (c.regs.pc == 0) break;
        cursor_load(&c);
        int is_handler = 0;
        if (!forced && exc->private_2 != 0 && c.regs.sp == exc->private_2)
            is_handler = 1;
        if (getenv("MB_UNWIND_DEBUG"))
            fprintf(stderr,
                    "unwind: p2 pc=%llx sp=%llx handler=%d pers=%llx\n",
                    (unsigned long long)c.regs.pc,
                    (unsigned long long)c.regs.sp, is_handler,
                    (unsigned long long)c.proc.pub.personality);
        _Unwind_Action actions = _UA_CLEANUP_PHASE;
        if (is_handler) actions |= _UA_HANDLER_FRAME;
        if (forced) actions |= _UA_FORCE_UNWIND;
        if (stop) {
            _Unwind_Reason_Code sr =
                stop(1, actions, exc->exception_class, exc,
                     (struct _Unwind_Context *)&c, stop_param);
            if (sr != _URC_NO_REASON) return _URC_FATAL_PHASE2_ERROR;
        }
        if (c.proc.pub.personality) {
            _Unwind_Personality_Fn pers =
                (_Unwind_Personality_Fn)c.proc.pub.personality;
            _Unwind_Reason_Code r = pers(1, actions, exc->exception_class,
                                         exc,
                                         (struct _Unwind_Context *)&c);
            if (getenv("MB_UNWIND_DEBUG"))
                fprintf(stderr, "unwind: p2 pers rc=%d\n", (int)r);
            if (r == _URC_INSTALL_CONTEXT) {
                install_context(&c.regs);
                return _URC_NO_REASON;
            }
            if (r != _URC_CONTINUE_UNWIND) return _URC_FATAL_PHASE2_ERROR;
            if (is_handler)
                return _URC_FATAL_PHASE2_ERROR;
        } else if (is_handler) {
            /* Phase 1 marked this frame but it has no personality now. */
            return _URC_FATAL_PHASE2_ERROR;
        }
        mb_unwind_state_t next;
        if (!cursor_step_state(&c, &next)) break;
        c.regs = next;
        c.loaded = 0;
    }
    if (stop) {
        (void)stop(1, (forced ? (_UA_FORCE_UNWIND | _UA_CLEANUP_PHASE |
                                  _UA_END_OF_STACK)
                             : (_UA_CLEANUP_PHASE | _UA_END_OF_STACK)),
                   exc->exception_class, exc, NULL, stop_param);
    }
    return _URC_END_OF_STACK;
}

/* -------------------------------------------------------- _Unwind_* API */

_Unwind_Reason_Code _Unwind_RaiseException(struct _Unwind_Exception *exc) {
    if (!exc) return _URC_FATAL_PHASE1_ERROR;
    exc->private_1 = 0;
    exc->private_2 = 0;
    mb_cursor_t rootc;
    if (!root_from_current(&rootc)) return _URC_FATAL_PHASE1_ERROR;
    mb_unwind_state_t root = rootc.regs;
    _Unwind_Reason_Code r = phase1_walk(&root, exc);
    if (r != _URC_NO_REASON) return r;
    return phase2_walk(&root, exc, 0, NULL, NULL);
}

_Unwind_Reason_Code _Unwind_Resume_or_Rethrow(struct _Unwind_Exception *exc) {
    if (!exc) return _URC_FATAL_PHASE1_ERROR;
    if (exc->private_1 == 0) return _Unwind_RaiseException(exc);
    _Unwind_Resume(exc);
    return _URC_FATAL_PHASE2_ERROR;
}

_Unwind_Reason_Code _Unwind_ForcedUnwind(struct _Unwind_Exception *exc,
                                         _Unwind_Stop_Fn stop, void *param) {
    if (!exc) return _URC_FATAL_PHASE1_ERROR;
    mb_cursor_t rootc;
    if (!root_from_current(&rootc)) return _URC_FATAL_PHASE1_ERROR;
    exc->private_1 = (uint64_t)(uintptr_t)stop;
    exc->private_2 = (uint64_t)(uintptr_t)param;
    return phase2_walk(&rootc.regs, exc, 1, stop, param);
}

void _Unwind_Resume(struct _Unwind_Exception *exc) {
    mb_cursor_t rootc;
    if (!exc) return;
    if (!root_from_current(&rootc)) return;
    _Unwind_Reason_Code r = phase2_walk(&rootc.regs, exc, 0, NULL, NULL);
    if (r != _URC_NO_REASON && g_cur_state) {
        extern int mb_guest_exit_requested;
        extern int mb_guest_exit_code;
        mb_guest_exit_requested = 1;
        mb_guest_exit_code = 134;
    }
}

void _Unwind_DeleteException(struct _Unwind_Exception *exc) {
    if (!exc) return;
    if (exc->exception_cleanup)
        exc->exception_cleanup(_URC_FOREIGN_EXCEPTION_CAUGHT, exc);
}

uintptr_t _Unwind_GetIP(struct _Unwind_Context *ctx) {
    if (!ctx) return 0;
    mb_cursor_t *c = (mb_cursor_t *)ctx;
    return (uintptr_t)c->regs.pc;
}

uintptr_t _Unwind_GetIPInfo(struct _Unwind_Context *ctx, int *ip_before_insn) {
    if (ip_before_insn) *ip_before_insn = 0;
    return _Unwind_GetIP(ctx);
}

void _Unwind_SetIP(struct _Unwind_Context *ctx, uintptr_t ip) {
    if (!ctx) return;
    mb_cursor_t *c = (mb_cursor_t *)ctx;
    c->regs.pc = (uint64_t)ip;
}

uintptr_t _Unwind_GetGR(struct _Unwind_Context *ctx, int index) {
    if (!ctx || index < 0) return 0;
    mb_cursor_t *c = (mb_cursor_t *)ctx;
    uint64_t v = 0;
    if (!state_get_reg(&c->regs, (uint64_t)index, &v)) return 0;
    return (uintptr_t)v;
}

void _Unwind_SetGR(struct _Unwind_Context *ctx, int index, uintptr_t value) {
    if (!ctx || index < 0) return;
    mb_cursor_t *c = (mb_cursor_t *)ctx;
    (void)state_set_reg(&c->regs, (uint64_t)index, (uint64_t)value);
}

uintptr_t _Unwind_GetCFA(struct _Unwind_Context *ctx) {
    if (!ctx) return 0;
    mb_cursor_t *c = (mb_cursor_t *)ctx;
    return (uintptr_t)c->regs.sp;
}

uintptr_t _Unwind_GetLanguageSpecificData(struct _Unwind_Context *ctx) {
    if (!ctx) return 0;
    mb_cursor_t *c = (mb_cursor_t *)ctx;
    return c->proc.pub.lsda;
}

uintptr_t _Unwind_GetRegionStart(struct _Unwind_Context *ctx) {
    if (!ctx) return 0;
    mb_cursor_t *c = (mb_cursor_t *)ctx;
    return c->proc.pub.start_ip;
}

uintptr_t _Unwind_GetDataRelBase(struct _Unwind_Context *ctx) {
    (void)ctx;
    return 0;
}

uintptr_t _Unwind_GetTextRelBase(struct _Unwind_Context *ctx) {
    (void)ctx;
    return 0;
}

void *_Unwind_FindEnclosingFunction(void *pc) {
    mb_unwind_proc_info_t info;
    if (!pc) return NULL;
    if (mb_unwind_find_proc((uintptr_t)pc, &info) && info.start_ip)
        return (void *)info.start_ip;
    return NULL;
}

_Unwind_Reason_Code _Unwind_Backtrace(_Unwind_Trace_Fn callback, void *ref) {
    if (!callback) return _URC_FATAL_PHASE1_ERROR;
    mb_cursor_t c;
    mb_unwind_state_t root;
    if (g_cur_state) {
        root = *g_cur_state;
        root.pc = root.x[30];
    } else {
        memset(&root, 0, sizeof(root));
    }
    cursor_init_root(&c, &root);
    for (int depth = 0; depth < 512; depth++) {
        if (c.regs.pc == 0) return _URC_END_OF_STACK;
        _Unwind_Reason_Code r = callback((struct _Unwind_Context *)&c, ref);
        if (r != _URC_NO_REASON) return r;
        mb_unwind_state_t next;
        if (!cursor_step_state(&c, &next)) return _URC_END_OF_STACK;
        c.regs = next;
        c.loaded = 0;
    }
    return _URC_END_OF_STACK;
}

/* ---------------------------------------------------------- test hooks */

void mb_unwind_test_reset(void) {
    g_test_neh = 0;
    g_test_nui = 0;
    g_test_nmem = 0;
    g_cur_state = NULL;
    g_redirect = 0;
}

static int test_add_mem_ptr(const void *data, size_t size) {
    if (!data || size == 0) return -1;
    if (g_test_nmem >= MB_TEST_MAX) return -1;
    g_test_mem[g_test_nmem].base = (uintptr_t)data;
    g_test_mem[g_test_nmem].size = size;
    g_test_nmem++;
    return 0;
}

int mb_unwind_test_add_eh_frame(const void *data, size_t size) {
    if (!data || size < 4) return -1;
    if (g_test_neh >= MB_TEST_MAX) return -1;
    if (test_add_mem_ptr(data, size) != 0) return -1;
    g_test_eh[g_test_neh].base = (const uint8_t *)data;
    g_test_eh[g_test_neh].size = size;
    g_test_neh++;
    return 0;
}

int mb_unwind_test_add_unwind_info(const void *data, size_t size,
                                   uintptr_t image_base) {
    if (!data || size < 28) return -1;
    if (g_test_nui >= MB_TEST_MAX) return -1;
    g_test_ui[g_test_nui].data = (const uint8_t *)data;
    g_test_ui[g_test_nui].size = size;
    g_test_ui[g_test_nui].base = image_base;
    g_test_nui++;
    return 0;
}

int mb_unwind_test_add_memory(const void *data, size_t size) {
    return test_add_mem_ptr(data, size);
}
