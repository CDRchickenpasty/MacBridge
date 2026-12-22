/*
 * agent-f-cg-gradient-linear.c — guest test: linear gradient pixels,
 * before/after option flags, stop interpolation and alpha stops.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 1;
    const mb_size stride = 64;
    unsigned char fb[16 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 1, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-gradient-linear", 1);
    CGColorComponents black = { 0.0, 0.0, 0.0, 1.0 };
    CGColorComponents white = { 1.0, 1.0, 1.0, 1.0 };
    CGColorRef c0 = CGColorCreateRGBA(&black);
    CGColorRef c1 = CGColorCreateRGBA(&white);
    const CGColorRef cols[2] = { c0, c1 };
    const CGFloat locs[2] = { 0.0, 1.0 };
    CGGradientRef grad = CGGradientCreateWithColors(0, cols, locs, 2);
    if (!c0 || !c1 || !grad) mb_fail("agent-f-cg-gradient-linear", 2);
    CGPoint s0 = { 0.0, 0.5 };
    CGPoint e0 = { 16.0, 0.5 };
    CGContextDrawLinearGradient(ctx, grad, &s0, &e0, 0);
    af_expect_px("agent-f-cg-gradient-linear", 3, fb, stride, W, H,
                 0, 0, 8, 8, 8, 255);
    af_expect_px("agent-f-cg-gradient-linear", 4, fb, stride, W, H,
                 7, 0, 120, 120, 120, 255);
    af_expect_px("agent-f-cg-gradient-linear", 5, fb, stride, W, H,
                 8, 0, 135, 135, 135, 255);
    af_expect_px("agent-f-cg-gradient-linear", 6, fb, stride, W, H,
                 15, 0, 247, 247, 247, 255);

    af_zero(fb, sizeof(fb));
    CGPoint s1 = { 4.0, 0.5 };
    CGPoint e1 = { 12.0, 0.5 };
    CGContextDrawLinearGradient(ctx, grad, &s1, &e1, 0);
    af_expect_px("agent-f-cg-gradient-linear", 7, fb, stride, W, H,
                 0, 0, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-gradient-linear", 8, fb, stride, W, H,
                 15, 0, 0, 0, 0, 0);
    af_zero(fb, sizeof(fb));
    CGContextDrawLinearGradient(ctx, grad, &s1, &e1,
                                kCGGradientDrawsBeforeStartLocation |
                                kCGGradientDrawsAfterEndLocation);
    af_expect_px("agent-f-cg-gradient-linear", 9, fb, stride, W, H,
                 0, 0, 0, 0, 0, 255);
    af_expect_px("agent-f-cg-gradient-linear", 10, fb, stride, W, H,
                 15, 0, 255, 255, 255, 255);
    CGGradientRelease(grad);
    CGColorRelease(c0);
    CGColorRelease(c1);
    CGContextRelease(ctx);

    unsigned char one[4];
    af_zero(one, sizeof(one));
    CGContextRef c1x = CGContextCreateWithBitmap(1, 1, 4, one);
    if (!c1x) mb_fail("agent-f-cg-gradient-linear", 11);
    CGColorComponents r0 = { 1.0, 0.0, 0.0, 0.5 };
    CGColorComponents b1 = { 0.0, 0.0, 1.0, 0.5 };
    CGColorRef a0 = CGColorCreateRGBA(&r0);
    CGColorRef a1 = CGColorCreateRGBA(&b1);
    const CGColorRef ac[2] = { a0, a1 };
    CGGradientRef ag = CGGradientCreateWithColors(0, ac, 0, 2);
    if (!a0 || !a1 || !ag) mb_fail("agent-f-cg-gradient-linear", 12);
    CGPoint s2 = { 0.0, 0.5 };
    CGPoint e2 = { 1.0, 0.5 };
    CGContextDrawLinearGradient(c1x, ag, &s2, &e2, 0);
    af_expect_px("agent-f-cg-gradient-linear", 13, one, 4, 1, 1,
                 0, 0, 64, 0, 64, 128);
    CGGradientRelease(ag);
    CGColorRelease(a0);
    CGColorRelease(a1);
    CGContextRelease(c1x);

    af_print_ok_hash("agent-f-cg-gradient-linear", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
