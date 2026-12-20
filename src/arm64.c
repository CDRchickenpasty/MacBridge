/*
 * arm64.c — AArch64 (Apple Silicon) userspace execution engine for MacBridge.
 *
 * Executes ARM64 Mach-O guest code on x86-64 Linux. Current backend: a
 * decoder/interpreter of AArch64 user instructions with guest register bank
 * (x0-x30, SP, PC, V0-V31), NZCV flags and direct dispatch of:
 *   - Darwin direct syscalls (SVC, x16 = 0x2000000|nr) translated to Linux
 *   - bound libSystem imports (GOT slots resolved by dyld.c) to host shims
 *
 * Implemented integer ISA (CI-tested via scripts/gen-fixtures.py):
 *   MOVZ/MOVN/MOVK, ADR/ADRP, ADD/SUB immediate + shifted/extended register,
 *   logical shifted register, logical immediate, branches (B/BL/RET/BR/BLR/
 *   B.cond/CBZ/CBNZ/TBZ/TBNZ), LDR/STR/LDP/STP (offset, pre/post-index,
 *   register-offset, literal), SBFM/BFM/UBFM bitfield, EXTR, CSEL/CSINC/
 *   CSINV/CSNEG, UDIV/SDIV/LSLV/LSRV/ASRV/RORV, MADD/MSUB/SMADDL/UMADDL/
 *   SMULH/UMULH.
 * Implemented scalar FP/AdvSIMD-SISD: FMOV (register/immediate/general),
 *   FADD/FSUB/FMUL/FDIV/FMAX/FMIN/FMAXNM/FMINNM/FNMUL, FABS/FNEG/FSQRT,
 *   FCMP/FCMPE, FCSEL, FCVT, FCVTZS/FCVTZU/SCVTF/UCVTF (integer),
 *   FMADD/FMSUB/FNMADD/FNMSUB, SIMD&FP LDR/STR/LDP/STP (S/D/Q).
 *
 * The decoder is the front end for the planned x86-64 block recompiler.
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <math.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/types.h>

#include "arm64.h"
#include "shims.h"
#include "darwin_syscall.h"

#define A64_SENTINEL 0xdeadbeef00000000ULL

typedef struct {
    uint64_t x[31];
    uint64_t sp;
    uint64_t pc;
    uint64_t v[32][2];    /* Vn: [0] low 64 bits, [1] high 64 bits */
    uint32_t nzcv;        /* bit3 N, bit2 Z, bit1 C, bit0 V */
    int exited;
    int jit_fault;
    int exit_code;
    mb_link_ctx_t *ctx;
    char *err;
    size_t errlen;
    uint64_t steps;
    int verbose;
} a64_cpu_t;

static void a64_error(a64_cpu_t *c, const char *fmt, ...) {
    if (!c->err || !c->errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->err, c->errlen, fmt, ap);
    va_end(ap);
}

static int seg_exec(const mb_link_ctx_t *ctx, uint64_t addr) {
    mb_seg_map_t *s = mb_segment_for_vmaddr((mb_image_t *)ctx->img, addr);
    return s && s->mapped && (s->initprot & 4);
}

static int mem_ok(const mb_link_ctx_t *ctx, uint64_t addr, size_t len) {
    if (len > UINT64_MAX - addr) return 0;
    if (mb_addr_in_image(ctx->img, addr, len)) return 1;
    uint64_t lo = 0, hi = 0;
    mb_stack_bounds(&lo, &hi);
    if (lo && addr >= lo && addr + len <= hi) return 1;
    return 0;
}

static uint64_t mask_sf(uint64_t v, int sf) { return sf ? v : (uint64_t)(uint32_t)v; }

static int64_t sext(uint64_t v, int bits) {
    if (bits >= 64) return (int64_t)v;
    uint64_t m = 1ULL << (bits - 1);
    return (int64_t)((v ^ m) - m);
}

/* General-purpose register access with SP semantics (encoding 31 == SP). */
static uint64_t rd_reg(const a64_cpu_t *c, int r) {
    return r == 31 ? c->sp : c->x[r];
}
static void wr_reg(a64_cpu_t *c, int r, uint64_t v, int sf) {
    v = mask_sf(v, sf);
    if (r == 31) c->sp = v; else c->x[r] = v;
}

/* General-purpose register access with ZR semantics (encoding 31 == ZR). */
static uint64_t xz(const a64_cpu_t *c, int r) {
    return r == 31 ? 0 : c->x[r];
}
static void wx(a64_cpu_t *c, int r, uint64_t v, int sf) {
    if (r != 31) c->x[r] = mask_sf(v, sf);
}

static uint64_t shift_reg(uint64_t v, int type, int amt, int sf) {
    int bits = sf ? 64 : 32;
    amt &= (bits - 1);
    uint64_t m = sf ? v : (uint64_t)(uint32_t)v;
    switch (type) {
        case 0: return mask_sf(m << amt, sf);
        case 1: return mask_sf(m >> amt, sf);
        case 2: { int64_t s = sf ? (int64_t)m : (int32_t)m;
                  return mask_sf((uint64_t)(s >> amt), sf); }
        default: {
            if (!amt) return mask_sf(m, sf);
            return mask_sf((m >> amt) | (m << (bits - amt)), sf);
        }
    }
}

static uint64_t ror_val(uint64_t v, int r, int width) {
    uint64_t mask = (width >= 64) ? ~0ULL : ((1ULL << width) - 1);
    v &= mask;
    r &= (width - 1);
    if (!r) return v;
    return ((v >> r) | (v << (width - r))) & mask;
}

static uint64_t extend_val(uint64_t v, int option, int shift) {
    switch (option & 7) {
        case 0: v = (uint8_t)v; break;
        case 1: v = (uint16_t)v; break;
        case 2: v = (uint32_t)v; break;
        case 3: break;
        case 4: v = (uint64_t)(int64_t)(int8_t)v; break;
        case 5: v = (uint64_t)(int64_t)(int16_t)v; break;
        case 6: v = (uint64_t)(int64_t)(int32_t)v; break;
        default: break;
    }
    return v << shift;
}

static int cond_true(const a64_cpu_t *c, int cond) {
    int N = (c->nzcv >> 3) & 1, Z = (c->nzcv >> 2) & 1;
    int C = (c->nzcv >> 1) & 1, V = c->nzcv & 1;
    switch (cond) {
        case 0: return Z; case 1: return !Z;
        case 2: return C; case 3: return !C;
        case 4: return N; case 5: return !N;
        case 6: return V; case 7: return !V;
        case 8: return C && !Z; case 9: return !C || Z;
        case 10: return N == V; case 11: return N != V;
        case 12: return !Z && N == V; case 13: return Z || N != V;
        default: return 1;
    }
}

static void set_logic_flags(a64_cpu_t *c, uint64_t r, int sf) {
    uint32_t v = 0;
    if (sf) {
        if (r >> 63) v |= 8;
        if (r == 0) v |= 4;
    } else {
        if ((uint32_t)r >> 31) v |= 8;
        if ((uint32_t)r == 0) v |= 4;
    }
    c->nzcv = v;
}

static void set_add_flags(a64_cpu_t *c, uint64_t a, uint64_t b, int sub, int sf) {
    uint32_t v = 0;
    if (sf) {
        uint64_t r = sub ? a - b : a + b;
        if (r >> 63) v |= 8;
        if (r == 0) v |= 4;
        if (sub) { if (a >= b) v |= 2; }
        else { if ((__uint128_t)a + b > UINT64_MAX) v |= 2; }
        __int128 sa = (int64_t)a, sb = (int64_t)b;
        __int128 sr = sub ? sa - sb : sa + sb;
        if (sr < INT64_MIN || sr > INT64_MAX) v |= 1;
    } else {
        uint32_t r = sub ? (uint32_t)(a - b) : (uint32_t)(a + b);
        if (r >> 31) v |= 8;
        if (r == 0) v |= 4;
        if (sub) { if ((uint32_t)a >= (uint32_t)b) v |= 2; }
        else { if ((uint64_t)(uint32_t)a + (uint32_t)b > UINT32_MAX) v |= 2; }
        int64_t sa = (int32_t)a, sb = (int32_t)b;
        int64_t sr = sub ? sa - sb : sa + sb;
        if (sr < INT32_MIN || sr > INT32_MAX) v |= 1;
    }
    c->nzcv = v;
}

/* ARM DecodeBitMasks(N, imms, immr, FALSE) for 32/64-bit widths. */
static int decode_bitmasks(uint32_t N, uint32_t immr, uint32_t imms, int sf,
                           uint64_t *wmask_out, uint64_t *tmask_out) {
    uint32_t combined = ((N & 1u) << 6) | ((~imms) & 0x3Fu);
    int len = -1;
    for (int i = 6; i >= 0; i--) if ((combined >> i) & 1u) { len = i; break; }
    if (len < 1) return -1;
    /* 64-bit logical immediates may also repeat smaller elements. */
    if (!sf && len > 5) return -1;
    int esize = 1 << len;
    uint32_t levels = (uint32_t)(esize - 1);
    uint32_t S = imms & levels;
    if (S == levels) return -1; /* reserved logical immediate */
    uint32_t R = immr & levels;
    uint32_t d = (S - R) & levels;
    uint64_t wmask = 0, tmask = 0;
    uint64_t wones = ((int)S + 1 >= esize) ? ((esize == 64) ? ~0ULL : ((1ULL << esize) - 1))
                                             : ((1ULL << (S + 1)) - 1);
    uint64_t tones = ((int)d + 1 >= esize) ? ((esize == 64) ? ~0ULL : ((1ULL << esize) - 1))
                                            : ((1ULL << (d + 1)) - 1);
    uint64_t welem = ror_val(wones, (int)R, esize);
    for (int i = 0; i < 64; i += esize) { wmask |= welem << i; tmask |= tones << i; }
    if (!sf) { wmask &= 0xFFFFFFFFULL; tmask &= 0xFFFFFFFFULL; }
    *wmask_out = wmask;
    *tmask_out = tmask;
    return 0;
}

/* ---------------------------------------------------------------- FP helpers */

static double vget_d(const a64_cpu_t *c, int r) {
    double d;
    uint64_t b = c->v[r][0];
    memcpy(&d, &b, sizeof(d));
    return d;
}
static void vset_d(a64_cpu_t *c, int r, double d) {
    uint64_t b;
    memcpy(&b, &d, sizeof(b));
    c->v[r][0] = b;
    c->v[r][1] = 0;
}
static float vget_f(const a64_cpu_t *c, int r) {
    float f;
    uint32_t b = (uint32_t)c->v[r][0];
    memcpy(&f, &b, sizeof(f));
    return f;
}
static void vset_f(a64_cpu_t *c, int r, float f) {
    uint32_t b;
    memcpy(&b, &f, sizeof(b));
    c->v[r][0] = b;
    c->v[r][1] = 0;
}
static void fp_set_compare_flags(a64_cpu_t *c, double a, double b) {
    if (isnan(a) || isnan(b)) c->nzcv = 0x3;       /* N=0 Z=0 C=1 V=1 */
    else if (a == b) c->nzcv = 0x6;                 /* Z=1 C=1 */
    else if (a < b) c->nzcv = 0x8;                  /* N=1 */
    else c->nzcv = 0x2;                              /* C=1 */
}

static double fp_round(double d, int rmode) {
    switch (rmode & 3) {
        case 0: return rint(d);
        case 1: return ceil(d);
        case 2: return floor(d);
        default: return trunc(d);
    }
}

static uint64_t fp_to_int(double d, int rmode, int is_unsigned, int bits) {
    double r = fp_round(d, rmode);
    if (isnan(r)) return 0;
    if (is_unsigned) {
        if (r <= 0.0) return 0;
        double lim = (bits >= 64) ? 18446744073709551615.0 : (double)UINT32_MAX;
        if (r >= lim) return (bits >= 64) ? UINT64_MAX : UINT32_MAX;
        return (uint64_t)r;
    }
    double maxv = (bits >= 64) ? 9223372036854775807.0 : (double)INT32_MAX;
    double minv = (bits >= 64) ? -9223372036854775808.0 : (double)INT32_MIN;
    if (r >= maxv) return (bits >= 64) ? (uint64_t)INT64_MAX : (uint64_t)(uint32_t)INT32_MAX;
    if (r <= minv) return (bits >= 64) ? (uint64_t)INT64_MIN : (uint64_t)(uint32_t)INT32_MIN;
    return (uint64_t)(int64_t)r;
}

static double int_to_fp(uint64_t v, int bits, int is_unsigned) {
    if (bits >= 64) {
        return is_unsigned ? (double)v : (double)(int64_t)v;
    }
    return is_unsigned ? (double)(uint32_t)v : (double)(int32_t)v;
}

/* FPExpandImm for scalar FMOV immediate (ftype 00=single, 01=double). */
static void fp_expand_imm(a64_cpu_t *c, int rd, uint32_t imm8, int ftype) {
    uint32_t sign = (imm8 >> 7) & 1u;
    uint32_t exp = ((~imm8 >> 6) & 1u) << 2 | ((imm8 >> 4) & 3u);
    double frac = (double)(imm8 & 0xFu) / 16.0;
    double val = ldexp(1.0 + frac, (int)exp - 3);
    if (sign) val = -val;
    if (ftype == 1) vset_d(c, rd, val);
    else vset_f(c, rd, (float)val);
}

/* ---------------------------------------------------------------- NEON helpers */

static int load_bytes(a64_cpu_t *c, uint64_t addr, size_t nb, uint64_t *out, int quiet);
static int store_bytes(a64_cpu_t *c, uint64_t addr, size_t nb, uint64_t v);

static uint64_t vmask_bits(int esize) {
    return esize >= 64 ? ~0ULL : ((1ULL << esize) - 1);
}

static uint64_t vget_lane(const a64_cpu_t *c, int r, int esize, int idx) {
    int bit = idx * esize;
    uint64_t mask = vmask_bits(esize);
    if (bit >= 128) return 0;
    if (bit >= 64) return (c->v[r][1] >> (bit - 64)) & mask;
    if (bit + esize <= 64) return (c->v[r][0] >> bit) & mask;
    uint64_t lo = c->v[r][0] >> bit;
    uint64_t hi = c->v[r][1] << (64 - bit);
    return (lo | hi) & mask;
}

static void vset_lane(a64_cpu_t *c, int r, int esize, int idx, uint64_t val) {
    int bit = idx * esize;
    uint64_t mask = vmask_bits(esize);
    val &= mask;
    if (bit >= 128) return;
    if (bit >= 64) {
        int sh = bit - 64;
        c->v[r][1] = (c->v[r][1] & ~(mask << sh)) | (val << sh);
    } else if (bit + esize <= 64) {
        c->v[r][0] = (c->v[r][0] & ~(mask << bit)) | (val << bit);
    } else {
        int lo_bits = 64 - bit;
        uint64_t lo_mask = vmask_bits(lo_bits);
        c->v[r][0] = (c->v[r][0] & ~(lo_mask << bit)) | ((val & lo_mask) << bit);
        int hi_bits = esize - lo_bits;
        uint64_t hi_mask = vmask_bits(hi_bits);
        c->v[r][1] = (c->v[r][1] & ~hi_mask) | ((val >> lo_bits) & hi_mask);
    }
}

static void vset_full(a64_cpu_t *c, int r, int Q, uint64_t lo, uint64_t hi) {
    c->v[r][0] = lo;
    c->v[r][1] = Q ? hi : 0;
}

static double vget_lane_d(const a64_cpu_t *c, int r, int idx) {
    uint64_t b = vget_lane(c, r, 64, idx);
    double d;
    memcpy(&d, &b, sizeof(d));
    return d;
}
static void vset_lane_d(a64_cpu_t *c, int r, int idx, double d) {
    uint64_t b;
    memcpy(&b, &d, sizeof(b));
    vset_lane(c, r, 64, idx, b);
}
static float vget_lane_f(const a64_cpu_t *c, int r, int idx) {
    uint32_t b = (uint32_t)vget_lane(c, r, 32, idx);
    float f;
    memcpy(&f, &b, sizeof(f));
    return f;
}
static void vset_lane_f(a64_cpu_t *c, int r, int idx, float f) {
    uint32_t b;
    memcpy(&b, &f, sizeof(b));
    vset_lane(c, r, 32, idx, b);
}

/* AdvSIMDExpandImm for MOVI/MVNI (integer variants). Returns replicated 64-bit pattern. */
static uint64_t advsimd_expand_imm(int op, int cmode, int imm8) {
    uint64_t imm64 = 0;
    if ((cmode & 0x9) == 0) {                 /* 0xx0: 32-bit shifted immediate */
        int shift = 8 * ((cmode >> 1) & 3);
        uint32_t v = (uint32_t)imm8 << shift;
        if (op) v = ~v;
        imm64 = ((uint64_t)v << 32) | v;
    } else if ((cmode & 0xD) == 0x8) {         /* 10x0: 16-bit shifted immediate */
        int shift = 8 * ((cmode >> 1) & 1);
        uint32_t v = (uint32_t)imm8 << shift;
        if (op) v = (~v) & 0xFFFFu;
        imm64 = (uint64_t)v | ((uint64_t)v << 16) | ((uint64_t)v << 32) | ((uint64_t)v << 48);
    } else if ((cmode & 0xE) == 0xC) {         /* 110x: 32-bit shifting ones */
        int shift = 8 * ((cmode & 1) + 1);
        uint32_t v = ((uint32_t)imm8 << shift) | ((1u << shift) - 1);
        if (op) v = ~v;
        imm64 = ((uint64_t)v << 32) | v;
    } else if (cmode == 0xE) {
        if (op) { /* MOVI D/2D: each bit independently fills one byte. */
            for (int i = 0; i < 8; ++i)
                if (imm8 & (1 << i)) imm64 |= UINT64_C(0xff) << (8 * i);
        } else {
            imm64 = (uint64_t)(uint8_t)imm8 * UINT64_C(0x0101010101010101);
        }
    } else {
        uint64_t v = (uint64_t)(uint8_t)imm8;
        imm64 = v * 0x0101010101010101ULL;
        if (op) imm64 = ~imm64;
    }
    return imm64;
}

/* LD1/ST1 multiple structures (no offset and post-index). */
static int do_simd_mult_ldst(a64_cpu_t *c, uint32_t insn) {
    int Q = (int)((insn >> 30) & 1);
    int L = (int)((insn >> 22) & 1);
    int opcode = (int)((insn >> 12) & 15);
    int size = (int)((insn >> 10) & 3);
    int rn = (int)((insn >> 5) & 31);
    int rt = (int)(insn & 31);
    int rpt = 0;
    switch (opcode) {
        case 0x2: rpt = 4; break;
        case 0x6: rpt = 3; break;
        case 0xA: rpt = 2; break;
        case 0x7: rpt = 1; break;
        default: return -1;
    }
    int datasize = Q ? 128 : 64;
    int esize = 8 << size;
    int elements = datasize / esize;
    int ebytes = esize / 8;
    int post = (insn & 0x00800000u) != 0;
    uint64_t addr = rd_reg(c, rn);
    uint64_t offs = 0;
    for (int r = 0; r < rpt; r++) {
        int tt = (rt + r) & 31;
        for (int e = 0; e < elements; e++) {
            if (L) {
                uint64_t v = 0;
                if (load_bytes(c, addr + offs, (size_t)ebytes, &v, 0) != 0) return -1;
                vset_lane(c, tt, esize, e, v);
            } else {
                uint64_t v = vget_lane(c, tt, esize, e);
                if (store_bytes(c, addr + offs, (size_t)ebytes, v) != 0) return -1;
            }
            offs += (uint64_t)ebytes;
        }
    }
    if (post) {
        int rm = (int)((insn >> 16) & 31);
        uint64_t delta = (rm == 31) ? offs : xz(c, rm);
        wr_reg(c, rn, addr + delta, 1);
    }
    return 0;
}

/* ---------------------------------------------------------------- syscalls */

static void guest_result(a64_cpu_t *c, long r) {
    if (r < 0) {
        c->x[0] = (uint64_t)mb_errno_linux_to_darwin(errno);
        c->nzcv |= 2;
    } else {
        c->x[0] = (uint64_t)r;
        c->nzcv &= ~2u;
    }
}

static int stat_to_guest(a64_cpu_t *c, const struct stat *st, uint64_t dst) {
    if (!mem_ok(c->ctx, dst, 144)) return -1;
    uint8_t lin[144], dar[144];
    memcpy(lin, st, 144);
    mb_convert_linux_stat_to_darwin(lin, dar);
    memcpy((void *)(uintptr_t)dst, dar, 144);
    return 0;
}

/* Direct Darwin syscall: number in x16 (0x2000000 | nr), args x0..x5,
 * result x0, carry flag on error. Triggered by SVC #0 / SVC #0x80. */
static void do_svc(a64_cpu_t *c) {
    uint64_t num = c->x[16];
    if (num < MB_SYS_CLASS_PREFIX) {
        c->x[0] = 78;
        c->nzcv |= 2;
        return;
    }
    uint64_t nr = num & ~MB_SYS_CLASS_PREFIX;
    uint64_t a0 = c->x[0], a1 = c->x[1], a2 = c->x[2], a3 = c->x[3], a4 = c->x[4], a5 = c->x[5];

    if (nr == 1) { /* exit */
        c->exited = 1;
        c->exit_code = (int)(a0 & 0xff);
        return;
    }
    long r = -1;
    errno = 0;
    switch (nr) {
    case 3: /* read */
        if (!mem_ok(c->ctx, a1, a2 ? 1 : 0)) { errno = EFAULT; break; }
        r = (long)read((int)a0, (void *)(uintptr_t)a1, (size_t)a2);
        break;
    case 4: /* write */
        if (!mem_ok(c->ctx, a1, a2 ? 1 : 0)) { errno = EFAULT; break; }
        r = (long)write((int)a0, (const void *)(uintptr_t)a1, (size_t)a2);
        break;
    case 5: { /* open */
        if (!mem_ok(c->ctx, a0, 1)) { errno = EFAULT; break; }
        r = open((const char *)(uintptr_t)a0, mb_open_flags_darwin_to_linux((int)a1), (mode_t)a2);
        break;
    }
    case 6: r = close((int)a0); break;
    case 20: r = getpid(); break;
    case 33:
        if (!mem_ok(c->ctx, a0, 1)) { errno = EFAULT; break; }
        r = access((const char *)(uintptr_t)a0, (int)a1);
        break;
    case 73: r = munmap((void *)(uintptr_t)a0, (size_t)a1); break;
    case 74: r = mprotect((void *)(uintptr_t)a0, (size_t)a1, (int)a2); break;
    case 188: case 338: { /* stat */
        if (!mem_ok(c->ctx, a0, 1)) { errno = EFAULT; break; }
        struct stat st;
        r = stat((const char *)(uintptr_t)a0, &st);
        if (r == 0 && stat_to_guest(c, &st, a1) != 0) { errno = EFAULT; r = -1; }
        break;
    }
    case 189: case 339: { /* fstat */
        struct stat st;
        r = fstat((int)a0, &st);
        if (r == 0 && stat_to_guest(c, &st, a1) != 0) { errno = EFAULT; r = -1; }
        break;
    }
    case 190: case 340: { /* lstat */
        if (!mem_ok(c->ctx, a0, 1)) { errno = EFAULT; break; }
        struct stat st;
        r = lstat((const char *)(uintptr_t)a0, &st);
        if (r == 0 && stat_to_guest(c, &st, a1) != 0) { errno = EFAULT; r = -1; }
        break;
    }
    case 197: { /* mmap */
        int flags = mb_mmap_flags_darwin_to_linux((int)a3);
        void *p = mmap((void *)(uintptr_t)a0, (size_t)a1, (int)a2, flags, (int)a4, (off_t)a5);
        if (p == MAP_FAILED) { guest_result(c, -1); return; }
        c->x[0] = (uint64_t)(uintptr_t)p;
        c->nzcv &= ~2u;
        return;
    }
    case 199: r = lseek((int)a0, (off_t)a1, (int)a2); break;
    default: errno = ENOSYS; r = -1; break;
    }
    guest_result(c, r);
}

/* ---------------------------------------------------------------- branches */

static int do_branch(a64_cpu_t *c, uint64_t target, int link, uint64_t lr) {
    if (link) c->x[30] = lr;
    if (target == A64_SENTINEL || target == 0) {
        c->exited = 1;
        c->exit_code = (int)(c->x[0] & 0xff);
        return 0;
    }
    if (seg_exec(c->ctx, target)) {
        c->pc = target;
        return 0;
    }
    uint64_t args[6] = { c->x[0], c->x[1], c->x[2], c->x[3], c->x[4], c->x[5] };
    uint64_t ret = 0;
    if (!mb_shim_call((void *)(uintptr_t)target, args, &ret)) {
        a64_error(c, "branch to unmapped address 0x%llx (not guest code or a libSystem shim)",
                  (unsigned long long)target);
        return -1;
    }
    c->x[0] = mask_sf(ret, 1);
    if (mb_guest_exit_requested) {
        c->exited = 1;
        c->exit_code = mb_guest_exit_code;
        return 0;
    }
    c->pc = c->x[30];
    if (c->pc == A64_SENTINEL || c->pc == 0) {
        c->exited = 1;
        c->exit_code = (int)(c->x[0] & 0xff);
    }
    return 0;
}

/* ---------------------------------------------------------------- loads/stores */

static int load_bytes(a64_cpu_t *c, uint64_t addr, size_t nb, uint64_t *out, int quiet) {
    if (!mem_ok(c->ctx, addr, nb)) {
        if (!quiet)
            a64_error(c, "load at 0x%llx outside mapped guest memory (pc 0x%llx)",
                      (unsigned long long)addr, (unsigned long long)c->pc);
        return -1;
    }
    uint64_t v = 0;
    memcpy(&v, (const void *)(uintptr_t)addr, nb);
    *out = v;
    return 0;
}

static int store_bytes(a64_cpu_t *c, uint64_t addr, size_t nb, uint64_t v) {
    if (!mem_ok(c->ctx, addr, nb)) {
        a64_error(c, "store at 0x%llx outside mapped guest memory (pc 0x%llx)",
                  (unsigned long long)addr, (unsigned long long)c->pc);
        return -1;
    }
    memcpy((void *)(uintptr_t)addr, &v, nb);
    return 0;
}

static int do_scalar_ldst(a64_cpu_t *c, uint32_t insn, uint64_t addr) {
    int size = (int)((insn >> 30) & 3);
    int opc = (int)((insn >> 22) & 3);
    int rt = (int)(insn & 31);
    int is_fp = (int)((insn >> 26) & 1);

    if (is_fp) {
        if (size == 0 && (opc == 2 || opc == 3)) { /* Q: 128-bit */
            if (opc == 2) {
                if (store_bytes(c, addr, 8, c->v[rt][0]) != 0 ||
                    store_bytes(c, addr + 8, 8, c->v[rt][1]) != 0) return -1;
            } else {
                uint64_t lo = 0, hi = 0;
                if (load_bytes(c, addr, 8, &lo, 0) != 0 ||
                    load_bytes(c, addr + 8, 8, &hi, 0) != 0) return -1;
                c->v[rt][0] = lo;
                c->v[rt][1] = hi;
            }
            return 0;
        }
        if (opc > 1) return -1;
        size_t nb = (size_t)1 << size;
        if (opc == 0) {
            return store_bytes(c, addr, nb, c->v[rt][0]);
        }
        uint64_t v = 0;
        if (load_bytes(c, addr, nb, &v, 0) != 0) return -1;
        c->v[rt][0] = v;
        c->v[rt][1] = 0;
        return 0;
    }
    size_t nb = (size_t)1 << size;
    if (opc == 0) { /* STR (Rt == 31 means WZR/XZR) */
        /* store_bytes copies exactly 1 << size bytes, including all 32 bits for STR W. */
        return store_bytes(c, addr, nb, xz(c, rt));
    }
    uint64_t v = 0;
    if (load_bytes(c, addr, nb, &v, 0) != 0) return -1;
    if (opc == 1) { /* LDR zero-extend */
        wx(c, rt, v, size == 3);
        return 0;
    }
    int64_t sv = sext(v, (int)nb * 8);
    if (opc == 2) { /* LDRSB/LDRSH/LDRSW: sign-extend (32-bit dest except LDRSW) */
        wx(c, rt, (uint64_t)sv, size == 2 || size == 3);
        return 0;
    }
    if (opc == 3) { /* 64-bit sign-extend */
        wx(c, rt, (uint64_t)sv, 1);
        return 0;
    }
    return -1;
}

static int do_pair_ldst(a64_cpu_t *c, uint32_t insn, uint64_t addr, int64_t off,
                        uint64_t base, int mode) {
    int opc = (int)((insn >> 30) & 3);
    int is_fp = (int)((insn >> 26) & 1);
    int L = (int)((insn >> 22) & 1);
    int rt2 = (int)((insn >> 10) & 31);
    int rt = (int)(insn & 31);
    size_t elem;
    int is128 = 0;
    if (is_fp) {
        if (opc == 0) elem = 4;
        else if (opc == 1) elem = 8;
        else if (opc == 2) { elem = 16; is128 = 1; }
        else return -1;
    } else {
        if (opc == 2) elem = 8;
        else if (opc == 0 || opc == 1) elem = 4;
        else return -1;
    }
    uint64_t a = (mode == 2 || mode == 3) ? base + (uint64_t)off : base;
    if (!L) {
        if (is_fp) {
            if (is128) {
                if (store_bytes(c, a, 8, c->v[rt][0]) != 0 ||
                    store_bytes(c, a + 8, 8, c->v[rt][1]) != 0) return -1;
                if (store_bytes(c, a + 16, 8, c->v[rt2][0]) != 0 ||
                    store_bytes(c, a + 24, 8, c->v[rt2][1]) != 0) return -1;
            } else {
                if (store_bytes(c, a, elem, c->v[rt][0]) != 0) return -1;
                if (store_bytes(c, a + elem, elem, c->v[rt2][0]) != 0) return -1;
            }
        } else {
            if (store_bytes(c, a, elem, mask_sf(xz(c, rt), opc == 2)) != 0) return -1;
            if (store_bytes(c, a + elem, elem, mask_sf(xz(c, rt2), opc == 2)) != 0) return -1;
        }
    } else {
        if (is_fp) {
            if (is128) {
                uint64_t v0, v1, v2, v3;
                if (load_bytes(c, a, 8, &v0, 0) != 0 || load_bytes(c, a + 8, 8, &v1, 0) != 0 ||
                    load_bytes(c, a + 16, 8, &v2, 0) != 0 || load_bytes(c, a + 24, 8, &v3, 0) != 0)
                    return -1;
                c->v[rt][0] = v0; c->v[rt][1] = v1;
                c->v[rt2][0] = v2; c->v[rt2][1] = v3;
            } else {
                uint64_t v0, v1;
                if (load_bytes(c, a, elem, &v0, 0) != 0 ||
                    load_bytes(c, a + elem, elem, &v1, 0) != 0) return -1;
                c->v[rt][0] = v0; c->v[rt][1] = 0;
                c->v[rt2][0] = v1; c->v[rt2][1] = 0;
            }
        } else {
            uint64_t v0, v1;
            if (load_bytes(c, a, elem, &v0, 0) != 0 ||
                load_bytes(c, a + elem, elem, &v1, 0) != 0) return -1;
            if (opc == 2) {
                wx(c, rt, v0, 1); wx(c, rt2, v1, 1);
            } else if (opc == 1) { /* LDPSW */
                wx(c, rt, (uint64_t)sext(v0, 32), 1);
                wx(c, rt2, (uint64_t)sext(v1, 32), 1);
            } else {
                wx(c, rt, v0, 0); wx(c, rt2, v1, 0);
            }
        }
    }
    if (mode == 1 || mode == 3) wr_reg(c, (int)((insn >> 5) & 31), base + (uint64_t)off, 1);
    return 0;
}

/* ---------------------------------------------------------------- interpreter */

/* ---------------------------------------------------------------- x86-64 JIT */

/* Emit helpers. All generated blocks are leaf x86-64 functions taking
 * a64_cpu_t * in rdi. RBX/RBP/R12/R13 are callee-saved and used for the
 * block's register allocation; R14 holds the cpu pointer; helper calls
 * (flag update, conditional branch selection) use the SysV ABI. */
typedef struct { uint8_t *p; size_t len, cap; } jb_t;

static void jb8(jb_t *b, uint8_t v) { if (b->len < b->cap && b->p) b->p[b->len] = v; b->len++; }
static void jb32(jb_t *b, uint32_t v) { for (int i = 0; i < 4; i++) jb8(b, (uint8_t)(v >> (8 * i))); }
static void jb64(jb_t *b, uint64_t v) { for (int i = 0; i < 8; i++) jb8(b, (uint8_t)(v >> (8 * i))); }
static void jb_rex(jb_t *b, int w, int reg, int rm) {
    uint8_t rex = (uint8_t)(0x40 | (w ? 8 : 0) | ((reg >= 8) ? 4 : 0) | ((rm >= 8) ? 1 : 0));
    if (rex != 0x40 || w) jb8(b, rex);
}
static void jb_modrm_mem(jb_t *b, int reg, int base, int32_t disp) {
    if ((base & 7) == 4) {
        jb8(b, (uint8_t)(0x80 | ((reg & 7) << 3) | 4));
        jb8(b, 0x24);
    } else {
        jb8(b, (uint8_t)(0x80 | ((reg & 7) << 3) | (base & 7)));
    }
    jb32(b, (uint32_t)disp);
}

#define X_AX 0
#define X_CX 1
#define X_DX 2
#define X_BX 3
#define X_BP 5
#define X_SI 6
#define X_DI 7
#define X_R8 8
#define X_R11 11
#define X_R12 12
#define X_R13 13
#define X_R14 14

static void x_mov_ri(jb_t *b, int reg, uint64_t imm) {
    jb_rex(b, 1, 0, reg);
    jb8(b, (uint8_t)(0xB8 + (reg & 7)));
    jb64(b, imm);
}
static void x_mov_ri32(jb_t *b, int reg, uint32_t imm) {
    jb_rex(b, 0, 0, reg);
    jb8(b, (uint8_t)(0xB8 + (reg & 7)));
    jb32(b, imm);
}
static void x_mov_rr(jb_t *b, int dst, int src) {
    jb_rex(b, 1, src, dst);
    jb8(b, 0x89);
    jb8(b, (uint8_t)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}
static void x_mov_rr32(jb_t *b, int dst, int src) {
    jb_rex(b, 0, src, dst);
    jb8(b, 0x89);
    jb8(b, (uint8_t)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}
static void x_load_m(jb_t *b, int w, int dst, int base, int32_t disp) {
    jb_rex(b, w, dst, base);
    jb8(b, 0x8B);
    jb_modrm_mem(b, dst, base, disp);
}
static void x_store_m(jb_t *b, int w, int base, int32_t disp, int src) {
    jb_rex(b, w, src, base);
    jb8(b, 0x89);
    jb_modrm_mem(b, src, base, disp);
}

static int32_t x_vec_offset(int reg) {
    return (int32_t)(offsetof(a64_cpu_t, v) + (size_t)reg * sizeof(((a64_cpu_t *)0)->v[0]));
}

static void x_sse_mem(jb_t *b, uint8_t prefix, int wide, uint8_t op, int xmm,
                      int base, int32_t disp) {
    if (prefix) jb8(b, prefix);
    jb_rex(b, wide, xmm, base);
    jb8(b, 0x0F); jb8(b, op);
    jb_modrm_mem(b, xmm, base, disp);
}

static void x_sse_reg(jb_t *b, uint8_t prefix, uint8_t op, int dst, int src) {
    if (prefix) jb8(b, prefix);
    jb8(b, 0x0F); jb8(b, op);
    jb8(b, (uint8_t)(0xC0 | (dst << 3) | src));
}

static void x_vec_load(jb_t *b, int xmm, int reg, int full) {
    /* MOVQ clears the upper half and prevents inactive FP lanes from participating. */
    x_sse_mem(b, 0xF3, 0, full ? 0x6F : 0x7E, xmm, X_R14, x_vec_offset(reg));
}

static void x_vec_store(jb_t *b, int xmm, int reg) {
    x_sse_mem(b, 0xF3, 0, 0x7F, xmm, X_R14, x_vec_offset(reg));
}
/* XMM0 is caller-saved. MOVSD from memory clears its high lane, so
 * MOVUPS writes both the scalar result and the architecturally required zero.
 * Both inputs are read before the store, including when Rd aliases Rm. */
static void x_scalar_double(jb_t *b, int rd, int rn, int rm, int multiply) {
    x_sse_mem(b, 0xF2, 0, 0x10, 0, X_R14, x_vec_offset(rn));
    x_sse_mem(b, 0xF2, 0, multiply ? 0x59 : 0x58, 0, X_R14, x_vec_offset(rm));
    x_vec_store(b, 0, rd);
}

static void x_store_sz(jb_t *b, int base, int32_t disp, int size) {
    if (size == 8) x_store_m(b, 1, base, disp, X_AX);
    else if (size == 4) x_store_m(b, 0, base, disp, X_AX);
    else if (size == 2) { jb8(b, 0x66); x_store_m(b, 0, base, disp, X_AX); }
    else {
        jb_rex(b, 0, X_AX, base);
        jb8(b, 0x88);
        jb_modrm_mem(b, X_AX, base, disp);
    }
}
static void x_load_sz(jb_t *b, int base, int32_t disp, int size) {
    if (size == 8) x_load_m(b, 1, X_AX, base, disp);
    else if (size == 4) x_load_m(b, 0, X_AX, base, disp);
    else if (size == 2) {
        jb_rex(b, 0, X_AX, base);
        jb8(b, 0x0F); jb8(b, 0xB7);
        jb_modrm_mem(b, X_AX, base, disp);
    } else {
        jb_rex(b, 0, X_AX, base);
        jb8(b, 0x0F); jb8(b, 0xB6);
        jb_modrm_mem(b, X_AX, base, disp);
    }
}
static void x_alu_rr(jb_t *b, int w, uint8_t op, int dst, int src) {
    jb_rex(b, w, src, dst);
    jb8(b, op);
    jb8(b, (uint8_t)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}
static void x_alu_ri(jb_t *b, int w, int subop, int dst, uint32_t imm) {
    jb_rex(b, w, 0, dst);
    jb8(b, 0x81);
    jb8(b, (uint8_t)(0xC0 | ((subop & 7) << 3) | (dst & 7)));
    jb32(b, imm);
}
static void x_shift_i(jb_t *b, int w, int dst, int type, int amt) {
    if (!amt) return;
    jb_rex(b, w, 0, dst);
    jb8(b, 0xC1);
    jb8(b, (uint8_t)(0xC0 | ((type & 7) << 3) | (dst & 7)));
    jb8(b, (uint8_t)amt);
}
static void x_push(jb_t *b, int r) {
    if (r >= 8) jb8(b, 0x41);
    jb8(b, (uint8_t)(0x50 + (r & 7)));
}
static void x_pop(jb_t *b, int r) {
    if (r >= 8) jb8(b, 0x41);
    jb8(b, (uint8_t)(0x58 + (r & 7)));
}
static void x_call(jb_t *b, void *fn) {
    x_mov_ri(b, X_R11, (uint64_t)(uintptr_t)fn);
    jb8(b, 0x41); jb8(b, 0xFF); jb8(b, 0xD3);   /* call r11 */
}

__attribute__((used, noinline))
static void mb_jit_flags(a64_cpu_t *c, uint64_t a, uint64_t b, int sub, int sf) {
    set_add_flags(c, a, b, sub, sf);
}
__attribute__((used, noinline))
static uint64_t mb_jit_bcond_pc(const a64_cpu_t *c, int cond, uint64_t target, uint64_t fall) {
    return cond_true(c, cond) ? target : fall;
}
__attribute__((used, noinline))
static uint64_t mb_jit_cbz_pc(uint64_t value, int nz, uint64_t target, uint64_t fall) {
    return ((value == 0) != nz) ? target : fall;
}

static int mb_jit_simd_pair(a64_cpu_t *c, uint32_t insn, uint64_t addr, uint64_t pc) {
    /* Reuse the interpreter's per-element memory checks and fault ordering. */
    if (do_pair_ldst(c, insn, addr, 0, addr, 2) == 0) return 0;
    a64_error(c, "faulting pair load/store 0x%08x at pc 0x%llx",
              insn, (unsigned long long)pc);
    c->jit_fault = 1;
    return -1;
}

enum {
    JIT_VEC_ADD = 12, JIT_VEC_WIDEN, JIT_VEC_SCVTF, JIT_VEC_FMUL,
    JIT_SCALAR_SCVTF, JIT_VEC_FMUL_ELEM, JIT_SIMD_PAIR,
};

typedef struct {
    int kind;   /* 1 movwide, 2 adr, 3 addsub imm, 4 addsub shift, 5 ldst, 6 b, 7 bl, 8 bcond, 9 cbz, 10 ret, 11 scalar double */
    int sf, sub, S, shift, amt, size, opc, cond, nz;
    int rd, rn, rm, rt;
    uint64_t imm, target, fall, pc;
    uint32_t insn;
    int is_branch;
} jinsn_t;

static int jit_decode(uint32_t insn, uint64_t pc, jinsn_t *d) {
    memset(d, 0, sizeof(*d));
    d->pc = pc; d->insn = insn; d->rd = d->rn = d->rm = d->rt = 31;
    /* Only FMUL and FADD Dd, Dn, Dm. Leave other precisions to the interpreter. */
    if ((insn & 0xFFE0DC00u) == 0x1E600800u) {
        d->kind = 11;
        d->opc = (int)((insn >> 13) & 1);
        d->rd = (int)(insn & 31);
        d->rn = (int)((insn >> 5) & 31);
        d->rm = (int)((insn >> 16) & 31);
        return 1;
    }
    int q = (int)((insn >> 30) & 1);
    int size = (int)((insn >> 22) & 3);
    if ((insn & 0x9F20FC00u) == 0x0E208400u && (q || size != 3)) {
        d->kind = JIT_VEC_ADD;
        d->opc = (int)((insn >> 29) & 1);
    } else if ((insn & 0x9F80FC00u) == 0x0F00A400u &&
               ((insn >> 19) & 15) != 0 && !(insn & (1u << 22))) {
        int value = (int)((insn >> 16) & 63);
        size = value >= 32 ? 2 : value >= 16 ? 1 : 0;
        d->amt = value - (8 << size);
        d->opc = (int)((insn >> 29) & 1);
        d->kind = JIT_VEC_WIDEN;
    } else if ((insn & 0xBF3FFC00u) == 0x0E21D800u && size <= 1 && (q || !size)) {
        d->kind = JIT_VEC_SCVTF;
    } else if ((insn & 0xBF20FC00u) == 0x2E20DC00u && size <= 1 && (q || !size)) {
        d->kind = JIT_VEC_FMUL;
    } else if ((insn & 0xFFE0F400u) == 0x4FC09000u) {
        /* FMUL Vd.2D, Vn.2D, Vm.D[H]. L is reserved in the double form. */
        d->kind = JIT_VEC_FMUL_ELEM;
        d->amt = (int)((insn >> 11) & 1);
    } else if ((insn & 0xFFBFFC00u) == 0x5E21D800u) {
        d->kind = JIT_SCALAR_SCVTF;
        size &= 1;
    }
    if (d->kind) {
        d->sf = q;
        d->size = size;
        d->rd = (int)(insn & 31);
        d->rn = (int)((insn >> 5) & 31);
        d->rm = (int)((insn >> 16) & 31);
        return 1;
    }
    if ((insn & 0x3E000000u) == 0x2C000000u && (insn >> 30) < 3) {
        int mode = (int)((insn >> 23) & 3);
        int rt = (int)(insn & 31), rt2 = (int)((insn >> 10) & 31);
        if (mode && (!(insn & (1u << 22)) || rt != rt2)) {
            d->kind = JIT_SIMD_PAIR;
            d->rn = (int)((insn >> 5) & 31);
            d->opc = mode;
            d->imm = (uint64_t)(sext((insn >> 15) & 127, 7) * (4 << (insn >> 30)));
            return 1;
        }
    }
    if ((insn & 0x1F800000u) == 0x12800000u) {          /* MOVZ/MOVN/MOVK */
        int opc = (int)((insn >> 29) & 3);
        if (opc == 3) return 0;
        int sf = (int)((insn >> 31) & 1);
        int hw = (int)((insn >> 21) & 3);
        if (!sf && hw > 1) return 0;
        d->kind = 1; d->opc = opc; d->sf = sf;
        d->imm = (uint64_t)((insn >> 5) & 0xFFFF);
        d->amt = hw * 16;
        d->rd = (int)(insn & 31);
        return 1;
    }
    if ((insn & 0x1F000000u) == 0x10000000u) {          /* ADR/ADRP */
        int is_adrp = (insn & 0x80000000u) != 0;
        uint64_t imm = (((insn >> 5) & 0x7FFFFu) << 2) | ((insn >> 29) & 3);
        int64_t simm = sext(imm, 21);
        d->kind = 2; d->rd = (int)(insn & 31);
        d->imm = is_adrp ? ((pc & ~0xfffULL) + ((uint64_t)simm << 12))
                         : (pc + (uint64_t)simm);
        return 1;
    }
    if ((insn & 0x1F800000u) == 0x11000000u) {          /* ADD/SUB immediate */
        d->kind = 3;
        d->sf = (int)((insn >> 31) & 1);
        d->sub = (int)((insn >> 30) & 1);
        d->S = (int)((insn >> 29) & 1);
        int sh = (int)((insn >> 22) & 1);
        d->imm = (uint64_t)((insn >> 10) & 0xFFF) << (sh ? 12 : 0);
        d->rn = (int)((insn >> 5) & 31);
        d->rd = (int)(insn & 31);
        return 1;
    }
    if ((insn & 0x1F200000u) == 0x0B000000u) {          /* ADD/SUB shifted reg */
        int sf = (int)((insn >> 31) & 1);
        int shift = (int)((insn >> 22) & 3);
        int amt = (int)((insn >> 10) & 63);
        if (shift == 3 || (!sf && amt >= 32)) return 0;
        d->kind = 4; d->sf = sf;
        d->sub = (int)((insn >> 30) & 1);
        d->S = (int)((insn >> 29) & 1);
        d->shift = shift; d->amt = amt;
        d->rm = (int)((insn >> 16) & 31);
        d->rn = (int)((insn >> 5) & 31);
        d->rd = (int)(insn & 31);
        return 1;
    }
    if ((insn & 0x3B000000u) == 0x39000000u) {          /* LDR/STR unsigned imm */
        if ((insn >> 26) & 1) return 0;                    /* FP/SIMD handled by interpreter */
        int opc = (int)((insn >> 22) & 3);
        if (opc > 1) return 0;
        int size = (int)((insn >> 30) & 3);
        d->kind = 5; d->size = size; d->opc = opc;
        d->imm = (uint64_t)((insn >> 10) & 0xFFF) << size;
        d->rn = (int)((insn >> 5) & 31);
        d->rt = (int)(insn & 31);
        return 1;
    }
    if ((insn & 0x7C000000u) == 0x14000000u) {          /* B / BL */
        int is_bl = (insn & 0x80000000u) != 0;
        d->kind = is_bl ? 7 : 6;
        d->target = pc + (uint64_t)(sext(insn & 0x03FFFFFFu, 26) * 4);
        d->is_branch = 1;
        return 1;
    }
    if ((insn & 0xFF000010u) == 0x54000000u) {           /* B.cond */
        d->kind = 8; d->cond = (int)(insn & 15);
        d->target = pc + (uint64_t)(sext((insn >> 5) & 0x7FFFFu, 19) * 4);
        d->fall = pc + 4;
        d->is_branch = 1;
        return 1;
    }
    if ((insn & 0x7E000000u) == 0x34000000u) {           /* CBZ/CBNZ */
        d->kind = 9;
        d->sf = (int)((insn >> 31) & 1);
        d->nz = (int)((insn >> 24) & 1);
        d->rt = (int)(insn & 31);
        d->target = pc + (uint64_t)(sext((insn >> 5) & 0x7FFFFu, 19) * 4);
        d->fall = pc + 4;
        d->is_branch = 1;
        return 1;
    }
    if ((insn & 0xFFFFFC1Fu) == 0xD65F0000u) {           /* RET */
        d->kind = 10; d->rn = (int)((insn >> 5) & 31);
        d->is_branch = 1;
        return 1;
    }
    return 0;
}

static void jit_emit_simd(jb_t *b, const jinsn_t *d) {
    static const uint8_t add[] = {0xFC, 0xFD, 0xFE, 0xD4};
    static const uint8_t sub[] = {0xF8, 0xF9, 0xFA, 0xFB};
    if (d->kind == JIT_VEC_ADD || d->kind == JIT_VEC_FMUL) {
        x_vec_load(b, 0, d->rn, d->sf);
        x_vec_load(b, 1, d->rm, d->sf);
        if (d->kind == JIT_VEC_ADD)
            x_sse_reg(b, 0x66, (d->opc ? sub : add)[d->size], 0, 1);
        else
            x_sse_reg(b, d->size ? 0x66 : 0, 0x59, 0, 1);
    } else if (d->kind == JIT_VEC_FMUL_ELEM) {
        x_vec_load(b, 0, d->rn, 1);
        x_sse_mem(b, 0xF3, 0, 0x7E, 1, X_R14, x_vec_offset(d->rm) + 8 * d->amt);
        x_sse_reg(b, 0x66, 0x14, 1, 1); /* unpcklpd xmm1, xmm1 */
        x_sse_reg(b, 0x66, 0x59, 0, 1);
    } else if (d->kind == JIT_VEC_WIDEN) {
        int32_t offset = x_vec_offset(d->rn) + 8 * d->sf;
        x_sse_mem(b, 0xF3, 0, 0x7E, 0, X_R14, offset);
        x_sse_reg(b, 0x66, 0xEF, 1, 1); /* pxor xmm1, xmm1 */
        if (!d->opc)
            x_sse_reg(b, 0x66, (uint8_t)(0x64 + d->size), 1, 0); /* signed lane mask */
        x_sse_reg(b, 0x66, (uint8_t)(0x60 + d->size), 0, 1); /* unpack with extension */
        if (d->amt) {
            x_sse_reg(b, 0x66, (uint8_t)(0x71 + d->size), 6, 0); /* psllw/d/q */
            jb8(b, (uint8_t)d->amt);
        }
    } else if (d->kind == JIT_VEC_SCVTF && !d->size) {
        x_vec_load(b, 0, d->rn, d->sf);
        x_sse_reg(b, 0, 0x5B, 0, 0); /* cvtdq2ps */
    } else {
        x_sse_reg(b, 0x66, 0xEF, 0, 0);
        x_sse_mem(b, d->size ? 0xF2 : 0xF3, d->size, 0x2A, 0, X_R14, x_vec_offset(d->rn));
        if (d->kind == JIT_VEC_SCVTF) {
            x_sse_mem(b, 0xF2, 1, 0x2A, 1, X_R14, x_vec_offset(d->rn) + 8);
            x_sse_reg(b, 0x66, 0x14, 0, 1); /* unpcklpd */
        }
    }
    x_vec_store(b, 0, d->rd);
}

typedef struct { int guest; int host; } jmap_t;
typedef struct { int n; jmap_t m[4]; } jalloc_t;

static int jit_host_for(const jalloc_t *a, int greg) {
    for (int i = 0; i < a->n; i++) if (a->m[i].guest == greg) return a->m[i].host;
    return -1;
}
static void jit_read_g(jb_t *b, const jalloc_t *a, int greg, int sp_sem, int dst) {
    if (greg == 31) {
        if (sp_sem) x_load_m(b, 1, dst, X_R14, (int32_t)offsetof(a64_cpu_t, sp));
        else x_mov_ri(b, dst, 0);
        return;
    }
    int h = jit_host_for(a, greg);
    if (h >= 0) {
        if (dst != h) x_mov_rr(b, dst, h);
    } else {
        x_load_m(b, 1, dst, X_R14, (int32_t)(offsetof(a64_cpu_t, x) + (size_t)greg * 8));
    }
}
static void jit_write_g(jb_t *b, const jalloc_t *a, int greg, int sp_sem, int src) {
    if (greg == 31) {
        if (sp_sem) x_store_m(b, 1, X_R14, (int32_t)offsetof(a64_cpu_t, sp), src);
        return;
    }
    int h = jit_host_for(a, greg);
    if (h >= 0) {
        if (src != h) x_mov_rr(b, h, src);
    } else {
        x_store_m(b, 1, X_R14, (int32_t)(offsetof(a64_cpu_t, x) + (size_t)greg * 8), src);
    }
}

#define MB_JIT_CACHE 512
#define MB_JIT_NEG 2048
#define MB_JIT_SLOTS 4096
_Static_assert(MB_JIT_SLOTS > MB_JIT_CACHE + MB_JIT_NEG &&
               (MB_JIT_SLOTS & (MB_JIT_SLOTS - 1)) == 0, "JIT cache probing requires empty slots");

/* ninsns is zero in an empty slot and -1 for an interpreter-only PC. */
typedef struct { uint64_t pc; void (*fn)(a64_cpu_t *); int ninsns; } jcache_t;
static jcache_t g_jit_cache[MB_JIT_SLOTS];
static int g_jit_ncache, g_jit_neg_used;
static uint8_t *g_jit_mem;
static size_t g_jit_used, g_jit_cap, g_jit_page_size, g_jit_code_bytes;
static int g_jit_tried;
/* JIT execution statistics (reported with MB_JIT_STATS=1 or verbose >= 2). */
static unsigned long g_jit_blocks_run;
static unsigned long g_jit_fallbacks;

/* Both translated blocks and decode misses share the PC index. */
static jcache_t *jit_cache_slot(uint64_t pc) {
    size_t i = (pc >> 2) & (MB_JIT_SLOTS - 1);
    while (g_jit_cache[i].ninsns && g_jit_cache[i].pc != pc)
        i = (i + 1) & (MB_JIT_SLOTS - 1);
    return &g_jit_cache[i];
}

static void jit_mark_negative(jcache_t *slot, uint64_t pc) {
    if (g_jit_neg_used < MB_JIT_NEG) {
        *slot = (jcache_t){.pc = pc, .ninsns = -1};
        g_jit_neg_used++;
    }
}

static void (*jit_get_block(mb_link_ctx_t *ctx, uint64_t start, int *ninsns_out))(a64_cpu_t *) {
    jcache_t *slot = jit_cache_slot(start);
    if (slot->ninsns) {
        if (slot->fn && ninsns_out) *ninsns_out = slot->ninsns;
        return slot->fn;
    }
    if (!g_jit_tried) {
        g_jit_tried = 1;
        long page_size = sysconf(_SC_PAGESIZE);
        if (page_size <= 0) return NULL;
        g_jit_page_size = (size_t)page_size;
        g_jit_cap = 1u << 20;
        void *m = mmap(NULL, g_jit_cap, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m != MAP_FAILED) g_jit_mem = (uint8_t *)m;
    }
    if (!g_jit_mem || g_jit_ncache >= MB_JIT_CACHE || g_jit_cap - g_jit_used < g_jit_page_size) {
        jit_mark_negative(slot, start);
        return NULL;
    }

    jinsn_t insns[64];
    int n = 0;
    uint64_t cur = start;
    int branch_end = 0;
    uint64_t end_pc = 0;
    while (n < 64) {
        if (!mem_ok(ctx, cur, 4) || !seg_exec(ctx, cur)) { end_pc = cur; break; }
        uint32_t insn;
        memcpy(&insn, (const void *)(uintptr_t)cur, 4);
        jinsn_t d;
        if (!jit_decode(insn, cur, &d)) { end_pc = cur; break; }
        insns[n++] = d;
        cur += 4;
        if (d.is_branch) { branch_end = 1; break; }
    }
    if (n == 0) { jit_mark_negative(slot, start); return NULL; }
    if (!branch_end) end_pc = cur;

    int counts[31] = {0};
    for (int i = 0; i < n; i++) {
        jinsn_t *d = &insns[i];
        if (d->kind == 1 || d->kind == 2) {
            if (d->rd < 31) counts[d->rd]++;
        } else if (d->kind == 3) {
            if (d->rn < 31) counts[d->rn]++;
            if (d->rd < 31 && !(d->S && d->rd == 31)) counts[d->rd]++;
        } else if (d->kind == 4) {
            if (d->rn < 31) counts[d->rn]++;
            if (d->rm < 31) counts[d->rm]++;
            if (d->rd < 31) counts[d->rd]++;
        } else if (d->kind == 5) {
            if (d->rn < 31) counts[d->rn]++;
            if (d->rt < 31) counts[d->rt]++;
        } else if (d->kind == JIT_SIMD_PAIR) {
            if (d->rn < 31) counts[d->rn] += (d->opc == 2 ? 1 : 2);
        } else if (d->kind == 9) {
            if (d->rt < 31) counts[d->rt]++;
        }
    }
    jalloc_t al;
    al.n = 0;
    static const int hostregs[4] = { X_BX, X_BP, X_R12, X_R13 };
    for (int slot = 0; slot < 4; slot++) {
        int best = -1, bestc = 0;
        for (int r = 0; r < 31; r++) if (counts[r] > bestc) { bestc = counts[r]; best = r; }
        if (best < 0) break;
        al.m[al.n].guest = best;
        al.m[al.n].host = hostregs[slot];
        al.n++;
        counts[best] = 0;
    }

    jb_t b;
    b.p = g_jit_mem + g_jit_used;
    b.len = 0;
    b.cap = g_jit_cap - g_jit_used;
    x_push(&b, X_BX); x_push(&b, X_BP); x_push(&b, X_R12); x_push(&b, X_R13); x_push(&b, X_R14);
    x_mov_rr(&b, X_R14, X_DI);
    for (int i = 0; i < al.n; i++)
        x_load_m(&b, 1, al.m[i].host, X_R14,
                 (int32_t)(offsetof(a64_cpu_t, x) + (size_t)al.m[i].guest * 8));

    int last_is_branch = branch_end, nfaults = 0;
    size_t fault_jumps[64];
    for (int i = 0; i < n; i++) {
        jinsn_t *d = &insns[i];
        if (d->kind == 1) { /* MOVZ/MOVN/MOVK */
            if (d->rd == 31) continue;
            if (d->opc == 2) {
                uint64_t v = d->imm << d->amt;
                if (!d->sf) v &= 0xffffffffULL;
                x_mov_ri(&b, X_AX, v);
            } else if (d->opc == 0) {
                uint64_t v = ~(d->imm << d->amt);
                if (!d->sf) v &= 0xffffffffULL;
                x_mov_ri(&b, X_AX, v);
            } else {
                jit_read_g(&b, &al, d->rd, 0, X_AX);
                uint64_t keep = ~(0xFFFFULL << d->amt);
                uint64_t ins = d->imm << d->amt;
                if (!d->sf) { keep &= 0xffffffffULL; ins &= 0xffffffffULL; }
                x_mov_ri(&b, X_CX, keep);
                x_alu_rr(&b, d->sf, 0x21, X_AX, X_CX);
                x_mov_ri(&b, X_CX, ins);
                x_alu_rr(&b, d->sf, 0x09, X_AX, X_CX);
            }
            jit_write_g(&b, &al, d->rd, 0, X_AX);
        } else if (d->kind == 2) { /* ADR/ADRP */
            if (d->rd == 31) continue;
            x_mov_ri(&b, X_AX, d->imm);
            jit_write_g(&b, &al, d->rd, 0, X_AX);
        } else if (d->kind == 3) { /* ADD/SUB immediate */
            jit_read_g(&b, &al, d->rn, 1, X_AX);
            if (d->S) {
                x_mov_rr(&b, X_SI, X_AX);
                x_mov_ri(&b, X_DX, d->imm);
            }
            if (d->imm) x_alu_ri(&b, d->sf, d->sub ? 5 : 0, X_AX, (uint32_t)d->imm);
            if (!d->S) {
                jit_write_g(&b, &al, d->rd, 1, X_AX);
            } else {
                if (d->rd != 31) jit_write_g(&b, &al, d->rd, 0, X_AX);
                x_mov_rr(&b, X_DI, X_R14);
                x_mov_ri32(&b, X_CX, (uint32_t)d->sub);
                x_mov_ri32(&b, X_R8, (uint32_t)d->sf);
                x_call(&b, (void *)(uintptr_t)mb_jit_flags);
            }
        } else if (d->kind == 4) { /* ADD/SUB shifted register */
            jit_read_g(&b, &al, d->rn, 0, X_AX);
            jit_read_g(&b, &al, d->rm, 0, X_CX);
            int xtype = d->shift == 0 ? 4 : d->shift == 1 ? 5 : 7;
            x_shift_i(&b, d->sf, X_CX, xtype, d->amt);
            if (d->S) {
                x_mov_rr(&b, X_SI, X_AX);
                x_mov_rr(&b, X_DX, X_CX);
            }
            x_alu_rr(&b, d->sf, d->sub ? 0x29 : 0x01, X_AX, X_CX);
            if (!d->S) {
                if (d->rd != 31) jit_write_g(&b, &al, d->rd, 0, X_AX);
            } else {
                if (d->rd != 31) jit_write_g(&b, &al, d->rd, 0, X_AX);
                x_mov_rr(&b, X_DI, X_R14);
                x_mov_ri32(&b, X_CX, (uint32_t)d->sub);
                x_mov_ri32(&b, X_R8, (uint32_t)d->sf);
                x_call(&b, (void *)(uintptr_t)mb_jit_flags);
            }
        } else if (d->kind == 5) { /* LDR/STR unsigned immediate */
            jit_read_g(&b, &al, d->rn, 1, X_CX);
            if (d->imm) x_alu_ri(&b, 1, 0, X_CX, (uint32_t)d->imm);
            if (d->opc == 0) {
                jit_read_g(&b, &al, d->rt, 0, X_AX);
                x_store_sz(&b, X_CX, 0, 1 << d->size);
            } else {
                x_load_sz(&b, X_CX, 0, 1 << d->size);
                if (d->rt != 31) jit_write_g(&b, &al, d->rt, 0, X_AX);
            }
        } else if (d->kind == 6) { /* B */
            x_mov_ri(&b, X_AX, d->target);
            last_is_branch = 1;
        } else if (d->kind == 7) { /* BL */
            x_mov_ri(&b, X_AX, d->pc + 4);
            jit_write_g(&b, &al, 30, 0, X_AX);
            x_mov_ri(&b, X_AX, d->target);
            last_is_branch = 1;
        } else if (d->kind == 8) { /* B.cond */
            x_mov_rr(&b, X_DI, X_R14);
            x_mov_ri32(&b, X_SI, (uint32_t)d->cond);
            x_mov_ri(&b, X_DX, d->target);
            x_mov_ri(&b, X_CX, d->fall);
            x_call(&b, (void *)(uintptr_t)mb_jit_bcond_pc);
            last_is_branch = 1;
        } else if (d->kind == 9) { /* CBZ/CBNZ */
            jit_read_g(&b, &al, d->rt, 0, X_AX);
            if (!d->sf) x_mov_rr32(&b, X_AX, X_AX);
            x_mov_rr(&b, X_DI, X_AX);
            x_mov_ri32(&b, X_SI, (uint32_t)d->nz);
            x_mov_ri(&b, X_DX, d->target);
            x_mov_ri(&b, X_CX, d->fall);
            x_call(&b, (void *)(uintptr_t)mb_jit_cbz_pc);
            last_is_branch = 1;
        } else if (d->kind == 11) {
            x_scalar_double(&b, d->rd, d->rn, d->rm, d->opc == 0);
        } else if (d->kind == JIT_SIMD_PAIR) {
            x_mov_rr(&b, X_DI, X_R14);
            x_mov_ri32(&b, X_SI, d->insn);
            jit_read_g(&b, &al, d->rn, 1, X_DX);
            if (d->opc != 1 && d->imm) x_alu_ri(&b, 1, 0, X_DX, (uint32_t)d->imm);
            x_mov_ri(&b, X_CX, d->pc);
            x_call(&b, (void *)(uintptr_t)mb_jit_simd_pair);
            jb8(&b, 0x85); jb8(&b, 0xC0); /* test eax, eax */
            jb8(&b, 0x0F); jb8(&b, 0x85); /* jne to the register-flushing epilogue */
            fault_jumps[nfaults++] = b.len;
            jb32(&b, 0);
            if (d->opc != 2 && d->imm) {
                jit_read_g(&b, &al, d->rn, 1, X_AX);
                x_alu_ri(&b, 1, 0, X_AX, (uint32_t)d->imm);
                jit_write_g(&b, &al, d->rn, 1, X_AX);
            }
        } else if (d->kind >= JIT_VEC_ADD) {
            jit_emit_simd(&b, d);
        } else if (d->kind == 10) { /* RET */
            jit_read_g(&b, &al, d->rn, 0, X_AX);
            last_is_branch = 1;
        }
    }
    if (!last_is_branch) x_mov_ri(&b, X_AX, end_pc);

    x_store_m(&b, 1, X_R14, (int32_t)offsetof(a64_cpu_t, pc), X_AX);
    size_t epilogue = b.len;
    for (int i = 0; i < al.n; i++)
        x_store_m(&b, 1, X_R14, (int32_t)(offsetof(a64_cpu_t, x) + (size_t)al.m[i].guest * 8),
                  al.m[i].host);
    x_pop(&b, X_R14); x_pop(&b, X_R13); x_pop(&b, X_R12); x_pop(&b, X_BP); x_pop(&b, X_BX);
    jb8(&b, 0xC3);

    /* Each block owns whole pages. Never reopen a cached block's page:
     * a decode miss may return to the interpreter before any code is emitted. */
    if (!b.len || b.len > b.cap) return NULL;
    for (int i = 0; i < nfaults; ++i) {
        size_t at = fault_jumps[i];
        uint32_t rel = (uint32_t)(epilogue - (at + 4));
        memcpy(b.p + at, &rel, sizeof(rel));
    }
    size_t pages = 1 + (b.len - 1) / g_jit_page_size;
    if (pages > b.cap / g_jit_page_size) return NULL;
    size_t span = pages * g_jit_page_size;
    if (mprotect(b.p, span, PROT_READ | PROT_EXEC) != 0) {
        /* Retire this range, even if only some of the pages were changed. */
        g_jit_used += span;
        return NULL;
    }
    void (*fn)(a64_cpu_t *) = (void (*)(a64_cpu_t *))(uintptr_t)b.p;
    *slot = (jcache_t){.pc = start, .fn = fn, .ninsns = n};
    g_jit_ncache++;
    g_jit_used += span;
    g_jit_code_bytes += b.len;
    if (ninsns_out) *ninsns_out = n;
    return fn;
}

int mb_a64_run(mb_link_ctx_t *ctx, int argc, char **argv, char **envp,
               int verbose, int *exit_code, char *err, size_t errlen) {
    mb_image_t *img = ctx->img;
    a64_cpu_t c;
    memset(&c, 0, sizeof(c));
    c.ctx = ctx; c.err = err; c.errlen = errlen; c.verbose = verbose;

    char serr[256] = {0};
    uint64_t sp = 0, argv_p = 0, envp_p = 0, apple_p = 0;
    int rc = mb_build_stack(argc, argv, envp, &sp, &argv_p, &envp_p, &apple_p, serr, sizeof(serr));
    if (rc != MB_OK) { a64_error(&c, "stack: %s", serr); return rc; }

    if (img->entry_kind == MB_ENTRY_MAIN) {
        c.x[0] = (uint64_t)argc;
        c.x[1] = argv_p;
        c.x[2] = envp_p;
        c.x[3] = apple_p;
        c.x[30] = A64_SENTINEL;
        c.sp = sp;
        c.pc = img->entry;
    } else {
        for (int i = 0; i < 31; i++) c.x[i] = img->thread.x[i];
        c.sp = img->thread.sp ? img->thread.sp : sp;
        c.pc = img->thread.pc ? img->thread.pc : img->entry;
        c.nzcv = (img->thread.cpsr >> 28) & 0xf;
    }

    if (verbose)
        fprintf(stderr, "mb-loader: arm64 engine start pc=0x%llx sp=0x%llx\n",
                (unsigned long long)c.pc, (unsigned long long)c.sp);

    int use_jit = 0;
    const char *jitenv = getenv("MB_JIT");
    if (jitenv && jitenv[0] && jitenv[0] != '0') use_jit = 1;
    if (getenv("MB_TRACE") && verbose < 2) verbose = 2;
    if (getenv("MB_NO_JIT")) use_jit = 0;

    while (!c.exited) {
        if (++c.steps > 500000000ULL) {
            a64_error(&c, "instruction limit reached at pc 0x%llx", (unsigned long long)c.pc);
            return MB_ERR_FORMAT;
        }
        if (use_jit) {
            int jn = 0;
            void (*jfn)(a64_cpu_t *) = jit_get_block(ctx, c.pc, &jn);
            if (jfn) {
                g_jit_blocks_run++;
                jfn(&c);
                if (c.jit_fault) return MB_ERR_FORMAT;
                c.steps += (uint64_t)jn;
                if (c.pc == A64_SENTINEL) {
                    c.exited = 1;
                    c.exit_code = (int)(c.x[0] & 0xff);
                }
                continue;
            }
            g_jit_fallbacks++;
        }
        uint64_t pc = c.pc;
        if (!mem_ok(ctx, pc, 4) || !seg_exec(ctx, pc)) {
            a64_error(&c, "pc 0x%llx is not in executable guest memory", (unsigned long long)pc);
            return MB_ERR_FORMAT;
        }
        uint32_t insn;
        memcpy(&insn, (const void *)(uintptr_t)pc, 4);
        if (verbose > 1)
            fprintf(stderr, "  pc=%llx insn=%08x x0=%llx x1=%llx x2=%llx x8=%llx nzcv=%x\n",
                    (unsigned long long)pc, insn,
                    (unsigned long long)c.x[0], (unsigned long long)c.x[1],
                    (unsigned long long)c.x[2], (unsigned long long)c.x[8], c.nzcv);

        c.pc = pc + 4;

        /* SVC #imm16 (Darwin syscall: svc #0 or svc #0x80) */
        if ((insn & 0xFFE0001Fu) == 0xD4000001u) {
            do_svc(&c);
            continue;
        }
        /* Hints / barriers */
        if ((insn & 0xFFFFF000u) == 0xD5033000u || (insn & 0xFFFFF01Fu) == 0xD503201Fu) {
            continue;
        }
        /* RET */
        if ((insn & 0xFFFFFC1Fu) == 0xD65F0000u) {
            int rn = (int)((insn >> 5) & 31);
            uint64_t t = rn == 30 ? c.x[30] : c.x[rn];
            if (do_branch(&c, t, 0, 0) != 0) return MB_ERR_FORMAT;
            continue;
        }
        /* BR / BLR */
        if ((insn & 0xFFFFFC1Fu) == 0xD61F0000u || (insn & 0xFFFFFC1Fu) == 0xD63F0000u) {
            int is_blr = (insn & 0x00200000u) != 0;
            int rn = (int)((insn >> 5) & 31);
            if (do_branch(&c, c.x[rn], is_blr, pc + 4) != 0) return MB_ERR_FORMAT;
            continue;
        }
        /* B / BL */
        if ((insn & 0x7C000000u) == 0x14000000u) {
            int is_bl = (insn & 0x80000000u) != 0;
            if (is_bl) c.x[30] = pc + 4;
            int64_t off = sext(insn & 0x03FFFFFFu, 26) * 4;
            c.pc = pc + (uint64_t)off;
            continue;
        }
        /* B.cond */
        if ((insn & 0xFF000010u) == 0x54000000u) {
            int cond = (int)(insn & 0xF);
            int64_t off = sext((insn >> 5) & 0x7FFFFu, 19) * 4;
            if (cond_true(&c, cond)) c.pc = pc + (uint64_t)off;
            continue;
        }
        /* CBZ / CBNZ */
        if ((insn & 0x7E000000u) == 0x34000000u) {
            int sf = (int)(insn >> 31);
            int nz = (int)((insn >> 24) & 1);
            int rt = (int)(insn & 31);
            int64_t off = sext((insn >> 5) & 0x7FFFFu, 19) * 4;
            uint64_t v = mask_sf(xz(&c, rt), sf);
            if ((v == 0) != nz) c.pc = pc + (uint64_t)off;
            continue;
        }
        /* TBZ / TBNZ */
        if ((insn & 0x7E000000u) == 0x36000000u) {
            int bit = (int)((((insn >> 31) & 1) << 5) | ((insn >> 19) & 0x1F));
            int nz = (int)((insn >> 24) & 1);
            int rt = (int)(insn & 31);
            int64_t off = sext((insn >> 5) & 0x3FFFu, 14) * 4;
            int set = (int)((xz(&c, rt) >> bit) & 1);
            if (set == nz) c.pc = pc + (uint64_t)off;
            continue;
        }
        /* ADR / ADRP */
        if ((insn & 0x1F000000u) == 0x10000000u) {
            int is_adrp = (insn & 0x80000000u) != 0;
            int rd = (int)(insn & 31);
            uint64_t imm = (((insn >> 5) & 0x7FFFFu) << 2) | ((insn >> 29) & 3);
            int64_t simm = sext(imm, 21);
            uint64_t v = is_adrp ? ((pc & ~0xfffULL) + ((uint64_t)simm << 12))
                                 : (pc + (uint64_t)simm);
            wx(&c, rd, v, 1);
            continue;
        }
        /* ADD/SUB immediate (SP-capable when S=0) */
        if ((insn & 0x1F800000u) == 0x11000000u) {
            int sf = (int)(insn >> 31);
            int sub = (int)((insn >> 30) & 1);
            int S = (int)((insn >> 29) & 1);
            int sh = (int)((insn >> 22) & 1);
            uint64_t imm = (uint64_t)((insn >> 10) & 0xFFF) << (sh ? 12 : 0);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(rd_reg(&c, rn), sf);
            uint64_t r = mask_sf(sub ? (a - imm) : (a + imm), sf);
            if (S) {
                set_add_flags(&c, a, imm, sub, sf);
                if (rd != 31) wr_reg(&c, rd, r, sf);
            } else {
                wr_reg(&c, rd, r, sf);
            }
            continue;
        }
        /* ADD/SUB shifted register (31 == ZR) */
        if ((insn & 0x1F200000u) == 0x0B000000u) {
            int sf = (int)(insn >> 31);
            int sub = (int)((insn >> 30) & 1);
            int S = (int)((insn >> 29) & 1);
            int sh = (int)((insn >> 22) & 3);
            int rm = (int)((insn >> 16) & 31), amt = (int)((insn >> 10) & 63);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(xz(&c, rn), sf);
            uint64_t b = mask_sf(shift_reg(xz(&c, rm), sh, amt, sf), sf);
            uint64_t r = mask_sf(sub ? (a - b) : (a + b), sf);
            if (S) { set_add_flags(&c, a, b, sub, sf); wx(&c, rd, r, sf); }
            else wx(&c, rd, r, sf);
            continue;
        }
        /* ADD/SUB extended register (SP-capable) */
        if ((insn & 0x1FE00000u) == 0x0B200000u) {
            int sf = (int)(insn >> 31);
            int sub = (int)((insn >> 30) & 1);
            int S = (int)((insn >> 29) & 1);
            int rm = (int)((insn >> 16) & 31);
            int option = (int)((insn >> 13) & 7);
            int imm3 = (int)((insn >> 10) & 7);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(rd_reg(&c, rn), sf);
            uint64_t b = mask_sf(extend_val(xz(&c, rm), option, imm3), sf);
            uint64_t r = mask_sf(sub ? (a - b) : (a + b), sf);
            if (S) { set_add_flags(&c, a, b, sub, sf); if (rd != 31) wr_reg(&c, rd, r, sf); }
            else wr_reg(&c, rd, r, sf);
            continue;
        }
        /* Logical shifted register (AND/ORR/EOR/ANDS; 31 == ZR) */
        if ((insn & 0x1F000000u) == 0x0A000000u) {
            int sf = (int)(insn >> 31);
            int opc = (int)((insn >> 29) & 3);
            int N = (int)((insn >> 21) & 1);
            int sh = (int)((insn >> 22) & 3);
            int rm = (int)((insn >> 16) & 31), amt = (int)((insn >> 10) & 63);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(xz(&c, rn), sf);
            uint64_t b = mask_sf(shift_reg(xz(&c, rm), sh, amt, sf), sf);
            if (N) b = mask_sf(~b, sf);
            uint64_t r;
            switch (opc) {
                case 0: case 3: r = mask_sf(a & b, sf); break;
                case 1: r = mask_sf(a | b, sf); break;
                default: r = mask_sf(a ^ b, sf); break;
            }
            if (opc == 3) { set_logic_flags(&c, r, sf); wx(&c, rd, r, sf); }
            else wx(&c, rd, r, sf);
            continue;
        }
        /* Logical immediate: Rn=31 reads zero; Rd=31 denotes SP for non-S forms. */
        if ((insn & 0x1F800000u) == 0x12000000u) {
            int sf = (int)(insn >> 31);
            int opc = (int)((insn >> 29) & 3);
            int N = (int)((insn >> 22) & 1);
            int immr = (int)((insn >> 16) & 63);
            int imms = (int)((insn >> 10) & 63);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t wmask = 0, tmask = 0;
            if (decode_bitmasks((uint32_t)N, (uint32_t)immr, (uint32_t)imms, sf, &wmask, &tmask) != 0) {
                a64_error(&c, "invalid logical immediate 0x%08x at pc 0x%llx",
                          insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            uint64_t a = mask_sf(xz(&c, rn), sf);
            uint64_t r;
            switch (opc) {
                case 0: case 3: r = mask_sf(a & wmask, sf); break;
                case 1: r = mask_sf(a | wmask, sf); break;
                default: r = mask_sf(a ^ wmask, sf); break;
            }
            if (opc == 3) { set_logic_flags(&c, r, sf); wx(&c, rd, r, sf); }
            else wr_reg(&c, rd, r, sf);
            continue;
        }
        /* MOVZ / MOVN / MOVK */
        if ((insn & 0x1F800000u) == 0x12800000u) {
            int sf = (int)(insn >> 31);
            int opc = (int)((insn >> 29) & 3);
            int hw = (int)((insn >> 21) & 3);
            uint64_t imm = (uint64_t)((insn >> 5) & 0xFFFF);
            int rd = (int)(insn & 31);
            uint64_t imm16 = (sf ? imm : (imm & 0xFFFF));
            uint64_t v = (uint64_t)hw * 16;
            uint64_t r;
            if (opc == 2) r = imm16 << v;
            else if (opc == 0) r = ~(imm16 << v);
            else {
                uint64_t old = mask_sf(c.x[rd], sf);
                uint64_t mask = ~(0xFFFFULL << v);
                r = (old & mask) | (imm16 << v);
            }
            wx(&c, rd, r, sf);
            continue;
        }
        /* SBFM / BFM / UBFM bitfield */
        if ((insn & 0x1F800000u) == 0x13000000u) {
            int sf = (int)(insn >> 31);
            int opc = (int)((insn >> 29) & 3);
            int N = (int)((insn >> 22) & 1);
            int immr = (int)((insn >> 16) & 63);
            int imms = (int)((insn >> 10) & 63);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            if (N != sf || (opc != 0 && opc != 1 && opc != 2)) {
                a64_error(&c, "invalid bitfield 0x%08x at pc 0x%llx", insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            uint64_t dmask = sf ? ~0ULL : 0xFFFFFFFFULL;
            uint64_t src = mask_sf(xz(&c, rn), sf);
            uint64_t dst = mask_sf(xz(&c, rd), sf);
            uint64_t result;
            if (imms >= immr) {
                int width = imms - immr + 1;
                uint64_t fmask = width >= 64 ? ~0ULL : ((1ULL << width) - 1);
                uint64_t field = (src >> immr) & fmask;
                if (opc == 2) result = field;               /* UBFM */
                else if (opc == 1) result = (dst & ~fmask) | field; /* BFM */
                else {                                       /* SBFM */
                    if ((field >> (width - 1)) & 1) result = field | ~fmask;
                    else result = field;
                }
            } else {
                int width = imms + 1;
                int pos = (sf ? 64 : 32) - immr;
                uint64_t fmask = width >= 64 ? ~0ULL : ((1ULL << width) - 1);
                uint64_t field = (src & fmask) << pos;
                if (opc == 2) result = field;               /* UBFM */
                else if (opc == 1) result = (dst & ~(fmask << pos)) | field; /* BFM */
                else {                                       /* SBFM */
                    result = field;
                    if ((src >> imms) & 1) result |= ~(fmask << pos);
                }
            }
            wx(&c, rd, result & dmask, sf);
            continue;
        }
        /* EXTR (ROR immediate) */
        if ((insn & 0x7FA00000u) == 0x13800000u) {
            int sf = (int)(insn >> 31);
            int rm = (int)((insn >> 16) & 31);
            int imms = (int)((insn >> 10) & 63);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(xz(&c, rn), sf);
            uint64_t b = mask_sf(xz(&c, rm), sf);
            uint64_t r;
            if (!imms) r = b;
            else {
                int width = sf ? 64 : 32;
                r = (b >> imms) | (a << (width - imms));
            }
            wx(&c, rd, r, sf);
            continue;
        }
        /* Conditional compare CCMP/CCMN (register and immediate).
         * Encoding: sf op S 11010010 Rm/imm5 cond (1=imm) 0 Rn 0 nzcv
         *   op (bit30): 1 = CCMP (subtract), 0 = CCMN (add); S (bit29) = 1.
         *   Bits 28..21 = 11010010; bit 11 = immediate form; bit 10 = 0;
         *   bit 4 = 0; nzcv = bits 3..0. */
        if ((((insn >> 21) & 0x3FF) == 0x3D2 || ((insn >> 21) & 0x3FF) == 0x1D2) &&
            ((insn >> 10) & 1) == 0 && ((insn >> 4) & 1) == 0) {
            int sf = (int)(insn >> 31);
            int is_ccmp = (int)((insn >> 30) & 1);
            int imm_form = (int)((insn >> 11) & 1);
            uint64_t bval = imm_form ? (uint64_t)((insn >> 16) & 31) : xz(&c, (int)((insn >> 16) & 31));
            int cond = (int)((insn >> 12) & 15);
            int rn = (int)((insn >> 5) & 31);
            uint32_t nzcv = (uint32_t)(insn & 15);
            uint64_t a = mask_sf(xz(&c, rn), sf);
            bval = mask_sf(bval, sf);
            if (cond_true(&c, cond)) {
                set_add_flags(&c, a, bval, is_ccmp, sf);
            } else {
                c.nzcv = nzcv;
            }
            continue;
        }
        /* Conditional select CSEL/CSINC/CSINV/CSNEG */
        if ((insn & 0x3FE00800u) == 0x1A800000u) {
            int sf = (int)(insn >> 31);
            int op = (int)((insn >> 30) & 1);
            int rm = (int)((insn >> 16) & 31);
            int cond = (int)((insn >> 12) & 15);
            int op2 = (int)((insn >> 10) & 1);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(xz(&c, rn), sf);
            uint64_t b = mask_sf(xz(&c, rm), sf);
            uint64_t r;
            if (cond_true(&c, cond)) r = a;
            else if (!op && !op2) r = b;              /* CSEL */
            else if (!op && op2) r = mask_sf(b + 1, sf); /* CSINC */
            else if (op && !op2) r = mask_sf(~b, sf);   /* CSINV */
            else r = mask_sf(~b + 1, sf);              /* CSNEG */
            wx(&c, rd, r, sf);
            continue;
        }
        /* Data-processing 2 source: UDIV/SDIV/LSLV/LSRV/ASRV/RORV */
        if ((insn & 0x7FE00000u) == 0x1AC00000u) {
            int sf = (int)(insn >> 31);
            int rm = (int)((insn >> 16) & 31), rn = (int)((insn >> 5) & 31);
            int rd = (int)(insn & 31);
            int opcode = (int)((insn >> 10) & 63);
            uint64_t a = mask_sf(xz(&c, rn), sf);
            uint64_t b = mask_sf(xz(&c, rm), sf);
            uint64_t r = 0;
            switch (opcode) {
                case 2: /* UDIV */
                    if (b == 0) r = 0;
                    else if (sf) r = a / b;
                    else r = (uint32_t)a / (uint32_t)b;
                    break;
                case 3: /* SDIV */
                    if (b == 0) r = 0;
                    else if (sf) {
                        int64_t sa = (int64_t)a, sb = (int64_t)b;
                        if (sa == INT64_MIN && sb == -1) r = (uint64_t)INT64_MIN;
                        else r = (uint64_t)(sa / sb);
                    } else {
                        int32_t sa = (int32_t)a, sb = (int32_t)b;
                        if (sa == INT32_MIN && sb == -1) r = (uint32_t)INT32_MIN;
                        else r = (uint64_t)(uint32_t)(sa / sb);
                    }
                    break;
                case 8: /* LSLV */
                    r = shift_reg(a, 0, (int)(b & 63), sf); break;
                case 9: /* LSRV */
                    r = shift_reg(a, 1, (int)(b & 63), sf); break;
                case 10: /* ASRV */
                    r = shift_reg(a, 2, (int)(b & 63), sf); break;
                case 11: /* RORV */
                    r = shift_reg(a, 3, (int)(b & 63), sf); break;
                default:
                    a64_error(&c, "unsupported 2-source opcode %d (0x%08x) at pc 0x%llx",
                              opcode, insn, (unsigned long long)pc);
                    return MB_ERR_FORMAT;
            }
            wx(&c, rd, r, sf);
            continue;
        }
        /* Data-processing 3 source: MADD/MSUB/SMADDL/UMADDL/SMULH/UMULH */
        if ((insn & 0x7F000000u) == 0x1B000000u) {
            int sf = (int)(insn >> 31);
            int op31 = (int)((insn >> 21) & 7);
            int rm = (int)((insn >> 16) & 31);
            int o0 = (int)((insn >> 15) & 1);
            int ra = (int)((insn >> 10) & 31), rn = (int)((insn >> 5) & 31);
            int rd = (int)(insn & 31);
            uint64_t r = 0;
            if (op31 == 0) {
                uint64_t a = mask_sf(xz(&c, ra), sf), b = mask_sf(xz(&c, rn), sf),
                         m = mask_sf(xz(&c, rm), sf);
                r = mask_sf(o0 ? (a - b * m) : (a + b * m), sf);
            } else if (op31 == 1 || op31 == 5) { /* SMADDL/SMSUBL, UMADDL/UMSUBL */
                if (!sf) { a64_error(&c, "3-source addlong requires sf=1"); return MB_ERR_FORMAT; }
                uint64_t addend = xz(&c, ra);
                uint64_t b, m;
                if (op31 == 1) {
                    b = (uint64_t)(int64_t)(int32_t)xz(&c, rn);
                    m = (uint64_t)(int64_t)(int32_t)xz(&c, rm);
                } else {
                    b = (uint32_t)xz(&c, rn);
                    m = (uint32_t)xz(&c, rm);
                }
                uint64_t p = (op31 == 1) ? (uint64_t)((int64_t)b * (int64_t)m) : (b * m);
                r = o0 ? (addend - p) : (addend + p);
            } else if (op31 == 2) { /* SMULH */
                __int128 p = (__int128)(int64_t)xz(&c, rn) * (__int128)(int64_t)xz(&c, rm);
                r = (uint64_t)(p >> 64);
            } else if (op31 == 6) { /* UMULH */
                unsigned __int128 p = (unsigned __int128)xz(&c, rn) * (unsigned __int128)xz(&c, rm);
                r = (uint64_t)(p >> 64);
            } else {
                a64_error(&c, "unsupported 3-source op31 %d (0x%08x) at pc 0x%llx",
                          op31, insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            wx(&c, rd, r, sf);
            continue;
        }
        /* LDR/STR (unsigned immediate) */
        if ((insn & 0x3B000000u) == 0x39000000u) {
            int size = (int)((insn >> 30) & 3);
            int opc = (int)((insn >> 22) & 3);
            int is_fp = (int)((insn >> 26) & 1);
            int scale = size;
            if (is_fp && opc >= 2) scale = 4; /* Q: 128-bit */
            uint64_t off = (uint64_t)((insn >> 10) & 0xFFF) << scale;
            int rn = (int)((insn >> 5) & 31);
            uint64_t addr = rd_reg(&c, rn) + off;
            if (do_scalar_ldst(&c, insn, addr) != 0) {
                a64_error(&c, "faulting load/store 0x%08x at pc 0x%llx", insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            continue;
        }
        /* LDR/STR unscaled / pre-index / post-index / register offset */
        if ((insn & 0x3B200C00u) == 0x38000000u ||
            (insn & 0x3B200C00u) == 0x38000400u ||
            (insn & 0x3B200C00u) == 0x38000C00u ||
            (insn & 0x3B200C00u) == 0x38200800u) {
            int kind = (insn & 0x3B200C00u);
            int rn = (int)((insn >> 5) & 31);
            uint64_t base = rd_reg(&c, rn);
            uint64_t addr = base;
            int64_t wb = 0;
            int writeback = 0;
            if (kind == 0x38200800u) { /* register offset */
                int rm = (int)((insn >> 16) & 31);
                int option = (int)((insn >> 13) & 7);
                int S = (int)((insn >> 12) & 1);
                int size = (int)((insn >> 30) & 3);
                int opc = (int)((insn >> 22) & 3);
                int is_fp = (int)((insn >> 26) & 1);
                int scale = (is_fp && size == 0 && opc >= 2) ? 4 : size;
                addr = base + extend_val(xz(&c, rm), option, S ? scale : 0);
            } else {
                int64_t off = sext((insn >> 12) & 0x1FF, 9);
                if (kind == 0x38000000u) { addr = base + (uint64_t)off; }
                else if (kind == 0x38000400u) { addr = base; wb = off; writeback = 1; }
                else { addr = base + (uint64_t)off; wb = off; writeback = 1; }
            }
            if (do_scalar_ldst(&c, insn, addr) != 0) {
                a64_error(&c, "faulting load/store 0x%08x at pc 0x%llx", insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            if (writeback) wr_reg(&c, rn, base + (uint64_t)wb, 1);
            continue;
        }
        /* LDR literal (GPR and SIMD&FP) */
        if ((insn & 0x3B000000u) == 0x18000000u) {
            int opc = (int)((insn >> 30) & 3);
            int is_fp = (int)((insn >> 26) & 1);
            int rt = (int)(insn & 31);
            int64_t off = sext((insn >> 5) & 0x7FFFFu, 19) * 4;
            uint64_t addr = pc + (uint64_t)off;
            if (is_fp) {
                size_t nb = (opc == 0) ? 4 : (opc == 1) ? 8 : 16;
                if (nb == 16) {
                    uint64_t lo, hi;
                    if (load_bytes(&c, addr, 8, &lo, 0) != 0 ||
                        load_bytes(&c, addr + 8, 8, &hi, 0) != 0) return MB_ERR_FORMAT;
                    c.v[rt][0] = lo; c.v[rt][1] = hi;
                } else {
                    uint64_t v;
                    if (load_bytes(&c, addr, nb, &v, 0) != 0) return MB_ERR_FORMAT;
                    c.v[rt][0] = v; c.v[rt][1] = 0;
                }
            } else if (opc == 3) {
                continue; /* PRFM literal */
            } else {
                size_t nb = (opc == 1) ? 8 : 4;
                uint64_t v;
                if (load_bytes(&c, addr, nb, &v, 0) != 0) return MB_ERR_FORMAT;
                if (opc == 2) wx(&c, rt, (uint64_t)sext(v, 32), 1);
                else wx(&c, rt, v, opc == 1);
            }
            continue;
        }
        /* LDP / STP (signed offset, post-index, pre-index) */
        if ((insn & 0x3A000000u) == 0x28000000u) {
            int mode = (int)((insn >> 23) & 3);
            if (mode == 1 || mode == 2 || mode == 3) {
                int opc = (int)((insn >> 30) & 3);
                int is_fp = (int)((insn >> 26) & 1);
                int64_t elem;
                if (is_fp) elem = (opc == 0) ? 4 : (opc == 1) ? 8 : (opc == 2 ? 16 : 8);
                else elem = (opc == 2 ? 8 : 4);
                int64_t off = sext((insn >> 15) & 0x7F, 7) * elem;
                int rn = (int)((insn >> 5) & 31);
                uint64_t base = rd_reg(&c, rn);
                if (do_pair_ldst(&c, insn, (mode == 2 || mode == 3) ? base + (uint64_t)off : base,
                                 off, base, mode) != 0) {
                    a64_error(&c, "faulting pair load/store 0x%08x at pc 0x%llx",
                              insn, (unsigned long long)pc);
                    return MB_ERR_FORMAT;
                }
                continue;
            }
        }
        /* NEON LD1/ST1 multiple structures (no offset and post-index) */
        if ((insn & 0xBFBF0000u) == 0x0C000000u || (insn & 0xBFBF0000u) == 0x0C800000u) {
            if (do_simd_mult_ldst(&c, insn) != 0) {
                a64_error(&c, "faulting/unsupported NEON structure load/store 0x%08x at pc 0x%llx",
                          insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            continue;
        }
        /* Advanced SIMD copy: DUP (general/element), INS (general/element), UMOV */
        if ((insn & 0x9FE08400u) == 0x0E000400u) {
            int Q = (int)((insn >> 30) & 1);
            int op = (int)((insn >> 29) & 1);
            int imm5 = (int)((insn >> 16) & 31);
            int imm4 = (int)((insn >> 11) & 15);
            int rn = (int)((insn >> 5) & 31);
            int rd = (int)(insn & 31);
            int handled = 0;
            if ((imm5 & 0x1F) != 0) {
                int low = imm5 & 15;
                int size = -1;
                for (int b = 0; b < 4; b++) if (low & (1 << b)) { size = b; break; }
                if (size >= 0) {
                    int esize = 8 << size;
                    int index = (size == 3) ? ((imm5 >> 4) & 1)
                                            : ((imm5 >> (size + 1)) & ((1 << (4 - size)) - 1));
                    if (op == 0 && imm4 == 0) { /* DUP (element) */
                        uint64_t val = vget_lane(&c, rn, esize, index);
                        int datasize = Q ? 128 : 64;
                        int elements = datasize / esize;
                        for (int e = 0; e < elements; e++) vset_lane(&c, rd, esize, e, val);
                        if (!Q) c.v[rd][1] = 0;
                        handled = 1;
                    } else if (op == 0 && imm4 == 1) { /* DUP (general) */
                        uint64_t val = xz(&c, rn) & vmask_bits(esize);
                        int datasize = Q ? 128 : 64;
                        int elements = datasize / esize;
                        for (int e = 0; e < elements; e++) vset_lane(&c, rd, esize, e, val);
                        if (!Q) c.v[rd][1] = 0;
                        handled = 1;
                    } else if (op == 0 && imm4 == 3) { /* INS (general) */
                        vset_lane(&c, rd, esize, index, xz(&c, rn));
                        handled = 1;
                    } else if (op == 0 && imm4 == 7) { /* UMOV */
                        uint64_t val = vget_lane(&c, rn, esize, index);
                        int is64 = (Q && esize == 64);
                        wx(&c, rd, val, is64 ? 1 : 0);
                        handled = 1;
                    } else if (op == 1 && imm4 == 0) { /* INS (element) */
                        int src_index = (size == 3) ? ((imm4 >> 3) & 1)
                                                    : ((imm4 >> size) & ((1 << (4 - size)) - 1));
                        uint64_t val = vget_lane(&c, rn, esize, src_index);
                        vset_lane(&c, rd, esize, index, val);
                        handled = 1;
                    }
                }
            }
            if (handled) continue;
        }
        /* Advanced SIMD modified immediate (MOVI/MVNI) */
        if ((insn & 0x9FF80400u) == 0x0F000400u) {
            int Q = (int)((insn >> 30) & 1);
            int op = (int)((insn >> 29) & 1);
            int cmode = (int)((insn >> 12) & 15);
            int o2 = (int)((insn >> 11) & 1);
            int rd = (int)(insn & 31);
            int imm8 = (int)((((insn >> 16) & 7) << 5) | ((insn >> 5) & 31));
            if (o2 == 0) {
                uint64_t v = advsimd_expand_imm(op, cmode, imm8);
                vset_full(&c, rd, Q, v, v);
                continue;
            }
        }
        /* Advanced SIMD scalar copy: MOV/DUP (element to scalar), e.g.
         * `mov d2, v2.d[1]` (0x5E180442). Encoding: 01 0 11110 0000 0 imm5 0
         * 0 0 0 0 Rn Rd; element size = lowest set bit of imm5, index =
         * imm5 >> (size+1). */
        if ((insn & 0xFFE0FC00u) == 0x5E000400u) {
            int imm5 = (int)((insn >> 16) & 31);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            if (imm5) {
                int lsb = 0;
                for (int b = 0; b < 5; b++) if (imm5 & (1 << b)) { lsb = b; break; }
                int esize = 8 << lsb;
                int index = imm5 >> (lsb + 1);
                uint64_t val = vget_lane(&c, Rn, esize, index);
                c.v[Rd][0] = val;
                c.v[Rd][1] = 0;
                continue;
            }
        }
        /* Advanced SIMD EXT: 0 Q 10 1110 00 0 Rm 0 imm4 0 Rn Rd */
        if ((insn & 0xBFE08400u) == 0x2E000000u) {
            int Q = (int)((insn >> 30) & 1);
            int Rm = (int)((insn >> 16) & 31);
            int imm4 = (int)((insn >> 11) & 15);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            int bytes = Q ? 16 : 8;
            uint8_t a[16], b[16];
            memcpy(a, &c.v[Rn], 16);
            memcpy(b, &c.v[Rm], 16);
            uint8_t out[16];
            memset(out, 0, sizeof(out));
            if (imm4 < bytes) {
                int n = bytes - imm4;
                memcpy(out, a + imm4, (size_t)n);
                memcpy(out + n, b, (size_t)imm4);
            }
            memcpy(&c.v[Rd], out, 16);
            continue;
        }
        /* ST1/LD1 of a single lane (no post-index). Q is the high
         * index bit. Bits S:size encode the offset within a 64-bit half. */
        if ((insn & 0xBFBF2000u) == 0x0D000000u) {
            int Q = (insn >> 30) & 1, rt = insn & 31;
            int scale = (insn >> 14) & 3;
            int offset = (insn >> 10) & 7;
            int valid = 1;
            if (scale == 2 && offset == 1) { /* doubleword */
                scale = 3;
                offset = 0;
            } else if (scale == 3 || (offset & ((1 << scale) - 1))) {
                valid = 0;
            }
            if (valid) {
                int lane = (8 * Q + offset) >> scale;
                int bits = 8 << scale;
                uint64_t addr = rd_reg(&c, (insn >> 5) & 31);
                if ((insn >> 22) & 1) {
                    uint64_t v;
                    if (load_bytes(&c, addr, bits / 8, &v, 0)) return MB_ERR_FORMAT;
                    vset_lane(&c, rt, bits, lane, v);
                } else {
                    uint64_t v = vget_lane(&c, rt, bits, lane);
                    if (store_bytes(&c, addr, bits / 8, v)) return MB_ERR_FORMAT;
                }
                continue;
            }
        }
        /* REV64: reverse the order of elements in each 64-bit part. */
        if ((insn & 0xBF3FFC00u) == 0x0E200800u && ((insn >> 22) & 3) != 3) {
            int Q = (insn >> 30) & 1, bits = 8 << ((insn >> 22) & 3);
            int Rn = (insn >> 5) & 31, Rd = insn & 31;
            for (int h = 0; h <= Q; ++h) {
                uint64_t v = c.v[Rn][h], r = 0;
                for (int n = 0; n < 64 / bits; ++n) {
                    r = (r << bits) | (v & vmask_bits(bits));
                    v >>= bits;
                }
                c.v[Rd][h] = r;
            }
            if (!Q) c.v[Rd][1] = 0;
            continue;
        }
        /* UZP, TRN and ZIP: gather before writing, since Rd can alias either source. */
        if ((insn & 0xBF208C00u) == 0x0E000800u) {
            int Q = (insn >> 30) & 1;
            int size = (insn >> 22) & 3;
            int op = (insn >> 12) & 3;
            int part = (insn >> 14) & 1;
            int Rm = (insn >> 16) & 31, Rn = (insn >> 5) & 31, Rd = insn & 31;
            if (op != 0 && (Q || size != 3)) {
                int bits = 8 << size;
                int count = (Q ? 128 : 64) / bits;
                int half = count / 2;
                uint64_t lane[16];
                for (int e = 0; e < half; ++e) {
                    if (op == 1) { /* UZP1/2 */
                        lane[e] = vget_lane(&c, Rn, bits, 2 * e + part);
                        lane[half + e] = vget_lane(&c, Rm, bits, 2 * e + part);
                    } else { /* TRN1/2 or ZIP1/2 */
                        int index = op == 2 ? 2 * e + part : e + half * part;
                        lane[2 * e] = vget_lane(&c, Rn, bits, index);
                        lane[2 * e + 1] = vget_lane(&c, Rm, bits, index);
                    }
                }
                for (int i = 0; i < count; ++i) vset_lane(&c, Rd, bits, i, lane[i]);
                if (!Q) c.v[Rd][1] = 0;
                continue;
            }
        }
        /* UMAXV, unsigned horizontal maximum. */
        if ((insn & 0xBF3FFC00u) == 0x2E30A800u) {
            int Q = (insn >> 30) & 1, size = (insn >> 22) & 3;
            int Rn = (insn >> 5) & 31, Rd = insn & 31;
            if (size < 2 || (Q && size == 2)) {
                int bits = 8 << size;
                uint64_t result = 0;
                for (int i = 0; i < (Q ? 128 : 64) / bits; ++i) {
                    uint64_t val = vget_lane(&c, Rn, bits, i);
                    if (val > result) result = val;
                }
                vset_full(&c, Rd, 0, result, 0);
                continue;
            }
        }
        /* Advanced SIMD across lanes: 0 Q U 01110 size 110001 opcode 10 Rn Rd
         * (ADDV: opcode bits 15..10 = 101110). */
        if ((insn & 0xBF3FFC00u) == 0x0E31B800u && ((insn >> 22) & 3) < (2 + ((insn >> 30) & 1))) {
            int Q = (int)((insn >> 30) & 1);
            int size = (int)((insn >> 22) & 3);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            int esize = 8 << size;
            int datasize = Q ? 128 : 64;
            int elements = datasize / esize;
            uint64_t m = vmask_bits(esize);
            uint64_t acc = 0;
            for (int e = 0; e < elements; e++) acc = (acc + vget_lane(&c, Rn, esize, e)) & m;
            vset_full(&c, Rd, 0, acc, 0);
            continue;
        }
        /* FMUL Vd.2D, Vn.2D, Vm.D[H]. Capture the scalar before writing any lane. */
        if ((insn & 0xFFE0F400u) == 0x4FC09000u) {
            int rd = insn & 31, rn = (insn >> 5) & 31, rm = (insn >> 16) & 31;
            double scalar = vget_lane_d(&c, rm, (insn >> 11) & 1);
            for (int lane = 0; lane < 2; ++lane)
                vset_lane_d(&c, rd, lane, vget_lane_d(&c, rn, lane) * scalar);
            continue;
        }
        /* Advanced SIMD vector x indexed element: 0 Q U 01111 size L M Rm opcode 00 Rn Rd.
         * FMUL (opcode 1001) and FMLA/FMLS (opcode 1000) by element. */
        if ((insn & 0x9F000C00u) == 0x0F000000u) {
            int Q = (int)((insn >> 30) & 1);
            int U = (int)((insn >> 29) & 1);
            int size = (int)((insn >> 22) & 3);
            int L = (int)((insn >> 21) & 1);
            int M = (int)((insn >> 20) & 1);
            int Rm = (int)((insn >> 16) & 15);
            int opc = (int)((insn >> 12) & 0xF);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            if (opc == 9 || opc == 8) { /* 1001 FMUL, 1000 FMLA/FMLS */
                int fe = (size == 3) ? 64 : (size == 2 ? 32 : 0);
                if (fe) {
                    int idx = (M << 1) | L;
                    int felems = (Q ? 128 : 64) / fe;
                    if (fe == 64) {
                        double s = vget_lane_d(&c, Rm, idx & 1);
                        for (int e = 0; e < felems; e++) {
                            double x = vget_lane_d(&c, Rn, e);
                            double acc = vget_lane_d(&c, Rd, e);
                            vset_lane_d(&c, Rd, e, opc == 9 ? x * s : (U ? acc - x * s : acc + x * s));
                        }
                    } else {
                        float s = vget_lane_f(&c, Rm, idx & 3);
                        for (int e = 0; e < felems; e++) {
                            float x = vget_lane_f(&c, Rn, e);
                            float acc = vget_lane_f(&c, Rd, e);
                            vset_lane_f(&c, Rd, e, opc == 9 ? x * s : (U ? acc - x * s : acc + x * s));
                        }
                    }
                    if (!Q) c.v[Rd][1] = 0;
                    continue;
                }
            }
        }
        /* Scalar SIMD conversion from integer: SCVTF (0x5E21/0x5E61 D800 form). */
        if ((insn & 0xFF7FFC00u) == 0x5E61D800u || (insn & 0xFF7FFC00u) == 0x5E21D800u) {
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            if ((insn & 0x00400000u) != 0) {
                vset_d(&c, Rd, (double)(int64_t)c.v[Rn][0]);
            } else {
                vset_f(&c, Rd, (float)(int32_t)(uint32_t)c.v[Rn][0]);
            }
            continue;
        }
        /* Advanced SIMD three same (integer arithmetic/logical, FP).
         * Encoding: 0 Q U 01110 size 1 Rm 1 opcode 1 Rn Rd — bit 10 is fixed 1,
         * bit 21 fixed 1, and Rm occupies bits 20..16 (no other fixed bits).
         * The opcode is bits 15..11; the 6-bit field kept below (bits 15..10)
         * consequently equals (opcode << 1) | 1. */
        if ((insn & 0x9F200400u) == 0x0E200400u) {
            int Q = (int)((insn >> 30) & 1);
            int U = (int)((insn >> 29) & 1);
            int size = (int)((insn >> 22) & 3);
            int Rm = (int)((insn >> 16) & 31);
            int opcode = (int)((insn >> 10) & 63);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            int datasize = Q ? 128 : 64;
            int esize = 8 << size;
            int elements = datasize / esize;
            int done = 0;
            if (opcode == 0x07) {
                /* Boolean operations act on the whole vector. The size field
                 * selects the operation, not the element width. */
                for (int i = 0; i <= Q; ++i) {
                    uint64_t a = c.v[Rn][i], b = c.v[Rm][i], old = c.v[Rd][i];
                    uint64_t v;
                    switch (4 * U + size) {
                        case 0: v = a & b; break;                       /* AND */
                        case 1: v = a & ~b; break;                      /* BIC */
                        case 2: v = a | b; break;                       /* ORR */
                        case 3: v = a | ~b; break;                      /* ORN */
                        case 4: v = a ^ b; break;                       /* EOR */
                        case 5: v = (a & old) | (b & ~old); break;      /* BSL */
                        case 6: v = (a & b) | (old & ~b); break;        /* BIT */
                        default: v = (a & ~b) | (old & b); break;       /* BIF */
                    }
                    c.v[Rd][i] = v;
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            } else if ((opcode == 0x21 || opcode == 0x23) && !(size == 3 && !Q)) {
                /* 0x21: ADD/SUB, 0x23: CMTST/CMEQ. U selects the
                 * second member of each pair. Read before writing Rd. */
                uint64_t m = vmask_bits(esize);
                for (int e = 0; e < elements; e++) {
                    uint64_t a = vget_lane(&c, Rn, esize, e), b = vget_lane(&c, Rm, esize, e);
                    uint64_t r;
                    if (opcode == 0x21)
                        r = (U ? a - b : a + b) & m;
                    else
                        r = (U ? a == b : (a & b) != 0) ? m : 0;
                    vset_lane(&c, Rd, esize, e, r);
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            } else if (opcode == 0x27 && U == 0 && size < 3) { /* MUL vector (10011) */
                uint64_t m = vmask_bits(esize);
                for (int e = 0; e < elements; e++) {
                    uint64_t a = vget_lane(&c, Rn, esize, e), b = vget_lane(&c, Rm, esize, e);
                    vset_lane(&c, Rd, esize, e, (a * b) & m);
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            } else if (opcode == 0x25 && size < 3) { /* MLA (10010,U=0) / MLS (10010,U=1) */
                uint64_t m = vmask_bits(esize);
                for (int e = 0; e < elements; e++) {
                    uint64_t acc = vget_lane(&c, Rd, esize, e);
                    uint64_t a = vget_lane(&c, Rn, esize, e), b = vget_lane(&c, Rm, esize, e);
                    uint64_t prod = (a * b) & m;
                    vset_lane(&c, Rd, esize, e, (U ? (acc - prod) : (acc + prod)) & m);
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            } else if (opcode == 0x35 && size <= 1) { /* FADD (U=0) / FSUB (U=1) */
                int fe = size == 0 ? 32 : 64;
                int felems = datasize / fe;
                if (fe == 32) {
                    for (int e = 0; e < felems; e++) {
                        float x = vget_lane_f(&c, Rn, e), y = vget_lane_f(&c, Rm, e);
                        vset_lane_f(&c, Rd, e, U ? x - y : x + y);
                    }
                } else {
                    for (int e = 0; e < felems; e++) {
                        double x = vget_lane_d(&c, Rn, e), y = vget_lane_d(&c, Rm, e);
                        vset_lane_d(&c, Rd, e, U ? x - y : x + y);
                    }
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            } else if (opcode == 0x37 && U && size <= 1 && (Q || !size)) { /* FMUL (U=0 is FMULX) */

                int fe = size == 0 ? 32 : 64;
                int felems = datasize / fe;
                if (fe == 32) {
                    for (int e = 0; e < felems; e++)
                        vset_lane_f(&c, Rd, e, vget_lane_f(&c, Rn, e) * vget_lane_f(&c, Rm, e));
                } else {
                    for (int e = 0; e < felems; e++)
                        vset_lane_d(&c, Rd, e, vget_lane_d(&c, Rn, e) * vget_lane_d(&c, Rm, e));
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            } else if (opcode == 0x33 && size <= 1) { /* FMLA (U=0) / FMLS (U=1) */
                int fe = size == 0 ? 32 : 64;
                int felems = datasize / fe;
                if (fe == 32) {
                    for (int e = 0; e < felems; e++) {
                        float acc = vget_lane_f(&c, Rd, e);
                        float p = vget_lane_f(&c, Rn, e) * vget_lane_f(&c, Rm, e);
                        vset_lane_f(&c, Rd, e, U ? acc - p : acc + p);
                    }
                } else {
                    for (int e = 0; e < felems; e++) {
                        double acc = vget_lane_d(&c, Rd, e);
                        double p = vget_lane_d(&c, Rn, e) * vget_lane_d(&c, Rm, e);
                        vset_lane_d(&c, Rd, e, U ? acc - p : acc + p);
                    }
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            }
            if (done) continue;
        }
        /* Advanced SIMD MVN/NOT (vector): `mvn v1.16b, v1.16b` = 0x6E205821. */
        if ((insn & 0xBF3FFC00u) == 0x2E205800u) {
            int Q = (int)((insn >> 30) & 1);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            c.v[Rd][0] = ~c.v[Rn][0];
            c.v[Rd][1] = Q ? ~c.v[Rn][1] : 0;
            continue;
        }
        /* ADDP Dd,Vn.2D is an integer sum modulo 2^64. */
        if ((insn & 0xFFFFFC00u) == 0x5EF1B800u) {
            int Rn = (insn >> 5) & 31, Rd = insn & 31;
            vset_full(&c, Rd, 0, c.v[Rn][0] + c.v[Rn][1], 0);
            continue;
        }
        /* FADDP Sd,Vn.2S and FADDP Dd,Vn.2D. */
        if ((insn & 0xFFBFFC00u) == 0x7E30D800u) {
            int Rn = (insn >> 5) & 31, Rd = insn & 31;
            if (insn & (1u << 22))
                vset_d(&c, Rd, vget_lane_d(&c, Rn, 0) + vget_lane_d(&c, Rn, 1));
            else
                vset_f(&c, Rd, vget_lane_f(&c, Rn, 0) + vget_lane_f(&c, Rn, 1));
            continue;
        }
        /* Widening and narrowing integer operations. Q selects which half
         * of the narrow operand to use. The wide operand is always 128 bits. */
        if ((insn & 0x9F208C00u) == 0x0E200000u && ((insn >> 22) & 3) != 3) {
            int Q = (insn >> 30) & 1, U = (insn >> 29) & 1;
            int Rm = (insn >> 16) & 31, Rn = (insn >> 5) & 31, Rd = insn & 31;
            int op = (insn >> 12) & 7;
            int bits = 8 << ((insn >> 22) & 3);
            int wide = 2 * bits, count = 128 / wide, first = Q * count;
            int narrow = op == 4 || op == 6;
            uint64_t results[8];
            for (int i = 0; i < count; ++i) {
                if (narrow) { /* [R]ADDHN, [R]SUBHN */
                    uint64_t a = vget_lane(&c, Rn, wide, i);
                    uint64_t b = vget_lane(&c, Rm, wide, i);
                    uint64_t bias = U ? UINT64_C(1) << (bits - 1) : 0;
                    results[i] = ((op == 4 ? a + b : a - b) + bias) >> bits;
                } else {
                    int wide_n = op == 1 || op == 3;
                    uint64_t a = wide_n ? vget_lane(&c, Rn, wide, i)
                                        : vget_lane(&c, Rn, bits, first + i);
                    uint64_t b = vget_lane(&c, Rm, bits, first + i);
                    if (!U) {
                        if (!wide_n) a = (uint64_t)sext(a, bits);
                        b = (uint64_t)sext(b, bits);
                    }
                    if (op == 5 || op == 7) { /* [SU]ABAL, [SU]ABDL */
                        int64_t delta = (int64_t)a - (int64_t)b;
                        results[i] = (uint64_t)(delta < 0 ? -delta : delta);
                        if (op == 5) results[i] += vget_lane(&c, Rd, wide, i);
                    } else { /* [SU]ADDL, [SU]ADDW, [SU]SUBL, [SU]SUBW */
                        results[i] = op < 2 ? a + b : a - b;
                    }
                }
            }
            for (int i = 0; i < count; ++i)
                vset_lane(&c, Rd, narrow ? bits : wide, narrow ? first + i : i, results[i]);
            if (narrow && !Q) c.v[Rd][1] = 0;
            continue;
        }
        /* Advanced SIMD three same extra: pairwise reduction forms
         * (ADDP, FADDP, SMAXP/SMINP/UMAXP/UMINP, FMAXP/FMINP and the FP
         * min/max-number pairs). Encoding: 0 Q U 01110 size 11000 opcode 10 Rn Rd. */
        if ((insn & 0x9F200C00u) == 0x0E200800u && ((insn >> 16) & 31) == 0x18) {
            int Q = (int)((insn >> 30) & 1);
            int U = (int)((insn >> 29) & 1);
            int size = (int)((insn >> 22) & 3);
            int opc = (int)((insn >> 12) & 0xF);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            int esize = 8 << size;
            int datasize = Q ? 128 : 64;
            int elements = datasize / esize;
            if (opc == 0xB && !(size == 3 && !Q)) { /* ADDP (integer) */
                uint64_t m = vmask_bits(esize);
                int nres = elements / 2;
                uint64_t lane[16];
                for (int i = 0; i < nres; i++) {
                    uint64_t a = vget_lane(&c, Rn, esize, 2 * i);
                    uint64_t b = vget_lane(&c, Rn, esize, 2 * i + 1);
                    lane[i] = (a + b) & m;
                }
                for (int i = 0; i < nres; i++) vset_lane(&c, Rd, esize, i, lane[i]);
                if (!Q) c.v[Rd][1] = 0;
                continue;
            }
            if (opc == 0xD && !(size == 3 && !Q)) { /* SMAXP (U=0) / SMINP (U=1) */
                uint64_t m = vmask_bits(esize);
                int nres = elements / 2;
                uint64_t lane[16];
                for (int i = 0; i < nres; i++) {
                    int64_t a = sext(vget_lane(&c, Rn, esize, 2 * i), esize);
                    int64_t b = sext(vget_lane(&c, Rn, esize, 2 * i + 1), esize);
                    int64_t r = U ? (a < b ? a : b) : (a > b ? a : b);
                    lane[i] = (uint64_t)r & m;
                }
                for (int i = 0; i < nres; i++) vset_lane(&c, Rd, esize, i, lane[i]);
                if (!Q) c.v[Rd][1] = 0;
                continue;
            }
            if (opc == 0xF && !(size == 3 && !Q)) { /* UMAXP (U=0) / UMINP (U=1) */
                uint64_t m = vmask_bits(esize);
                int nres = elements / 2;
                uint64_t lane[16];
                for (int i = 0; i < nres; i++) {
                    uint64_t a = vget_lane(&c, Rn, esize, 2 * i);
                    uint64_t b = vget_lane(&c, Rn, esize, 2 * i + 1);
                    lane[i] = (U ? (a < b ? a : b) : (a > b ? a : b)) & m;
                }
                for (int i = 0; i < nres; i++) vset_lane(&c, Rd, esize, i, lane[i]);
                if (!Q) c.v[Rd][1] = 0;
                continue;
            }
        }
        /* Advanced SIMD shift by immediate (SSHLL/USHLL/SHL/USHR/SSHR) */
        if ((insn & 0x9F800400u) == 0x0F000400u) {
            int Q = (int)((insn >> 30) & 1);
            int U = (int)((insn >> 29) & 1);
            int immh = (int)((insn >> 19) & 15);
            int immb = (int)((insn >> 16) & 7);
            int opcode = (int)((insn >> 10) & 63);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            int hs = -1;
            for (int bit = 3; bit >= 0; bit--) if (immh & (1 << bit)) { hs = bit; break; }
            if (hs >= 0) {
                int esize = 8 << hs;
                int value = (immh << 3) | immb;
                int datasize = Q ? 128 : 64;
                if (opcode == 0x29 && esize <= 32) { /* SSHLL/USHLL and high-half variants */
                    int count = 64 / esize;
                    int shift = value - esize;
                    uint64_t lane[8];
                    for (int e = 0; e < count; ++e) {
                        uint64_t v = vget_lane(&c, Rn, esize, Q * count + e);
                        lane[e] = (U ? v : (uint64_t)sext(v, esize)) << shift;
                    }
                    for (int e = 0; e < count; ++e)
                        vset_lane(&c, Rd, esize * 2, e, lane[e]);
                    continue;
                } else if (opcode == 0x15 || opcode == 0x01) {
                    int elements = datasize / esize;
                    int shift = (opcode == 0x15) ? (value - esize) : (2 * esize - value);
                    if (shift >= 0) {
                        for (int e = 0; e < elements; e++) {
                            uint64_t v = vget_lane(&c, Rn, esize, e);
                            uint64_t r;
                            if (opcode == 0x15) r = (v << shift) & vmask_bits(esize);
                            else if (U) r = (v >> shift) & vmask_bits(esize);
                            else r = (uint64_t)((int64_t)sext(v, esize) >> shift) & vmask_bits(esize);
                            vset_lane(&c, Rd, esize, e, r);
                        }
                        if (!Q) c.v[Rd][1] = 0;
                        continue;
                    }
                }
            }
        }
        /* Advanced SIMD two-reg misc (ABS/NEG, SCVTF/UCVTF, FCVTZS/FCVTZU) */
        if ((insn & 0x9F3E0C00u) == 0x0E200800u) {
            int Q = (int)((insn >> 30) & 1);
            int U = (int)((insn >> 29) & 1);
            int size = (int)((insn >> 22) & 3);
            int opcode = (int)((insn >> 12) & 31);
            int Rn = (int)((insn >> 5) & 31);
            int Rd = (int)(insn & 31);
            int datasize = Q ? 128 : 64;
            int done = 0;
            if (opcode == 0x0B && !(size == 3 && !Q)) { /* ABS/NEG vector */
                int esize = 8 << size;
                int elements = datasize / esize;
                uint64_t m = vmask_bits(esize);
                for (int e = 0; e < elements; e++) {
                    uint64_t v = vget_lane(&c, Rn, esize, e);
                    int64_t sv = sext(v, esize);
                    if (U) sv = -sv;
                    else if (sv < 0) sv = -sv;
                    vset_lane(&c, Rd, esize, e, (uint64_t)sv & m);
                }
                if (!Q) c.v[Rd][1] = 0;
                done = 1;
            } else if (opcode == 0x1D && size <= 1) { /* SCVTF/UCVTF vector */
                int esize = 32 << size;
                if (esize <= datasize) {
                    int elements = datasize / esize;
                    for (int e = 0; e < elements; e++) {
                        uint64_t iv = vget_lane(&c, Rn, esize, e);
                        if (esize == 32) {
                            float f = U ? (float)(uint32_t)iv : (float)(int32_t)iv;
                            vset_lane_f(&c, Rd, e, f);
                        } else {
                            double d = U ? (double)iv : (double)(int64_t)iv;
                            vset_lane_d(&c, Rd, e, d);
                        }
                    }
                    if (!Q) c.v[Rd][1] = 0;
                    done = 1;
                }
            } else if (opcode == 0x1B && size <= 1) { /* FCVTZS/FCVTZU vector */
                int esize = 32 << size;
                if (esize <= datasize) {
                    int elements = datasize / esize;
                    for (int e = 0; e < elements; e++) {
                        double d = (esize == 32)
                            ? (double)vget_lane_f(&c, Rn, e)
                            : vget_lane_d(&c, Rn, e);
                        uint64_t r = fp_to_int(d, 3, U, esize);
                        vset_lane(&c, Rd, esize, e, r);
                    }
                    if (!Q) c.v[Rd][1] = 0;
                    done = 1;
                }
            }
            if (done) continue;
        }
        /* Scalar FP: 2-source (FMUL/FDIV/FADD/FSUB/FMAX/FMIN/FMAXNM/FMINNM/FNMUL) */
        if ((insn & 0xFF200C00u) == 0x1E200800u) {
            int ftype = (int)((insn >> 22) & 3);
            int rm = (int)((insn >> 16) & 31), rn = (int)((insn >> 5) & 31);
            int rd = (int)(insn & 31);
            int opcode = (int)((insn >> 12) & 15);
            if (ftype != 0 && ftype != 1) {
                a64_error(&c, "unsupported FP precision ftype=%d at pc 0x%llx", ftype, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            if (ftype == 1) {
                double a = vget_d(&c, rn), b = vget_d(&c, rm), r = 0;
                switch (opcode) {
                    case 0: r = a * b; break;
                    case 1: r = a / b; break;
                    case 2: r = a + b; break;
                    case 3: r = a - b; break;
                    case 4: r = (isnan(a) || isnan(b)) ? NAN : fmax(a, b); break;
                    case 5: r = (isnan(a) || isnan(b)) ? NAN : fmin(a, b); break;
                    case 6: r = isnan(a) ? b : isnan(b) ? a : fmax(a, b); break;
                    case 7: r = isnan(a) ? b : isnan(b) ? a : fmin(a, b); break;
                    case 8: r = -(a * b); break;
                    default:
                        a64_error(&c, "unsupported FP 2-source op %d at pc 0x%llx", opcode, (unsigned long long)pc);
                        return MB_ERR_FORMAT;
                }
                vset_d(&c, rd, r);
            } else {
                float a = vget_f(&c, rn), b = vget_f(&c, rm), r = 0;
                switch (opcode) {
                    case 0: r = a * b; break;
                    case 1: r = a / b; break;
                    case 2: r = a + b; break;
                    case 3: r = a - b; break;
                    case 4: r = (isnan(a) || isnan(b)) ? NAN : fmaxf(a, b); break;
                    case 5: r = (isnan(a) || isnan(b)) ? NAN : fminf(a, b); break;
                    case 6: r = isnan(a) ? b : isnan(b) ? a : fmaxf(a, b); break;
                    case 7: r = isnan(a) ? b : isnan(b) ? a : fminf(a, b); break;
                    case 8: r = -(a * b); break;
                    default:
                        a64_error(&c, "unsupported FP 2-source op %d at pc 0x%llx", opcode, (unsigned long long)pc);
                        return MB_ERR_FORMAT;
                }
                vset_f(&c, rd, r);
            }
            continue;
        }
        /* Scalar FP compare FCMP/FCMPE (register and zero forms) */
        if ((insn & 0xFF20FC07u) == 0x1E202000u) {
            int ftype = (int)((insn >> 22) & 3);
            int rm = (int)((insn >> 16) & 31), rn = (int)((insn >> 5) & 31);
            int cmp_zero = (int)((insn >> 3) & 1);
            if (ftype != 0 && ftype != 1) {
                a64_error(&c, "unsupported FP compare ftype=%d at pc 0x%llx", ftype, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            double a = (ftype == 1) ? vget_d(&c, rn) : (double)vget_f(&c, rn);
            double b = 0.0;
            if (!cmp_zero) b = (ftype == 1) ? vget_d(&c, rm) : (double)vget_f(&c, rm);
            fp_set_compare_flags(&c, a, b);
            continue;
        }
        /* FCSEL */
        if ((insn & 0xFF20FC00u) == 0x1E200C00u) {
            int ftype = (int)((insn >> 22) & 3);
            int rm = (int)((insn >> 16) & 31), cond = (int)((insn >> 12) & 15);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            if (ftype != 0 && ftype != 1) {
                a64_error(&c, "unsupported FCSEL ftype=%d at pc 0x%llx", ftype, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            int src = cond_true(&c, cond) ? rn : rm;
            if (ftype == 1) vset_d(&c, rd, vget_d(&c, src));
            else vset_f(&c, rd, vget_f(&c, src));
            continue;
        }
        /* Scalar FP 1-source: FMOV/FABS/FNEG/FSQRT + FCVT via opcode 4/5 */
        if ((insn & 0xFF207C00u) == 0x1E204000u) {
            int ftype = (int)((insn >> 22) & 3);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            int opcode = (int)((insn >> 15) & 63);
            if (ftype != 0 && ftype != 1) {
                a64_error(&c, "unsupported FP 1-source ftype=%d at pc 0x%llx", ftype, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            if (opcode == 0) { /* FMOV */
                if (ftype == 1) vset_d(&c, rd, vget_d(&c, rn));
                else vset_f(&c, rd, vget_f(&c, rn));
            } else if (opcode == 1) { /* FABS */
                if (ftype == 1) vset_d(&c, rd, fabs(vget_d(&c, rn)));
                else vset_f(&c, rd, fabsf(vget_f(&c, rn)));
            } else if (opcode == 2) { /* FNEG */
                if (ftype == 1) vset_d(&c, rd, -vget_d(&c, rn));
                else vset_f(&c, rd, -vget_f(&c, rn));
            } else if (opcode == 3) { /* FSQRT */
                if (ftype == 1) vset_d(&c, rd, sqrt(vget_d(&c, rn)));
                else vset_f(&c, rd, sqrtf(vget_f(&c, rn)));
            } else if (opcode == 4 || opcode == 5) { /* FCVT */
                if (ftype == 1 && opcode == 4) vset_f(&c, rd, (float)vget_d(&c, rn));
                else if (ftype == 0 && opcode == 5) vset_d(&c, rd, (double)vget_f(&c, rn));
                else {
                    a64_error(&c, "invalid FCVT opcode=%d ftype=%d at pc 0x%llx",
                              opcode, ftype, (unsigned long long)pc);
                    return MB_ERR_FORMAT;
                }
            } else {
                a64_error(&c, "unsupported FP 1-source opcode %d at pc 0x%llx",
                          opcode, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            continue;
        }
        /* FP move immediate (scalar) */
        if ((insn & 0xFF201F00u) == 0x1E201000u) {
            int ftype = (int)((insn >> 22) & 3);
            int imm8 = (int)((insn >> 13) & 0xFF);
            int rd = (int)(insn & 31);
            if (ftype != 0 && ftype != 1) {
                a64_error(&c, "unsupported FMOV imm ftype=%d at pc 0x%llx", ftype, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            fp_expand_imm(&c, rd, (uint32_t)imm8, ftype);
            continue;
        }
        /* Conversion between FP and integer (FCVTZS/FCVTZU/SCVTF/UCVTF/FMOV gen) */
        if ((insn & 0x7F20FC00u) == 0x1E200000u) {
            int sf = (int)(insn >> 31);
            int ftype = (int)((insn >> 22) & 3);
            int rmode = (int)((insn >> 19) & 3);
            int opcode = (int)((insn >> 16) & 7);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            if (ftype != 0 && ftype != 1) {
                a64_error(&c, "unsupported FP/int conv ftype=%d at pc 0x%llx", ftype, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            int fbits = (ftype == 1) ? 64 : 32;
            if (opcode == 0 || opcode == 1) { /* FCVTxZ / FCVTx* (FP to int) */
                double d = (ftype == 1) ? vget_d(&c, rn) : (double)vget_f(&c, rn);
                uint64_t v = fp_to_int(d, rmode, opcode == 1, sf ? 64 : 32);
                wx(&c, rd, v, sf);
            } else if (opcode == 2 || opcode == 3) { /* SCVTF / UCVTF */
                int ibits = sf ? 64 : 32;
                uint64_t iv = mask_sf(xz(&c, rn), sf);
                double d = int_to_fp(iv, ibits, opcode == 3);
                if (fbits == 64) vset_d(&c, rd, d);
                else vset_f(&c, rd, (float)d);
            } else if (opcode == 6) { /* FMOV FtoI */
                uint64_t v = c.v[rn][0];
                if (sf && fbits == 64) wx(&c, rd, v, 1);
                else if (!sf && fbits == 32) wx(&c, rd, v, 0);
                else {
                    a64_error(&c, "FMOV general size mismatch opcode=6 sf=%d ftype=%d at pc 0x%llx",
                              sf, ftype, (unsigned long long)pc);
                    return MB_ERR_FORMAT;
                }
            } else if (opcode == 7) { /* FMOV ItoF */
                uint64_t v = mask_sf(xz(&c, rn), sf);
                c.v[rd][0] = v;
                c.v[rd][1] = 0;
            } else {
                a64_error(&c, "unsupported FP/int conv opcode %d at pc 0x%llx",
                          opcode, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            continue;
        }
        /* Scalar FP 3-source: FMADD/FMSUB/FNMADD/FNMSUB */
        if ((insn & 0x7F000000u) == 0x1F000000u) {
            int ftype = (int)((insn >> 22) & 3);
            int o1 = (int)((insn >> 21) & 1);
            int rm = (int)((insn >> 16) & 31);
            int o0 = (int)((insn >> 15) & 1);
            int ra = (int)((insn >> 10) & 31), rn = (int)((insn >> 5) & 31);
            int rd = (int)(insn & 31);
            if (ftype != 0 && ftype != 1) {
                a64_error(&c, "unsupported FP 3-source ftype=%d at pc 0x%llx", ftype, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            if (ftype == 1) {
                double a = vget_d(&c, ra), n = vget_d(&c, rn), m = vget_d(&c, rm);
                double p = n * m;
                if (o0) p = -p;
                double r = a + p;
                if (o1) r = -r;
                vset_d(&c, rd, r);
            } else {
                float a = vget_f(&c, ra), n = vget_f(&c, rn), m = vget_f(&c, rm);
                float p = n * m;
                if (o0) p = -p;
                float r = a + p;
                if (o1) r = -r;
                vset_f(&c, rd, r);
            }
            continue;
        }

        a64_error(&c, "unimplemented AArch64 instruction 0x%08x at pc 0x%llx",
                  insn, (unsigned long long)pc);
        return MB_ERR_FORMAT;
    }
    *exit_code = c.exit_code;
    if (use_jit && (verbose > 1 || getenv("MB_JIT_STATS")))
        fprintf(stderr,
                "mb-loader: jit stats: blocks_cached=%d block_invocations=%lu "
                "interpreter_fallbacks=%lu code_bytes=%zu\n",
                g_jit_ncache, g_jit_blocks_run, g_jit_fallbacks, g_jit_code_bytes);
    if (verbose)
        fprintf(stderr, "mb-loader: arm64 engine exit %d after %llu instructions\n",
                c.exit_code, (unsigned long long)c.steps);
    return MB_OK;
}
