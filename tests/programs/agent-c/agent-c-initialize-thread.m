#import "objc_test.h"
#include "../arm64_test.h"

/* +initialize thread safety: several guest worker threads send the first
 * message to a class at the same time; +initialize runs exactly once and
 * every thread waits for it to finish before its method runs.  Main's
 * stack lives in .bss (inside the mapped image). */

static unsigned char it_main_stack[65536] __attribute__((used, aligned(16)));

static volatile int g_init_count;
static volatile int g_init_done;
static volatile int g_err[4];

@interface OnceInit : NSObject
+ (void)initialize;
+ (int)ping;
@end
@implementation OnceInit
+ (void)initialize {
    /* give the other threads time to hit the wait path */
    volatile int spin = 0;
    for (int i = 0; i < 200000; i++) spin = spin + 1;
    g_init_count = g_init_count + 1;
    g_init_done = 1;
}
+ (int)ping {
    if (!g_init_done) return -1;
    return 7;
}
@end

static void *it_worker(void *arg) {
    int idx = (int)(long)arg;
    for (int i = 0; i < 20; i++) {
        if ([OnceInit ping] != 7) g_err[idx] = 1;
    }
    return 0;
}

int it_main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        g_init_count = 0;
        g_init_done = 0;
        for (int i = 0; i < 4; i++) g_err[i] = 0;
        pthread_t t[4];
        int cr = 0;
        for (int i = 0; i < 4; i++)
            cr += pthread_create(&t[i], 0, it_worker, (void *)(long)i);
        if (cr != 0) FAIL(1);
        /* the main thread also races to send the first message */
        if ([OnceInit ping] != 7) FAIL(2);
        for (int i = 0; i < 4; i++) {
            void *rv = 0;
            if (pthread_join(t[i], &rv) != 0) FAIL(3);
        }
        if (g_init_count != 1) FAIL(4);
        if (g_init_done != 1) FAIL(5);
        for (int i = 0; i < 4; i++)
            if (g_err[i] != 0) FAIL(6 + i);
        if ([OnceInit ping] != 7) FAIL(11);
    }
    if (ok)
        mb_puts("OK objc-initialize-thread\n");
    else
        mb_fail("objc-initialize-thread", fail ? fail : 99);
    return 0;
}

__attribute__((naked, used)) int main(void) {
    __asm__ volatile(
        "adrp x9, _it_main_stack@PAGE\n"
        "add x9, x9, _it_main_stack@PAGEOFF\n"
        "movz x10, #1, lsl #16\n"
        "add x9, x9, x10\n"
        "add sp, x9, #0\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl _it_main\n"
        "ldp x29, x30, [sp], #16\n"
        "ret\n");
}
