/*
 * agent-f-cg-ctm.c — guest test: translate/scale CTM, GetCTM,
 * save/restore, inline by-value Concat/Apply math, ConcatCTM and
 * MakeRotation.  Values are verified through pixels (no double field
 * comparisons, so no vectorized FP compare instructions are required).
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-ctm", 1);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGRect all = { { 0.0, 0.0 }, { 16.0, 16.0 } };

    CGContextSaveGState(ctx);
    CGFloat tx = 2.0, ty = 0.0;
    CGContextTranslateCTM(ctx, &tx, &ty);
    CGFloat sx = 2.0, sy = 1.0;
    CGContextScaleCTM(ctx, &sx, &sy);
    CGAffineTransform got;
    CGContextGetCTM(ctx, &got);
    CGRect r = { { 1.0, 1.0 }, { 2.0, 2.0 } };
    CGContextFillRect(ctx, &r);
    af_expect_count("agent-f-cg-ctm", 2, fb, stride, W, H, 255, 0, 0, 255, 8);
    af_expect_px("agent-f-cg-ctm", 3, fb, stride, W, H, 6, 13, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-ctm", 4, fb, stride, W, H, 5, 13, 0, 0, 0, 0);
    CGContextRestoreGState(ctx);

    /* Restored state: identity CTM and opaque red fill. */
    CGContextClearRect(ctx, &all);
    CGRect unit = { { 0.0, 0.0 }, { 1.0, 1.0 } };
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-ctm", 5, fb, stride, W, H, 255, 0, 0, 255, 1);
    af_expect_px("agent-f-cg-ctm", 6, fb, stride, W, H, 0, 15, 255, 0, 0, 255);

    /* Inline by-value concat: T(3,4) then S(2,2) maps (x,y) to
     * (2x+6, 2y+8); apply to p=(1,1) gives q=(8,10). */
    CGContextClearRect(ctx, &all);
    CGAffineTransform t1 = CGAffineTransformMakeTranslation(3.0, 4.0);
    CGAffineTransform t2 = CGAffineTransformMakeScale(2.0, 2.0);
    CGAffineTransform tc = CGAffineTransformConcatValue(&t1, &t2);
    CGPoint p = { 1.0, 1.0 };
    CGPoint q = CGPointApplyAffineTransformValue(&p, &tc);
    CGRect qrect = { { q.x, q.y }, { 1.0, 1.0 } };
    CGContextFillRect(ctx, &qrect);
    af_expect_count("agent-f-cg-ctm", 7, fb, stride, W, H, 255, 0, 0, 255, 1);
    af_expect_px("agent-f-cg-ctm", 8, fb, stride, W, H, 8, 5, 255, 0, 0, 255);

    CGContextClearRect(ctx, &all);
    CGContextSaveGState(ctx);
    CGContextConcatCTM(ctx, &tc);
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-ctm", 9, fb, stride, W, H, 255, 0, 0, 255, 4);
    af_expect_px("agent-f-cg-ctm", 10, fb, stride, W, H, 6, 7, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-ctm", 11, fb, stride, W, H, 5, 7, 0, 0, 0, 0);
    CGContextRestoreGState(ctx);

    CGContextClearRect(ctx, &all);
    CGRect rr = { { 1.0, 1.0 }, { 2.0, 2.0 } };
    CGRect rb = CGRectApplyAffineTransformValue(&rr, &tc);
    CGContextFillRect(ctx, &rb);
    af_expect_count("agent-f-cg-ctm", 12, fb, stride, W, H, 255, 0, 0, 255, 16);
    af_expect_px("agent-f-cg-ctm", 13, fb, stride, W, H, 8, 2, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-ctm", 14, fb, stride, W, H, 7, 2, 0, 0, 0, 0);

    CGContextClearRect(ctx, &all);
    CGFloat zero = 0.0;
    CGAffineTransform rot;
    CGAffineTransformMakeRotation(&zero, &rot);
    CGContextSaveGState(ctx);
    CGContextConcatCTM(ctx, &rot);
    CGRect top = { { 12.0, 12.0 }, { 2.0, 2.0 } };
    CGContextFillRect(ctx, &top);
    af_expect_count("agent-f-cg-ctm", 15, fb, stride, W, H, 255, 0, 0, 255, 4);
    af_expect_px("agent-f-cg-ctm", 16, fb, stride, W, H, 12, 2, 255, 0, 0, 255);
    CGContextRestoreGState(ctx);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-ctm", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
