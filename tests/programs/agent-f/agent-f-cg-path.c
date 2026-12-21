/*
 * agent-f-cg-path.c — guest test: offscreen CGBitmapContextCreate
 * (+snapshot), retained CGPath/AddPath/bbox, blend modes, gray color and
 * save/restore state.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

int main(void) {
    const int W = 16, H = 16;
    const mb_size stride = 64;
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));

    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    if (!rgb) mb_fail("agent-f-cg-path", 1);
    CGContextRef ctx = CGBitmapContextCreate(0, 16, 16, 8, 0, rgb, 1);
    CGColorSpaceRelease(rgb);
    if (!ctx) mb_fail("agent-f-cg-path", 2);
    if (CGContextGetPixels(ctx) == 0 || CGContextGetWidth(ctx) != 16 ||
        CGContextGetHeight(ctx) != 16 || CGContextGetBytesPerRow(ctx) != 64)
        mb_fail("agent-f-cg-path", 3);
    af_expect_count("agent-f-cg-path", 4, fb, stride, W, H, 0, 0, 0, 0, 256);
    if (CGBitmapContextCreate(0, 16, 16, 16, 0, 0, 1) != 0)
        mb_fail("agent-f-cg-path", 5);
    if (mb_cg_last_error()[0] == 0) mb_fail("agent-f-cg-path", 6);

    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGRect all = { { 0.0, 0.0 }, { 16.0, 16.0 } };
    CGRect r = { { 2.0, 2.0 }, { 4.0, 4.0 } };

    CGPathRef path = CGPathCreateMutable();
    if (!path || !CGPathIsEmpty(path)) mb_fail("agent-f-cg-path", 7);
    CGPathAddRect(path, 0, &r);
    CGRect box;
    CGPathGetBoundingBox(path, &box);
    if (box.origin.x != 2.0 || box.origin.y != 2.0 || box.size.width != 4.0 ||
        box.size.height != 4.0)
        mb_fail("agent-f-cg-path", 8);
    CGPathRetain(path);
    CGContextAddPath(ctx, path);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillPath(ctx);
    af_expect_count("agent-f-cg-path", 9, fb, stride, W, H, 255, 0, 0, 255, 16);

    CGImageRef snap = CGBitmapContextCreateImage(ctx);
    if (!snap) mb_fail("agent-f-cg-path", 10);
    CGContextClearRect(ctx, &all);
    af_expect_count("agent-f-cg-path", 11, fb, stride, W, H, 0, 0, 0, 0, 256);
    CGContextDrawImage(ctx, 0, snap);
    af_expect_count("agent-f-cg-path", 12, fb, stride, W, H, 255, 0, 0, 255, 16);
    CGImageRelease(snap);
    CGPathRelease(path);
    CGPathRelease(path);

    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillRect(ctx, &all);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextSetBlendMode(ctx, kCGBlendModeMultiply);
    CGContextFillRect(ctx, &all);
    af_expect_count("agent-f-cg-path", 13, fb, stride, W, H, 0, 0, 0, 255, 256);
    CGContextSetBlendMode(ctx, kCGBlendModeNormal);

    CGContextClearRect(ctx, &all);
    CGFloat gray[2] = { 0.5, 1.0 };
    CGContextSetGrayFillColor(ctx, gray);
    CGContextFillRect(ctx, &all);
    af_expect_count("agent-f-cg-path", 14, fb, stride, W, H,
                    128, 128, 128, 255, 256);

    CGContextClearRect(ctx, &all);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextSaveGState(ctx);
    CGContextSetRGBFillColor(ctx, &blue);
    CGFloat tx = 4.0, ty = 0.0;
    CGContextTranslateCTM(ctx, &tx, &ty);
    CGContextFillRect(ctx, &r);
    CGContextRestoreGState(ctx);
    CGRect corner = { { 14.0, 14.0 }, { 2.0, 2.0 } };
    CGContextFillRect(ctx, &corner);
    af_expect_count("agent-f-cg-path", 15, fb, stride, W, H, 0, 0, 255, 255, 16);
    af_expect_count("agent-f-cg-path", 16, fb, stride, W, H, 255, 0, 0, 255, 4);
    af_expect_px("agent-f-cg-path", 17, fb, stride, W, H, 14, 14,
                 255, 0, 0, 255);

    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-path", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
