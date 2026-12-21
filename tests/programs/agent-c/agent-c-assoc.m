#import "objc_test.h"
#include "../arm64_test.h"

/* Associated objects: retain/copy/assign policies, replacement releasing
 * the old value, removeAssociatedObjects and object-destroy cleanup. */

static const char g_key1;
static const char g_key2;

int main(void) {
    int ok = 1;
    @autoreleasepool {
        NSObject *host = [[NSObject alloc] init];
        void *h = (__bridge void *)host;
        if (objc_getAssociatedObject(h, &g_key1) != nil) ok = 0;

        /* RETAIN: the association keeps the value alive after the local
         * strong reference is dropped */
        NSObject *val = [[NSObject alloc] init];
        void *expect = (__bridge void *)val;
        objc_setAssociatedObject(h, &g_key1, expect,
                                 MB_ASSOC_RETAIN_NONATOMIC);
        val = nil;
        if (objc_getAssociatedObject(h, &g_key1) != expect) ok = 0;
        if (mb_objc_live_object_count() != 2) ok = 0; /* host + val */

        /* replacing an association releases the old value */
        NSObject *val2 = [[NSObject alloc] init];
        void *expect2 = (__bridge void *)val2;
        objc_setAssociatedObject(h, &g_key1, expect2,
                                 MB_ASSOC_RETAIN_NONATOMIC);
        val2 = nil;
        if (objc_getAssociatedObject(h, &g_key1) != expect2) ok = 0;
        if (mb_objc_live_object_count() != 2) ok = 0; /* host + val2 */

        /* ASSIGN does not retain and removal does not release */
        NSObject *av = [[NSObject alloc] init];
        void *aexp = (__bridge void *)av;
        objc_setAssociatedObject(h, &g_key2, aexp, MB_ASSOC_ASSIGN);
        av = nil;
        [NSObject class];
        if (objc_getAssociatedObject(h, &g_key2) != aexp) ok = 0;
        objc_setAssociatedObject(h, &g_key2, nil, MB_ASSOC_ASSIGN);
        if (objc_getAssociatedObject(h, &g_key2) != nil) ok = 0;
        if (mb_objc_live_object_count() != 2) ok = 0; /* host + val2 */

        /* COPY uses the object's copy method (NSObject copy retains) */
        NSObject *cv = [[NSObject alloc] init];
        void *cexp = (__bridge void *)cv;
        objc_setAssociatedObject(h, &g_key2, cexp, MB_ASSOC_COPY_NONATOMIC);
        cv = nil;
        if (objc_getAssociatedObject(h, &g_key2) != cexp) ok = 0;
        if (mb_objc_live_object_count() != 3) ok = 0; /* host + val2 + cv */
        objc_removeAssociatedObjects(h);
        if (objc_getAssociatedObject(h, &g_key1) != nil) ok = 0;
        if (objc_getAssociatedObject(h, &g_key2) != nil) ok = 0;
        if (mb_objc_live_object_count() != 1) ok = 0; /* host */
        [NSObject class];

        /* destroying the object drops its associations and releases the
         * retained values */
        NSObject *hv = [[NSObject alloc] init];
        void *hexp = (__bridge void *)hv;
        objc_setAssociatedObject(h, &g_key1, hexp, MB_ASSOC_RETAIN);
        hv = nil;
        if (mb_objc_live_object_count() != 2) ok = 0; /* host + hv */
        host = nil;
        [NSObject class];
        if (mb_objc_live_object_count() != 0) ok = 0;
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (ok && live == 0 && bal == 0)
        mb_puts("OK objc-assoc\n");
    else
        mb_fail("objc-assoc", 1);
    return 0;
}
