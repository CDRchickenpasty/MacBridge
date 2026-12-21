/*
 * agent-a-jit-threads.c — spawned guest threads execute JIT-translated
 * blocks concurrently with the main thread: each round runs four workers
 * with distinct loops (rotate/ALU, memory traffic, internal branches and a
 * guest call/return pair) so block-cache lookup/insert, emission and
 * concurrent block execution are stressed.  With MB_JIT=1 MB_JIT_STATS=1
 * the last engine stats line must show worker block_invocations and
 * blocks_cached (checked by tests/programs/agent-a/run-validation.sh).
 * Prints "OK agent-a-jit-threads" on success.
 */
#include "agent_a_thread_test.h"

typedef void *pthread_t;
extern int pthread_create(pthread_t *t, const void *attr,
                          void *(*start)(void *), void *arg);
extern int pthread_join(pthread_t t, void **retval);
extern pthread_t pthread_self(void);

#define TT_THREADS 4
#define TT_ITERS   2000
#define TT_ROUNDS  5

static volatile aa_u32 g_result[TT_THREADS];
static volatile aa_u32 g_ring[TT_THREADS][64];

/* Worker 0: rotate / ALU loop. */
static void *w_jit_sum(void *arg) {
    long id = (long)arg;
    aa_u32 a = 1u + (aa_u32)id;
    for (int i = 0; i < TT_ITERS; i++) {
        a = (a + (aa_u32)i) ^ (a >> 3);
        a = (a << 1) | (a >> 31);
    }
    g_result[id] = a;
    return (void *)(unsigned long)a;
}

/* Worker 1: per-worker ring memory traffic.  The worker's own ring row is
 * reset first so every round computes the same result. */
static void *w_jit_mem(void *arg) {
    long id = (long)arg;
    aa_u32 acc = 0x1234567u + (aa_u32)id;
    for (int j = 0; j < 64; j++) g_ring[id][j] = 0;
    for (int i = 0; i < TT_ITERS; i++) {
        aa_u32 k = ((aa_u32)i + (aa_u32)id) & 63u;
        g_ring[id][k] = acc;
        acc = (acc * 33u) + k + 7u;
        acc ^= g_ring[id][(k + 1u) & 63u];
    }
    g_result[id] = acc;
    return (void *)(unsigned long)acc;
}

/* Worker 2: data-dependent branches inside the loop. */
static void *w_jit_cond(void *arg) {
    long id = (long)arg;
    aa_u32 a = 7u + (aa_u32)id, b = 3u + (aa_u32)id;
    for (int i = 0; i < TT_ITERS; i++) {
        if (a & 1u) {
            a = (a >> 1) ^ (b * 2654435761u);
        } else if (a & 2u) {
            b += a;
            a = (a << 2) | 1u;
        } else {
            b ^= a + 0x9e3779b9u;
            a += 0x01000193u;
        }
        if ((i & 7) == 7) b = (b << 5) | (b >> 27);
    }
    g_result[id] = a ^ b;
    return (void *)(unsigned long)(a ^ b);
}

/* Worker 3: guest call/return inside a loop. */
static __attribute__((noinline)) aa_u32 jit_mix(aa_u32 x, aa_u32 k) {
    aa_u32 y = x ^ (k + 0x9e3779b9u);
    y = (y << 7) | (y >> 25);
    return y * 0x85ebca6bu + 1u;
}

static void *w_jit_call(void *arg) {
    long id = (long)arg;
    aa_u32 h = 0xabcdef01u ^ (aa_u32)id;
    for (int i = 0; i < TT_ITERS; i++) {
        h = jit_mix(h, (aa_u32)i);
    }
    g_result[id] = h;
    return (void *)(unsigned long)h;
}

int aa_main(void) {
    pthread_t t[TT_THREADS];
    void *rv = 0;
    aa_u32 first[TT_THREADS];
    for (int i = 0; i < TT_THREADS; i++) first[i] = 0;
    if (pthread_self() == 0) aa_fail("agent-a-jit-threads", 10);

    for (int r = 0; r < TT_ROUNDS; r++) {
        for (int i = 0; i < TT_THREADS; i++) g_result[i] = 0;
        if (pthread_create(&t[0], 0, w_jit_sum, (void *)0) != 0)
            aa_fail("agent-a-jit-threads", 20);
        if (pthread_create(&t[1], 0, w_jit_mem, (void *)1) != 0)
            aa_fail("agent-a-jit-threads", 21);
        if (pthread_create(&t[2], 0, w_jit_cond, (void *)2) != 0)
            aa_fail("agent-a-jit-threads", 22);
        if (pthread_create(&t[3], 0, w_jit_call, (void *)3) != 0)
            aa_fail("agent-a-jit-threads", 23);
        for (int i = 0; i < TT_THREADS; i++) {
            rv = 0;
            if (pthread_join(t[i], &rv) != 0)
                aa_fail("agent-a-jit-threads", 30 + i);
            aa_u32 res = g_result[i];
            if ((unsigned long)rv != (unsigned long)res)
                aa_fail("agent-a-jit-threads", 40 + i);
            if (res == 0) aa_fail("agent-a-jit-threads", 50 + i);
            if (r == 0) first[i] = res;
            else if (res != first[i])
                aa_fail("agent-a-jit-threads", 60 + i);
        }
    }
    return aa_pass("agent-a-jit-threads");
}
