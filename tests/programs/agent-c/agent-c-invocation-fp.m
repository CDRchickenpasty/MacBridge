#import "objc_test.h"
#include "../arm64_test.h"

/* NSInvocation floating-point and HFA extension (DC4.3 a): double and
 * float arguments/returns, geometry HFA arguments/returns (CGPoint/CGSize
 * in d0..d1, CGRect in d0..d3), mixed GP+FP argument ordering, get/set
 * Argument and get/setReturnValue for FP values, and a host target whose
 * double argument is delivered through the guest FP snapshot and whose
 * double return is read from x0 bits. */

typedef double CGFloat;
typedef struct CGSize { CGFloat width; CGFloat height; } CGSize;
typedef struct CGPoint { CGFloat x; CGFloat y; } CGPoint;
typedef struct CGRect { CGPoint origin; CGSize size; } CGRect;

@interface FPCalc : NSObject
- (double)addD:(double)a to:(double)b;
- (double)scale:(double)x by:(int)k;
- (float)halfF:(float)f;
- (CGPoint)shiftPoint:(CGPoint)p by:(double)d;
- (CGRect)makeRectX:(double)x y:(double)y w:(double)w h:(double)h;
@end
@implementation FPCalc
- (double)addD:(double)a to:(double)b { return a + b; }
- (double)scale:(double)x by:(int)k { return x * (double)k; }
- (float)halfF:(float)f { return f * 0.5f; }
- (CGPoint)shiftPoint:(CGPoint)p by:(double)d {
    CGPoint r = { p.x + d, p.y - d };
    return r;
}
- (CGRect)makeRectX:(double)x y:(double)y w:(double)w h:(double)h {
    CGRect r = { { x, y }, { w, h } };
    return r;
}
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        FPCalc *c = [[FPCalc alloc] init];

        /* double arguments and double return */
        SEL sAdd = @selector(addD:to:);
        NSMethodSignature *sig = [FPCalc instanceMethodSignatureForSelector:
                                     sAdd];
        if (!sig) FAIL(1);
        else {
            if ([sig numberOfArguments] != 4) FAIL(2);
            if (strcmp([sig methodReturnType], "d") != 0) FAIL(3);
            if ([sig methodReturnLength] != 8) FAIL(4);
            if (strcmp([sig getArgumentTypeAtIndex:2], "d") != 0) FAIL(5);
            if (strcmp([sig getArgumentTypeAtIndex:3], "d") != 0) FAIL(6);
        }
        NSInvocation *inv = sig ? [NSInvocation invocationWithMethodSignature:sig]
                                : nil;
        if (!inv) FAIL(7);
        else {
            double a = 1.5, b = 2.25, r = 0.0;
            [inv setTarget:c];
            [inv setSelector:sAdd];
            [inv setArgument:&a atIndex:2];
            [inv setArgument:&b atIndex:3];
            [inv invoke];
            [inv getReturnValue:&r];
            if (r != 3.75) FAIL(8);
            double ga = 0.0, gb = 0.0;
            [inv getArgument:&ga atIndex:2];
            [inv getArgument:&gb atIndex:3];
            if (ga != 1.5 || gb != 2.25) FAIL(9);
            double override_v = 9.25, back = 0.0;
            [inv setReturnValue:&override_v];
            [inv getReturnValue:&back];
            if (back != 9.25) FAIL(10);
            r = 0.0;
            [inv invokeWithTarget:c];
            [inv getReturnValue:&r];
            if (r != 3.75) FAIL(11);
        }

        /* mixed FP + GP arguments (double, int) */
        SEL sScale = @selector(scale:by:);
        NSMethodSignature *sigS = [FPCalc instanceMethodSignatureForSelector:
                                       sScale];
        NSInvocation *invS = sigS ? [NSInvocation invocationWithMethodSignature:
                                         sigS] : nil;
        if (!invS) FAIL(12);
        else {
            double x = 2.5, r = 0.0;
            int k = 4;
            [invS setTarget:c];
            [invS setSelector:sScale];
            [invS setArgument:&x atIndex:2];
            [invS setArgument:&k atIndex:3];
            [invS invoke];
            [invS getReturnValue:&r];
            if (r != 10.0) FAIL(13);
        }

        /* float argument and float return */
        SEL sHalf = @selector(halfF:);
        NSMethodSignature *sigF = [FPCalc instanceMethodSignatureForSelector:
                                       sHalf];
        if (!sigF) FAIL(14);
        else {
            if (strcmp([sigF methodReturnType], "f") != 0) FAIL(15);
            if ([sigF methodReturnLength] != 4) FAIL(16);
            if (strcmp([sigF getArgumentTypeAtIndex:2], "f") != 0) FAIL(17);
        }
        NSInvocation *invF = sigF ? [NSInvocation invocationWithMethodSignature:
                                         sigF] : nil;
        if (!invF) FAIL(18);
        else {
            float f = 3.0f, r = 0.0f;
            [invF setTarget:c];
            [invF setSelector:sHalf];
            [invF setArgument:&f atIndex:2];
            [invF invoke];
            [invF getReturnValue:&r];
            if (r != 1.5f) FAIL(19);
        }

        /* HFA argument and return: CGPoint (two doubles in d0/d1) */
        SEL sShift = @selector(shiftPoint:by:);
        NSMethodSignature *sigP = [FPCalc instanceMethodSignatureForSelector:
                                       sShift];
        if (!sigP) FAIL(20);
        else {
            if (strncmp([sigP methodReturnType], "{CGPoint=", 9) != 0)
                FAIL(21);
            if ([sigP methodReturnLength] != 16) FAIL(22);
            if (strncmp([sigP getArgumentTypeAtIndex:2], "{CGPoint=", 9) != 0)
                FAIL(23);
        }
        NSInvocation *invP = sigP ? [NSInvocation invocationWithMethodSignature:
                                         sigP] : nil;
        if (!invP) FAIL(24);
        else {
            CGPoint p = { 3.0, 4.0 }, rp = { 0.0, 0.0 };
            double d = 1.5;
            [invP setTarget:c];
            [invP setSelector:sShift];
            [invP setArgument:&p atIndex:2];
            [invP setArgument:&d atIndex:3];
            [invP invoke];
            [invP getReturnValue:&rp];
            if (rp.x != 4.5 || rp.y != 2.5) FAIL(25);
            CGPoint gp = { 0.0, 0.0 };
            [invP getArgument:&gp atIndex:2];
            if (gp.x != 3.0 || gp.y != 4.0) FAIL(26);
        }

        /* HFA return with four doubles: CGRect (d0..d3) */
        SEL sRect = @selector(makeRectX:y:w:h:);
        NSMethodSignature *sigR = [FPCalc instanceMethodSignatureForSelector:
                                       sRect];
        if (!sigR) FAIL(27);
        else {
            if (strncmp([sigR methodReturnType], "{CGRect=", 8) != 0)
                FAIL(28);
            if ([sigR methodReturnLength] != 32) FAIL(29);
            if ([sigR numberOfArguments] != 6) FAIL(30);
        }
        NSInvocation *invR = sigR ? [NSInvocation invocationWithMethodSignature:
                                         sigR] : nil;
        if (!invR) FAIL(31);
        else {
            double x = 1.0, y = 2.0, w = 3.0, h = 4.0;
            CGRect r = { { 0.0, 0.0 }, { 0.0, 0.0 } };
            [invR setTarget:c];
            [invR setSelector:sRect];
            [invR setArgument:&x atIndex:2];
            [invR setArgument:&y atIndex:3];
            [invR setArgument:&w atIndex:4];
            [invR setArgument:&h atIndex:5];
            [invR invoke];
            [invR getReturnValue:&r];
            if (r.origin.x != 1.0 || r.origin.y != 2.0 ||
                r.size.width != 3.0 || r.size.height != 4.0) FAIL(32);
        }

        /* host target: +[NSNumber numberWithDouble:] with a double argument
         * (guest FP snapshot) and -[NSNumber doubleValue] double return */
        SEL sNumD = @selector(numberWithDouble:);
        NSMethodSignature *sigH =
            [NSMethodSignature signatureWithObjCTypes:"@24@0:8d16"];
        if (!sigH) FAIL(33);
        else {
            if ([sigH numberOfArguments] != 3) FAIL(34);
            if (strcmp([sigH methodReturnType], "@") != 0) FAIL(35);
            if (strcmp([sigH getArgumentTypeAtIndex:2], "d") != 0) FAIL(36);
        }
        NSInvocation *invH = sigH ? [NSInvocation invocationWithMethodSignature:
                                         sigH] : nil;
        if (!invH) FAIL(37);
        else {
            double arg = 2.5;
            [invH setTarget:(id)[NSNumber class]];
            [invH setSelector:sNumD];
            [invH setArgument:&arg atIndex:2];
            [invH invoke];
            void *raw = 0;
            [invH getReturnValue:&raw];
            NSNumber *hn = (__bridge NSNumber *)raw;
            if (!hn) FAIL(38);
            else if ([hn doubleValue] != 2.5) FAIL(39);
            else {
                SEL sDV = @selector(doubleValue);
                NSMethodSignature *sigDV =
                    [NSNumber instanceMethodSignatureForSelector:sDV];
                NSInvocation *invDV =
                    sigDV ? [NSInvocation invocationWithMethodSignature:sigDV]
                          : nil;
                if (!sigDV || !invDV) FAIL(40);
                else {
                    double dv = 0.0;
                    [invDV setTarget:hn];
                    [invDV setSelector:sDV];
                    [invDV invoke];
                    [invDV getReturnValue:&dv];
                    if (dv != 2.5) FAIL(41);
                }
            }
        }
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-invocation-fp\n");
    else
        mb_fail("objc-invocation-fp", fail ? fail : 99);
    return 0;
}
