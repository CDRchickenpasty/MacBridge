/*
 * agent-f-cg-bezier.c — guest test: cubic bezier flattening, closed-path
 * fill, and FillPath consuming the current path.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));

    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-bezier", 1);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);

    CGPoint start = { 2.5, 2.5 };
    CGPoint cp1 = { 4.5, 12.5 };
    CGPoint cp2 = { 8.5, 12.5 };
    CGPoint end = { 10.5, 2.5 };
    CGContextMoveToPoint(ctx, &start);
    CGContextAddCurveToPoint(ctx, &cp1, &cp2, &end);
    CGContextAddLineToPoint(ctx, &start);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);

    /* Inside the arch. */
    af_expect_px("agent-f-cg-bezier", 2, fb, stride, W, H, 6, 6, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-bezier", 3, fb, stride, W, H, 6, 11, 255, 0, 0, 255);
    /* Outside above the apex. */
    af_expect_px("agent-f-cg-bezier", 4, fb, stride, W, H, 6, 5, 0, 0, 0, 0);
    /* Curve-vs-straight-triangle probe: the cubic arch is above the chord
     * line (2.5,2.5)->(6.5,10) at x=4.5, while the triangle is not. */
    af_expect_px("agent-f-cg-bezier", 5, fb, stride, W, H, 4, 8, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-bezier", 6, fb, stride, W, H, 4, 6, 0, 0, 0, 0);
    /* Outside below the closing bottom edge and left of the arch. */
    af_expect_px("agent-f-cg-bezier", 7, fb, stride, W, H, 6, 14, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-bezier", 8, fb, stride, W, H, 1, 4, 0, 0, 0, 0);

    /* FillPath consumed the path: stroking now paints nothing. */
    CGFloat width = 1.0;
    CGContextSetLineWidth(ctx, &width);
    CGContextSetRGBStrokeColor(ctx, &blue);
    CGContextStrokePath(ctx);
    af_expect_count("agent-f-cg-bezier", 9, fb, stride, W, H,
                    0, 0, 255, 255, 0);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-bezier", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
