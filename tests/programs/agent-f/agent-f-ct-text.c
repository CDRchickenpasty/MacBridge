/*
 * agent-f-ct-text.c — guest test: CTLineDraw of 'H' at scale 1, "HH"
 * spacing, scale 2 ('H'), and a non-ASCII UTF-8 fallback to '?'.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"
#include "../../../src/mb_ct.h"

int main(void) {
    const int W = 32, H = 16;
    const mb_size stride = 128;
    unsigned char fb[32 * 16 * 4];
    af_zero(fb, sizeof(fb));

    CGContextRef ctx = CGContextCreateWithBitmap(32, 16, 128, fb);
    if (!ctx) mb_fail("agent-f-ct-text", 1);
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);

    CGFloat size7 = 7.0;
    CTFontRef font = CTFontCreateWithName("Helvetica", &size7);
    if (!font) mb_fail("agent-f-ct-text", 2);
    CTLineRef line = CTLineCreateWithString(font, "H");
    if (!line) mb_fail("agent-f-ct-text", 3);
    CGFloat asc = 0.0, desc = 0.0, lead = 0.0, width = 0.0;
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (asc != 7.0 || desc != 1.0 || lead != 2.0 || width != 6.0)
        mb_fail("agent-f-ct-text", 4);

    CGPoint origin = { 2.0, 2.0 };
    CTLineDraw(ctx, line, &origin);
    af_expect_px("agent-f-ct-text", 5, fb, stride, W, H, 2, 7, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 6, fb, stride, W, H, 2, 13, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 7, fb, stride, W, H, 6, 7, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 8, fb, stride, W, H, 6, 13, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 9, fb, stride, W, H, 4, 10, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 10, fb, stride, W, H, 4, 7, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 11, fb, stride, W, H, 4, 13, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 12, fb, stride, W, H, 1, 10, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 13, fb, stride, W, H, 7, 10, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 14, fb, stride, W, H, 4, 6, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 15, fb, stride, W, H, 4, 14, 0, 0, 0, 0);
    af_expect_count("agent-f-ct-text", 16, fb, stride, W, H,
                    0, 0, 255, 255, 17);
    CTLineRelease(line);

    CGRect all = { { 0.0, 0.0 }, { 32.0, 16.0 } };
    CGContextClearRect(ctx, &all);
    line = CTLineCreateWithString(font, "HH");
    if (!line) mb_fail("agent-f-ct-text", 17);
    CTLineDraw(ctx, line, &origin);
    af_expect_px("agent-f-ct-text", 18, fb, stride, W, H, 8, 7, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 19, fb, stride, W, H, 12, 13, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 20, fb, stride, W, H, 10, 10, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 21, fb, stride, W, H, 4, 10, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 22, fb, stride, W, H, 7, 10, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 23, fb, stride, W, H, 13, 10, 0, 0, 0, 0);
    af_expect_count("agent-f-ct-text", 24, fb, stride, W, H,
                    0, 0, 255, 255, 34);
    CTLineRelease(line);

    CGContextClearRect(ctx, &all);
    CGFloat size14 = 14.0;
    CTFontRef big = CTFontCreateWithName("Helvetica", &size14);
    if (!big) mb_fail("agent-f-ct-text", 25);
    line = CTLineCreateWithString(big, "H");
    if (!line) mb_fail("agent-f-ct-text", 26);
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (asc != 14.0 || desc != 2.0 || lead != 4.0 || width != 12.0)
        mb_fail("agent-f-ct-text", 27);
    CGPoint o2 = { 1.0, 1.0 };
    CTLineDraw(ctx, line, &o2);
    af_expect_px("agent-f-ct-text", 28, fb, stride, W, H, 1, 1, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 29, fb, stride, W, H, 2, 14, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 30, fb, stride, W, H, 9, 1, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 31, fb, stride, W, H, 10, 14, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 32, fb, stride, W, H, 4, 7, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 33, fb, stride, W, H, 8, 8, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-text", 34, fb, stride, W, H, 4, 1, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 35, fb, stride, W, H, 4, 14, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 36, fb, stride, W, H, 0, 1, 0, 0, 0, 0);
    af_expect_px("agent-f-ct-text", 37, fb, stride, W, H, 11, 1, 0, 0, 0, 0);
    af_expect_count("agent-f-ct-text", 38, fb, stride, W, H,
                    0, 0, 255, 255, 68);
    CTLineRelease(line);
    CTFontRelease(big);

    CGContextClearRect(ctx, &all);
    line = CTLineCreateWithString(font, "\xC3\xA9");
    if (!line) mb_fail("agent-f-ct-text", 39);
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (width != 6.0) mb_fail("agent-f-ct-text", 40);
    CTLineDraw(ctx, line, &origin);
    af_expect_px("agent-f-ct-text", 41, fb, stride, W, H, 7, 10, 0, 0, 0, 0);
    af_expect_count("agent-f-ct-text", 42, fb, stride, W, H,
                    0, 0, 255, 255, 9);
    CTLineRelease(line);
    CTFontRelease(font);
    CGContextRelease(ctx);

    af_print_ok_hash("agent-f-ct-text", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
