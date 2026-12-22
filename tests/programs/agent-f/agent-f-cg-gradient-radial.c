/*
 * agent-f-cg-gradient-radial.c — guest test: coaxial two-circle radial
 * gradient values, before/after option flags and radius clamping.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 8, H = 8;
    const mb_size stride = 32;
    unsigned char fb[8 * 8 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(8, 8, 32, fb);
    if (!ctx) mb_fail("agent-f-cg-gradient-radial", 1);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGColorRef rc0 = CGColorCreateRGBA(&red);
    CGColorRef rc1 = CGColorCreateRGBA(&blue);
    const CGColorRef cols[2] = { rc0, rc1 };
    CGGradientRef grad = CGGradientCreateWithColors(0, cols, 0, 2);
    if (!rc0 || !rc1 || !grad) mb_fail("agent-f-cg-gradient-radial", 2);
    CGPoint center = { 4.0, 4.0 };
    CGFloat r0 = 0.0;
    CGFloat r1 = 4.0;
    mb_cg_radial_gradient_t params;
    params.start_center = &center;
    params.start_radius = &r0;
    params.end_center = &center;
    params.end_radius = &r1;
    CGContextDrawRadialGradient(ctx, grad, &params, 0);
    af_expect_px("agent-f-cg-gradient-radial", 3, fb, stride, W, H,
                 4, 3, 210, 0, 45, 255);
    af_expect_px("agent-f-cg-gradient-radial", 4, fb, stride, W, H,
                 7, 7, 0, 0, 0, 0);
    af_zero(fb, sizeof(fb));
    CGContextDrawRadialGradient(ctx, grad, &params,
                                kCGGradientDrawsAfterEndLocation);
    af_expect_px("agent-f-cg-gradient-radial", 5, fb, stride, W, H,
                 7, 7, 0, 0, 255, 255);
    af_zero(fb, sizeof(fb));
    r0 = 2.0;
    CGContextDrawRadialGradient(ctx, grad, &params, 0);
    af_expect_px("agent-f-cg-gradient-radial", 6, fb, stride, W, H,
                 4, 3, 0, 0, 0, 0);
    af_zero(fb, sizeof(fb));
    CGContextDrawRadialGradient(ctx, grad, &params,
                                kCGGradientDrawsBeforeStartLocation);
    af_expect_px("agent-f-cg-gradient-radial", 7, fb, stride, W, H,
                 4, 3, 255, 0, 0, 255);
    r0 = -3.0;
    af_zero(fb, sizeof(fb));
    CGContextDrawRadialGradient(ctx, grad, &params,
                                kCGGradientDrawsBeforeStartLocation |
                                kCGGradientDrawsAfterEndLocation);
    af_expect_px("agent-f-cg-gradient-radial", 8, fb, stride, W, H,
                 4, 3, 210, 0, 45, 255);
    CGGradientRelease(grad);
    CGColorRelease(rc0);
    CGColorRelease(rc1);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-gradient-radial", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
