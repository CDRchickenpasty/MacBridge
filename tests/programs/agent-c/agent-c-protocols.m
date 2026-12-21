#import "objc_test.h"
#include "../arm64_test.h"

/* Protocols as runtime types: protocol_t in __objc_protolist, Protocol
 * class isa, adopted-protocol walk (conformsToProtocol), class/object
 * conformance and method descriptions. */

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

@protocol MyProto
@property (nonatomic, readonly) int count;
- (int)value;
@optional
+ (id)make;
- (void)other:(int)x;
@end

@protocol SubProto <MyProto>
- (void)extra;
@end

@interface PImpl : NSObject <SubProto>
@end

@implementation PImpl
- (int)value { return 1; }
- (void)extra {}
- (int)count { return 9; }
@end

int main(void) {
    int ok = 1;
    @autoreleasepool {
        void *mp = (__bridge void *)@protocol(MyProto);
        void *sp = (__bridge void *)@protocol(SubProto);
        if (!mp || !sp) ok = 0;
        if (objc_getProtocol("MyProto") != mp) ok = 0;
        if (objc_getProtocol("SubProto") != sp) ok = 0;
        if (objc_getProtocol("NoSuchProto") != nil) ok = 0;
        if (mp && !str_eq(protocol_getName(mp), "MyProto")) ok = 0;
        if (sp && !str_eq(protocol_getName(sp), "SubProto")) ok = 0;
        if (mp && sp) {
            if (protocol_isEqual(mp, mp) != 1) ok = 0;
            if (protocol_isEqual(mp, sp) != 0) ok = 0;
            if (protocol_conformsToProtocol(sp, mp) != 1) ok = 0;
            if (protocol_conformsToProtocol(mp, sp) != 0) ok = 0;
        }
        if (class_conformsToProtocol([PImpl class], mp) != 1) ok = 0;
        if (class_conformsToProtocol([PImpl class], sp) != 1) ok = 0;
        if (class_conformsToProtocol([NSObject class], mp) != 0) ok = 0;

        PImpl *impl = [[PImpl alloc] init];
        if (object_conformsToProtocol((__bridge void *)impl, mp) != 1) ok = 0;
        if (object_conformsToProtocol((__bridge void *)impl, sp) != 1) ok = 0;
        NSObject *plain = [[NSObject alloc] init];
        if (object_conformsToProtocol((__bridge void *)plain, mp) != 0) ok = 0;

        MBMethodDesc reqI =
            protocol_getMethodDescription(mp, @selector(value), 1, 1);
        if (reqI.name != @selector(value)) ok = 0;
        MBMethodDesc optI =
            protocol_getMethodDescription(mp, @selector(other:), 0, 1);
        if (optI.name != @selector(other:)) ok = 0;
        MBMethodDesc optC =
            protocol_getMethodDescription(mp, @selector(make), 0, 0);
        if (optC.name != @selector(make)) ok = 0;
        MBMethodDesc wrong =
            protocol_getMethodDescription(mp, @selector(value), 0, 1);
        if (wrong.name != nil) ok = 0;
        MBMethodDesc wrong2 =
            protocol_getMethodDescription(mp, @selector(value), 1, 0);
        if (wrong2.name != nil) ok = 0;
        MBMethodDesc subExtra =
            protocol_getMethodDescription(sp, @selector(extra), 1, 1);
        if (subExtra.name != @selector(extra)) ok = 0;
        if (mb_objc_protocol_count() < 2) ok = 0;
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (ok && live == 0 && bal == 0)
        mb_puts("OK objc-protocols\n");
    else
        mb_fail("objc-protocols", 1);
    return 0;
}
