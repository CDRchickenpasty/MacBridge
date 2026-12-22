/*
 * mb_shim_abi.h — full-register guest shim ABI for MacBridge (agent A, wave 3).
 *
 * Contract between the ARM64 engine (src/arm64.c) and the shim dispatcher
 * (src/shims.c):
 *
 *   MB_SHIM_ABI_INT (0): the legacy x0..x5 argument path with a single x0
 *     result, mb_shim_call(void *fn, const uint64_t args[6], uint64_t *ret).
 *     Existing pointer-form CG/CT exports, libSystem and framework shims
 *     keep this convention unchanged.
 *
 *   MB_SHIM_ABI_FP (1): the full register file.  Input: x0..x7 in
 *     abi.x[0..7] and the low 64 bits of v0..v7 (d0..d7) in abi.d[0..7].
 *     Output: x0/x1 in abi.x[0..1] and v0..v3 in abi.v[0..3]
 *     ([i][0] = low 64 bits, the d_i double result, [i][1] = high 64
 *     bits).  This covers Apple arm64 HFA/by-value arguments (CGRect in
 *     d0..d3, CGPoint in d0..d1, CGAffineTransform/CGColorComponents
 *     in d0..d3, CGFloat in d0), C double results (v0/d0) and 16-byte
 *     integer struct returns (x0/x1): by-value CoreGraphics/CoreText
 *     symbols, libm, os_log and the platform version probes.
 *
 * The ARM64 engine publishes the live argument registers before every
 * shim call (mb_shim_abi_prepare) and merges x1/v0..v3 back after an
 * MB_SHIM_ABI_FP result (mb_shim_abi_finish).  mb_shim_call() keeps its
 * three-argument signature: when the published state is present it
 * routes through mb_shim_call_fp(), otherwise it is the unchanged
 * legacy path (host tests and --wrap=mb_shim_call keep working).
 *
 * By-value CoreGraphics/CoreText symbols are registered in agent A's
 * adapter table in src/shims.c: the Apple symbol names map to
 * MB_SHIM_ABI_FP adapters that call agent F's pointer-form core.
 * Downstream agents resolve a name and its calling convention with
 * mb_shim_lookup_by_abi()/mb_shim_abi_for_fn() and dispatch through
 * mb_shim_call_fp(); new by-value symbols need an adapter entry.
 */
#ifndef MB_SHIM_ABI_H
#define MB_SHIM_ABI_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MB_SHIM_ABI_ABI_VERSION 1U

typedef enum {
    MB_SHIM_ABI_INT = 0,  /* legacy x0..x5 in, x0 out (mb_shim_call) */
    MB_SHIM_ABI_FP = 1    /* x0..x7 + d0..d7 in; x0, x1, v0..v3 out */
} mb_shim_abi_kind_t;

typedef struct mb_shim_abi_v {
    uint64_t x[8];        /* in: x0..x7; out: x0, x1 */
    uint64_t d[8];        /* in: d0..d7 (bit patterns) */
    uint64_t v[4][2];     /* out: v0..v3, [i][0] low (d_i), [i][1] high */
} mb_shim_abi_v_t;

/* Calling convention of a resolved shim address. */
mb_shim_abi_kind_t mb_shim_abi_for_fn(void *fn);

/* Resolve a Mach-O import name (leading underscore, e.g.
 * "_CGContextFillRect") to its host callable address, identical to
 * mb_shim_lookup(name).  *kind_out (when non-NULL) receives
 * MB_SHIM_ABI_FP when the address must be called through
 * mb_shim_call_fp(); MB_SHIM_ABI_INT keeps mb_shim_call().  Returns NULL
 * when the name is not a registered shim. */
void *mb_shim_lookup_by_abi(const char *name, mb_shim_abi_kind_t *kind_out);

/* Dispatch fn with a full register file.  Returns 1 when fn is a
 * registered shim: an MB_SHIM_ABI_FP shim writes its results into
 * abi->x[0..1] and abi->v[0..3]; an MB_SHIM_ABI_INT shim is called
 * through the legacy path and only abi->x[0] is written.  Returns 0 when
 * fn is not a registered shim (abi is left unchanged). */
int mb_shim_call_fp(void *fn, mb_shim_abi_v_t *abi);

/* Engine <-> shim bridge.  src/arm64.c calls mb_shim_abi_prepare() with
 * x[0..7] = x0..x7, the flat v array v[2*i] = low 64 bits of v_i (the
 * d_i argument registers, i = 0..7; v[2*i + 1] = high half) and the
 * guest stack pointer (Apple variadic stack slots) before
 * mb_shim_call(), then mb_shim_abi_finish() after the legacy x0 result
 * has been stored: it merges x1 and v0..v3 (v[2*i] = low, v[2*i + 1] =
 * high, i = 0..3) back only when the called shim was MB_SHIM_ABI_FP.
 * The state is per host thread (each guest worker thread has its own).
 * prepare clears any previous pending state. */
void mb_shim_abi_prepare(uint64_t sp, const uint64_t *x, const uint64_t *v);
void mb_shim_abi_finish(uint64_t *x, uint64_t *v);

/* 1 when [addr, addr + len) is readable guest memory on the current
 * thread: the current image's segments, an agent A worker's synthetic
 * segments, or the guest stack window.  Used by the by-value CG/CT
 * adapters to recognise the legacy pointer-form register shapes. */
int mb_shim_abi_guest_readable(uint64_t addr, size_t len);

/* Small helpers for FP adapters. */
static inline double mb_shim_abi_get_d(const mb_shim_abi_v_t *abi, int i) {
    double v;
    memcpy(&v, &abi->d[i], sizeof(v));
    return v;
}

static inline void mb_shim_abi_set_d(mb_shim_abi_v_t *abi, int i, double v) {
    memcpy(&abi->d[i], &v, sizeof(v));
}

static inline void mb_shim_abi_set_v(mb_shim_abi_v_t *abi, int i, double v) {
    uint64_t bits;
    memcpy(&bits, &v, sizeof(bits));
    abi->v[i][0] = bits;
    abi->v[i][1] = 0;
}

#ifdef __cplusplus
}
#endif

#endif /* MB_SHIM_ABI_H */
