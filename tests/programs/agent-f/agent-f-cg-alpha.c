/*
 * agent-f-cg-alpha.c — guest test: premultiplied source-over alpha,
 * global alpha, CGColorCreateRGBA + SetFillColorWithColor, and transparent
 * no-op fills.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 8, H = 8;
    const mb_size stride = 32;
    unsigned char fb[8 * 8 * 4];
    af_zero(fb, sizeof(fb));

    CGContextRef ctx = CGContextCreateWithBitmap(8, 8, 32, fb);
    if (!ctx) mb_fail("agent-f-cg-alpha", 1);
    CGRect all = { { 0.0, 0.0 }, { 8.0, 8.0 } };

    CGColorComponents red = { 1.0, 0.0, 0.0, 0.5 };
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    af_expect_count("agent-f-cg-alpha", 2, fb, stride, W, H,
                    128, 0, 0, 128, 64);

    CGColorComponents blue = { 0.0, 0.0, 1.0, 0.5 };
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillRect(ctx, &all);
    af_expect_count("agent-f-cg-alpha", 3, fb, stride, W, H,
                    64, 0, 128, 192, 64);

    CGFloat half = 0.5;
    CGContextSetAlpha(ctx, &half);
    CGColorComponents green = { 0.0, 1.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &green);
    CGContextFillRect(ctx, &all);
    af_expect_count("agent-f-cg-alpha", 4, fb, stride, W, H,
                    32, 128, 64, 224, 64);

    CGFloat one = 1.0;
    CGContextSetAlpha(ctx, &one);
    CGColorComponents yellow = { 1.0, 1.0, 0.0, 0.25 };
    CGColorRef color = CGColorCreateRGBA(&yellow);
    if (!color) mb_fail("agent-f-cg-alpha", 5);
    CGContextSetFillColorWithColor(ctx, color);
    CGContextFillRect(ctx, &all);
    af_expect_px("agent-f-cg-alpha", 6, fb, stride, W, H,
                 0, 0, 88, 160, 48, 232);
    af_expect_count("agent-f-cg-alpha", 7, fb, stride, W, H,
                    88, 160, 48, 232, 64);
    CGColorRelease(color);

    CGColorComponents clear = { 0.0, 0.0, 0.0, 0.0 };
    CGContextSetRGBFillColor(ctx, &clear);
    CGContextFillRect(ctx, &all);
    af_expect_count("agent-f-cg-alpha", 8, fb, stride, W, H,
                    88, 160, 48, 232, 64);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-alpha", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
