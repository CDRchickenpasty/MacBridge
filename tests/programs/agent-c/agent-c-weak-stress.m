#import "objc_test.h"
#include "../arm64_test.h"

/* Weak zeroing under concurrent load: several guest worker threads each
 * repeatedly allocate an object, store it in a weak slot, drop the last
 * strong reference and verify the weak slot is zeroed; the weak table is
 * updated under the runtime lock while other threads allocate/release.
 * Main's stack lives in .bss (inside the mapped image). */

static unsigned char ws_main_stack[65536] __attribute__((used, aligned(16)));

static void *g_slot[3];
static volatile int g_ok[3];
static volatile int g_bad[3];

static void *ws_worker(void *arg) {
    int idx = (int)(long)arg;
    int okc = 0, bad = 0;
    for (int i = 0; i < 300; i++) {
        NSObject *o = [[NSObject alloc] init];
        objc_storeWeak(&g_slot[idx], (__bridge void *)o);
        o = nil;   /* ARC releases; dealloc zeroes the weak slot */
        void *p = objc_loadWeakRetained(&g_slot[idx]);
        if (p) {
            bad++;
            objc_release(p);
        } else {
            okc++;
        }
    }
    g_ok[idx] = okc;
    g_bad[idx] = bad;
    return 0;
}

int ws_main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        for (int i = 0; i < 3; i++) {
            g_slot[i] = 0;
            g_ok[i] = 0;
            g_bad[i] = 0;
        }
        pthread_t t[3];
        int cr = 0;
        for (int i = 0; i < 3; i++)
            cr += pthread_create(&t[i], 0, ws_worker, (void *)(long)i);
        if (cr != 0) FAIL(1);
        for (int i = 0; i < 3; i++) {
            void *rv = 0;
            if (pthread_join(t[i], &rv) != 0) FAIL(2);
        }
        for (int i = 0; i < 3; i++) {
            if (g_bad[i] != 0) FAIL(3);
            if (g_ok[i] != 300) FAIL(4);
            if (g_slot[i] != 0) FAIL(5);
            objc_destroyWeak(&g_slot[i]);
        }
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) FAIL(6);
    if (mb_objc_balance_error_count() != 0) FAIL(7);
    if (ok)
        mb_puts("OK objc-weak-stress\n");
    else
        mb_fail("objc-weak-stress", fail ? fail : 99);
    return 0;
}

__attribute__((naked, used)) int main(void) {
    __asm__ volatile(
        "adrp x9, _ws_main_stack@PAGE\n"
        "add x9, x9, _ws_main_stack@PAGEOFF\n"
        "movz x10, #1, lsl #16\n"
        "add x9, x9, x10\n"
        "add sp, x9, #0\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl _ws_main\n"
        "ldp x29, x30, [sp], #16\n"
        "ret\n");
}
