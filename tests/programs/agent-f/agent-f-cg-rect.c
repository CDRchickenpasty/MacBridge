/*
 * agent-f-cg-rect.c — guest test: CGContext fill/clear rectangles, getters
 * and invalid-context checks.  Prints "OK agent-f-cg-rect fnv=<hash>".
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));

    if (CGContextCreateWithBitmap(16, 16, 63, fb) != 0)
        mb_fail("agent-f-cg-rect", 1);
    if (CGContextCreateWithBitmap(16, 16, 64, 0) != 0)
        mb_fail("agent-f-cg-rect", 2);
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-rect", 3);
    if (CGContextGetWidth(ctx) != (size_t)W ||
        CGContextGetHeight(ctx) != (size_t)H ||
        CGContextGetBytesPerRow(ctx) != stride ||
        CGContextGetPixels(ctx) != fb)
        mb_fail("agent-f-cg-rect", 4);

    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGRect r = { { 2.0, 3.0 }, { 4.0, 5.0 } };
    CGContextFillRect(ctx, &r);

    af_expect_px("agent-f-cg-rect", 5, fb, stride, W, H, 2, 8, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-rect", 6, fb, stride, W, H, 5, 12, 255, 0, 0, 255);
    af_expect_count("agent-f-cg-rect", 7, fb, stride, W, H,
                    255, 0, 0, 255, 20);
    af_expect_px("agent-f-cg-rect", 8, fb, stride, W, H, 2, 7, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-rect", 9, fb, stride, W, H, 6, 8, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-rect", 10, fb, stride, W, H, 1, 8, 0, 0, 0, 0);

    CGContextClearRect(ctx, &r);
    af_expect_count("agent-f-cg-rect", 11, fb, stride, W, H,
                    0, 0, 0, 0, 256);

    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);
    CGRect r2 = { { 10.0, 10.0 }, { 2.0, 2.0 } };
    CGContextFillRect(ctx, &r2);
    af_expect_px("agent-f-cg-rect", 12, fb, stride, W, H, 10, 4, 0, 0, 255, 255);
    af_expect_px("agent-f-cg-rect", 13, fb, stride, W, H, 11, 5, 0, 0, 255, 255);
    af_expect_count("agent-f-cg-rect", 14, fb, stride, W, H,
                    0, 0, 255, 255, 4);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-rect", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
