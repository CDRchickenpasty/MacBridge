#import "objc_test.h"
#include "../arm64_test.h"

/* @property: compiler-synthesized accessors (nonatomic/atomic, strong/copy/
 * weak/assign, readonly, getter=/setter=, custom names), runtime-synthesized
 * accessors for @dynamic properties (ivar lookup by default _name), and the
 * property introspection API. */

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static int str_has(const char *s, const char *sub) {
    if (!s || !sub) return 0;
    for (; *s; s++) {
        const char *p = s, *q = sub;
        while (*p && *q && *p == *q) { p++; q++; }
        if (!*q) return 1;
    }
    return 0;
}

@interface Props : NSObject {
    id _name;
    int _count;
    int _on;
    id _renamed;
    int _roCount;
    double _ratio;
    __weak id _weakRef;
    id _dynamicProp;
    int _dynCount;
}
@property (nonatomic, strong) id name;
@property (nonatomic, assign) int count;
@property (nonatomic, copy) NSString *copied;
@property (nonatomic, weak) id weakRef;
@property (atomic, strong) id atomicName;
@property (nonatomic, readonly) int roCount;
@property (nonatomic, getter=isOn, setter=setOn:) int on;
@property (nonatomic, getter=renamedGetter, setter=renamedSetter:) id renamed;
@property (nonatomic, assign) double ratio;
@property (nonatomic, strong) id dynamicProp;
@property (nonatomic, assign) int dynCount;
@property (class, readonly) int magic;
@end

@implementation Props
@dynamic dynamicProp;
@dynamic dynCount;
+ (int)magic { return 77; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        Props *p = [[Props alloc] init];
        p.count = 5;
        if (p.count != 5) FAIL(1);
        p.name = @"hi";
        if (![p.name isEqualToString:@"hi"]) FAIL(2);
        p.atomicName = @"atom";
        if (![p.atomicName isEqualToString:@"atom"]) FAIL(3);
        p.on = 1;
        if (!(p.on == 1) || [p isOn] != 1) FAIL(4);
        p.renamed = @"rn";
        if (![[p renamedGetter] isEqualToString:@"rn"]) FAIL(5);
        p.ratio = 2.5;
        if (p.ratio != 2.5) FAIL(6);

        NSObject *t = [[NSObject alloc] init];
        p.weakRef = t;
        if (p.weakRef != t) FAIL(7);
        t = nil;
        [NSObject class];
        if (p.weakRef != nil) FAIL(8);

        NSString *cs = [NSString stringWithUTF8String:"copy-me"];
        p.copied = cs;
        cs = nil;
        if (![p.copied isEqualToString:@"copy-me"]) FAIL(9);
        if (p.roCount != 0) FAIL(10);

        /* runtime-synthesized accessors (@dynamic, ivars _dynamicProp/_dynCount) */
        p.dynamicProp = @"dyn";
        if (![p.dynamicProp isEqualToString:@"dyn"]) FAIL(11);
        p.dynCount = 42;
        if (p.dynCount != 42) FAIL(12);
        [p setDynamicProp:@"again"];
        if (![[p dynamicProp] isEqualToString:@"again"]) FAIL(13);
        if ([p dynCount] != 42) FAIL(14);

        /* introspection */
        void *prop = class_getProperty([Props class], "name");
        void *prop2 = class_getProperty([Props class], "copied");
        void *prop3 = class_getProperty([Props class], "count");
        void *prop4 = class_getProperty([Props class], "dynamicProp");
        if (!prop || !prop2 || !prop3 || !prop4) FAIL(15);
        if (prop && !str_eq(property_getName(prop), "name")) FAIL(16);
        if (prop2) {
            const char *a2 = property_getAttributes(prop2);
            if (!a2 || !str_has(a2, "C") || !str_has(a2, "N")) FAIL(17);
        }
        if (prop3) {
            const char *a3 = property_getAttributes(prop3);
            if (!str_eq(property_getName(prop3), "count") || !a3 ||
                !str_has(a3, "i"))
                FAIL(18);
        }
        if (class_getProperty([Props class], "missing") != nil) FAIL(19);
        void *cprop = class_getClassProperty([Props class], "magic");
        if (!cprop || !str_eq(property_getName(cprop), "magic")) FAIL(20);
        if (class_getClassProperty([Props class], "name") != nil) FAIL(21);
        if ([Props magic] != 77) FAIL(22);

        unsigned int n = 0;
        void **arr = class_copyPropertyList([Props class], &n);
        if (!arr || n < 10) {
            FAIL(23);
        } else {
            int found = 0;
            for (unsigned int i = 0; i < n; i++) {
                const char *pn = property_getName(arr[i]);
                if (pn && str_eq(pn, "dynamicProp")) found = 1;
            }
            if (!found) FAIL(24);
            /* arr is a guest-arena allocation (class_copyPropertyList):
             * not host-free'd; the registration script's shim_free also
             * skips arena pointers when applied. */
        }
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (live != 0) FAIL(25);
    if (bal != 0) FAIL(26);
    if (ok)
        mb_puts("OK objc-properties\n");
    else
        mb_fail("objc-properties", fail ? fail : 99);
    return 0;
#undef FAIL
}
