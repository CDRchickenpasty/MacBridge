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
    int ok = 1;
    @autoreleasepool {
        Props *p = [[Props alloc] init];
        p.count = 5;
        if (p.count != 5) ok = 0;
        p.name = @"hi";
        if (![p.name isEqualToString:@"hi"]) ok = 0;
        p.atomicName = @"atom";
        if (![p.atomicName isEqualToString:@"atom"]) ok = 0;
        p.on = 1;
        if (!(p.on == 1) || [p isOn] != 1) ok = 0;
        p.renamed = @"rn";
        if (![[p renamedGetter] isEqualToString:@"rn"]) ok = 0;
        p.ratio = 2.5;
        if (p.ratio != 2.5) ok = 0;

        NSObject *t = [[NSObject alloc] init];
        p.weakRef = t;
        if (p.weakRef != t) ok = 0;
        t = nil;
        [NSObject class];
        if (p.weakRef != nil) ok = 0;

        NSString *cs = [NSString stringWithUTF8String:"copy-me"];
        p.copied = cs;
        cs = nil;
        if (![p.copied isEqualToString:@"copy-me"]) ok = 0;
        if (p.roCount != 0) ok = 0;

        /* runtime-synthesized accessors (@dynamic, ivars _dynamicProp/_dynCount) */
        p.dynamicProp = @"dyn";
        if (![p.dynamicProp isEqualToString:@"dyn"]) ok = 0;
        p.dynCount = 42;
        if (p.dynCount != 42) ok = 0;
        [p setDynamicProp:@"again"];
        if (![[p dynamicProp] isEqualToString:@"again"]) ok = 0;
        if ([p dynCount] != 42) ok = 0;

        /* introspection */
        void *prop = class_getProperty([Props class], "name");
        void *prop2 = class_getProperty([Props class], "copied");
        void *prop3 = class_getProperty([Props class], "count");
        void *prop4 = class_getProperty([Props class], "dynamicProp");
        if (!prop || !prop2 || !prop3 || !prop4) ok = 0;
        if (prop && !str_eq(property_getName(prop), "name")) ok = 0;
        if (prop2) {
            const char *a2 = property_getAttributes(prop2);
            if (!a2 || !str_has(a2, "C") || !str_has(a2, "N")) ok = 0;
        }
        if (prop3) {
            const char *a3 = property_getAttributes(prop3);
            if (!str_eq(property_getName(prop3), "count") || !a3 ||
                !str_has(a3, "i"))
                ok = 0;
        }
        if (class_getProperty([Props class], "missing") != nil) ok = 0;
        void *cprop = class_getClassProperty([Props class], "magic");
        if (!cprop || !str_eq(property_getName(cprop), "magic")) ok = 0;
        if (class_getClassProperty([Props class], "name") != nil) ok = 0;
        if ([Props magic] != 77) ok = 0;

        unsigned int n = 0;
        void **arr = class_copyPropertyList([Props class], &n);
        if (!arr || n < 10) {
            ok = 0;
        } else {
            int found = 0;
            for (unsigned int i = 0; i < n; i++) {
                const char *pn = property_getName(arr[i]);
                if (pn && str_eq(pn, "dynamicProp")) found = 1;
            }
            if (!found) ok = 0;
            free(arr);
        }
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (ok && live == 0 && bal == 0)
        mb_puts("OK objc-properties\n");
    else
        mb_fail("objc-properties", 1);
    return 0;
}
