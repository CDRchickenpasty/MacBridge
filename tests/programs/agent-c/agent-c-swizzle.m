#import "objc_test.h"
#include "../arm64_test.h"

/* Method swizzling / replacement: class_getInstanceMethod,
 * class_getClassMethod, class_getMethodImplementation,
 * class_addMethod, class_replaceMethod, method_setImplementation,
 * method_exchangeImplementations, method_getTypeEncoding,
 * method_getName, method_getNumberOfArguments/ReturnType/ArgumentType
 * and object_setClass. */

@interface Sw : NSObject
- (int)one;
- (int)two;
- (int)three;
@end
@implementation Sw
- (int)one { return 1; }
- (int)two { return 2; }
@end

static int repl_one(id self, SEL cmd) {
    (void)self; (void)cmd;
    return 77;
}
static int repl_three(id self, SEL cmd) {
    (void)self; (void)cmd;
    return 33;
}
static int repl_len(id self, SEL cmd) {
    (void)self; (void)cmd;
    return 99;
}

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        Sw *s = [[Sw alloc] init];
        if ([s one] != 1 || [s two] != 2) FAIL(1);

        void *m1 = class_getInstanceMethod([Sw class], @selector(one));
        void *m2 = class_getInstanceMethod([Sw class], @selector(two));
        void *mc = class_getClassMethod([Sw class], @selector(class));
        if (!m1 || !m2 || !mc) FAIL(2);
        if (!sel_isEqual((SEL)method_getName(m1), @selector(one))) FAIL(3);
        if (!sel_isEqual((SEL)method_getName(mc), @selector(class))) FAIL(4);
        if (!method_getTypeEncoding(m1)) FAIL(5);
        if (method_getNumberOfArguments(m1) != 2) FAIL(6);
        {
            char buf[16];
            method_getReturnType(m1, buf, sizeof(buf));
            if (strcmp(buf, "i") != 0) FAIL(7);
            buf[0] = 0;
            method_getArgumentType(m1, 0, buf, sizeof(buf));
            if (strcmp(buf, "@") != 0) FAIL(8);
            buf[0] = 0;
            method_getArgumentType(m1, 1, buf, sizeof(buf));
            if (strcmp(buf, ":") != 0) FAIL(9);
        }
        if (class_getMethodImplementation([Sw class], @selector(one)) ==
            class_getMethodImplementation([Sw class], @selector(two)))
            FAIL(10);

        method_exchangeImplementations(m1, m2);
        if ([s one] != 2 || [s two] != 1) FAIL(11);
        method_exchangeImplementations(m1, m2);
        if ([s one] != 1 || [s two] != 2) FAIL(12);

        /* replace the implementation of -one, then restore it */
        IMP prev = class_replaceMethod([Sw class], @selector(one),
                                       (IMP)repl_one, "i16@0:8");
        if (!prev) FAIL(13);
        if ([s one] != 77) FAIL(14);
        (void)method_setImplementation(m1, prev);
        if ([s one] != 1) FAIL(15);

        /* add a brand new method */
        BOOL added = class_addMethod([Sw class], @selector(three),
                                     (IMP)repl_three, "i16@0:8");
        if (!added) FAIL(16);
        if ([s three] != 33) FAIL(17);
        if (class_addMethod([Sw class], @selector(three),
                            (IMP)repl_three, "i16@0:8"))
            FAIL(18);

        void *prevCls = object_setClass(s, [Sw class]);
        if (prevCls != (__bridge void *)[Sw class]) FAIL(19);
        if (!class_respondsToSelector([Sw class], @selector(three)))
            FAIL(20);

        /* a class whose method table was built by the host registration
         * path (mb_objc_host_add_methods — the same path Foundation and
         * AppKit classes use): swap -[NSString length] with a guest IMP
         * and restore it */
        void *mlen = class_getInstanceMethod([NSString class],
                                              @selector(length));
        if (!mlen) FAIL(21);
        else {
            IMP prevLen = method_setImplementation(mlen, (IMP)repl_len);
            NSString *cs = @"swz";
            if ([cs length] != 99) FAIL(22);
            (void)method_setImplementation(mlen, prevLen);
            if ([cs length] != 3) FAIL(23);
        }
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-swizzle\n");
    else
        mb_fail("objc-swizzle", fail ? fail : 99);
    return 0;
}
