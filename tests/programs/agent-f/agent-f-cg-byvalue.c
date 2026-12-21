/*
 * agent-f-cg-byvalue.c — guest test: by-value CGAffineTransform/CGPoint/
 * CGRect inline helpers evaluated in the caller, then the pointer-form
 * context entry point.  The by-value structs stay in guest registers.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));

    CGAffineTransform ident = CGAffineTransformIdentityValue();
    if (ident.a != 1.0 || ident.d != 1.0 || ident.b != 0.0 ||
        ident.c != 0.0 || ident.tx != 0.0 || ident.ty != 0.0)
        mb_fail("agent-f-cg-byvalue", 1);
    CGAffineTransform t1 = CGAffineTransformMakeTranslation(2.0, 3.0);
    CGAffineTransform t2 = CGAffineTransformMakeScale(2.0, 2.0);
    CGAffineTransform tc = CGAffineTransformConcatValue(&t1, &t2);
    if (tc.a != 2.0 || tc.d != 2.0 || tc.tx != 4.0 || tc.ty != 6.0 ||
        tc.b != 0.0 || tc.c != 0.0)
        mb_fail("agent-f-cg-byvalue", 2);
    CGPoint p = { 1.0, 1.0 };
    CGPoint q = CGPointApplyAffineTransformValue(&p, &tc);
    if (q.x != 6.0 || q.y != 8.0) mb_fail("agent-f-cg-byvalue", 3);
    CGRect r = { { 1.0, 1.0 }, { 2.0, 2.0 } };
    CGRect rb = CGRectApplyAffineTransformValue(&r, &tc);
    if (rb.origin.x != 6.0 || rb.origin.y != 8.0 || rb.size.width != 4.0 ||
        rb.size.height != 4.0)
        mb_fail("agent-f-cg-byvalue", 4);
    CGAffineTransform make = CGAffineTransformMake(3.0, 0.0, 0.0, 4.0,
                                                    5.0, 6.0);
    if (make.a != 3.0 || make.d != 4.0 || make.tx != 5.0 || make.ty != 6.0)
        mb_fail("agent-f-cg-byvalue", 5);

    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-byvalue", 6);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGContextConcatCTM(ctx, &tc);
    CGRect unit = { { 0.0, 0.0 }, { 1.0, 1.0 } };
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-byvalue", 7, fb, stride, W, H,
                    255, 0, 0, 255, 4);
    af_expect_px("agent-f-cg-byvalue", 8, fb, stride, W, H,
                 4, 8, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-byvalue", 9, fb, stride, W, H,
                 3, 8, 0, 0, 0, 0);
    CGFloat zero = 0.0;
    CGAffineTransform rot;
    CGAffineTransformMakeRotation(&zero, &rot);
    if (rot.a != 1.0 || rot.d != 1.0 || rot.b != 0.0 || rot.c != 0.0)
        mb_fail("agent-f-cg-byvalue", 10);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-byvalue", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
