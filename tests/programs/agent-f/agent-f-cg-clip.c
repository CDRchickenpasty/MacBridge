/*
 * agent-f-cg-clip.c — guest test: clip rect, save/restore clip, clip path
 * (antialiased, consumed) and ClipToRect path preservation.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-clip", 1);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGColorComponents green = { 0.0, 1.0, 0.0, 1.0 };
    CGRect all = { { 0.0, 0.0 }, { 16.0, 16.0 } };
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    CGContextSaveGState(ctx);
    CGRect clip = { { 4.0, 4.0 }, { 8.0, 8.0 } };
    CGContextClipToRect(ctx, &clip);
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillRect(ctx, &all);
    af_expect_count("agent-f-cg-clip", 2, fb, stride, W, H, 0, 0, 255, 255, 64);
    af_expect_px("agent-f-cg-clip", 3, fb, stride, W, H, 3, 4, 255, 0, 0, 255);
    CGContextRestoreGState(ctx);
    CGContextSetRGBFillColor(ctx, &green);
    CGRect corner = { { 0.0, 0.0 }, { 4.0, 4.0 } };
    CGContextFillRect(ctx, &corner);
    af_expect_count("agent-f-cg-clip", 4, fb, stride, W, H, 0, 255, 0, 255, 16);

    CGContextClearRect(ctx, &all);
    CGPoint p0 = { 0.0, 0.0 };
    CGPoint p1 = { 16.0, 0.0 };
    CGPoint p2 = { 0.0, 16.0 };
    CGContextMoveToPoint(ctx, &p0);
    CGContextAddLineToPoint(ctx, &p1);
    CGContextAddLineToPoint(ctx, &p2);
    CGContextClosePath(ctx);
    CGContextClip(ctx);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    af_expect_px("agent-f-cg-clip", 5, fb, stride, W, H, 0, 15, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-clip", 6, fb, stride, W, H, 15, 0, 0, 0, 0, 0);
    CGContextSetRGBFillColor(ctx, &green);
    CGContextFillPath(ctx);
    af_expect_px("agent-f-cg-clip", 7, fb, stride, W, H, 0, 15, 255, 0, 0, 255);

    /* ClipToRect does not modify the current path. */
    CGContextClearRect(ctx, &all);
    CGPoint r0 = { 2.0, 2.0 };
    CGPoint r1 = { 6.0, 2.0 };
    CGPoint r2 = { 6.0, 6.0 };
    CGPoint r3 = { 2.0, 6.0 };
    CGContextBeginPath(ctx);
    CGContextMoveToPoint(ctx, &r0);
    CGContextAddLineToPoint(ctx, &r1);
    CGContextAddLineToPoint(ctx, &r2);
    CGContextAddLineToPoint(ctx, &r3);
    CGContextClosePath(ctx);
    CGRect clip2 = { { 4.0, 4.0 }, { 8.0, 8.0 } };
    CGContextClipToRect(ctx, &clip2);
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillPath(ctx);
    af_expect_count("agent-f-cg-clip", 8, fb, stride, W, H, 0, 0, 255, 255, 4);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-clip", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
