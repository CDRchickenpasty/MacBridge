#import "objc_test.h"
#include "../arm64_test.h"

/* Blocks ABI (Apple libclosure): global/stack/malloc block classes,
 * _Block_copy/_Block_release, __block byref forwarding, captured object
 * retain/release through the heap block lifetime, block-as-object ARC
 * retainBlock/release. */

static int (^g_global)(int) = ^(int x) { return x * 3; };

typedef struct {
    void *isa;
    int flags;
    int reserved;
    void *invoke;
    void *descriptor;
} Blk;
typedef struct { unsigned long reserved; unsigned long size; } Desc;

static void put_int(int v) {
    char buf[16], out[16];
    int n = 0, m = 0;
    if (v < 0) { mb_puts("-"); v = -v; }
    if (v == 0) buf[n++] = '0';
    while (v > 0) { buf[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0) out[m++] = buf[--n];
    out[m] = 0;
    mb_puts(out);
}

static void put_hex(unsigned long v) {
    static const char hx[] = "0123456789abcdef";
    char out[19];
    int n = 0;
    out[n++] = '0'; out[n++] = 'x';
    for (int s = 60; s >= 0; s -= 4) {
        if (n == 2 && ((v >> s) & 0xf) == 0) continue;
        out[n++] = hx[(v >> s) & 0xf];
    }
    out[n] = 0;
    mb_puts(out);
}

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    long live0 = mb_objc_live_object_count();
    if (live0 != 0) FAIL(1);

    /* global block: _Block_copy is a no-op and the block is callable */
    const void *gp = (__bridge const void *)g_global;
    if (_Block_copy(gp) != gp) FAIL(2);
    if (g_global(4) != 12) FAIL(3);
    long live_g = mb_objc_live_object_count();

    /* stack block literal (captures bias, so it is not a global block)
     * copied by ARC's objc_retainBlock (stack -> heap); _Block_copy on the
     * heap block retains and _Block_release balances */
    {
        int bias = 3;
        int (^rawcopy)(int) = ^(int x) { return x + bias; };
        if (rawcopy(5) != 8) FAIL(4);
        long live_r = mb_objc_live_object_count();
        if (live_r != 1) {
            Blk *bb = (Blk *)(__bridge void *)rawcopy;
            mb_puts("dbgb live0="); put_int((int)live0);
            mb_puts(" live_g="); put_int((int)live_g);
            mb_puts(" live_r="); put_int((int)live_r);
            mb_puts(" flags="); put_hex((unsigned long)(unsigned)bb->flags);
            mb_puts(" isa="); put_hex((unsigned long)bb->isa);
            mb_puts(" desc="); put_hex((unsigned long)bb->descriptor);
            if (bb->descriptor) {
                Desc *dd = (Desc *)bb->descriptor;
                mb_puts(" dsize="); put_int((int)dd->size);
            }
            mb_puts("\n");
            FAIL(5);
        }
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
