/*
 * agent-f-ct-attributed.c — guest test: attributed runs (font, color,
 * underline), attributed line bounds and mixed bitmap font scales.
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"
#include "../../../src/mb_ct.h"

int main(void) {
    const int W = 48, H = 32;
    const mb_size stride = 192;
    unsigned char fb[48 * 32 * 4];
    af_zero(fb, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(48, 32, 192, fb);
    if (!ctx) mb_fail("agent-f-ct-attributed", 1);
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);
    CGColorRef redc = CGColorCreateRGBA(&red);
    if (!redc) mb_fail("agent-f-ct-attributed", 2);

    CFAttributedStringRef attr = mb_ct_attributed_create("A B");
    if (!attr || mb_ct_attributed_length(attr) != 3)
        mb_fail("agent-f-ct-attributed", 3);
    mb_ct_attributed_set_color(attr, redc, 2, 1);
    CTLineRef line = CTLineCreateWithAttributedString(attr);
    if (!line) mb_fail("agent-f-ct-attributed", 4);
    CGFloat asc = 0.0, desc = 0.0, lead = 0.0, width = 0.0;
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (asc != 7.0 || desc != 1.0 || lead != 2.0 || width != 18.0)
        mb_fail("agent-f-ct-attributed", 5);
    CGPoint origin = { 1.0, 8.0 };
    CTLineDraw(ctx, line, &origin);
    if (af_count_px(fb, stride, W, H, 255, 0, 0, 255) == 0 ||
        af_count_px(fb, stride, W, H, 0, 0, 255, 255) == 0)
        mb_fail("agent-f-ct-attributed", 6);
    CTLineRelease(line);

    CGRect all = { { 0.0, 0.0 }, { 48.0, 32.0 } };
    CGContextClearRect(ctx, &all);
    line = CTLineCreateWithAttributedString(attr);
    if (!line) mb_fail("agent-f-ct-attributed", 7);
    CTLineDraw(ctx, line, &origin);
    unsigned int blue_plain = af_count_px(fb, stride, W, H, 0, 0, 255, 255);
    CTLineRelease(line);
    CGContextClearRect(ctx, &all);
    mb_ct_attributed_set_underline(attr, 1, 0, 1);
    line = CTLineCreateWithAttributedString(attr);
    if (!line) mb_fail("agent-f-ct-attributed", 8);
    CTLineDraw(ctx, line, &origin);
    if (af_count_px(fb, stride, W, H, 0, 0, 255, 255) != blue_plain + 6)
        mb_fail("agent-f-ct-attributed", 9);
    CTLineRelease(line);

    CGFloat size14 = 14.0;
    CTFontRef big = CTFontCreateWithName("Helvetica", &size14);
    if (!big) mb_fail("agent-f-ct-attributed", 10);
    mb_ct_attributed_set_font(attr, big, 2, 1);
    CGContextClearRect(ctx, &all);
    line = CTLineCreateWithAttributedString(attr);
    if (!line) mb_fail("agent-f-ct-attributed", 11);
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (asc != 14.0 || desc != 2.0 || lead != 4.0 || width != 24.0)
        mb_fail("agent-f-ct-attributed", 12);
    CGPoint o2 = { 1.0, 1.0 };
    CTLineDraw(ctx, line, &o2);
    af_expect_px("agent-f-ct-attributed", 13, fb, stride, W, H,
                 2, 24, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-attributed", 14, fb, stride, W, H,
                 13, 18, 0, 0, 255, 255);
    CTLineRelease(line);
    CTFontRelease(big);
    mb_ct_attributed_release(attr);
    CGColorRelease(redc);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-ct-attributed", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
