/*
 * agent-f-cg-shadow.c — guest test: CGContextSetShadow /
 * SetShadowWithColor hard-offset shadows, default 1/3 alpha, separable
 * box blur approximation, save/restore and clipping.
 * Prints "OK agent-f-cg-shadow fnv=<hash>".
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

static unsigned int count_nonzero_alpha(const unsigned char *fb,
                                        mb_size stride, int w, int h) {
    unsigned int count = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (fb[(mb_size)y * stride + (mb_size)x * 4 + 3] != 0) count++;
    return count;
}

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-shadow", 1);
    CGColorComponents red = { 1, 0, 0, 1 };
    CGColorComponents half = { 0, 0, 0, 0.5 };
    CGColorRef shadow = CGColorCreateRGBA(&half);
    if (!shadow) mb_fail("agent-f-cg-shadow", 2);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextSetShadowWithColor(ctx, &(CGSize){ 3, 2 }, &(CGFloat){ 0 },
                                shadow);
    CGContextFillRect(ctx, &(CGRect){ { 4, 4 }, { 6, 6 } });
    af_expect_px("agent-f-cg-shadow", 3, fb, stride, W, H,
                 4, 6, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-shadow", 4, fb, stride, W, H,
                 9, 11, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-shadow", 5, fb, stride, W, H,
                 11, 7, 0, 0, 0, 128);
    af_expect_count("agent-f-cg-shadow", 6, fb, stride, W, H,
                    0, 0, 0, 128, 24);
    af_expect_px("agent-f-cg-shadow", 7, fb, stride, W, H,
                 11, 11, 0, 0, 0, 0);
    CGContextRelease(ctx);

    /* Default CGContextSetShadow: black alpha 1/3, offset (2,0). */
    unsigned char fb2[8 * 8 * 4];
    af_zero(fb2, sizeof(fb2));
    CGContextRef ctx2 = CGContextCreateWithBitmap(8, 8, 32, fb2);
    if (!ctx2) mb_fail("agent-f-cg-shadow", 8);
    CGContextSetRGBFillColor(ctx2, &red);
    CGContextSetShadow(ctx2, &(CGSize){ 2, 0 }, &(CGFloat){ 0 });
    CGContextFillRect(ctx2, &(CGRect){ { 1, 1 }, { 2, 2 } });
    af_expect_px("agent-f-cg-shadow", 9, fb2, 32, 8, 8,
                 3, 5, 0, 0, 0, 85);
    af_expect_count("agent-f-cg-shadow", 10, fb2, 32, 8, 8,
                    0, 0, 0, 85, 4);
    af_expect_px("agent-f-cg-shadow", 11, fb2, 32, 8, 8,
                 1, 5, 255, 0, 0, 255);
    CGContextRelease(ctx2);

    /* Box blur: 1px content, blur 2 -> 5x5 block of 1/25 alpha. */
    unsigned char fb3[9 * 9 * 4];
    af_zero(fb3, sizeof(fb3));
    CGContextRef ctx3 = CGContextCreateWithBitmap(9, 9, 36, fb3);
    if (!ctx3) mb_fail("agent-f-cg-shadow", 12);
    CGColorComponents opaque = { 0, 0, 0, 1 };
    CGColorRef blk = CGColorCreateRGBA(&opaque);
    if (!blk) mb_fail("agent-f-cg-shadow", 13);
    CGContextSetRGBFillColor(ctx3, &red);
    CGContextSetShadowWithColor(ctx3, &(CGSize){ 0, 0 }, &(CGFloat){ 2 }, blk);
    CGContextFillRect(ctx3, &(CGRect){ { 4, 4 }, { 1, 1 } });
    af_expect_px("agent-f-cg-shadow", 14, fb3, 36, 9, 9,
                 4, 4, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-shadow", 15, fb3, 36, 9, 9,
                 2, 2, 0, 0, 0, 10);
    af_expect_px("agent-f-cg-shadow", 16, fb3, 36, 9, 9,
                 6, 6, 0, 0, 0, 10);
    af_expect_count("agent-f-cg-shadow", 17, fb3, 36, 9, 9,
                    0, 0, 0, 10, 24);
    af_expect_px("agent-f-cg-shadow", 18, fb3, 36, 9, 9,
                 1, 4, 0, 0, 0, 0);
    CGColorRelease(blk);
    CGContextRelease(ctx3);

    /* Save/restore shadow state; FillPath shadows too. */
    for (mb_size i = 0; i < sizeof(fb); i++) fb[i] = 0;
    ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-shadow", 19);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextSaveGState(ctx);
    CGContextSetShadowWithColor(ctx, &(CGSize){ 4, 0 }, &(CGFloat){ 0 },
                                shadow);
    CGContextRestoreGState(ctx);
    CGContextFillRect(ctx, &(CGRect){ { 2, 2 }, { 2, 2 } });
    af_expect_count("agent-f-cg-shadow", 20, fb, stride, W, H,
                    255, 0, 0, 255, 4);
    if (count_nonzero_alpha(fb, stride, W, H) != 4)
        mb_fail("agent-f-cg-shadow", 21);
    CGContextSetShadowWithColor(ctx, &(CGSize){ 2, 0 }, &(CGFloat){ 0 },
                                shadow);
    CGContextAddRect(ctx, &(CGRect){ { 8, 8 }, { 2, 2 } });
    CGContextFillPath(ctx);
    af_expect_px("agent-f-cg-shadow", 22, fb, stride, W, H,
                 10, 6, 0, 0, 0, 128);
    CGContextRelease(ctx);

    /* Shadow is clipped by the current clip when composited. */
    unsigned char fb4[10 * 8 * 4];
    af_zero(fb4, sizeof(fb4));
    CGContextRef ctx4 = CGContextCreateWithBitmap(10, 8, 40, fb4);
    if (!ctx4) mb_fail("agent-f-cg-shadow", 23);
    CGContextSetRGBFillColor(ctx4, &red);
    CGContextClipToRect(ctx4, &(CGRect){ { 0, 0 }, { 6, 8 } });
    CGContextSetShadowWithColor(ctx4, &(CGSize){ 2, 0 }, &(CGFloat){ 0 },
                                shadow);
    CGContextFillRect(ctx4, &(CGRect){ { 3, 1 }, { 2, 2 } });
    af_expect_px("agent-f-cg-shadow", 24, fb4, 40, 10, 8,
                 3, 5, 255, 0, 0, 255);
    af_expect_px("agent-f-cg-shadow", 25, fb4, 40, 10, 8,
                 5, 5, 0, 0, 0, 128);
    af_expect_px("agent-f-cg-shadow", 26, fb4, 40, 10, 8,
                 6, 5, 0, 0, 0, 0);
    CGContextRelease(ctx4);
    CGColorRelease(shadow);

    /* Final deterministic mark for the hash. */
    for (mb_size i = 0; i < sizeof(fb); i++) fb[i] = 0;
    ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) mb_fail("agent-f-cg-shadow", 27);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &(CGRect){ { 0, 0 }, { 1, 1 } });
    af_expect_px("agent-f-cg-shadow", 28, fb, stride, W, H,
                 0, 15, 255, 0, 0, 255);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-shadow", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
