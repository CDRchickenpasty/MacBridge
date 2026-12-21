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
    const void *gp = (__bridge const void *)g_global;
    if (_Block_copy(gp) != gp) ok = 0;
    if (g_global(4) != 12) ok = 0;

    /* stack block literal copied by ARC's objc_retainBlock (stack -> heap);
     * _Block_copy on the heap block retains and _Block_release balances */
    {
        int (^rawcopy)(int) = ^(int x) { return x + 3; };
        if (rawcopy(5) != 8) ok = 0;
        if (mb_objc_live_object_count() != 1) ok = 0;
        const void *bc = _Block_copy((__bridge const void *)rawcopy);
        if (!bc) {
            ok = 0;
        } else {
            int (^hb)(int) = (__bridge int (^)(int))bc;
            if (hb(6) != 9) ok = 0;
            _Block_release(bc);
        }
    }
    [NSObject class];
    if (mb_objc_live_object_count() != 0) ok = 0;

    /* __block byref: moved to the guest arena when the stack block is
     * copied; the stack byref's forwarding pointer and the heap block see
     * the same value */
    __block int counter = 7;
    {
        int (^block)(void) = ^{ counter += 3; return counter; };
        if (block() != 10) ok = 0;
        if (counter != 10) ok = 0;
        counter += 5;
        if (block() != 18) ok = 0;
        if (counter != 18) ok = 0;
        const void *bc = _Block_copy((__bridge const void *)block);
        if (!bc) ok = 0;
        else _Block_release(bc);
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
        int (^addx)(void) = ^{ return x + 1; };
        if (addx() != 11) ok = 0;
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
