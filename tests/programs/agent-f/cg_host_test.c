/*
 * cg_host_test.c — host-side validation of agent F's CoreGraphics and
 * CoreText subsets.  Not shipped to guests.  Usage: cg-host-test
 */
#include "../../../src/mb_cg.h"
#include "../../../src/mb_ct.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
        failures++; \
    } \
} while (0)

static int px_eq(const unsigned char *fb, int stride, int w, int h,
                 int x, int y, int r, int g, int b, int a) {
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    const unsigned char *p = fb + (size_t)y * (size_t)stride + (size_t)x * 4;
    return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}

static int count_px(const unsigned char *fb, int stride, int w, int h,
                    int r, int g, int b, int a) {
    int count = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (px_eq(fb, stride, w, h, x, y, r, g, b, a)) count++;
    return count;
}

static void clear_all(CGContextRef ctx, double w, double h) {
    CGRect r = { { 0.0, 0.0 }, { w, h } };
    CGContextClearRect(ctx, &r);
}

static void test_rects(void) {
    unsigned char fb[16 * 16 * 4];
    memset(fb, 0, sizeof(fb));
    CHECK(CGContextCreateWithBitmap(16, 16, 63, fb) == NULL,
          "bytesPerRow < width*4 rejected");
    CHECK(CGContextCreateWithBitmap(16, 16, 64, NULL) == NULL,
          "NULL pixels rejected");
    CHECK(CGContextCreateWithBitmap(0, 16, 64, fb) == NULL,
          "zero width rejected");
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 0, fb);
    CHECK(ctx != NULL, "context create with bytesPerRow=0");
    if (!ctx) return;
    CHECK(CGContextGetWidth(ctx) == 16 && CGContextGetHeight(ctx) == 16 &&
          CGContextGetBytesPerRow(ctx) == 64 && CGContextGetPixels(ctx) == fb,
          "context getters/default bytesPerRow");

    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGRect r = { { 2.0, 3.0 }, { 4.0, 5.0 } };
    CGContextFillRect(ctx, &r);
    CHECK(px_eq(fb, 64, 16, 16, 2, 8, 255, 0, 0, 255), "fill rect top-left");
    CHECK(px_eq(fb, 64, 16, 16, 5, 12, 255, 0, 0, 255), "fill rect bottom-right");
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 20, "fill rect count 20");
    CHECK(px_eq(fb, 64, 16, 16, 2, 7, 0, 0, 0, 0), "fill rect outside above");
    CHECK(px_eq(fb, 64, 16, 16, 6, 8, 0, 0, 0, 0), "fill rect outside right");
    CHECK(px_eq(fb, 64, 16, 16, 1, 8, 0, 0, 0, 0), "fill rect outside left");

    CGContextClearRect(ctx, &r);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 0, 0) == 256, "clear rect zeroes all");

    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);
    CGRect neg = { { 12.0, 12.0 }, { -2.0, -2.0 } };
    CGContextFillRect(ctx, &neg);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 4,
          "fill rect standardizes negative size");
    CHECK(px_eq(fb, 64, 16, 16, 10, 4, 0, 0, 255, 255),
          "negative rect pixel probe");

    CGContextRelease(ctx);
}

static void test_stroke_and_paths(void) {
    unsigned char fb[16 * 16 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    CHECK(ctx != NULL, "stroke context create");
    if (!ctx) return;
    CGFloat lw = 1.0;
    CGContextSetLineWidth(ctx, &lw);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGColorComponents green = { 0.0, 1.0, 0.0, 1.0 };

    CGContextSetRGBStrokeColor(ctx, &red);
    CGPoint p0 = { 2.5, 2.5 }, p1 = { 10.5, 2.5 };
    CGContextMoveToPoint(ctx, &p0);
    CGContextAddLineToPoint(ctx, &p1);
    CGContextStrokePath(ctx);
    CHECK(px_eq(fb, 64, 16, 16, 2, 13, 255, 0, 0, 255), "hline start");
    CHECK(px_eq(fb, 64, 16, 16, 10, 13, 255, 0, 0, 255), "hline end cap");
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 9, "hline count 9");

    clear_all(ctx, 16, 16);
    CGContextSetRGBStrokeColor(ctx, &blue);
    CGPoint v0 = { 3.5, 3.5 }, v1 = { 3.5, 10.5 };
    CGContextMoveToPoint(ctx, &v0);
    CGContextAddLineToPoint(ctx, &v1);
    CGContextStrokePath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 8, "vline count 8");
    CHECK(px_eq(fb, 64, 16, 16, 3, 4, 0, 0, 0, 0), "vline cap outside");

    clear_all(ctx, 16, 16);
    CGContextSetRGBStrokeColor(ctx, &green);
    CGPoint d0 = { 2.5, 2.5 }, d1 = { 10.5, 10.5 };
    CGContextMoveToPoint(ctx, &d0);
    CGContextAddLineToPoint(ctx, &d1);
    CGContextStrokePath(ctx);
    CHECK(px_eq(fb, 64, 16, 16, 6, 9, 0, 255, 0, 255), "diag on-line");
    CHECK(px_eq(fb, 64, 16, 16, 6, 8, 0, 0, 0, 0), "diag off-line");
    CHECK(count_px(fb, 64, 16, 16, 0, 255, 0, 255) == 9, "diag count 9");

    clear_all(ctx, 16, 16);
    CGContextSetRGBStrokeColor(ctx, &green);
    CGRect rect = { { 2.5, 3.5 }, { 4.0, 3.0 } };
    CGContextStrokeRect(ctx, &rect);
    CHECK(px_eq(fb, 64, 16, 16, 2, 9, 0, 255, 0, 255), "strokeRect top-left");
    CHECK(px_eq(fb, 64, 16, 16, 6, 12, 0, 255, 0, 255), "strokeRect bottom-right");
    CHECK(px_eq(fb, 64, 16, 16, 4, 10, 0, 0, 0, 0), "strokeRect interior");
    CHECK(count_px(fb, 64, 16, 16, 0, 255, 0, 255) == 14, "strokeRect outline 14");

    /* Bezier arch + fill consumption. */
    clear_all(ctx, 16, 16);
    CGContextSetRGBFillColor(ctx, &red);
    CGPoint start = { 2.5, 2.5 }, cp1 = { 4.5, 12.5 };
    CGPoint cp2 = { 8.5, 12.5 }, end = { 10.5, 2.5 };
    CGContextMoveToPoint(ctx, &start);
    CGContextAddCurveToPoint(ctx, &cp1, &cp2, &end);
    CGContextAddLineToPoint(ctx, &start);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
    CHECK(px_eq(fb, 64, 16, 16, 6, 6, 255, 0, 0, 255), "bezier inside center");
    CHECK(px_eq(fb, 64, 16, 16, 4, 8, 255, 0, 0, 255), "bezier curve vs triangle");
    CHECK(px_eq(fb, 64, 16, 16, 4, 6, 0, 0, 0, 0), "bezier outside above");
    CHECK(px_eq(fb, 64, 16, 16, 6, 5, 0, 0, 0, 0), "bezier above apex");
    CHECK(px_eq(fb, 64, 16, 16, 6, 14, 0, 0, 0, 0), "bezier below bottom");
    CGContextSetRGBStrokeColor(ctx, &blue);
    CGContextStrokePath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 0,
          "FillPath consumes the path");

    /* Non-zero fill with opposite-winding hole and open polyline stroke. */
    clear_all(ctx, 16, 16);
    CGContextSetRGBFillColor(ctx, &red);
    CGPoint o0 = { 2.0, 2.0 }, o1 = { 10.0, 2.0 };
    CGPoint o2 = { 10.0, 10.0 }, o3 = { 2.0, 10.0 };
    CGContextMoveToPoint(ctx, &o0);
    CGContextAddLineToPoint(ctx, &o1);
    CGContextAddLineToPoint(ctx, &o2);
    CGContextAddLineToPoint(ctx, &o3);
    CGContextClosePath(ctx);
    CGPoint h0 = { 5.0, 5.0 }, h1 = { 5.0, 8.0 };
    CGPoint h2 = { 8.0, 8.0 }, h3 = { 8.0, 5.0 };
    CGContextMoveToPoint(ctx, &h0);
    CGContextAddLineToPoint(ctx, &h1);
    CGContextAddLineToPoint(ctx, &h2);
    CGContextAddLineToPoint(ctx, &h3);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 55, "nonzero hole count 55");
    CHECK(px_eq(fb, 64, 16, 16, 6, 9, 0, 0, 0, 0), "nonzero hole center");
    CHECK(px_eq(fb, 64, 16, 16, 3, 12, 255, 0, 0, 255), "nonzero outer");

    clear_all(ctx, 16, 16);
    CGContextSetRGBStrokeColor(ctx, &green);
    CGPoint s0 = { 2.5, 2.5 }, s1 = { 10.5, 2.5 }, s2 = { 10.5, 6.5 };
    CGContextMoveToPoint(ctx, &s0);
    CGContextAddLineToPoint(ctx, &s1);
    CGContextAddLineToPoint(ctx, &s2);
    CGContextStrokePath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 0, 255, 0, 255) == 13, "polyline count 13");
    CHECK(px_eq(fb, 64, 16, 16, 10, 9, 0, 255, 0, 255), "polyline end cap");
    CHECK(px_eq(fb, 64, 16, 16, 10, 8, 0, 0, 0, 0), "polyline beyond cap");
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillPath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 0,
          "StrokePath consumes the path");

    CGContextRelease(ctx);
}

static void test_alpha_and_images(void) {
    unsigned char fb[8 * 8 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(8, 8, 32, fb);
    CHECK(ctx != NULL, "alpha context create");
    if (!ctx) return;
    CGRect all = { { 0.0, 0.0 }, { 8.0, 8.0 } };

    CGColorComponents red = { 1.0, 0.0, 0.0, 0.5 };
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 32, 8, 8, 128, 0, 0, 128) == 64, "alpha step 1");

    CGColorComponents blue = { 0.0, 0.0, 1.0, 0.5 };
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 32, 8, 8, 64, 0, 128, 192) == 64, "alpha step 2");

    CGFloat half = 0.5;
    CGContextSetAlpha(ctx, &half);
    CGColorComponents green = { 0.0, 1.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &green);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 32, 8, 8, 32, 128, 64, 224) == 64, "alpha step 3");

    CGFloat one = 1.0;
    CGContextSetAlpha(ctx, &one);
    CGColorComponents yellow = { 1.0, 1.0, 0.0, 0.25 };
    CGColorRef color = CGColorCreateRGBA(&yellow);
    CHECK(color != NULL, "CGColorCreateRGBA");
    if (color) {
        CGContextSetFillColorWithColor(ctx, color);
        CGContextFillRect(ctx, &all);
        CHECK(px_eq(fb, 32, 8, 8, 0, 0, 88, 160, 48, 232), "alpha color setter");
        CHECK(count_px(fb, 32, 8, 8, 88, 160, 48, 232) == 64,
              "alpha step 4 count");
        CGColorRelease(color);
    }
    CGColorComponents clear = { 0.0, 0.0, 0.0, 0.0 };
    CGContextSetRGBFillColor(ctx, &clear);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 32, 8, 8, 88, 160, 48, 232) == 64,
          "alpha 0 leaves pixels unchanged");

    /* Image copy, top-row mapping, scaling and alpha. */
    memset(fb, 0, sizeof(fb));
    unsigned char pattern[2 * 2 * 4] = {
        255, 0, 0, 255,     0, 255, 0, 255,
        0, 0, 255, 255,     255, 255, 255, 255
    };
    CGImageRef img = CGImageCreateWithRGBA(2, 2, 8, pattern);
    CHECK(img != NULL, "CGImageCreateWithRGBA");
    if (img) {
        memset(pattern, 0, sizeof(pattern));
        CGRect dst = { { 2.0, 2.0 }, { 4.0, 4.0 } };
        CGContextDrawImage(ctx, &dst, img);
        CHECK(px_eq(fb, 32, 8, 8, 2, 2, 255, 0, 0, 255), "image top-left");
        CHECK(px_eq(fb, 32, 8, 8, 5, 2, 0, 255, 0, 255), "image top-right");
        CHECK(px_eq(fb, 32, 8, 8, 2, 5, 0, 0, 255, 255), "image bottom-left");
        CHECK(px_eq(fb, 32, 8, 8, 5, 5, 255, 255, 255, 255), "image bottom-right");
        CHECK(count_px(fb, 32, 8, 8, 255, 0, 0, 255) == 4, "image red block");
        CHECK(count_px(fb, 32, 8, 8, 0, 255, 0, 255) == 4, "image green block");
        CHECK(count_px(fb, 32, 8, 8, 0, 0, 255, 255) == 4, "image blue block");
        CHECK(count_px(fb, 32, 8, 8, 255, 255, 255, 255) == 4, "image white block");
        CHECK(px_eq(fb, 32, 8, 8, 1, 2, 0, 0, 0, 0), "image outside left");
        CHECK(px_eq(fb, 32, 8, 8, 2, 6, 0, 0, 0, 0), "image outside below");
        CGContextDrawImage(ctx, NULL, img);
        CHECK(px_eq(fb, 32, 8, 8, 0, 6, 255, 0, 0, 255), "NULL rect image top");
        CHECK(px_eq(fb, 32, 8, 8, 1, 7, 255, 255, 255, 255), "NULL rect image bottom");
        CGImageRelease(img);
    }

    memset(fb, 0, sizeof(fb));
    CGColorComponents bg = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &bg);
    CGContextFillRect(ctx, &all);
    unsigned char half_white[4] = { 128, 128, 128, 128 };
    CGImageRef img2 = CGImageCreateWithRGBA(1, 1, 4, half_white);
    CHECK(img2 != NULL, "alpha image create");
    if (img2) {
        CGContextDrawImage(ctx, &all, img2);
        CHECK(count_px(fb, 32, 8, 8, 128, 128, 255, 255) == 64,
              "image alpha blend");
        CGImageRelease(img2);
    }
    CGContextRelease(ctx);
}

static void test_text(void) {
    unsigned char fb[32 * 16 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(32, 16, 128, fb);
    CHECK(ctx != NULL, "text context create");
    if (!ctx) return;
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);

    CGFloat size7 = 7.0, size14 = 14.0;
    CTFontRef font = CTFontCreateWithName("Helvetica", &size7);
    CHECK(font != NULL, "CTFontCreateWithName");
    if (!font) return;
    CHECK(CTFontGetGlyphForChar(font, 'H') == 41, "glyph H");
    CHECK(CTFontGetGlyphForChar(font, ' ') == 1, "glyph space");
    CHECK(CTFontGetGlyphForChar(font, '~') == 95, "glyph tilde");
    CHECK(CTFontGetGlyphForChar(font, 0xE9) == 0, "glyph non-ASCII 0");
    CGFontRef cgfont = CGFontCreateWithName("Helvetica");
    CHECK(cgfont && CGFontGetGlyphForChar(cgfont, 'A') == 34, "CGFont glyph A");
    if (cgfont) CGFontRelease(cgfont);

    CTLineRef line = CTLineCreateWithString(font, "H");
    CHECK(line != NULL, "line H");
    if (!line) return;
    CGFloat a = 0, d = 0, l = 0, w = 0;
    CTLineGetTypographicBounds(line, &a, &d, &l, &w);
    CHECK(a == 7.0 && d == 1.0 && l == 2.0 && w == 6.0, "H bounds");
    CGPoint origin = { 2.0, 2.0 };
    CTLineDraw(ctx, line, &origin);
    CHECK(px_eq(fb, 128, 32, 16, 2, 7, 0, 0, 255, 255), "text H top-left");
    CHECK(px_eq(fb, 128, 32, 16, 6, 13, 0, 0, 255, 255), "text H bottom-right");
    CHECK(px_eq(fb, 128, 32, 16, 4, 10, 0, 0, 255, 255), "text H crossbar");
    CHECK(px_eq(fb, 128, 32, 16, 4, 7, 0, 0, 0, 0), "text H top gap");
    CHECK(px_eq(fb, 128, 32, 16, 4, 13, 0, 0, 0, 0), "text H bottom gap");
    CHECK(px_eq(fb, 128, 32, 16, 7, 10, 0, 0, 0, 0), "text H right gap");
    CHECK(count_px(fb, 128, 32, 16, 0, 0, 255, 255) == 17, "text H count 17");
    CTLineRelease(line);

    clear_all(ctx, 32, 16);
    line = CTLineCreateWithString(font, "HH");
    CHECK(line != NULL, "line HH");
    if (line) {
        CTLineDraw(ctx, line, &origin);
        CHECK(px_eq(fb, 128, 32, 16, 8, 7, 0, 0, 255, 255), "text HH second cell");
        CHECK(px_eq(fb, 128, 32, 16, 7, 10, 0, 0, 0, 0), "text HH cell gap");
        CHECK(count_px(fb, 128, 32, 16, 0, 0, 255, 255) == 34, "text HH count 34");
        CTLineRelease(line);
    }

    clear_all(ctx, 32, 16);
    CTFontRef big = CTFontCreateWithName("Helvetica", &size14);
    CHECK(big != NULL, "CTFontCreateWithName 14");
    if (big) {
        line = CTLineCreateWithString(big, "H");
        CHECK(line != NULL, "line H scale2");
        if (line) {
            CTLineGetTypographicBounds(line, &a, &d, &l, &w);
            CHECK(a == 14.0 && d == 2.0 && l == 4.0 && w == 12.0, "H bounds scale2");
            CGPoint o2 = { 1.0, 1.0 };
            CTLineDraw(ctx, line, &o2);
            CHECK(px_eq(fb, 128, 32, 16, 1, 1, 0, 0, 255, 255), "text scale2 top-left");
            CHECK(px_eq(fb, 128, 32, 16, 10, 14, 0, 0, 255, 255), "text scale2 bottom-right");
            CHECK(px_eq(fb, 128, 32, 16, 4, 7, 0, 0, 255, 255), "text scale2 crossbar");
            CHECK(px_eq(fb, 128, 32, 16, 4, 1, 0, 0, 0, 0), "text scale2 top gap");
            CHECK(count_px(fb, 128, 32, 16, 0, 0, 255, 255) == 68, "text scale2 count 68");
            CTLineRelease(line);
        }
        CTFontRelease(big);
    }

    clear_all(ctx, 32, 16);
    line = CTLineCreateWithString(font, "\xC3\xA9");
    CHECK(line != NULL, "line non-ASCII");
    if (line) {
        CTLineGetTypographicBounds(line, 0, 0, 0, &w);
        CHECK(w == 6.0, "non-ASCII width 6");
        CTLineDraw(ctx, line, &origin);
        CHECK(px_eq(fb, 128, 32, 16, 7, 10, 0, 0, 0, 0), "fallback cell gap");
        CHECK(count_px(fb, 128, 32, 16, 0, 0, 255, 255) == 9, "fallback '?' count 9");
        CTLineRelease(line);
    }

    line = CTLineCreateWithString(font, "");
    CHECK(line != NULL, "empty line");
    if (line) {
        CTLineGetTypographicBounds(line, &a, &d, &l, &w);
        CHECK(a == 7.0 && w == 0.0, "empty line bounds");
        CTLineRelease(line);
    }
    line = CTLineCreateWithString(font, "\xC3\xA9");
    if (line) {
        CTLineGetTypographicBounds(line, 0, 0, 0, &w);
        CHECK(w == 6.0, "UTF-8 ellipsis width");
        CTLineRelease(line);
    }
    line = CTLineCreateWithString(font, "A B");
    if (line) {
        CTLineGetTypographicBounds(line, 0, 0, 0, &w);
        CHECK(w == 18.0, "spaces count as cells");
        CTLineRelease(line);
    }
    CTFontRelease(font);

    CTLineGetTypographicBounds(NULL, &a, &d, &l, &w);
    CHECK(a == 0.0 && d == 0.0 && l == 0.0 && w == 0.0, "NULL line bounds zero");
    CGContextRelease(ctx);
}

static int g_hook_called;
static void *g_hook_user;
static CGContextRef g_hook_ctx;

static void present_cb(void *user, CGContextRef ctx) {
    g_hook_called++;
    g_hook_user = user;
    g_hook_ctx = ctx;
}

static void test_present_hook(void) {
    unsigned char fb[4 * 4 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(4, 4, 16, fb);
    CHECK(ctx != NULL, "present context create");
    if (!ctx) return;
    static mb_cg_present_hook_t hook;
    hook.abi_version = MB_CG_PRESENT_HOOK_ABI;
    hook.reserved = 0;
    hook.present = present_cb;
    void *user = &fb;
    g_hook_called = 0;
    g_hook_user = NULL;
    g_hook_ctx = NULL;
    CHECK(mb_cg_present(ctx) == 0, "present without hook returns 0");
    mb_cg_set_present_hook(&hook, user);
    void *got_user = NULL;
    CHECK(mb_cg_get_present_hook(&got_user) == &hook, "present hook stored");
    CHECK(got_user == user, "present hook user stored");
    CHECK(mb_cg_present(ctx) == 1, "present with hook returns 1");
    CHECK(g_hook_called == 1 && g_hook_user == user && g_hook_ctx == ctx,
          "present hook arguments");
    CHECK(mb_cg_present(NULL) == 0, "present NULL ctx returns 0");
    mb_cg_set_present_hook(NULL, NULL);
    CHECK(mb_cg_get_present_hook(NULL) == NULL, "present hook cleared");
    CHECK(mb_cg_present(ctx) == 0, "present after clear returns 0");
    CGContextRelease(ctx);
}

int main(void) {
    test_rects();
    test_stroke_and_paths();
    test_alpha_and_images();
    test_text();
    test_present_hook();
    if (failures) {
        fprintf(stderr, "cg-host-test: %d failure(s)\n", failures);
        return 1;
    }
    printf("OK cg-host-test\n");
    return 0;
}
