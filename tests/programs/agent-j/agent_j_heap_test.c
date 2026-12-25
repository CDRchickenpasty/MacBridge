/*
 * agent_j_heap_test.c — host unit tests for the reclaimable guest heap
 * (src/guest_heap.c, src/mb_guest_heap.h).
 *
 * Runs on the host with gcc and the standalone allocator (no guest image
 * or mem_ok hook is needed for the host checks):
 *   1. agent-j-heap-stress:   10k allocations, free halves, reuse the
 *                             freed blocks without new chunks;
 *   2. agent-j-heap-alignment: 16-byte alignment, usable sizes,
 *                             posix_memalign (valid/invalid);
 *   3. agent-j-heap-realloc:   grow/shrink preserve bytes, calloc zeroes
 *                             and overflow, 200 large alloc/free reuse;
 *   4. agent-j-heap-stats:     in_use/allocs/frees counters, contains,
 *                             double free and NULL handling;
 *   5. agent-j-heap-leak-stats: in_use_bytes is 0 after every test.
 * Prints one "RESULT host <name> PASS|FAIL" line per check.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mb_guest_heap.h"

#define STRESS_N 10000u
#define STRESS_SECOND 5000u

static void *g_stress_ptrs[STRESS_N];
static size_t g_stress_sizes[STRESS_N];
static void *g_second_ptrs[STRESS_SECOND];
static size_t g_second_sizes[STRESS_SECOND];
static int g_failed;

#define REQ(name, code, cond)                                      \
    do {                                                           \
        if (!(cond)) {                                             \
            printf("RESULT host %s FAIL code=%d\n", name, code);    \
            fflush(stdout);                                        \
            g_failed = 1;                                          \
            return;                                                \
        }                                                          \
    } while (0)

static int run_test(const char *name, void (*fn)(void)) {
    g_failed = 0;
    fn();
    if (g_failed) return 1;
    printf("RESULT host %s PASS\n", name);
    fflush(stdout);
    return 0;
}

static size_t stress_size(unsigned i) {
    static const size_t sizes[8] = {
        16, 32, 64, 128, 256, 512, 1024, 2048
    };
    return sizes[i & 7u];
}

static size_t second_size(unsigned i) {
    static const size_t sizes[4] = { 16, 64, 256, 1024 };
    return sizes[i & 3u];
}

static void test_stress(void) {
    mb_guest_heap_stats_t before, mid, second, end;
    mb_guest_heap_stats(&before);

    for (size_t i = 0; i < STRESS_N; i++) {
        size_t sz = stress_size((unsigned)i);
        unsigned char *p = (unsigned char *)mb_guest_alloc(sz);
        REQ("agent-j-heap-stress", 1, p != NULL);
        REQ("agent-j-heap-stress", 2, ((uintptr_t)p & 15u) == 0);
        for (size_t j = 0; j < sz; j++)
            p[j] = (unsigned char)((i + j * 3u) & 0xffu);
        g_stress_ptrs[i] = p;
        g_stress_sizes[i] = sz;
    }
    for (size_t i = 0; i < STRESS_N; i++) {
        const unsigned char *p = (const unsigned char *)g_stress_ptrs[i];
        size_t sz = g_stress_sizes[i];
        for (size_t j = 0; j < sz; j++)
            REQ("agent-j-heap-stress", 3,
                p[j] == (unsigned char)((i + j * 3u) & 0xffu));
    }

    /* Free every even-index block; the surviving odd half must stay
     * intact and the freed half fills the size-class free lists. */
    for (size_t i = 0; i < STRESS_N; i += 2) {
        mb_guest_free(g_stress_ptrs[i]);
        g_stress_ptrs[i] = NULL;
    }
    mb_guest_heap_stats(&mid);

    /* Re-allocate the same number of blocks from the freed classes only:
     * every request must be served from a freed block, no new chunk. */
    for (size_t i = 0; i < STRESS_SECOND; i++) {
        size_t sz = second_size((unsigned)i);
        unsigned char *p = (unsigned char *)mb_guest_alloc(sz);
        REQ("agent-j-heap-stress", 4, p != NULL);
        REQ("agent-j-heap-stress", 5, ((uintptr_t)p & 15u) == 0);
        for (size_t j = 0; j < sz; j++)
            p[j] = (unsigned char)((i * 5u + j + 0x40u) & 0xffu);
        g_second_ptrs[i] = p;
        g_second_sizes[i] = sz;
    }
    mb_guest_heap_stats(&second);
    REQ("agent-j-heap-stress", 6, second.chunks <= mid.chunks);

    for (size_t i = 1; i < STRESS_N; i += 2) {
        const unsigned char *p = (const unsigned char *)g_stress_ptrs[i];
        size_t sz = g_stress_sizes[i];
        for (size_t j = 0; j < sz; j++)
            REQ("agent-j-heap-stress", 7,
                p[j] == (unsigned char)((i + j * 3u) & 0xffu));
    }
    for (size_t i = 0; i < STRESS_SECOND; i++) {
        const unsigned char *p = (const unsigned char *)g_second_ptrs[i];
        size_t sz = g_second_sizes[i];
        for (size_t j = 0; j < sz; j++)
            REQ("agent-j-heap-stress", 8,
                p[j] == (unsigned char)((i * 5u + j + 0x40u) & 0xffu));
    }

    for (size_t i = 1; i < STRESS_N; i += 2) {
        mb_guest_free(g_stress_ptrs[i]);
        g_stress_ptrs[i] = NULL;
    }
    for (size_t i = 0; i < STRESS_SECOND; i++) {
        mb_guest_free(g_second_ptrs[i]);
        g_second_ptrs[i] = NULL;
    }
    mb_guest_heap_stats(&end);
    REQ("agent-j-heap-stress", 9,
        end.in_use_bytes == before.in_use_bytes);
    REQ("agent-j-heap-stress", 10,
        end.double_frees == before.double_frees);
    REQ("agent-j-heap-stress", 11,
        end.peak_in_use_bytes - before.peak_in_use_bytes >= 4000000u);
    REQ("agent-j-heap-stress", 12,
        end.chunks - before.chunks <= 128u);
    REQ("agent-j-heap-stress", 13,
        end.allocs - before.allocs == end.frees - before.frees);
}

static void test_alignment(void) {
    mb_guest_heap_stats_t before, after;
    void *ptrs[128];
    size_t np = 0;
    mb_guest_heap_stats(&before);

    for (size_t sz = 0; sz <= 64u; sz++) {
        unsigned char *p = (unsigned char *)mb_guest_alloc(sz);
        REQ("agent-j-heap-alignment", 1, p != NULL);
        REQ("agent-j-heap-alignment", 2, ((uintptr_t)p & 15u) == 0);
        size_t usable = mb_guest_heap_usable_size(p);
        REQ("agent-j-heap-alignment", 3, usable >= (sz ? sz : 1u));
        p[0] = 0x5a;
        p[usable - 1] = 0xa5;
        REQ("agent-j-heap-alignment", 4,
            p[0] == 0x5a && p[usable - 1] == 0xa5);
        ptrs[np++] = p;
    }

    static const size_t aligns[] = { 8, 16, 32, 64, 256, 4096 };
    static const size_t sizes[] = { 1, 15, 16, 17, 100 };
    for (size_t ai = 0; ai < sizeof(aligns) / sizeof(aligns[0]); ai++) {
        for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); si++) {
            void *p = NULL;
            int rc = mb_guest_posix_memalign(&p, aligns[ai], sizes[si]);
            REQ("agent-j-heap-alignment", 5, rc == 0);
            REQ("agent-j-heap-alignment", 6, p != NULL);
            REQ("agent-j-heap-alignment", 7,
                ((uintptr_t)p % (uintptr_t)aligns[ai]) == 0);
            size_t usable = mb_guest_heap_usable_size(p);
            REQ("agent-j-heap-alignment", 8, usable >= sizes[si]);
            unsigned char *b = (unsigned char *)p;
            b[0] = (unsigned char)si;
            b[sizes[si] - 1] = (unsigned char)ai;
            REQ("agent-j-heap-alignment", 9,
                b[0] == (unsigned char)si &&
                b[sizes[si] - 1] == (unsigned char)ai);
            ptrs[np++] = p;
        }
    }

    void *badp = (void *)0x1;
    REQ("agent-j-heap-alignment", 10,
        mb_guest_posix_memalign(NULL, 16, 16) == EINVAL);
    REQ("agent-j-heap-alignment", 11,
        mb_guest_posix_memalign(&badp, 0, 16) == EINVAL);
    REQ("agent-j-heap-alignment", 12,
        mb_guest_posix_memalign(&badp, 3, 16) == EINVAL);
    REQ("agent-j-heap-alignment", 13,
        mb_guest_posix_memalign(&badp, 12, 16) == EINVAL);
    REQ("agent-j-heap-alignment", 14,
        mb_guest_posix_memalign(&badp, 4, 16) == EINVAL);

    for (size_t i = 0; i < np; i++) mb_guest_free(ptrs[i]);
    mb_guest_heap_stats(&after);
    REQ("agent-j-heap-alignment", 15,
        after.in_use_bytes == before.in_use_bytes);
}

static void test_realloc(void) {
    mb_guest_heap_stats_t before, mid, end;
    mb_guest_heap_stats(&before);

    unsigned char *p = (unsigned char *)mb_guest_alloc(32);
    REQ("agent-j-heap-realloc", 1,
        p != NULL && ((uintptr_t)p & 15u) == 0);
    for (size_t i = 0; i < 32; i++) p[i] = (unsigned char)(i ^ 0x5au);
    unsigned char *q = (unsigned char *)mb_guest_realloc(p, 4096);
    REQ("agent-j-heap-realloc", 2,
        q != NULL && ((uintptr_t)q & 15u) == 0);
    for (size_t i = 0; i < 32; i++)
        REQ("agent-j-heap-realloc", 3, q[i] == (unsigned char)(i ^ 0x5au));
    q[4095] = 0x77;
    unsigned char *r = (unsigned char *)mb_guest_realloc(q, 16);
    REQ("agent-j-heap-realloc", 4,
        r != NULL && ((uintptr_t)r & 15u) == 0);
    for (size_t i = 0; i < 16; i++)
        REQ("agent-j-heap-realloc", 5, r[i] == (unsigned char)(i ^ 0x5au));
    mb_guest_free(r);

    unsigned char *n1 = (unsigned char *)mb_guest_realloc(NULL, 100);
    REQ("agent-j-heap-realloc", 6,
        n1 != NULL && ((uintptr_t)n1 & 15u) == 0);
    n1[0] = 1;
    n1[99] = 2;
    REQ("agent-j-heap-realloc", 7, n1[0] == 1 && n1[99] == 2);
    mb_guest_free(n1);

    unsigned char *n2 = (unsigned char *)mb_guest_realloc(NULL, 48);
    REQ("agent-j-heap-realloc", 8, n2 != NULL);
    REQ("agent-j-heap-realloc", 9, mb_guest_realloc(n2, 0) == NULL);

    unsigned char *z = (unsigned char *)mb_guest_calloc(64, 8);
    REQ("agent-j-heap-realloc", 10, z != NULL);
    for (size_t i = 0; i < 512; i++)
        REQ("agent-j-heap-realloc", 11, z[i] == 0);
    z[0] = 0x11;
    z[511] = 0x22;
    mb_guest_free(z);
    REQ("agent-j-heap-realloc", 12,
        mb_guest_calloc(((size_t)-1) / 2u + 2u, 2) == NULL);

    mb_guest_heap_stats(&mid);
    for (int i = 0; i < 200; i++) {
        unsigned char *lp = (unsigned char *)mb_guest_alloc(65536);
        REQ("agent-j-heap-realloc", 13,
            lp != NULL && ((uintptr_t)lp & 15u) == 0);
        lp[0] = (unsigned char)i;
        lp[65535] = (unsigned char)(i ^ 0xff);
        if (i & 1) {
            unsigned char *lq = (unsigned char *)mb_guest_realloc(lp, 131072);
            REQ("agent-j-heap-realloc", 14,
                lq != NULL && ((uintptr_t)lq & 15u) == 0);
            REQ("agent-j-heap-realloc", 15,
                lq[0] == (unsigned char)i &&
                lq[65535] == (unsigned char)(i ^ 0xff));
            lp = lq;
            lp[131071] = 0x3c;
        }
        mb_guest_free(lp);
    }
    mb_guest_heap_stats(&end);
    REQ("agent-j-heap-realloc", 16, end.chunks <= mid.chunks + 8u);
    REQ("agent-j-heap-realloc", 17,
        end.in_use_bytes == before.in_use_bytes);
}

static void test_stats(void) {
    mb_guest_heap_stats_t before, s1, s2, s3;
    mb_guest_heap_stats(&before);
    mb_guest_heap_stats(NULL);

    void *p = mb_guest_alloc(100);
    REQ("agent-j-heap-stats", 1, p != NULL);
    mb_guest_heap_stats(&s1);
    REQ("agent-j-heap-stats", 2,
        s1.in_use_bytes == before.in_use_bytes + 100u);
    REQ("agent-j-heap-stats", 3, s1.allocs == before.allocs + 1u);
    REQ("agent-j-heap-stats", 4,
        s1.peak_in_use_bytes >= s1.in_use_bytes);
    REQ("agent-j-heap-stats", 5, mb_guest_heap_usable_size(p) >= 100u);
    REQ("agent-j-heap-stats", 6,
        mb_guest_heap_usable_size((const void *)"host") == 0u);
    REQ("agent-j-heap-stats", 7, mb_guest_heap_contains(p, 1) == 1);
    REQ("agent-j-heap-stats", 8, mb_guest_heap_contains(p, 0) == 1);
    REQ("agent-j-heap-stats", 9,
        mb_guest_heap_contains(p, (size_t)-1) == 0);
    REQ("agent-j-heap-stats", 10, mb_guest_heap_contains(NULL, 1) == 0);
    REQ("agent-j-heap-stats", 11,
        mb_guest_heap_contains((const void *)"host", 1) == 0);
    {
        char hostbuf[16];
        hostbuf[0] = 1;
        REQ("agent-j-heap-stats", 12,
            mb_guest_heap_contains(hostbuf, 1) == 0);
    }

    mb_guest_free(p);
    mb_guest_heap_stats(&s2);
    REQ("agent-j-heap-stats", 13,
        s2.in_use_bytes == before.in_use_bytes);
    REQ("agent-j-heap-stats", 14, s2.frees == s1.frees + 1u);

    mb_guest_free(p);
    mb_guest_heap_stats(&s3);
    REQ("agent-j-heap-stats", 15,
        s3.double_frees == s2.double_frees + 1u);
    REQ("agent-j-heap-stats", 16, s3.frees == s2.frees);
    REQ("agent-j-heap-stats", 17,
        s3.in_use_bytes == s2.in_use_bytes);

    mb_guest_free(NULL);
    mb_guest_heap_stats(&s3);
    REQ("agent-j-heap-stats", 18, s3.frees == s2.frees);
    REQ("agent-j-heap-stats", 19, mb_guest_heap_usable_size(p) == 0);
}

int main(void) {
    int rc = 0;
    mb_guest_heap_stats_t end;
    rc |= run_test("agent-j-heap-stress", test_stress);
    rc |= run_test("agent-j-heap-alignment", test_alignment);
    rc |= run_test("agent-j-heap-realloc", test_realloc);
    rc |= run_test("agent-j-heap-stats", test_stats);
    mb_guest_heap_stats(&end);
    if (end.in_use_bytes != 0) {
        printf("RESULT host agent-j-heap-leak-stats FAIL in_use=%llu\n",
               (unsigned long long)end.in_use_bytes);
        rc = 1;
    } else {
        printf("RESULT host agent-j-heap-leak-stats PASS in_use=0\n");
    }
    fflush(stdout);
    return rc;
}
