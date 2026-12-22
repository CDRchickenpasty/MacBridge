#import "objc_test.h"
#include "../arm64_test.h"

/* Class clusters and toll-free bridging: the Foundation factories return
 * the concrete __NSCF* classes (object_getClass vs the public class,
 * isKindOfClass: still reaches the public class), and the bridge table
 * converts NS objects to CoreFoundation objects and back with cached
 * identity (NSString <-> CFString, NSArray <-> CFArray, NSNumber <->
 * CFNumber, NSData <-> CFData). */

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        NSString *s = [NSString stringWithFormat:@"hi %d", 7];
        if (!s || ![s isEqualToString:@"hi 7"]) FAIL(1);
        if (![s isKindOfClass:[NSString class]]) FAIL(2);
        if (object_getClass(s) == (__bridge void *)[NSString class]) FAIL(3);
        if (object_getClass(s) != objc_getClass("__NSCFString")) FAIL(4);

        NSArray *a = [NSArray arrayWithObject:s];
        if (!a || [a count] != 1) FAIL(5);
        if (object_getClass(a) != objc_getClass("__NSCFArray")) FAIL(6);
        if (![a isKindOfClass:[NSArray class]]) FAIL(7);
        if (![[a objectAtIndex:0] isEqualToString:@"hi 7"]) FAIL(8);

        NSNumber *n = [NSNumber numberWithInt:42];
        if (!n || [n intValue] != 42) FAIL(9);
        if (object_getClass(n) != objc_getClass("__NSCFNumber")) FAIL(10);
        if (![n isKindOfClass:[NSNumber class]]) FAIL(11);

        NSData *d = [NSData dataWithBytes:"abc" length:3];
        if (!d || [d length] != 3) FAIL(12);
        if (object_getClass(d) != objc_getClass("__NSCFData")) FAIL(13);

        /* the bridge maps the CF type IDs for the cluster objects */
        CFTypeID strtid = CFStringGetTypeID();
        if (strtid == 0) FAIL(14);
        if (mb_objc_bridge_get_type_id((__bridge void *)s) != strtid)
            FAIL(15);
        if (mb_objc_bridge_get_type_id((__bridge void *)a) !=
            CFArrayGetTypeID()) FAIL(16);
        if (mb_objc_bridge_get_type_id((__bridge void *)n) !=
            CFNumberGetTypeID()) FAIL(17);
        if (mb_objc_bridge_get_type_id((__bridge void *)d) !=
            CFDataGetTypeID()) FAIL(18);

        /* NSString -> CFString, identity both ways */
        const void *cf = mb_objc_bridge_ns_to_cf((__bridge void *)s);
        if (!cf) FAIL(19);
        if (CFGetTypeID(cf) != strtid) FAIL(20);
        if (CFStringGetLength(cf) != 4) FAIL(21);
        if (mb_objc_bridge_ns_to_cf((__bridge void *)s) != cf) FAIL(22);
        void *ns2 = mb_objc_bridge_cf_to_ns(cf);
        if (ns2 != (__bridge void *)s) FAIL(23);
        if (mb_objc_bridge_ns_to_cf(ns2) != cf) FAIL(24);

        /* array/number/data convert with the same cached identity */
        const void *cfa = mb_objc_bridge_ns_to_cf((__bridge void *)a);
        if (!cfa || CFGetTypeID(cfa) != CFArrayGetTypeID()) FAIL(25);
        if (mb_objc_bridge_cf_to_ns(cfa) != (__bridge void *)a) FAIL(26);
        const void *cfn = mb_objc_bridge_ns_to_cf((__bridge void *)n);
        if (!cfn || CFGetTypeID(cfn) != CFNumberGetTypeID()) FAIL(27);
        if (mb_objc_bridge_cf_to_ns(cfn) != (__bridge void *)n) FAIL(28);
        const void *cfd = mb_objc_bridge_ns_to_cf((__bridge void *)d);
        if (!cfd || CFGetTypeID(cfd) != CFDataGetTypeID()) FAIL(29);
        if (mb_objc_bridge_cf_to_ns(cfd) != (__bridge void *)d) FAIL(30);

        /* CFString created first wraps once and maps back by identity */
        const void *c2 = CFStringCreateWithCString(0, "bridge", 0x08000100);
        if (!c2) FAIL(31);
        else {
            NSString *ns3 = (__bridge NSString *)mb_objc_bridge_cf_to_ns(c2);
            if (!ns3) FAIL(32);
            else {
                if (![ns3 isEqualToString:@"bridge"]) FAIL(33);
                if (mb_objc_bridge_cf_to_ns(c2) != (__bridge void *)ns3)
                    FAIL(34);
                if (mb_objc_bridge_ns_to_cf((__bridge void *)ns3) != c2)
                    FAIL(35);
                if (mb_objc_bridge_get_type_id((__bridge void *)ns3) != strtid)
                    FAIL(36);
            }
            if (mb_objc_bridge_get_type_id(c2) != strtid) FAIL(37);
            CFRelease(c2);
        }
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-bridging\n");
    else
        mb_fail("objc-bridging", fail ? fail : 99);
    return 0;
}
