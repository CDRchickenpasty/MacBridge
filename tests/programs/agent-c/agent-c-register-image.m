#import "objc_test.h"
#include "../arm64_test.h"

/* mb_objc_register_image export for agent B: idempotent per image/handle,
 * NULL = main image, strict per-handle section read (an invalid non-NULL
 * handle returns a negative MB_ERR_*, never the main image's sections),
 * class/protocol counts unchanged on repeated registration. */

@interface RegObj : NSObject
+ (int)ping;
@end

@implementation RegObj
+ (int)ping { return 5; }
@end

int main(void) {
    int ok = 1;
    @autoreleasepool {
        long classes0 = mb_objc_class_count();
        long protos0 = mb_objc_protocol_count();
        if (classes0 < 1) ok = 0;

        /* NULL = main image: already registered by the bootstrap, so a
         * repeated call is a no-op without re-registering anything. */
        if (mb_objc_register_image((void *)0) != 0) ok = 0;
        if (mb_objc_register_image((void *)0) != 0) ok = 0;
        if (mb_objc_class_count() != classes0) ok = 0;
        if (mb_objc_protocol_count() != protos0) ok = 0;

        /* invalid non-NULL handle: negative error, counts untouched */
        int bad = mb_objc_register_image((void *)0x1234);
        if (bad >= 0) ok = 0;
        if (mb_objc_class_count() != classes0) ok = 0;

        /* explicit-section test hook: walking the classlist of an
         * already-registered guest class changes nothing */
        void *cls = (void *)objc_getClass("RegObj");
        if (!cls) ok = 0;
        void *synthetic[1];
        synthetic[0] = cls;
        if (mb_objc_register_sections(
                (unsigned long)synthetic, 1,
                0, 0, 0, 0, 0, 0) != 0)
            ok = 0;
        if (mb_objc_class_count() != classes0) ok = 0;
        if (mb_objc_register_sections(0, 0, 0, 0, 0, 0, 0, 0) != 0) ok = 0;

        if ([RegObj ping] != 5) ok = 0;
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (ok && live == 0 && bal == 0)
        mb_puts("OK objc-register-image\n");
    else
        mb_fail("objc-register-image", 1);
    return 0;
}
