/*
 * agent-f-cg-image.c — guest test: CGImageCreateWithRGBA copies pixels,
 * CGContextDrawImage maps top rows correctly with nearest-neighbor scaling,
 * and premultiplied image alpha blends source-over.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 8, H = 8;
    const mb_size stride = 32;
    unsigned char fb[8 * 8 * 4];
    af_zero(fb, sizeof(fb));

    unsigned char pattern[2 * 2 * 4] = {
        255, 0, 0, 255,     0, 255, 0, 255,
        0, 0, 255, 255,     255, 255, 255, 255
    };
    CGImageRef img = CGImageCreateWithRGBA(2, 2, 8, pattern);
    if (!img) mb_fail("agent-f-cg-image", 1);
    /* The image must own a copy: overwrite the source before drawing. */
    af_zero(pattern, sizeof(pattern));

    CGContextRef ctx = CGContextCreateWithBitmap(8, 8, 32, fb);
    if (!ctx) mb_fail("agent-f-cg-image", 2);
    CGRect dst = { { 2.0, 2.0 }, { 4.0, 4.0 } };
    CGContextDrawImage(ctx, &dst, img);

    af_expect_px("agent-f-cg-image", 3, fb, stride, W, H, 2, 2, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-image", 4, fb, stride, W, H, 5, 2, 0, 255, 0, 255);
    af_expect_px("agent-f-cg-image", 5, fb, stride, W, H, 2, 5, 0, 0, 255, 255);
    af_expect_px("agent-f-cg-image", 6, fb, stride, W, H, 5, 5, 255, 255, 255, 255);
    af_expect_count("agent-f-cg-image", 7, fb, stride, W, H, 255, 0, 0, 255, 4);
    af_expect_count("agent-f-cg-image", 8, fb, stride, W, H, 0, 255, 0, 255, 4);
    af_expect_count("agent-f-cg-image", 9, fb, stride, W, H, 0, 0, 255, 255, 4);
    af_expect_count("agent-f-cg-image", 10, fb, stride, W, H, 255, 255, 255, 255, 4);
    af_expect_px("agent-f-cg-image", 11, fb, stride, W, H, 1, 2, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-image", 12, fb, stride, W, H, 6, 2, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-image", 13, fb, stride, W, H, 2, 1, 0, 0, 0, 0);
    af_expect_px("agent-f-cg-image", 14, fb, stride, W, H, 2, 6, 0, 0, 0, 0);
    CGImageRelease(img);

    /* Premultiplied white at 50% alpha over opaque blue. */
    CGRect all = { { 0.0, 0.0 }, { 8.0, 8.0 } };
    CGContextClearRect(ctx, &all);
    CGColorComponents bg = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &bg);
    CGContextFillRect(ctx, &all);
    unsigned char half_white[4] = { 128, 128, 128, 128 };
    CGImageRef img2 = CGImageCreateWithRGBA(1, 1, 4, half_white);
    if (!img2) mb_fail("agent-f-cg-image", 15);
    CGContextDrawImage(ctx, &all, img2);
    af_expect_px("agent-f-cg-image", 16, fb, stride, W, H,
                 0, 0, 128, 128, 255, 255);
    af_expect_count("agent-f-cg-image", 17, fb, stride, W, H,
                    128, 128, 255, 255, 64);
    CGImageRelease(img2);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-image", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
