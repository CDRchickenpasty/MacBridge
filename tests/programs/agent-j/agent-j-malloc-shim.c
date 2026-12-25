/*
 * agent-j-malloc-shim.c — guest test: libc malloc family through the
 * guest heap shims (agent J Wave 4).
 *
 * Calls the libSystem imports _malloc, _calloc, _realloc, _free and
 * _posix_memalign (resolved through src/shims.c) in a 1024-allocation
 * loop, frees the odd half and reallocates the freed blocks, then checks
 * realloc grow/shrink preservation, calloc zeroing and posix_memalign.
 * Prints "OK agent-j-malloc-shim" on success.
 */
#include "agent_j_test.h"

extern void *malloc(aj_u64 size);
extern void *calloc(aj_u64 count, aj_u64 size);
extern void *realloc(void *ptr, aj_u64 size);
extern void free(void *ptr);
extern int posix_memalign(void **memptr, aj_u64 alignment, aj_u64 size);

#define GS_N 1024u
static void *g_ptrs[GS_N];
static aj_u64 g_sizes[GS_N];
static aj_u8 g_seeds[GS_N];

static aj_u64 gs_size(aj_u64 i) {
    return 16u + ((i & 15u) * 16u); /* 16..256 in 16-byte steps */
}

static void gs_fill(aj_u8 *p, aj_u64 n, aj_u8 seed) {
    for (aj_u64 i = 0; i < n; i++) p[i] = (aj_u8)((seed + i) & 0xffu);
}

static int gs_check(const aj_u8 *p, aj_u64 n, aj_u8 seed) {
    for (aj_u64 i = 0; i < n; i++)
        if (p[i] != (aj_u8)((seed + i) & 0xffu)) return 0;
    return 1;
}

int main(void) {
    aj_u64 i, j;
    /* 1. 1024 allocations of 16..256 bytes: aligned, distinct, intact. */
    for (i = 0; i < GS_N; i++) {
        aj_u64 sz = gs_size(i);
        aj_u8 *p = (aj_u8 *)malloc(sz);
        if (!p) aj_fail("agent-j-malloc-shim", 1);
        if (((aj_u64)(unsigned long)p & 15u) != 0)
            aj_fail("agent-j-malloc-shim", 2);
        g_seeds[i] = (aj_u8)(i & 0xffu);
        gs_fill(p, sz, g_seeds[i]);
        g_ptrs[i] = p;
        g_sizes[i] = sz;
    }
    for (i = 0; i < GS_N; i++)
        if (!gs_check((const aj_u8 *)g_ptrs[i], g_sizes[i], g_seeds[i]))
            aj_fail("agent-j-malloc-shim", 3);

    /* 2. free the odd half and allocate the same sizes again: the freed
     * blocks are reused and the surviving even blocks stay intact. */
    for (i = 1; i < GS_N; i += 2) {
        free(g_ptrs[i]);
        g_ptrs[i] = (void *)0;
    }
    for (i = 1; i < GS_N; i += 2) {
        aj_u64 sz = g_sizes[i];
        aj_u8 *p = (aj_u8 *)malloc(sz);
        if (!p) aj_fail("agent-j-malloc-shim", 4);
        if (((aj_u64)(unsigned long)p & 15u) != 0)
            aj_fail("agent-j-malloc-shim", 5);
        g_seeds[i] = (aj_u8)((i + 0x40u) & 0xffu);
        gs_fill(p, sz, g_seeds[i]);
        g_ptrs[i] = p;
    }
    for (i = 0; i < GS_N; i++)
        if (!gs_check((const aj_u8 *)g_ptrs[i], g_sizes[i], g_seeds[i]))
            aj_fail("agent-j-malloc-shim", 6);
    for (i = 0; i < GS_N; i++) free(g_ptrs[i]);

    /* 3. realloc grows and shrinks while preserving the old bytes. */
    aj_u8 *rp = (aj_u8 *)malloc(32);
    if (!rp) aj_fail("agent-j-malloc-shim", 10);
    gs_fill(rp, 32, 0x11);
    aj_u8 *rq = (aj_u8 *)realloc(rp, 1024);
    if (!rq) aj_fail("agent-j-malloc-shim", 11);
    if (((aj_u64)(unsigned long)rq & 15u) != 0)
        aj_fail("agent-j-malloc-shim", 12);
    if (!gs_check(rq, 32, 0x11)) aj_fail("agent-j-malloc-shim", 13);
    rq[1023] = 0x5a;
    aj_u8 *rr = (aj_u8 *)realloc(rq, 16);
    if (!rr) aj_fail("agent-j-malloc-shim", 14);
    if (!gs_check(rr, 16, 0x11)) aj_fail("agent-j-malloc-shim", 15);
    free(rr);
    aj_u8 *r0 = (aj_u8 *)realloc((void *)0, 64);
    if (!r0) aj_fail("agent-j-malloc-shim", 16);
    gs_fill(r0, 64, 0x22);
    if (!gs_check(r0, 64, 0x22)) aj_fail("agent-j-malloc-shim", 17);
    free(r0);

    /* 4. calloc returns zeroed bytes. */
    aj_u8 *cp = (aj_u8 *)calloc(32, 8);
    if (!cp) aj_fail("agent-j-malloc-shim", 18);
    for (j = 0; j < 256; j++)
        if (cp[j] != 0) aj_fail("agent-j-malloc-shim", 19);
    cp[0] = 0x77;
    cp[255] = 0x88;
    if (cp[0] != 0x77 || cp[255] != 0x88)
        aj_fail("agent-j-malloc-shim", 20);
    free(cp);

    /* 5. posix_memalign aligns to 64 and rejects a bad alignment. */
    void *ap = (void *)0;
    if (posix_memalign(&ap, 64, 128) != 0)
        aj_fail("agent-j-malloc-shim", 21);
    if (!ap) aj_fail("agent-j-malloc-shim", 22);
    if (((aj_u64)(unsigned long)ap & 63u) != 0)
        aj_fail("agent-j-malloc-shim", 23);
    gs_fill((aj_u8 *)ap, 128, 0x33);
    if (!gs_check((const aj_u8 *)ap, 128, 0x33))
        aj_fail("agent-j-malloc-shim", 24);
    free(ap);
    void *badp = (void *)1;
    if (posix_memalign(&badp, 3, 16) == 0)
        aj_fail("agent-j-malloc-shim", 25);

    return aj_pass("agent-j-malloc-shim");
}
