#import "objc_test.h"
#include "../arm64_test.h"

/* Thread-safe weak references: three guest worker threads concurrently
 * load/store/destroy weak refs while the main thread drops the last
 * strong reference.  Main's stack lives in .bss (inside the mapped image)
 * because guest worker creation moves the engine's stack-bounds window
 * (same pattern as the agent A thread tests). */

static unsigned char wc_main_stack[65536] __attribute__((used, aligned(16)));

static pthread_mutex_t g_mutex;
static pthread_cond_t g_cond;
static volatile int g_phase;
static volatile int g_started;
static volatile int g_phase1_done;
static volatile int g_done;
static volatile int g_errors;
static volatile int g_hits;
static volatile int g_nulls;
static void *g_wslot;

/* Counter updates are serialised with g_mutex so a lost update cannot make
 * the hit/null totals flaky (the weak table itself is protected by the
 * runtime mutex). */
static void wc_add(volatile int *p) {
    pthread_mutex_lock(&g_mutex);
    *p = *p + 1;
    pthread_mutex_unlock(&g_mutex);
}

/* One load/store/load/destroy/release round; returns 1 on a non-nil weak
 * load and 0 when the weak slot is already nil (after the release). */
static int wc_one_round(void) {
    void *p = objc_loadWeakRetained(&g_wslot);
    if (!p) return 0;
    wc_add(&g_hits);
    void *slot = 0;
    objc_storeWeak(&slot, p);
    void *q = objc_loadWeakRetained(&slot);
    if (!q || q != p) wc_add(&g_errors);
    if (q) objc_release(q);
    objc_destroyWeak(&slot);
    objc_release(p);
    return 1;
}

static void *wc_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_mutex);
    g_started = g_started + 1;
    pthread_cond_broadcast(&g_cond);
    while (g_phase < 1) pthread_cond_wait(&g_cond, &g_mutex);
    pthread_mutex_unlock(&g_mutex);

    /* phase 1: the main thread keeps the object alive */
    for (int i = 0; i < 100; i++)
        if (!wc_one_round()) wc_add(&g_errors);

    pthread_mutex_lock(&g_mutex);
    g_phase1_done = g_phase1_done + 1;
    pthread_cond_broadcast(&g_cond);
    while (g_phase < 2) pthread_cond_wait(&g_cond, &g_mutex);
    pthread_mutex_unlock(&g_mutex);

    /* phase 2: runs concurrently with the main thread's release */
    for (int i = 0; i < 2000; i++)
        if (!wc_one_round()) wc_add(&g_nulls);

    pthread_mutex_lock(&g_mutex);
    while (g_phase < 3) pthread_cond_wait(&g_cond, &g_mutex);
    pthread_mutex_unlock(&g_mutex);

    /* phase 3: after the release, every weak load must be nil */
    for (int i = 0; i < 50; i++) {
        void *p = objc_loadWeakRetained(&g_wslot);
        if (p) {
            wc_add(&g_errors);
            objc_release(p);
        } else {
            wc_add(&g_nulls);
        }
    }

    pthread_mutex_lock(&g_mutex);
    g_done = g_done + 1;
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_mutex);
    return 0;
}

int wc_main(void) {
    int ok = 1, fail = 0;
    @autoreleasepool {
        if (pthread_mutex_init(&g_mutex, 0) != 0) { ok = 0; if (!fail) fail = 1; }
        if (pthread_cond_init(&g_cond, 0) != 0) { ok = 0; if (!fail) fail = 2; }
        g_phase = 0;
        g_started = 0;
        g_phase1_done = 0;
        g_done = 0;
        g_errors = 0;
        g_hits = 0;
        g_nulls = 0;

        NSObject *obj = [[NSObject alloc] init];
        objc_storeWeak(&g_wslot, (__bridge void *)obj);

        pthread_t t[3];
        int cr = 0;
        for (int i = 0; i < 3; i++)
            cr += pthread_create(&t[i], 0, wc_worker, 0);
        if (cr != 0) { ok = 0; if (!fail) fail = 3; }

        pthread_mutex_lock(&g_mutex);
        g_phase = 1;
        pthread_cond_broadcast(&g_cond);
        pthread_mutex_unlock(&g_mutex);

        pthread_mutex_lock(&g_mutex);
        for (int i = 0; i < 3; i++)
            while (g_phase1_done < 3) pthread_cond_wait(&g_cond, &g_mutex);
        g_phase = 2;
        pthread_cond_broadcast(&g_cond);
        pthread_mutex_unlock(&g_mutex);

        /* drop the last strong reference while the workers load the weak ref */
        obj = nil;

        pthread_mutex_lock(&g_mutex);
        g_phase = 3;
        pthread_cond_broadcast(&g_cond);
        pthread_mutex_unlock(&g_mutex);

        for (int i = 0; i < 3; i++) {
            void *rv = 0;
            if (pthread_join(t[i], &rv) != 0) { ok = 0; if (!fail) fail = 4; }
        }

        void *after = objc_loadWeakRetained(&g_wslot);
        if (after) {
            ok = 0; if (!fail) fail = 5;
            objc_release(after);
        }
        objc_destroyWeak(&g_wslot);

        if (g_started != 3) { ok = 0; if (!fail) fail = 6; }
        if (g_done != 3) { ok = 0; if (!fail) fail = 7; }
        if (g_phase1_done != 3) { ok = 0; if (!fail) fail = 8; }
        if (g_errors != 0) { ok = 0; if (!fail) fail = 9; }
        if (g_hits < 300) { ok = 0; if (!fail) fail = 10; }
        if (g_nulls < 150) { ok = 0; if (!fail) fail = 11; }
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    if (live != 0) { ok = 0; if (!fail) fail = 12; }
    if (mb_objc_balance_error_count() != 0) { ok = 0; if (!fail) fail = 13; }
    if (ok)
        mb_puts("OK objc-weak-concurrent\n");
    else
        mb_fail("objc-weak-concurrent", fail ? fail : 99);
    return 0;
}

__attribute__((naked, used)) int main(void) {
    __asm__ volatile(
        "adrp x9, _wc_main_stack@PAGE\n"
        "add x9, x9, _wc_main_stack@PAGEOFF\n"
        "movz x10, #1, lsl #16\n"
        "add x9, x9, x10\n"
        "add sp, x9, #0\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl _wc_main\n"
        "ldp x29, x30, [sp], #16\n"
        "ret\n");
}
