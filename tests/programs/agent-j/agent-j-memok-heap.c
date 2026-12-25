/*
 * agent-j-memok-heap.c — guest test: dereference guest-heap blocks that
 * live outside the guest stack window, across several chunks, under the
 * interpreter's mem_ok() check (and in JIT differential).
 *
 * Eight 300 KiB mallocs are larger than the guest stack window (about
 * 16 KiB plus argv/env), so each is a separate heap chunk; every 4 KiB
 * page's first and last byte is written and read back, then one block is
 * reallocated to 512 KiB (new chunk) and its old bytes checked.  A
 * 2048-byte size-class block is carved and checked too.  Prints
 * "OK agent-j-memok-heap" on success.
 */
#include "agent_j_test.h"

extern void *malloc(aj_u64 size);
extern void *realloc(void *ptr, aj_u64 size);
extern void free(void *ptr);

#define GM_N 8u
#define GM_BIG (300u * 1024u)
#define GM_GROW (512u * 1024u)
static void *g_big[GM_N];

static void gm_fill(aj_u8 *p, aj_u64 n, aj_u8 seed) {
    for (aj_u64 i = 0; i < n; i++) p[i] = (aj_u8)((seed + i) & 0xffu);
}

static int gm_check(const aj_u8 *p, aj_u64 n, aj_u8 seed) {
    for (aj_u64 i = 0; i < n; i++)
        if (p[i] != (aj_u8)((seed + i) & 0xffu)) return 0;
    return 1;
}

int main(void) {
    aj_u64 i;
    /* 1. 300 KiB blocks in separate chunks; touch every page edge. */
    for (i = 0; i < GM_N; i++) {
        aj_u8 *p = (aj_u8 *)malloc(GM_BIG);
        if (!p) aj_fail("agent-j-memok-heap", 1);
        if (((aj_u64)(unsigned long)p & 15u) != 0)
            aj_fail("agent-j-memok-heap", 2);
        for (aj_u64 off = 0; off < GM_BIG; off += 4096u) {
            p[off] = (aj_u8)((i * 13u + off) & 0xffu);
            p[off + 4095u] = (aj_u8)((i * 7u + off) & 0xffu);
        }
        g_big[i] = p;
    }
    for (i = 0; i < GM_N; i++) {
        const aj_u8 *p = (const aj_u8 *)g_big[i];
        for (aj_u64 off = 0; off < GM_BIG; off += 4096u) {
            if (p[off] != (aj_u8)((i * 13u + off) & 0xffu))
                aj_fail("agent-j-memok-heap", 3);
            if (p[off + 4095u] != (aj_u8)((i * 7u + off) & 0xffu))
                aj_fail("agent-j-memok-heap", 4);
        }
    }

    /* 2. grow one block to 512 KiB (new chunk): old page edges stay. */
    aj_u8 *rp = (aj_u8 *)realloc(g_big[3], GM_GROW);
    if (!rp) aj_fail("agent-j-memok-heap", 5);
    if (((aj_u64)(unsigned long)rp & 15u) != 0)
        aj_fail("agent-j-memok-heap", 6);
    g_big[3] = rp;
    for (aj_u64 off = 0; off < GM_BIG; off += 4096u) {
        if (rp[off] != (aj_u8)((3u * 13u + off) & 0xffu))
            aj_fail("agent-j-memok-heap", 7);
        if (rp[off + 4095u] != (aj_u8)((3u * 7u + off) & 0xffu))
            aj_fail("agent-j-memok-heap", 8);
    }
    rp[GM_BIG] = 0x6b;
    rp[GM_GROW - 1u] = 0x9d;
    if (rp[GM_BIG] != 0x6b || rp[GM_GROW - 1u] != 0x9d)
        aj_fail("agent-j-memok-heap", 9);

    /* 3. a size-class block carved from a chunk, written and read back. */
    aj_u8 *small = (aj_u8 *)malloc(2048);
    if (!small) aj_fail("agent-j-memok-heap", 10);
    gm_fill(small, 2048, 0x44);
    if (!gm_check(small, 2048, 0x44)) aj_fail("agent-j-memok-heap", 11);
    free(small);

    /* 4. free everything; the host runner checks the atexit report. */
    for (i = 0; i < GM_N; i++) free(g_big[i]);
    return aj_pass("agent-j-memok-heap");
}
