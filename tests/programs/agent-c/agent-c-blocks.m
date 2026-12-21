#import "objc_test.h"
#include "../arm64_test.h"

/* Blocks ABI (Apple libclosure): global/stack/malloc block classes,
 * _Block_copy/_Block_release, __block byref forwarding, captured object
 * retain/release through the heap block lifetime, block-as-object ARC
 * retainBlock/release. */

static int (^g_global)(int) = ^(int x) { return x * 3; };

int main(void) {
    int ok = 1;
    if (mb_objc_live_object_count() != 0) ok = 0;

    /* global block: _Block_copy is a no-op and the block is callable */
    if (_Block_copy((__bridge const void *)g_global) !=
        (__bridge const void *)g_global)
        ok = 0;
    if (g_global(4) != 12) ok = 0;

    /* raw stack block literal copied directly (not retained by ARC) */
    {
        const void *rawcopy = _Block_copy(
            (__bridge const void *) ^(int x) { return x + 3; });
        if (!rawcopy) {
            ok = 0;
        } else {
            int (^hb)(int) = (__bridge int (^)(int))rawcopy;
            if (hb(5) != 8) ok = 0;
            _Block_release(rawcopy);
        }
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) ok = 0;

    /* __block byref: moved to the guest arena on copy; both the stack
     * byref's forwarding pointer and the heap block see the same value */
    __block int counter = 7;
    {
        const void *heap1 = _Block_copy(
            (__bridge const void *) ^{ counter += 3; return counter; });
        if (!heap1) {
            ok = 0;
        } else {
            int (^block)(void) = (__bridge int (^)(void))heap1;
            if (block() != 10) ok = 0;
            if (counter != 10) ok = 0;
            counter += 5;
            if (block() != 18) ok = 0;
            if (counter != 18) ok = 0;
            _Block_release(heap1);
        }
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) ok = 0;

    /* captured object: the heap block copy retains it until the block is
     * destroyed; the captured scalar is copied verbatim */
    {
        long before = mb_objc_live_object_count();
        NSObject *cap = [[NSObject alloc] init];
        int (^hasCap)(void) = ^{ return cap ? 1 : 0; };
        cap = nil;
        /* live objects: the heap block copy + the retained captured object */
        if (mb_objc_live_object_count() != before + 2) ok = 0;
        if (hasCap() != 1) ok = 0;
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) ok = 0;

    {
        int x = 10;
        int (^addx)(int) = ^{ return x + 1; };
        if (addx(0) != 11) ok = 0;
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) ok = 0;

    long bal = mb_objc_balance_error_count();
    if (ok && bal == 0)
        mb_puts("OK objc-blocks\n");
    else
        mb_fail("objc-blocks", 1);
    return 0;
}
