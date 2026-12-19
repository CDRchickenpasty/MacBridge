/*
 * arm64.c — AArch64 (Apple Silicon) userspace execution engine for MacBridge.
 *
 * Executes ARM64 Mach-O guest code on x86-64 Linux. Current backend: a
 * decoder/interpreter of AArch64 user instructions with guest register bank,
 * NZCV condition flags and direct dispatch of:
 *   - Darwin direct syscalls (SVC #0, x16 = 0x2000000|nr) translated to Linux
 *   - bound libSystem imports (GOT slots resolved by dyld.c) to host shims
 *
 * The same instruction decoder feeds the x86-64 block recompiler planned for
 * Milestone 7 (ARM64 -> x86-64 dynamic recompilation, block cache).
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
    uint32_t nzcv;       /* bit3 N, bit2 Z, bit1 C, bit0 V */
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
    uint64_t m = 1ULL << (bits - 1);
    return (int64_t)((v ^ m) - m);
}

static uint64_t rd_reg(const a64_cpu_t *c, int r) {
    return r == 31 ? c->sp : c->x[r];
}
static void wr_reg(a64_cpu_t *c, int r, uint64_t v, int sf) {
    v = mask_sf(v, sf);
    if (r == 31) c->sp = v; else c->x[r] = v;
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
 * result x0, carry flag on error. */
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

/* LDR/STR group: size=0..3 (1/2/4/8 bytes). */
static int do_ldst(a64_cpu_t *c, uint32_t insn, uint64_t addr) {
    int size = (int)(insn >> 30) & 3;
    int opc = (int)((insn >> 22) & 3);
    int rt = (int)(insn & 31);
    size_t nb = (size_t)1 << size;
    int is_fp = (insn >> 26) & 1;
    if (is_fp) return -1;
    if (opc == 0) { /* STR */
        uint64_t v = c->x[rt];
        return store_bytes(c, addr, nb, v);
    }
    if (opc == 1) { /* LDR zero-extend */
        uint64_t v;
        if (load_bytes(c, addr, nb, &v, 0) != 0) return -1;
        wr_reg(c, rt, size == 3 ? v : v, size == 3 ? 1 : 0);
        return 0;
    }
    if (opc == 2) { /* LDRSW / LDRSH etc sign-extend to 64 (or 32) */
        uint64_t v;
        if (load_bytes(c, addr, nb, &v, 0) != 0) return -1;
        int64_t sv = sext(v, (int)nb * 8);
        wr_reg(c, rt, (uint64_t)sv, size == 3 ? 1 : 0);
        return 0;
    }
    return -1;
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
        if (++c.steps > 200000000ULL) {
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

        /* Always-advance by default; branches/loads set c.pc explicitly. */
        c.pc = pc + 4;

        /* Hints / NOP / barriers (keep SVC handled separately below) */
        if ((insn & 0xFFFFF000u) == 0xD5033000u || insn == 0xD503201Fu ||
            (insn & 0xFFE0001Fu) == 0xD500001Fu) {
            if ((insn & 0xFFE0001Fu) == 0xD500001Fu) { /* SVC #imm */
                do_svc(&c);
            }
            continue;
        }
        /* SVC #imm (anything else that reaches here) */
        if ((insn & 0xFFE0001Fu) == 0xD4000001u) {
            do_svc(&c);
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
            uint64_t v = mask_sf(c.x[rt], sf);
            if ((v == 0) != nz) c.pc = pc + (uint64_t)off;
            continue;
        }
        /* TBZ / TBNZ */
        if ((insn & 0x7E000000u) == 0x36000000u) {
            int bit = (int)(((insn >> 31) & 1) << 5) | (int)((insn >> 19) & 0x1F);
            int nz = (int)((insn >> 24) & 1);
            int rt = (int)(insn & 31);
            int64_t off = sext((insn >> 5) & 0x3FFFu, 14) << 2;
            int set = (int)((c.x[rt] >> bit) & 1);
            if (set == nz) c.pc = pc + (uint64_t)off;
            continue;
        }
        /* ADR / ADRP */
        if ((insn & 0x1F000000u) == 0x10000000u) {
            int is_adrp = (insn & 0x80000000u) != 0;
            int rd = (int)(insn & 31);
            uint64_t imm = (((insn >> 5) & 0x7FFFFu) << 2) | ((insn >> 29) & 3);
            int64_t simm = sext(imm, 21);
            c.x[rd] = is_adrp ? ((pc & ~0xfffULL) + ((uint64_t)simm << 12))
                              : (pc + (uint64_t)simm);
            continue;
        }
        /* ADD/SUB immediate (with/without S, SP-capable when S=0) */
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
        /* ADD/SUB shifted register (with/without S) */
        if ((insn & 0x1F200000u) == 0x0B000000u) {
            int sf = (int)(insn >> 31);
            int sub = (int)((insn >> 30) & 1);
            int S = (int)((insn >> 29) & 1);
            int sh = (int)((insn >> 22) & 3);
            int rm = (int)((insn >> 16) & 31), amt = (int)((insn >> 10) & 63);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(rd_reg(&c, rn), sf);
            uint64_t b = mask_sf(shift_reg(c.x[rm], sh, amt, sf), sf);
            uint64_t r = mask_sf(sub ? (a - b) : (a + b), sf);
            if (S) {
                set_add_flags(&c, a, b, sub, sf);
                if (rd != 31) wr_reg(&c, rd, r, sf);
            } else {
                wr_reg(&c, rd, r, sf);
            }
            continue;
        }
        /* Logical shifted register: AND/ORR/EOR/ANDS (N inverts operand 2) */
        if ((insn & 0x1F000000u) == 0x0A000000u) {
            int sf = (int)(insn >> 31);
            int opc = (int)((insn >> 29) & 3);
            int N = (int)((insn >> 21) & 1);
            int sh = (int)((insn >> 22) & 3);
            int rm = (int)((insn >> 16) & 31), amt = (int)((insn >> 10) & 63);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(rd_reg(&c, rn), sf);
            uint64_t b = mask_sf(shift_reg(c.x[rm], sh, amt, sf), sf);
            if (N) b = mask_sf(~b, sf);
            uint64_t r;
            switch (opc) {
                case 0: case 3: r = mask_sf(a & b, sf); break;
                case 1: r = mask_sf(a | b, sf); break;
                default: r = mask_sf(a ^ b, sf); break;
            }
            if (opc == 3) { set_logic_flags(&c, r, sf); if (rd != 31) wr_reg(&c, rd, r, sf); }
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
            uint64_t shift = (uint64_t)hw * 16;
            uint64_t r;
            if (opc == 2) r = imm << shift;                             /* MOVZ */
            else if (opc == 0) r = ~(imm << shift);                     /* MOVN */
            else {                                                      /* MOVK */
                /* 32-bit: hw 0/1 select halfwords 0/1. 64-bit: hw 0..3. */
                int sh = (sf ? hw : (hw & 1)) * 16;
                uint64_t old = mask_sf(c.x[rd], sf);
                uint64_t mask = ~(0xFFFFULL << sh);
                r = (old & mask) | (imm << sh);
            }
            wr_reg(&c, rd, r, sf);
            continue;
        }
        /* LDR/STR unsigned immediate */
        if ((insn & 0x3B000000u) == 0x39000000u) {
            int size = (int)(insn >> 30);
            uint64_t off = (uint64_t)((insn >> 10) & 0xFFF) << size;
            int rn = (int)((insn >> 5) & 31);
            uint64_t addr = rd_reg(&c, rn) + off;
            if (do_ldst(&c, insn, addr) != 0) {
                a64_error(&c, "unsupported or faulting load/store 0x%08x at pc 0x%llx",
                          insn, (unsigned long long)pc);
                return MB_ERR_FORMAT;
            }
            continue;
        }
        /* LDR literal */
        if ((insn & 0x3B000000u) == 0x18000000u) {
            int opc = (int)((insn >> 30) & 3);
            int rt = (int)(insn & 31);
            int64_t off = sext((insn >> 5) & 0x7FFFFu, 19) << 2;
            uint64_t addr = pc + (uint64_t)off;
            size_t nb = (opc & 1) ? 8 : 4;
            uint64_t v;
            if (load_bytes(&c, addr, nb, &v, 0) != 0) return MB_ERR_FORMAT;
            if (opc == 2) wr_reg(&c, rt, (uint64_t)sext(v, 32), 0);
            else if (opc == 3) wr_reg(&c, rt, (uint64_t)sext(v, 32), 1);
            else wr_reg(&c, rt, v, opc == 1);
            continue;
        }
        /* LDP / STP (signed offset) */
        if ((insn & 0x3A000000u) == 0x28000000u && ((insn >> 23) & 3) == 2) {
            int opc = (int)((insn >> 30) & 3);
            int L = (int)((insn >> 22) & 1);
            int rt2 = (int)((insn >> 10) & 31), rn = (int)((insn >> 5) & 31);
            int64_t off = sext((insn >> 15) & 0x7Full, 7) * 8;
            uint64_t addr = rd_reg(&c, rn) + (uint64_t)off;
            int rt = (int)(insn & 31);
            size_t nb = opc == 2 ? 8 : 4;
            if (!L) {
                if (store_bytes(&c, addr, nb, mask_sf(c.x[rt], opc == 2 ? 1 : 0)) != 0) return MB_ERR_FORMAT;
                if (store_bytes(&c, addr + nb, nb, mask_sf(c.x[rt2], opc == 2 ? 1 : 0)) != 0) return MB_ERR_FORMAT;
            } else {
                uint64_t v1, v2;
                if (load_bytes(&c, addr, nb, &v1, 0) != 0 || load_bytes(&c, addr + nb, nb, &v2, 0) != 0)
                    return MB_ERR_FORMAT;
                wr_reg(&c, rt, v1, opc == 2);
                wr_reg(&c, rt2, v2, opc == 2);
            }
            continue;
        }
        /* MADD / MSUB / MUL */
        if ((insn & 0x1F000000u) == 0x1B000000u && (insn & 0x0000FC00u) == 0) {
            int sf = (int)(insn >> 31);
            int o0 = (int)((insn >> 15) & 1);
            int rm = (int)((insn >> 16) & 31), ra = (int)((insn >> 10) & 31);
            int rn = (int)((insn >> 5) & 31), rd = (int)(insn & 31);
            uint64_t a = mask_sf(c.x[ra], sf), b = mask_sf(c.x[rn], sf), m = mask_sf(c.x[rm], sf);
            uint64_t r = mask_sf(o0 ? (a - b * m) : (a + b * m), sf);
            wr_reg(&c, rd, r, sf);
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
