/*
 * agent-f-cg-dash.c — guest test: butt/square caps, miter/bevel joins,
 * dash lengths and dash phase.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 32, H = 32;
    const mb_size stride = 128;
    unsigned char fb[32 * 32 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(32, 32, 128, fb);
    if (!ctx) mb_fail("agent-f-cg-dash", 1);
    CGColorComponents black = { 0.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBStrokeColor(ctx, &black);
    CGFloat w2 = 2.0;
    CGContextSetLineWidth(ctx, &w2);
    CGContextSetLineCap(ctx, kCGLineCapButt);
    CGPoint a = { 4.0, 10.0 };
    CGPoint b = { 20.0, 10.0 };
    CGContextMoveToPoint(ctx, &a);
    CGContextAddLineToPoint(ctx, &b);
    CGContextStrokePath(ctx);
    af_expect_count("agent-f-cg-dash", 2, fb, stride, W, H, 0, 0, 0, 255, 32);
    af_expect_px("agent-f-cg-dash", 3, fb, stride, W, H, 3, 21, 0, 0, 0, 0);

    CGRect all = { { 0.0, 0.0 }, { 32.0, 32.0 } };
    CGContextClearRect(ctx, &all);
    CGContextSetLineCap(ctx, kCGLineCapSquare);
    CGContextMoveToPoint(ctx, &a);
    CGContextAddLineToPoint(ctx, &b);
    CGContextStrokePath(ctx);
    af_expect_count("agent-f-cg-dash", 4, fb, stride, W, H, 0, 0, 0, 255, 36);
    af_expect_px("agent-f-cg-dash", 5, fb, stride, W, H, 20, 21, 0, 0, 0, 255);

    CGContextClearRect(ctx, &all);
    CGContextSetLineCap(ctx, kCGLineCapButt);
    CGContextSetLineJoin(ctx, kCGLineJoinMiter);
    CGPoint c1 = { 4.0, 10.0 };
    CGPoint c2 = { 12.0, 10.0 };
    CGPoint c3 = { 12.0, 20.0 };
    CGContextMoveToPoint(ctx, &c1);
    CGContextAddLineToPoint(ctx, &c2);
    CGContextAddLineToPoint(ctx, &c3);
    CGContextStrokePath(ctx);
    af_expect_px("agent-f-cg-dash", 6, fb, stride, W, H, 12, 22, 0, 0, 0, 255);

    CGContextClearRect(ctx, &all);
    CGContextSetLineJoin(ctx, kCGLineJoinBevel);
    CGContextMoveToPoint(ctx, &c1);
    CGContextAddLineToPoint(ctx, &c2);
    CGContextAddLineToPoint(ctx, &c3);
    CGContextStrokePath(ctx);
    af_expect_px("agent-f-cg-dash", 7, fb, stride, W, H, 12, 22, 0, 0, 0, 0);

    CGContextClearRect(ctx, &all);
    CGFloat w1 = 1.0;
    CGContextSetLineWidth(ctx, &w1);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGFloat dashes[2] = { 4.0, 4.0 };
    CGFloat phase = 0.0;
    CGContextSetLineDash(ctx, &phase, dashes, 2);
    CGPoint d0 = { 0.0, 10.5 };
    CGPoint d1 = { 32.0, 10.5 };
    CGContextMoveToPoint(ctx, &d0);
    CGContextAddLineToPoint(ctx, &d1);
    CGContextStrokePath(ctx);
    af_expect_count("agent-f-cg-dash", 8, fb, stride, W, H, 0, 0, 0, 255, 16);
    af_expect_px("agent-f-cg-dash", 9, fb, stride, W, H, 0, 21, 0, 0, 0, 255);
    af_expect_px("agent-f-cg-dash", 10, fb, stride, W, H, 4, 21, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-dash", 11, fb, stride, W, H, 8, 21, 0, 0, 0, 255);

    CGContextClearRect(ctx, &all);
    phase = 2.0;
    CGContextSetLineDash(ctx, &phase, dashes, 2);
    CGContextMoveToPoint(ctx, &d0);
    CGContextAddLineToPoint(ctx, &d1);
    CGContextStrokePath(ctx);
    af_expect_px("agent-f-cg-dash", 12, fb, stride, W, H, 0, 21, 0, 0, 0, 255);
    af_expect_px("agent-f-cg-dash", 13, fb, stride, W, H, 2, 21, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-dash", 14, fb, stride, W, H, 6, 21, 0, 0, 0, 255);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-dash", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
