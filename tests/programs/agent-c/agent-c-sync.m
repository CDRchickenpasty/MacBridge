#import "objc_test.h"
#include "../arm64_test.h"

/* @synchronized: per-object recursive mutex (nested @synchronized on the
 * same object does not deadlock) and mutual exclusion across guest
 * worker threads.  Main's stack lives in .bss (inside the mapped image)
 * because guest worker creation moves the engine's stack-bounds window;
 * the counter itself is a file static in the image so guest worker code
 * never dereferences the object (the @synchronized lock only needs the
 * object pointer). */

static unsigned char sy_main_stack[65536] __attribute__((used, aligned(16)));

static volatile int g_value;

@interface SyncCounter : NSObject
- (void)addOne;
- (int)value;
@end
@implementation SyncCounter
- (void)addOne {
    @synchronized (self) {
        g_value = g_value + 1;
        @synchronized (self) {
            g_value = g_value + 0;
        }
    }
}
- (int)value {
    @synchronized (self) {
        return g_value;
    }
}
@end

static SyncCounter *g_counter;

static void *sy_worker(void *arg) {
    (void)arg;
    for (int i = 0; i < 500; i++) [g_counter addOne];
    return 0;
}

int sy_main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        g_value = 0;
        SyncCounter *c = [[SyncCounter alloc] init];
        g_counter = c;
        @synchronized (c) {
            @synchronized (c) {
                [c value];
            }
        }
        if ([c value] != 0) FAIL(1);

        pthread_t t[4];
        int cr = 0;
        for (int i = 0; i < 4; i++)
            cr += pthread_create(&t[i], 0, sy_worker, 0);
        if (cr != 0) FAIL(2);
        for (int i = 0; i < 4; i++) {
            void *rv = 0;
            if (pthread_join(t[i], &rv) != 0) FAIL(3);
        }
        if ([c value] != 2000) FAIL(4);
        if (g_value != 2000) FAIL(5);
        g_counter = nil;
    }
    if (ok)
        mb_puts("OK objc-sync\n");
    else
        mb_fail("objc-sync", fail ? fail : 99);
    return 0;
}

__attribute__((naked, used)) int main(void) {
    __asm__ volatile(
        "adrp x9, _sy_main_stack@PAGE\n"
        "add x9, x9, _sy_main_stack@PAGEOFF\n"
        "movz x10, #1, lsl #16\n"
        "add x9, x9, x10\n"
        "add sp, x9, #0\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl _sy_main\n"
        "ldp x29, x30, [sp], #16\n"
        "ret\n");
}
