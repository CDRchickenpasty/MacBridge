/*
 * agent-f-cg-line.c — guest test: stroked horizontal, vertical and diagonal
 * lines, round caps and path consumption.  Prints "OK agent-f-cg-line fnv=...".
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));

    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-line", 1);

    CGFloat width = 1.0;
    CGContextSetLineWidth(ctx, &width);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGColorComponents green = { 0.0, 1.0, 0.0, 1.0 };
    CGContextSetRGBStrokeColor(ctx, &red);

    CGPoint p0 = { 2.5, 2.5 };
    CGPoint p1 = { 10.5, 2.5 };
    CGContextMoveToPoint(ctx, &p0);
    CGContextAddLineToPoint(ctx, &p1);
    CGContextStrokePath(ctx);
    af_expect_px("agent-f-cg-line", 2, fb, stride, W, H, 2, 13, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-line", 3, fb, stride, W, H, 6, 13, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-line", 4, fb, stride, W, H, 10, 13, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-line", 5, fb, stride, W, H, 1, 13, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-line", 6, fb, stride, W, H, 6, 12, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-line", 7, fb, stride, W, H, 6, 14, 0, 0, 0, 0);
    af_expect_count("agent-f-cg-line", 8, fb, stride, W, H,
                    255, 0, 0, 255, 9);

    CGRect all = { { 0.0, 0.0 }, { 16.0, 16.0 } };
    CGContextClearRect(ctx, &all);
    CGContextSetRGBStrokeColor(ctx, &blue);
    CGPoint a0 = { 3.5, 3.5 };
    CGPoint a1 = { 3.5, 10.5 };
    CGContextMoveToPoint(ctx, &a0);
    CGContextAddLineToPoint(ctx, &a1);
    CGContextStrokePath(ctx);
    af_expect_px("agent-f-cg-line", 9, fb, stride, W, H, 3, 5, 0, 0, 255, 255);
    af_expect_px("agent-f-cg-line", 10, fb, stride, W, H, 3, 8, 0, 0, 255, 255);
    af_expect_px("agent-f-cg-line", 11, fb, stride, W, H, 3, 12, 0, 0, 255, 255);
    af_expect_px("agent-f-cg-line", 12, fb, stride, W, H, 2, 8, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-line", 13, fb, stride, W, H, 4, 8, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-line", 14, fb, stride, W, H, 3, 4, 0, 0, 0, 0);
    af_expect_count("agent-f-cg-line", 15, fb, stride, W, H,
                    0, 0, 255, 255, 8);

    CGContextClearRect(ctx, &all);
    CGContextSetRGBStrokeColor(ctx, &green);
    CGPoint d0 = { 2.5, 2.5 };
    CGPoint d1 = { 10.5, 10.5 };
    CGContextMoveToPoint(ctx, &d0);
    CGContextAddLineToPoint(ctx, &d1);
    CGContextStrokePath(ctx);
    af_expect_px("agent-f-cg-line", 16, fb, stride, W, H, 2, 13, 0, 255, 0, 255);
    af_expect_px("agent-f-cg-line", 17, fb, stride, W, H, 6, 9, 0, 255, 0, 255);
    af_expect_px("agent-f-cg-line", 18, fb, stride, W, H, 10, 5, 0, 255, 0, 255);
    af_expect_px("agent-f-cg-line", 19, fb, stride, W, H, 6, 8, 0, 0, 0, 0);
    af_expect_count("agent-f-cg-line", 20, fb, stride, W, H,
                    0, 255, 0, 255, 9);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-line", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
