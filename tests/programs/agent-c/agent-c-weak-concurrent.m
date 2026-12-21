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

/* One load/store/load/destroy/release round; returns 1 on a non-nil weak
 * load and 0 when the weak slot is already nil (after the release). */
static int wc_one_round(void) {
    void *p = objc_loadWeakRetained(&g_wslot);
    if (!p) return 0;
    g_hits = g_hits + 1;
    void *slot = 0;
    objc_storeWeak(&slot, p);
    void *q = objc_loadWeakRetained(&slot);
    if (!q || q != p) g_errors = g_errors + 1;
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
        if (!wc_one_round()) g_errors = g_errors + 1;

    pthread_mutex_lock(&g_mutex);
    g_phase1_done = g_phase1_done + 1;
    pthread_cond_broadcast(&g_cond);
    while (g_phase < 2) pthread_cond_wait(&g_cond, &g_mutex);
    pthread_mutex_unlock(&g_mutex);

    /* phase 2: runs concurrently with the main thread's release */
    for (int i = 0; i < 2000; i++)
        if (!wc_one_round()) g_nulls = g_nulls + 1;

    pthread_mutex_lock(&g_mutex);
    while (g_phase < 3) pthread_cond_wait(&g_cond, &g_mutex);
    pthread_mutex_unlock(&g_mutex);

    /* phase 3: after the release, every weak load must be nil */
    for (int i = 0; i < 50; i++) {
        void *p = objc_loadWeakRetained(&g_wslot);
        if (p) {
            g_errors = g_errors + 1;
            objc_release(p);
        } else {
            g_nulls = g_nulls + 1;
        }
    }

    pthread_mutex_lock(&g_mutex);
    g_done = g_done + 1;
    pthread_cond_broadcast(&g_cond);
    pthread_mutex_unlock(&g_mutex);
    return 0;
}

int wc_main(void) {
    int ok = 1;
    @autoreleasepool {
        if (pthread_mutex_init(&g_mutex, 0) != 0) ok = 0;
        if (pthread_cond_init(&g_cond, 0) != 0) ok = 0;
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
        if (cr != 0) ok = 0;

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
            if (pthread_join(t[i], &rv) != 0) ok = 0;
        }

        void *after = objc_loadWeakRetained(&g_wslot);
        if (after) {
            ok = 0;
            objc_release(after);
        }
        objc_destroyWeak(&g_wslot);

        if (g_started != 3 || g_done != 3) ok = 0;
        if (g_phase1_done != 3) ok = 0;
        if (g_errors != 0) ok = 0;
        if (g_hits < 300) ok = 0;
        if (g_nulls < 150) ok = 0;
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (ok && live == 0 && bal == 0)
        mb_puts("OK objc-weak-concurrent\n");
    else
        mb_fail("objc-weak-concurrent", 1);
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
