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
    if (sf) { if (len != 6) return -1; }
    else { if (len > 5) return -1; }
    int esize = 1 << len;
    uint32_t levels = (uint32_t)(esize - 1);
    uint32_t S = imms & levels;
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
    double val;
    if (exp == 0) val = frac * 0.25;
    else val = (1.0 + frac) * (double)(1 << (exp - 3));
    if (sign) val = -val;
    if (ftype == 1) vset_d(c, rd, val);
    else vset_f(c, rd, (float)val);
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
        uint64_t v = xz(c, rt);
        if (size < 3) v &= (1ULL << (size * 8 + 8)) - 1;
        return store_bytes(c, addr, nb, v);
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

    while (!c.exited) {
        if (++c.steps > 500000000ULL) {
            a64_error(&c, "instruction limit reached at pc 0x%llx", (unsigned long long)c.pc);
            return MB_ERR_FORMAT;
        }
        uint64_t pc = c.pc;
        if (!mem_ok(ctx, pc, 4) || !seg_exec(ctx, pc)) {
            a64_error(&c, "pc 0x%llx is not in executable guest memory", (unsigned long long)pc);
            return MB_ERR_FORMAT;
        }
        uint32_t insn;
        memcpy(&insn, (const void *)(uintptr_t)pc, 4);
        if (verbose > 1)
            fprintf(stderr, "  pc=%llx insn=%08x\n", (unsigned long long)pc, insn);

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
            int64_t off = sext(insn & 0x03FFFFFFu, 26) << 2;
            c.pc = pc + (uint64_t)off;
            continue;
        }
        /* B.cond */
        if ((insn & 0xFF000010u) == 0x54000000u) {
            int cond = (int)(insn & 0xF);
            int64_t off = sext((insn >> 5) & 0x7FFFFu, 19) << 2;
            if (cond_true(&c, cond)) c.pc = pc + (uint64_t)off;
            continue;
        }
        /* CBZ / CBNZ */
        if ((insn & 0x7E000000u) == 0x34000000u) {
            int sf = (int)(insn >> 31);
            int nz = (int)((insn >> 24) & 1);
            int rt = (int)(insn & 31);
            int64_t off = sext((insn >> 5) & 0x7FFFFu, 19) << 2;
            uint64_t v = mask_sf(xz(&c, rt), sf);
            if ((v == 0) != nz) c.pc = pc + (uint64_t)off;
            continue;
        }
        /* TBZ / TBNZ */
        if ((insn & 0x7E000000u) == 0x36000000u) {
            int bit = (int)((((insn >> 31) & 1) << 5) | ((insn >> 19) & 0x1F));
            int nz = (int)((insn >> 24) & 1);
            int rt = (int)(insn & 31);
            int64_t off = sext((insn >> 5) & 0x3FFFu, 14) << 2;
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
        /* Logical immediate (AND/ORR/EOR/ANDS; SP for non-S 31) */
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
            uint64_t a = (opc == 3) ? mask_sf(xz(&c, rn), sf) : mask_sf(rd_reg(&c, rn), sf);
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
            uint64_t wmask = 0, tmask = 0;
            if (decode_bitmasks((uint32_t)N, (uint32_t)immr, (uint32_t)imms, sf, &wmask, &tmask) != 0) {
                a64_error(&c, "invalid bitfield masks 0x%08x at pc 0x%llx", insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            uint64_t width = sf ? ~0ULL : 0xFFFFFFFFULL;
            uint64_t src = mask_sf(xz(&c, rn), sf);
            uint64_t dst = mask_sf(xz(&c, rd), sf);
            uint64_t rot = ror_val(src, immr, sf ? 64 : 32);
            uint64_t bot = rot & wmask;
            uint64_t result;
            if (opc == 2) result = bot & tmask;            /* UBFM */
            else if (opc == 1) {                           /* BFM */
                uint64_t b2 = (dst & ~wmask) | bot;
                result = (dst & ~tmask) | (b2 & tmask);
            } else {                                        /* SBFM */
                uint64_t top = ((src >> imms) & 1) ? width : 0;
                result = (top & ~tmask) | (bot & tmask);
            }
            wx(&c, rd, result & width, sf);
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
            int64_t off = sext((insn >> 5) & 0x7FFFFu, 19) << 2;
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
    if (verbose)
        fprintf(stderr, "mb-loader: arm64 engine exit %d after %llu instructions\n",
                c.exit_code, (unsigned long long)c.steps);
    return MB_OK;
}
