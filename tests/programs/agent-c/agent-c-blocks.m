#import "objc_test.h"
#include "../arm64_test.h"

/* Blocks ABI (Apple libclosure): global/stack/malloc block classes,
 * _Block_copy/_Block_release, __block byref forwarding, captured object
 * retain/release through the heap block lifetime, block-as-object ARC
 * retainBlock/release. */

static int (^g_global)(int) = ^(int x) { return x * 3; };

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    if (mb_objc_live_object_count() != 0) FAIL(1);

    /* global block: _Block_copy is a no-op and the block is callable */
    const void *gp = (__bridge const void *)g_global;
    if (_Block_copy(gp) != gp) FAIL(2);
    if (g_global(4) != 12) FAIL(3);

    /* stack block literal copied by ARC's objc_retainBlock (stack -> heap);
     * _Block_copy on the heap block retains and _Block_release balances */
    {
        int (^rawcopy)(int) = ^(int x) { return x + 3; };
        if (rawcopy(5) != 8) FAIL(4);
        if (mb_objc_live_object_count() != 1) FAIL(5);
        const void *bc = _Block_copy((__bridge const void *)rawcopy);
        if (!bc) {
            FAIL(6);
        } else {
            int (^hb)(int) = (__bridge int (^)(int))bc;
            if (hb(6) != 9) FAIL(7);
            _Block_release(bc);
        }
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) FAIL(8);

    /* __block byref: moved to the guest arena when the stack block is
     * copied; the stack byref's forwarding pointer and the heap block see
     * the same value */
    __block int counter = 7;
    {
        int (^block)(void) = ^{ counter += 3; return counter; };
        if (block() != 10) FAIL(9);
        if (counter != 10) FAIL(10);
        counter += 5;
        if (block() != 18) FAIL(11);
        if (counter != 18) FAIL(12);
        const void *bc = _Block_copy((__bridge const void *)block);
        if (!bc) FAIL(13);
        else _Block_release(bc);
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) FAIL(14);

    /* captured object: the heap block copy retains it until the block is
     * destroyed; the captured scalar is copied verbatim */
    {
        long before = mb_objc_live_object_count();
        NSObject *cap = [[NSObject alloc] init];
        int (^hasCap)(void) = ^{ return cap ? 1 : 0; };
        cap = nil;
        /* live objects: the heap block copy + the retained captured object */
        if (mb_objc_live_object_count() != before + 2) FAIL(15);
        if (hasCap() != 1) FAIL(16);
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) FAIL(17);

    {
        int x = 10;
        int (^addx)(void) = ^{ return x + 1; };
        if (addx() != 11) FAIL(18);
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) FAIL(19);

    if (mb_objc_balance_error_count() != 0) FAIL(20);
    if (ok)
        mb_puts("OK objc-blocks\n");
    else
        mb_fail("objc-blocks", fail ? fail : 99);
    return 0;
#undef FAIL
}
