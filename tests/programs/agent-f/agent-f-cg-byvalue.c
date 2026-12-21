/*
 * agent-f-cg-byvalue.c — guest test: by-value CGAffineTransform/CGPoint/
 * CGRect inline helpers evaluated in the caller, then the pointer-form
 * context entry point.  Verified through pixels; no double comparisons.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-byvalue", 1);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGRect all = { { 0.0, 0.0 }, { 16.0, 16.0 } };
    CGRect unit = { { 0.0, 0.0 }, { 1.0, 1.0 } };

    /* Identity concat leaves the CTM unchanged (bottom-left pixel). */
    CGAffineTransform ident = CGAffineTransformIdentityValue();
    CGContextConcatCTM(ctx, &ident);
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-byvalue", 2, fb, stride, W, H,
                    255, 0, 0, 255, 1);
    af_expect_px("agent-f-cg-byvalue", 3, fb, stride, W, H,
                 0, 15, 255, 0, 0, 255);

    /* T(2,3) then S(2,2): (x,y) -> (2x+4, 2y+6). */
    CGContextClearRect(ctx, &all);
    CGAffineTransform t1 = CGAffineTransformMakeTranslation(2.0, 3.0);
    CGAffineTransform t2 = CGAffineTransformMakeScale(2.0, 2.0);
    CGAffineTransform tc = CGAffineTransformConcatValue(&t1, &t2);
    CGContextSaveGState(ctx);
    CGContextConcatCTM(ctx, &tc);
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-byvalue", 4, fb, stride, W, H,
                    255, 0, 0, 255, 4);
    af_expect_px("agent-f-cg-byvalue", 5, fb, stride, W, H,
                 4, 8, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-byvalue", 6, fb, stride, W, H,
                 3, 8, 0, 0, 0, 0);
    CGContextRestoreGState(ctx);

    /* Make helper: (3,4) scale + (5,6) translation -> 3x4 at x 5..8. */
    CGContextClearRect(ctx, &all);
    CGAffineTransform make = CGAffineTransformMake(3.0, 0.0, 0.0, 4.0,
                                                    5.0, 6.0);
    CGContextSaveGState(ctx);
    CGContextConcatCTM(ctx, &make);
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-byvalue", 12, fb, stride, W, H,
                    255, 0, 0, 255, 12);
    af_expect_px("agent-f-cg-byvalue", 13, fb, stride, W, H,
                 5, 6, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-byvalue", 14, fb, stride, W, H,
                 4, 6, 0, 0, 0, 0);
    CGContextRestoreGState(ctx);

    /* Rotation helper at angle 0 is identity. */
    CGContextClearRect(ctx, &all);
    CGFloat zero = 0.0;
    CGAffineTransform rot;
    CGAffineTransformMakeRotation(&zero, &rot);
    CGContextSaveGState(ctx);
    CGContextConcatCTM(ctx, &rot);
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-byvalue", 15, fb, stride, W, H,
                    255, 0, 0, 255, 1);
    af_expect_px("agent-f-cg-byvalue", 16, fb, stride, W, H,
                 0, 15, 255, 0, 0, 255);
    CGContextRestoreGState(ctx);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-byvalue", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
