/*
 * agent-f-cg-fill-stroke.c — guest test: non-zero path fill with an
 * opposite-winding hole, open polyline stroke with round join/caps, and
 * path consumption by StrokePath/FillPath.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));

    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-fill-stroke", 1);

    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGColorComponents green = { 0.0, 1.0, 0.0, 1.0 };
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);

    CGPoint o0 = { 2.0, 2.0 };
    CGPoint o1 = { 10.0, 2.0 };
    CGPoint o2 = { 10.0, 10.0 };
    CGPoint o3 = { 2.0, 10.0 };
    CGContextMoveToPoint(ctx, &o0);
    CGContextAddLineToPoint(ctx, &o1);
    CGContextAddLineToPoint(ctx, &o2);
    CGContextAddLineToPoint(ctx, &o3);
    CGContextClosePath(ctx);

    /* Reversed inner square cuts a non-zero-winding hole. */
    CGPoint h0 = { 5.0, 5.0 };
    CGPoint h1 = { 5.0, 8.0 };
    CGPoint h2 = { 8.0, 8.0 };
    CGPoint h3 = { 8.0, 5.0 };
    CGContextMoveToPoint(ctx, &h0);
    CGContextAddLineToPoint(ctx, &h1);
    CGContextAddLineToPoint(ctx, &h2);
    CGContextAddLineToPoint(ctx, &h3);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);

    af_expect_px("agent-f-cg-fill-stroke", 2, fb, stride, W, H,
                 3, 12, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-fill-stroke", 3, fb, stride, W, H,
                 3, 7, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-fill-stroke", 4, fb, stride, W, H,
                 8, 9, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-fill-stroke", 5, fb, stride, W, H,
                 6, 9, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-fill-stroke", 6, fb, stride, W, H,
                 5, 8, 0, 0, 0, 0);
    af_expect_count("agent-f-cg-fill-stroke", 7, fb, stride, W, H,
                    255, 0, 0, 255, 55);

    CGRect all = { { 0.0, 0.0 }, { 16.0, 16.0 } };
    CGContextClearRect(ctx, &all);
    CGFloat width = 1.0;
    CGContextSetLineWidth(ctx, &width);
    CGContextSetRGBStrokeColor(ctx, &green);

    CGPoint s0 = { 2.5, 2.5 };
    CGPoint s1 = { 10.5, 2.5 };
    CGPoint s2 = { 10.5, 6.5 };
    CGContextMoveToPoint(ctx, &s0);
    CGContextAddLineToPoint(ctx, &s1);
    CGContextAddLineToPoint(ctx, &s2);
    CGContextStrokePath(ctx);

    af_expect_px("agent-f-cg-fill-stroke", 8, fb, stride, W, H,
                 2, 13, 0, 255, 0, 255);
    af_expect_px("agent-f-cg-fill-stroke", 9, fb, stride, W, H,
                 10, 13, 0, 255, 0, 255);
    af_expect_px("agent-f-cg-fill-stroke", 10, fb, stride, W, H,
                 10, 9, 0, 255, 0, 255);
    af_expect_px("agent-f-cg-fill-stroke", 11, fb, stride, W, H,
                 10, 8, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-fill-stroke", 12, fb, stride, W, H,
                 6, 12, 0, 0, 0, 0);
    af_expect_count("agent-f-cg-fill-stroke", 13, fb, stride, W, H,
                    0, 255, 0, 255, 13);

    /* StrokePath consumed the path: FillPath draws nothing. */
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillPath(ctx);
    af_expect_count("agent-f-cg-fill-stroke", 14, fb, stride, W, H,
                    0, 0, 255, 255, 0);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-fill-stroke", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
