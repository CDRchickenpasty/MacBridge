/*
 * agent-f-cg-ctm.c — guest test: translate/scale CTM, GetCTM, inline
 * by-value Concat/Apply math, ConcatCTM and MakeRotation.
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

    CGContextSaveGState(ctx);
    CGFloat tx = 2.0, ty = 0.0;
    CGContextTranslateCTM(ctx, &tx, &ty);
    CGFloat sx = 2.0, sy = 1.0;
    CGContextScaleCTM(ctx, &sx, &sy);
    CGAffineTransform got;
    CGContextGetCTM(ctx, &got);
    if (got.a != 2.0 || got.d != 1.0 || got.tx != 4.0 || got.ty != 0.0 ||
        got.b != 0.0 || got.c != 0.0)
        mb_fail("agent-f-cg-ctm", 2);
    CGRect r = { { 1.0, 1.0 }, { 2.0, 2.0 } };
    CGContextFillRect(ctx, &r);
    af_expect_count("agent-f-cg-ctm", 3, fb, stride, W, H, 255, 0, 0, 255, 8);
    af_expect_px("agent-f-cg-ctm", 4, fb, stride, W, H, 6, 13, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-ctm", 5, fb, stride, W, H, 5, 13, 0, 0, 0, 0);
    CGContextRestoreGState(ctx);
    CGContextGetCTM(ctx, &got);
    if (got.a != 1.0 || got.d != 1.0 || got.tx != 0.0 || got.ty != 0.0)
        mb_fail("agent-f-cg-ctm", 6);

    CGAffineTransform t1 = CGAffineTransformMakeTranslation(3.0, 4.0);
    CGAffineTransform t2 = CGAffineTransformMakeScale(2.0, 2.0);
    CGAffineTransform tc = CGAffineTransformConcatValue(&t1, &t2);
    if (tc.a != 2.0 || tc.d != 2.0 || tc.tx != 6.0 || tc.ty != 8.0 ||
        tc.b != 0.0 || tc.c != 0.0)
        mb_fail("agent-f-cg-ctm", 7);
    CGPoint p = { 1.0, 1.0 };
    CGPoint pr = CGPointApplyAffineTransformValue(&p, &tc);
    if (pr.x != 8.0 || pr.y != 10.0) mb_fail("agent-f-cg-ctm", 8);
    CGRect rr = { { 1.0, 1.0 }, { 2.0, 2.0 } };
    CGRect rb = CGRectApplyAffineTransformValue(&rr, &tc);
    if (rb.origin.x != 8.0 || rb.origin.y != 10.0 || rb.size.width != 4.0 ||
        rb.size.height != 4.0)
        mb_fail("agent-f-cg-ctm", 9);

    /* Apply the concatenated transform to the context; the inline
     * by-value struct is passed by pointer as the pointer-form ABI. */
    CGContextConcatCTM(ctx, &tc);
    CGRect unit = { { 0.0, 0.0 }, { 1.0, 1.0 } };
    CGContextFillRect(ctx, &unit);
    af_expect_count("agent-f-cg-ctm", 10, fb, stride, W, H, 255, 0, 0, 255, 8);
    af_expect_px("agent-f-cg-ctm", 11, fb, stride, W, H, 6, 7, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-ctm", 12, fb, stride, W, H, 5, 7, 0, 0, 0, 0);
    CGContextRestoreGState(ctx);

    CGFloat zero = 0.0;
    CGAffineTransform rot;
    CGAffineTransformMakeRotation(&zero, &rot);
    if (rot.a != 1.0 || rot.d != 1.0 || rot.b != 0.0 || rot.c != 0.0 ||
        rot.tx != 0.0 || rot.ty != 0.0)
        mb_fail("agent-f-cg-ctm", 13);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-ctm", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
