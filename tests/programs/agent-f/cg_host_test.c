/*
 * cg_host_test.c — host-side validation of agent F's CoreGraphics and
 * CoreText subsets.  Not shipped to guests.  Usage: cg-host-test
 */
#include "../../../src/mb_cg.h"
#include "../../../src/mb_ct.h"

#include <math.h>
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

static void put16(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static void put32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

/* Synthetic TTF: gid0 empty, gid1 simple square (100..900, 0..700) in a
 * 1000 upem, gid2 composite = gid1 offset (300,200), cmap 'A'->1 'B'->2. */
static size_t build_synth_ttf(unsigned char *out, size_t cap) {
    unsigned char glyf[64];
    memset(glyf, 0, sizeof(glyf));
    size_t gl = 0;
    put16(glyf + gl, 1); gl += 2;              /* numberOfContours */
    put16(glyf + gl, 100); gl += 2;            /* xMin */
    put16(glyf + gl, 0); gl += 2;              /* yMin */
    put16(glyf + gl, 900); gl += 2;            /* xMax */
    put16(glyf + gl, 700); gl += 2;            /* yMax */
    put16(glyf + gl, 3); gl += 2;              /* endPtsOfContours */
    put16(glyf + gl, 0); gl += 2;              /* instructionLength */
    glyf[gl++] = 0x21;                         /* on, y same */
    glyf[gl++] = 0x21;
    glyf[gl++] = 0x11;                         /* on, x same */
    glyf[gl++] = 0x21;
    put16(glyf + gl, 100); gl += 2;            /* x deltas */
    put16(glyf + gl, 800); gl += 2;
    put16(glyf + gl, (unsigned)(unsigned short)(short)-800); gl += 2;
    put16(glyf + gl, 700); gl += 2;            /* y delta (p2) */
    size_t g2 = gl;
    put16(glyf + gl, (unsigned)(unsigned short)(short)-1); gl += 2;
    for (int i = 0; i < 8; i++) glyf[gl++] = 0; /* bbox */
    put16(glyf + gl, 0x0003); gl += 2;          /* words | xy values */
    put16(glyf + gl, 1); gl += 2;              /* component gid1 */
    put16(glyf + gl, 300); gl += 2;
    put16(glyf + gl, 200); gl += 2;
    (void)g2;
    unsigned char loca[16];
    put32(loca, 0);
    put32(loca + 4, 0);
    put32(loca + 8, 26);
    put32(loca + 12, (unsigned)gl);
    unsigned char hmtx[12];
    for (int i = 0; i < 3; i++) {
        put16(hmtx + i * 4, 600);
        put16(hmtx + i * 4 + 2, 0);
    }
    unsigned char hhea[36];
    memset(hhea, 0, sizeof(hhea));
    put32(hhea, 0x00010000u);
    put16(hhea + 4, 800);
    put16(hhea + 6, (unsigned)(unsigned short)(short)-200);
    put16(hhea + 8, 0);
    put16(hhea + 34, 3);
    unsigned char maxp[6];
    put32(maxp, 0x00010000u);
    put16(maxp + 4, 3);
    unsigned char head[54];
    memset(head, 0, sizeof(head));
    put32(head, 0x00010000u);
    put16(head + 18, 1000);
    put16(head + 50, 1);
    unsigned char cmap[52];
    memset(cmap, 0, sizeof(cmap));
    put16(cmap, 0);
    put16(cmap + 2, 1);
    put16(cmap + 4, 3);
    put16(cmap + 6, 1);
    put32(cmap + 8, 12);
    unsigned char *s = cmap + 12;
    put16(s, 4);
    put16(s + 2, 40);
    put16(s + 4, 0);
    put16(s + 6, 6);                            /* segCountX2 */
    put16(s + 14, 0x41);
    put16(s + 16, 0x42);
    put16(s + 18, 0xFFFF);
    put16(s + 20, 0);
    put16(s + 22, 0x41);
    put16(s + 24, 0x42);
    put16(s + 26, 0xFFFF);
    put16(s + 28, 0xFFC0);
    put16(s + 30, 0xFFC0);
    put16(s + 32, 0x0001);
    put16(s + 34, 0);
    put16(s + 36, 0);
    put16(s + 38, 0);
    struct tbl {
        unsigned tag;
        const unsigned char *data;
        size_t len;
    };
    const struct tbl tbls[7] = {
        { 0x636D6170u, cmap, sizeof(cmap) },
        { 0x676C7966u, glyf, gl },
        { 0x68656164u, head, sizeof(head) },
        { 0x68686561u, hhea, sizeof(hhea) },
        { 0x686D7478u, hmtx, sizeof(hmtx) },
        { 0x6C6F6361u, loca, sizeof(loca) },
        { 0x6D617870u, maxp, sizeof(maxp) }
    };
    if (cap < 124) return 0;
    memset(out, 0, cap);
    put32(out, 0x00010000u);
    put16(out + 4, 7);
    size_t off = 12 + 7 * 16;
    for (int i = 0; i < 7; i++) {
        off = (off + 3) & ~(size_t)3;
        if (off + tbls[i].len > cap) return 0;
        put32(out + 12 + i * 16, tbls[i].tag);
        put32(out + 12 + i * 16 + 8, (unsigned)off);
        put32(out + 12 + i * 16 + 12, (unsigned)tbls[i].len);
        memcpy(out + off, tbls[i].data, tbls[i].len);
        off += tbls[i].len;
    }
    return off;
}

static int count_partial_alpha(const unsigned char *fb, int stride, int w,
                               int h) {
    int count = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const unsigned char *p = fb + (size_t)y * (size_t)stride +
                                     (size_t)x * 4;
            if (p[3] > 0 && p[3] < 255) count++;
        }
    return count;
}

static int count_nonzero_alpha(const unsigned char *fb, int stride, int w,
                               int h) {
    int count = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const unsigned char *p = fb + (size_t)y * (size_t)stride +
                                     (size_t)x * 4;
            if (p[3] != 0) count++;
        }
    return count;
}

static void test_ctm_and_state(void) {
    unsigned char fb[16 * 16 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    CHECK(ctx != NULL, "ctm ctx");
    if (!ctx) return;
    CGColorComponents red = { 1, 0, 0, 1 };
    CGColorComponents blue = { 0, 0, 1, 1 };
    CGColorComponents green = { 0, 1, 0, 1 };
    CGContextSetRGBFillColor(ctx, &red);
    CGRect r = { { 2, 2 }, { 4, 4 } };
    CGContextFillRect(ctx, &r);
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 16, "ctm base red");

    CGContextSaveGState(ctx);
    CGContextSetRGBFillColor(ctx, &blue);
    CGFloat tx = 4, ty = 0;
    CGContextTranslateCTM(ctx, &tx, &ty);
    CGContextFillRect(ctx, &r);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 16, "translated blue");
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 16, "red preserved");
    CHECK(px_eq(fb, 64, 16, 16, 6, 13, 0, 0, 255, 255), "translated pixel");
    CGAffineTransform out;
    CGContextGetCTM(ctx, &out);
    CHECK(out.tx == 4.0 && out.ty == 0.0 && out.a == 1.0, "get CTM");
    CGContextRestoreGState(ctx);
    CGContextGetCTM(ctx, &out);
    CHECK(out.tx == 0.0 && out.a == 1.0, "restored CTM");
    CGContextFillRect(ctx, &r);
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 16, "fill color restored");

    clear_all(ctx, 16, 16);
    CGContextSaveGState(ctx);
    CGContextScaleCTM(ctx, &(CGFloat){ 2.0 }, &(CGFloat){ 1.0 });
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &(CGRect){ { 1, 1 }, { 2, 2 } });
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 8, "scale pixel count");
    CHECK(px_eq(fb, 64, 16, 16, 2, 13, 255, 0, 0, 255), "scale pixel left");
    CHECK(px_eq(fb, 64, 16, 16, 1, 13, 0, 0, 0, 0), "scale pixel outside");
    CGContextRestoreGState(ctx);

    clear_all(ctx, 16, 16);
    CGContextSaveGState(ctx);
    CGContextSetAlpha(ctx, &(CGFloat){ 0.5 });
    CGContextSetRGBFillColor(ctx, &green);
    CGContextFillRect(ctx, &r);
    CHECK(count_px(fb, 64, 16, 16, 0, 128, 0, 128) == 16, "alpha half green");
    CGContextRestoreGState(ctx);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &(CGRect){ { 12, 12 }, { 2, 2 } });
    CHECK(px_eq(fb, 64, 16, 16, 12, 2, 255, 0, 0, 255), "alpha restored");
    CGAffineTransform ha = CGAffineTransformMakeTranslation(3.0, 4.0);
    CGAffineTransform hb = CGAffineTransformMakeScale(2.0, 2.0);
    CGAffineTransform hc = CGAffineTransformConcatValue(&ha, &hb);
    CGPoint hp = { 1.0, 1.0 };
    CGPoint hq = CGPointApplyAffineTransformValue(&hp, &hc);
    CHECK(hq.x == 8.0 && hq.y == 10.0, "inline point apply");
    CGRect hr = { { 1.0, 1.0 }, { 2.0, 2.0 } };
    CGRect hrb = CGRectApplyAffineTransformValue(&hr, &hc);
    CHECK(hrb.origin.x == 8.0 && hrb.origin.y == 10.0 &&
          hrb.size.width == 4.0 && hrb.size.height == 4.0,
          "inline rect apply");
    CGContextRelease(ctx);
}

static void test_clip_and_paths(void) {
    unsigned char fb[16 * 16 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    CHECK(ctx != NULL, "clip ctx");
    if (!ctx) return;
    CGColorComponents red = { 1, 0, 0, 1 };
    CGColorComponents blue = { 0, 0, 1, 1 };
    CGColorComponents green = { 0, 1, 0, 1 };
    CGColorComponents black = { 0, 0, 0, 1 };
    CGRect all = { { 0, 0 }, { 16, 16 } };
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    CGContextSaveGState(ctx);
    CGContextClipToRect(ctx, &(CGRect){ { 4, 4 }, { 8, 8 } });
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 64, "clip rect blue 64");
    CHECK(px_eq(fb, 64, 16, 16, 4, 4, 0, 0, 255, 255), "clip inside");
    CHECK(px_eq(fb, 64, 16, 16, 3, 4, 255, 0, 0, 255), "clip outside");
    CGContextRestoreGState(ctx);
    CGContextSetRGBFillColor(ctx, &green);
    CGContextFillRect(ctx, &(CGRect){ { 0, 0 }, { 4, 4 } });
    CHECK(count_px(fb, 64, 16, 16, 0, 255, 0, 255) == 16, "clip restored");

    clear_all(ctx, 16, 16);
    CGContextMoveToPoint(ctx, &(CGPoint){ 0, 0 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 16, 0 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 0, 16 });
    CGContextClosePath(ctx);
    CGContextClip(ctx);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    CHECK(px_eq(fb, 64, 16, 16, 0, 15, 255, 0, 0, 255),
          "clip path interior");
    CHECK(px_eq(fb, 64, 16, 16, 15, 0, 0, 0, 0, 0), "clip path outside");
    CGContextFillPath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 0, 255, 0, 255) == 0,
          "clip consumed path");

    clear_all(ctx, 16, 16);
    CGPathRef path = CGPathCreateMutable();
    CHECK(path != NULL && CGPathIsEmpty(path), "CGPath create");
    if (!path) { CGContextRelease(ctx); return; }
    CGRect pr = { { 2, 2 }, { 4, 4 } };
    CGPathAddRect(path, NULL, &pr);
    CHECK(!CGPathIsEmpty(path), "CGPath non-empty");
    CGRect box;
    CGPathGetBoundingBox(path, &box);
    CHECK(box.origin.x == 2 && box.origin.y == 2 && box.size.width == 4 &&
          box.size.height == 4, "CGPath bbox");
    CGAffineTransform move = CGAffineTransformMakeTranslation(4, 0);
    CGPathAddRect(path, &move, &pr);
    CGPathGetBoundingBox(path, &box);
    CHECK(box.origin.x == 2 && box.origin.y == 2 && box.size.width == 8 &&
          box.size.height == 4, "CGPath transformed bbox");
    CGPathRetain(path);
    CGContextAddPath(ctx, path);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillPath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 255, 0, 0, 255) == 32, "CGPath fill 32");
    CGContextAddPath(ctx, path);
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillPath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 32, "CGPath add twice");
    CGPathRelease(path);
    CGPathRelease(path);

    CGContextBeginPath(ctx);
    CGContextMoveToPoint(ctx, &(CGPoint){ 0, 0 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 10, 0 });
    CGContextBeginPath(ctx);
    CGContextSetRGBFillColor(ctx, &black);
    CGContextFillPath(ctx);
    CHECK(count_px(fb, 64, 16, 16, 0, 0, 255, 255) == 32, "BeginPath clears");
    CGContextRelease(ctx);
}

static void test_line_style(void) {
    unsigned char fb[32 * 32 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(32, 32, 128, fb);
    CHECK(ctx != NULL, "style ctx");
    if (!ctx) return;
    CGColorComponents black = { 0, 0, 0, 1 };
    CGContextSetRGBStrokeColor(ctx, &black);
    CGContextSetLineWidth(ctx, &(CGFloat){ 2.0 });
    CGContextSetLineCap(ctx, kCGLineCapButt);
    CGContextMoveToPoint(ctx, &(CGPoint){ 4, 10 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 20, 10 });
    CGContextStrokePath(ctx);
    CHECK(count_px(fb, 128, 32, 32, 0, 0, 0, 255) == 32, "butt cap count");
    CHECK(px_eq(fb, 128, 32, 32, 4, 21, 0, 0, 0, 255), "butt end pixel");
    CHECK(px_eq(fb, 128, 32, 32, 3, 21, 0, 0, 0, 0), "butt no cap beyond");

    clear_all(ctx, 32, 32);
    CGContextSetLineCap(ctx, kCGLineCapSquare);
    CGContextMoveToPoint(ctx, &(CGPoint){ 4, 10 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 20, 10 });
    CGContextStrokePath(ctx);
    CHECK(count_px(fb, 128, 32, 32, 0, 0, 0, 255) == 36, "square cap count");
    CHECK(px_eq(fb, 128, 32, 32, 3, 21, 0, 0, 0, 255), "square cap left");
    CHECK(px_eq(fb, 128, 32, 32, 20, 21, 0, 0, 0, 255), "square cap right");

    clear_all(ctx, 32, 32);
    CGContextSetLineCap(ctx, kCGLineCapButt);
    CGContextSetLineJoin(ctx, kCGLineJoinMiter);
    CGContextMoveToPoint(ctx, &(CGPoint){ 4, 10 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 12, 10 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 12, 20 });
    CGContextStrokePath(ctx);
    CHECK(px_eq(fb, 128, 32, 32, 12, 22, 0, 0, 0, 255), "miter tip pixel");

    clear_all(ctx, 32, 32);
    CGContextSetLineJoin(ctx, kCGLineJoinBevel);
    CGContextMoveToPoint(ctx, &(CGPoint){ 4, 10 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 12, 10 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 12, 20 });
    CGContextStrokePath(ctx);
    CHECK(px_eq(fb, 128, 32, 32, 12, 22, 0, 0, 0, 0), "bevel no tip pixel");

    clear_all(ctx, 32, 32);
    CGContextSetLineWidth(ctx, &(CGFloat){ 1.0 });
    CGContextSetLineCap(ctx, kCGLineCapButt);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGFloat lengths[2] = { 4.0, 4.0 };
    CGContextSetLineDash(ctx, &(CGFloat){ 0.0 }, lengths, 2);
    CGContextMoveToPoint(ctx, &(CGPoint){ 0, 10.5 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 32, 10.5 });
    CGContextStrokePath(ctx);
    CHECK(count_px(fb, 128, 32, 32, 0, 0, 0, 255) == 16, "dash count 16");
    CHECK(px_eq(fb, 128, 32, 32, 0, 21, 0, 0, 0, 255), "dash first on");
    CHECK(px_eq(fb, 128, 32, 32, 4, 21, 0, 0, 0, 0), "dash gap start");
    CHECK(px_eq(fb, 128, 32, 32, 8, 21, 0, 0, 0, 255), "dash second on");

    clear_all(ctx, 32, 32);
    CGContextSetLineDash(ctx, &(CGFloat){ 2.0 }, lengths, 2);
    CGContextMoveToPoint(ctx, &(CGPoint){ 0, 10.5 });
    CGContextAddLineToPoint(ctx, &(CGPoint){ 32, 10.5 });
    CGContextStrokePath(ctx);
    CHECK(px_eq(fb, 128, 32, 32, 0, 21, 0, 0, 0, 255), "dash phase first");
    CHECK(px_eq(fb, 128, 32, 32, 2, 21, 0, 0, 0, 0), "dash phase gap");
    CHECK(px_eq(fb, 128, 32, 32, 6, 21, 0, 0, 0, 255), "dash phase next on");
    CGContextRelease(ctx);
}

static void test_blend_offscreen_colors(void) {
    unsigned char fb[8 * 8 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(8, 8, 32, fb);
    CHECK(ctx != NULL, "blend ctx");
    if (!ctx) return;
    CGColorComponents red = { 1, 0, 0, 1 };
    CGColorComponents blue = { 0, 0, 1, 1 };
    CGColorComponents green = { 0, 1, 0, 1 };
    CGRect all = { { 0, 0 }, { 8, 8 } };
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillRect(ctx, &all);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextSetBlendMode(ctx, kCGBlendModeMultiply);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 32, 8, 8, 0, 0, 0, 255) == 64, "multiply blend black");
    CGContextSetBlendMode(ctx, kCGBlendModeNormal);
    clear_all(ctx, 8, 8);
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextFillRect(ctx, &all);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextSetBlendMode(ctx, kCGBlendModeScreen);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 32, 8, 8, 255, 0, 255, 255) == 64, "screen blend magenta");
    CGContextSetBlendMode(ctx, kCGBlendModeNormal);
    clear_all(ctx, 8, 8);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    CGContextSetRGBFillColor(ctx, &green);
    CGContextSetBlendMode(ctx, kCGBlendModePlusLighter);
    CGContextFillRect(ctx, &all);
    CHECK(count_px(fb, 32, 8, 8, 255, 255, 0, 255) == 64, "plus lighter yellow");
    CGContextSetBlendMode(ctx, kCGBlendModeNormal);
    clear_all(ctx, 8, 8);
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &all);
    CGContextSetRGBFillColor(ctx, &blue);
    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    CGContextFillRect(ctx, &(CGRect){ { 0, 0 }, { 2, 2 } });
    CHECK(px_eq(fb, 32, 8, 8, 0, 7, 0, 0, 255, 255), "copy blend");
    CHECK(px_eq(fb, 32, 8, 8, 0, 5, 255, 0, 0, 255), "copy untouched");
    CHECK(px_eq(fb, 32, 8, 8, 2, 2, 255, 0, 0, 255), "copy untouched 2");
    CGContextSetBlendMode(ctx, kCGBlendModeNormal);
    CGContextRelease(ctx);

    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    CHECK(rgb != NULL && gray != NULL, "color spaces");
    CGFloat comps[4] = { 1.0, 0.5, 0.0, 1.0 };
    CGColorRef c = CGColorCreate(rgb, comps);
    CHECK(c != NULL, "CGColorCreate");
    if (c) {
        CGFloat out[4] = { 0, 0, 0, 0 };
        CGColorGetComponents(c, out);
        CHECK(out[0] == 1.0 && out[1] == 0.5 && out[2] == 0.0 &&
              out[3] == 1.0, "CGColorGetComponents");
        CGColorRef c2 = CGColorCreateCopyWithAlpha(c, &(CGFloat){ 0.25 });
        CHECK(c2 != NULL, "copy with alpha");
        if (c2) {
            CGFloat a = 0;
            CGColorGetAlpha(c2, &a);
            CHECK(a == 0.25, "copy alpha read");
            CGColorRelease(c2);
        }
        CGColorRelease(c);
    }
    CGFloat gcomp[2] = { 0.5, 1.0 };
    CGColorRef gc = CGColorCreate(gray, gcomp);
    CHECK(gc != NULL, "gray color create");
    if (gc) {
        CGFloat gout[4] = { 0, 0, 0, 0 };
        CGColorGetComponents(gc, gout);
        CHECK(gout[0] == 0.5 && gout[1] == 1.0, "gray components");
        unsigned char gfb[4 * 4 * 4];
        memset(gfb, 0, sizeof(gfb));
        CGContextRef gctx = CGContextCreateWithBitmap(4, 4, 16, gfb);
        CHECK(gctx != NULL, "gray ctx");
        if (gctx) {
            CGContextSetFillColorWithColor(gctx, gc);
            CGRect gr = { { 0, 0 }, { 4, 4 } };
            CGContextFillRect(gctx, &gr);
            CHECK(count_px(gfb, 16, 4, 4, 128, 128, 128, 255) == 16,
                  "gray color fill");
            memset(gfb, 0, sizeof(gfb));
            CGContextSetGrayFillColor(gctx, (CGFloat[]){ 0.25, 0.5 });
            CGContextFillRect(gctx, &gr);
            CHECK(count_px(gfb, 16, 4, 4, 32, 32, 32, 128) == 16,
                  "gray fill alpha");
            CGContextRelease(gctx);
        }
        CGColorRelease(gc);
    }
    if (rgb) CGColorSpaceRelease(rgb);
    if (gray) CGColorSpaceRelease(gray);

    CGContextRef off = CGBitmapContextCreate(NULL, 4, 4, 8, 0, 1);
    CHECK(off != NULL, "offscreen create");
    if (off) {
        unsigned char *pix = CGContextGetPixels(off);
        CHECK(pix != NULL && CGContextGetWidth(off) == 4 &&
              CGContextGetHeight(off) == 4, "offscreen getters");
        if (pix) {
            int zeroed = 1;
            for (int i = 0; i < 4 * 4 * 4; i++) if (pix[i]) zeroed = 0;
            CHECK(zeroed, "offscreen zeroed");
        }
        CGContextSetRGBFillColor(off, &red);
        CGContextFillRect(off, &(CGRect){ { 0, 0 }, { 2, 2 } });
        CGImageRef snap = CGBitmapContextCreateImage(off);
        CHECK(snap != NULL, "offscreen snapshot");
        if (snap) {
            clear_all(off, 4, 4);
            CGContextDrawImage(off, NULL, snap);
            CHECK(count_px(pix, 16, 4, 4, 255, 0, 0, 255) == 4,
                  "snapshot copy back");
            CGImageRelease(snap);
        }
        CGContextRelease(off);
    }
    CHECK(CGBitmapContextCreate(NULL, 4, 4, 16, 0, 1) == NULL,
          "offscreen bits rejected");
    CHECK(mb_cg_last_error()[0] != '\0', "offscreen error text");
    unsigned char buf[64];
    memset(buf, 0xAA, sizeof(buf));
    CGContextRef borrowed = CGBitmapContextCreate(buf, 4, 4, 8, 16, 1);
    CHECK(borrowed && CGContextGetPixels(borrowed) == buf &&
          CGContextGetBytesPerRow(borrowed) == 16, "borrowed offscreen");
    if (borrowed) CGContextRelease(borrowed);
    mb_cg_clear_last_error();
    CHECK(mb_cg_last_error()[0] == '\0', "clear last error");
    CHECK(CGImageCreateWithPNGData((const unsigned char *)"x", 1) == NULL,
          "PNG deferred returns NULL");
    CHECK(mb_cg_last_error()[0] != '\0', "PNG deferred sets error");
    mb_cg_clear_last_error();
}

static void test_gradients(void) {
    unsigned char fb[16 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(16, 1, 64, fb);
    CHECK(ctx != NULL, "gradient ctx");
    if (!ctx) return;
    CGColorComponents black = { 0, 0, 0, 1 };
    CGColorComponents white = { 1, 1, 1, 1 };
    CGColorRef c0 = CGColorCreateRGBA(&black);
    CGColorRef c1 = CGColorCreateRGBA(&white);
    const CGColorRef cols[2] = { c0, c1 };
    const CGFloat locs[2] = { 0.0, 1.0 };
    CGGradientRef grad = CGGradientCreateWithColors(NULL, cols, locs, 2);
    CHECK(grad != NULL, "linear gradient create");
    if (grad) {
        CGContextDrawLinearGradient(ctx, grad, &(CGPoint){ 0, 0.5 },
                                    &(CGPoint){ 16, 0.5 }, 0);
        CHECK(px_eq(fb, 64, 16, 1, 0, 0, 8, 8, 8, 255), "linear px0");
        CHECK(px_eq(fb, 64, 16, 1, 7, 0, 120, 120, 120, 255), "linear px7");
        CHECK(px_eq(fb, 64, 16, 1, 8, 0, 135, 135, 135, 255), "linear px8");
        CHECK(px_eq(fb, 64, 16, 1, 15, 0, 247, 247, 247, 255), "linear px15");

        memset(fb, 0, sizeof(fb));
        CGContextDrawLinearGradient(ctx, grad, &(CGPoint){ 4, 0.5 },
                                    &(CGPoint){ 12, 0.5 }, 0);
        CHECK(px_eq(fb, 64, 16, 1, 0, 0, 0, 0, 0, 0), "linear outside before");
        CHECK(px_eq(fb, 64, 16, 1, 15, 0, 0, 0, 0, 0), "linear outside after");
        memset(fb, 0, sizeof(fb));
        CGContextDrawLinearGradient(ctx, grad, &(CGPoint){ 4, 0.5 },
                                    &(CGPoint){ 12, 0.5 },
                                    kCGGradientDrawsBeforeStartLocation |
                                    kCGGradientDrawsAfterEndLocation);
        CHECK(px_eq(fb, 64, 16, 1, 0, 0, 0, 0, 0, 255), "linear before fill");
        CHECK(px_eq(fb, 64, 16, 1, 15, 0, 255, 255, 255, 255), "linear after fill");
        CGGradientRelease(grad);
    }
    CGColorRelease(c0);
    CGColorRelease(c1);
    CGContextRelease(ctx);

    unsigned char one[4];
    memset(one, 0, sizeof(one));
    CGContextRef c1x = CGContextCreateWithBitmap(1, 1, 4, one);
    CHECK(c1x != NULL, "gradient 1x1 ctx");
    if (c1x) {
        CGColorComponents r0 = { 1, 0, 0, 0.5 };
        CGColorComponents b1 = { 0, 0, 1, 0.5 };
        CGColorRef a0 = CGColorCreateRGBA(&r0);
        CGColorRef a1 = CGColorCreateRGBA(&b1);
        const CGColorRef ac[2] = { a0, a1 };
        CGGradientRef ag = CGGradientCreateWithColors(NULL, ac, NULL, 2);
        CHECK(ag != NULL, "alpha gradient create");
        if (ag) {
            CGContextDrawLinearGradient(c1x, ag, &(CGPoint){ 0, 0.5 },
                                        &(CGPoint){ 1, 0.5 }, 0);
            CHECK(px_eq(one, 4, 1, 1, 0, 0, 64, 0, 64, 128),
                  "gradient alpha midpoint");
            CGGradientRelease(ag);
        }
        CGColorRelease(a0);
        CGColorRelease(a1);
        CGContextRelease(c1x);
    }

    unsigned char rfb[8 * 8 * 4];
    memset(rfb, 0, sizeof(rfb));
    CGContextRef rctx = CGContextCreateWithBitmap(8, 8, 32, rfb);
    CHECK(rctx != NULL, "radial ctx");
    if (!rctx) return;
    CGColorComponents red = { 1, 0, 0, 1 };
    CGColorComponents blue = { 0, 0, 1, 1 };
    CGColorRef rc0 = CGColorCreateRGBA(&red);
    CGColorRef rc1 = CGColorCreateRGBA(&blue);
    const CGColorRef rcols[2] = { rc0, rc1 };
    CGGradientRef rg = CGGradientCreateWithColors(NULL, rcols, NULL, 2);
    CHECK(rg != NULL, "radial gradient create");
    if (rg) {
        mb_cg_radial_gradient_t params;
        params.start_center = &(CGPoint){ 4, 4 };
        params.start_radius = &(CGFloat){ 0.0 };
        params.end_center = &(CGPoint){ 4, 4 };
        params.end_radius = &(CGFloat){ 4.0 };
        CGContextDrawRadialGradient(rctx, rg, &params, 0);
        CHECK(px_eq(rfb, 32, 8, 8, 4, 3, 210, 0, 45, 255), "radial mid pixel");
        CHECK(px_eq(rfb, 32, 8, 8, 7, 7, 0, 0, 0, 0), "radial outside untouched");
        memset(rfb, 0, sizeof(rfb));
        CGContextDrawRadialGradient(rctx, rg, &params,
                                    kCGGradientDrawsAfterEndLocation);
        CHECK(px_eq(rfb, 32, 8, 8, 7, 7, 0, 0, 255, 255), "radial after fill");
        params.start_radius = &(CGFloat){ 2.0 };
        memset(rfb, 0, sizeof(rfb));
        CGContextDrawRadialGradient(rctx, rg, &params, 0);
        CHECK(px_eq(rfb, 32, 8, 8, 4, 3, 0, 0, 0, 0), "radial before untouched");
        memset(rfb, 0, sizeof(rfb));
        CGContextDrawRadialGradient(rctx, rg, &params,
                                    kCGGradientDrawsBeforeStartLocation);
        CHECK(px_eq(rfb, 32, 8, 8, 4, 3, 255, 0, 0, 255), "radial before fill");
        CGGradientRelease(rg);
    }
    CGColorRelease(rc0);
    CGColorRelease(rc1);
    CGContextRelease(rctx);
}

static void test_attributed_framesetter(void) {
    unsigned char fb[48 * 32 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(48, 32, 192, fb);
    CHECK(ctx != NULL, "attributed ctx");
    if (!ctx) return;
    CGColorComponents blue = { 0, 0, 1, 1 };
    CGContextSetRGBFillColor(ctx, &blue);
    CGColorComponents rc = { 1, 0, 0, 1 };
    CGColorRef redc = CGColorCreateRGBA(&rc);

    CFAttributedStringRef attr = mb_ct_attributed_create("A B");
    CHECK(attr != NULL && mb_ct_attributed_length(attr) == 3, "attr create");
    if (attr && redc) {
        mb_ct_attributed_set_color(attr, redc, 2, 1);
        CTLineRef line = CTLineCreateWithAttributedString(attr);
        CHECK(line != NULL, "attributed line");
        if (line) {
            CGFloat a = 0, d = 0, l = 0, w = 0;
            CTLineGetTypographicBounds(line, &a, &d, &l, &w);
            CHECK(a == 7 && d == 1 && l == 2 && w == 18, "attributed bounds");
            CGPoint o = { 1, 8 };
            CTLineDraw(ctx, line, &o);
            int red_count = count_px(fb, 192, 48, 32, 255, 0, 0, 255);
            int blue_count = count_px(fb, 192, 48, 32, 0, 0, 255, 255);
            CHECK(red_count > 0 && blue_count > 0, "attributed colors");
            CTLineRelease(line);
        }
        clear_all(ctx, 48, 32);
        line = CTLineCreateWithAttributedString(attr);
        if (line) {
            CGPoint o = { 1, 8 };
            CTLineDraw(ctx, line, &o);
            int blue_plain = count_px(fb, 192, 48, 32, 0, 0, 255, 255);
            CTLineRelease(line);
            clear_all(ctx, 48, 32);
            mb_ct_attributed_set_underline(attr, 1, 0, 1);
            line = CTLineCreateWithAttributedString(attr);
            CGPoint o2 = { 1, 8 };
            CTLineDraw(ctx, line, &o2);
            int blue_ul = count_px(fb, 192, 48, 32, 0, 0, 255, 255);
            CHECK(blue_ul == blue_plain + 6, "attributed underline delta");
            CTLineRelease(line);
        }
        CGFloat size14 = 14.0;
        CTFontRef big = CTFontCreateWithName("Helvetica", &size14);
        CHECK(big != NULL, "attributed big font");
        if (big) {
            mb_ct_attributed_set_font(attr, big, 2, 1);
            clear_all(ctx, 48, 32);
            CTLineRef line = CTLineCreateWithAttributedString(attr);
            CHECK(line != NULL, "attributed mixed line");
            if (line) {
                CGFloat a = 0, d = 0, l = 0, w = 0;
                CTLineGetTypographicBounds(line, &a, &d, &l, &w);
                CHECK(a == 14 && d == 2 && l == 4 && w == 24,
                      "attributed mixed bounds");
                CGPoint o = { 1, 1 };
                CTLineDraw(ctx, line, &o);
                CHECK(px_eq(fb, 192, 48, 32, 2, 24, 0, 0, 255, 255),
                      "mixed A top");
                CHECK(px_eq(fb, 192, 48, 32, 13, 18, 255, 0, 0, 255),
                      "mixed B top red run");
                CTLineRelease(line);
            }
            CTFontRelease(big);
        }
        mb_ct_attributed_release(attr);
    }
    if (redc) CGColorRelease(redc);
    CGContextRelease(ctx);

    unsigned char ffb[32 * 40 * 4];
    memset(ffb, 0, sizeof(ffb));
    CGContextRef fctx = CGContextCreateWithBitmap(32, 40, 128, ffb);
    CHECK(fctx != NULL, "frame ctx");
    if (!fctx) return;
    CGContextSetRGBFillColor(fctx, &blue);
    CFAttributedStringRef text = mb_ct_attributed_create("AAAA AAAA AAAA");
    CHECK(text != NULL, "frame attr");
    if (text) {
        CTFramesetterRef fs = CTFramesetterCreateWithAttributedString(text);
        CHECK(fs != NULL, "framesetter create");
        mb_ct_attributed_release(text);
        if (fs) {
            CGPathRef path = CGPathCreateMutable();
            CHECK(path != NULL, "frame path");
            if (path) {
                CGPathAddRect(path, NULL, &(CGRect){ { 0, 0 }, { 30, 40 } });
                CTFrameRef frame = CTFramesetterCreateFrame(fs, path);
                CHECK(frame != NULL && CTFrameGetLineCount(frame) == 3,
                      "frame wraps to 3 lines");
                if (frame) {
                    CTFrameDraw(frame, fctx);
                    CHECK(px_eq(ffb, 128, 32, 40, 1, 0, 0, 0, 255, 255),
                          "frame line1 ink");
                    CHECK(px_eq(ffb, 128, 32, 40, 1, 10, 0, 0, 255, 255),
                          "frame line2 ink");
                    CHECK(px_eq(ffb, 128, 32, 40, 1, 20, 0, 0, 255, 255),
                          "frame line3 ink");
                    CTFrameRelease(frame);
                }
                CGPathRef shortp = CGPathCreateMutable();
                CGPathAddRect(shortp, NULL, &(CGRect){ { 0, 0 }, { 30, 15 } });
                CTFrameRef shortf = CTFramesetterCreateFrame(fs, shortp);
                CHECK(shortf != NULL && CTFrameGetLineCount(shortf) == 1,
                      "frame clips vertically");
                if (shortf) CTFrameRelease(shortf);
                CGPathRelease(shortp);
                CHECK(CTFramesetterCreateFrame(fs, NULL) == NULL,
                      "frame NULL path");
                CGPathRelease(path);
            }
            CTFramesetterRelease(fs);
        }
    }

    /* Empty path (bbox zero) yields NULL. */
    CFAttributedStringRef ax = mb_ct_attributed_create("A");
    CTFramesetterRef fxs = CTFramesetterCreateWithAttributedString(ax);
    CGPathRef emptyp = CGPathCreateMutable();
    CHECK(fxs && emptyp &&
          CTFramesetterCreateFrame(fxs, emptyp) == NULL, "frame empty path");
    if (emptyp) CGPathRelease(emptyp);
    if (fxs) CTFramesetterRelease(fxs);
    if (ax) mb_ct_attributed_release(ax);
    CGContextRelease(fctx);
}

static void test_real_fonts(void) {
    unsigned char ttf[1024];
    size_t n = build_synth_ttf(ttf, sizeof(ttf));
    CHECK(n > 0, "synth TTF build");
    if (!n) return;
    CHECK(CTFontManagerRegisterFontData("SynthTest", ttf, n) == 1,
          "register synth TTF");
    CGFloat sz20 = 20.0;
    CTFontRef font = CTFontCreateWithNameAndSize("SynthTest", &sz20);
    CHECK(font != NULL, "create synth font");
    if (!font) return;
    CHECK(CTFontGetGlyphForChar(font, 'A') == 1, "synth glyph A");
    CHECK(CTFontGetGlyphForChar(font, 'B') == 2, "synth glyph B");
    CHECK(CTFontGetGlyphForChar(font, 'C') == 0, "synth glyph C missing");
    CGFloat v = -1;
    CTFontGetAscent(font, &v);
    CHECK(v == 16.0, "synth ascent 16");
    CTFontGetDescent(font, &v);
    CHECK(v == 4.0, "synth descent 4");
    CTFontGetLeading(font, &v);
    CHECK(v == 0.0, "synth leading 0");
    CTFontGetSize(font, &v);
    CHECK(v == 20.0, "synth size 20");
    CTFontGetAdvanceForGlyph(font, 1, &v);
    CHECK(v == 12.0, "synth advance 12");

    unsigned char fb[32 * 32 * 4];
    memset(fb, 0, sizeof(fb));
    CGContextRef ctx = CGContextCreateWithBitmap(32, 32, 128, fb);
    CHECK(ctx != NULL, "realfont ctx");
    if (ctx) {
        CGColorComponents blue = { 0, 0, 1, 1 };
        CGContextSetRGBFillColor(ctx, &blue);
        CTLineRef line = CTLineCreateWithString(font, "A");
        CHECK(line != NULL, "synth line A");
        if (line) {
            CGFloat a = 0, d = 0, l = 0, w = 0;
            CTLineGetTypographicBounds(line, &a, &d, &l, &w);
            CHECK(a == 16 && d == 4 && l == 0 && w == 12, "synth line bounds");
            CGPoint o = { 2.25, 2.25 };
            CTLineDraw(ctx, line, &o);
            CHECK(px_eq(fb, 128, 32, 32, 4, 29, 0, 0, 143, 143),
                  "synth AA corner 143");
            CHECK(px_eq(fb, 128, 32, 32, 5, 29, 0, 0, 191, 191),
                  "synth AA edge 191");
            CHECK(px_eq(fb, 128, 32, 32, 10, 20, 0, 0, 255, 255),
                  "synth interior full");
            CHECK(px_eq(fb, 128, 32, 32, 21, 29, 0, 0, 0, 0),
                  "synth outside transparent");
            CTLineRelease(line);
        }
        clear_all(ctx, 32, 32);
        line = CTLineCreateWithString(font, "B");
        CHECK(line != NULL, "synth composite line B");
        if (line) {
            CGPoint o = { 2, 2 };
            CTLineDraw(ctx, line, &o);
            CHECK(count_px(fb, 128, 32, 32, 0, 0, 255, 255) == 224,
                  "composite glyph count 224");
            CTLineRelease(line);
        }
        CGContextRelease(ctx);
    }
    CTFontRelease(font);

    unsigned char otto[28];
    memset(otto, 0, sizeof(otto));
    otto[0] = 'O'; otto[1] = 'T'; otto[2] = 'T'; otto[3] = 'O';
    put16(otto + 4, 1);
    put32(otto + 12, 0x68656164u);
    put32(otto + 20, 28);
    put32(otto + 24, 0);
    CHECK(CTFontManagerRegisterFontData("OttoTest", otto, sizeof(otto)) == 0,
          "CFF font fails explicitly");
    CHECK(mb_cg_last_error()[0] != '\0', "CFF error text");

    static const char *const paths[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        NULL
    };
    const char *djpath = getenv("MB_FONT_PATH");
    int loaded = 0;
    for (int i = -1; i < 3 && !loaded; i++) {
        const char *p = (i < 0) ? djpath : paths[i];
        if (!p || !p[0]) continue;
        FILE *fp = fopen(p, "rb");
        if (!fp) continue;
        fclose(fp);
        if (CTFontManagerRegisterFontsForURL(p, 0)) loaded = 1;
    }
    if (loaded) {
        CGFloat sz24 = 24.0;
        CTFontRef dj = CTFontCreateWithNameAndSize("DejaVu Sans", &sz24);
        if (!dj) dj = CTFontCreateWithNameAndSize("DejaVuSans", &sz24);
        CHECK(dj != NULL, "DejaVu real font create");
        if (dj) {
            CHECK(CTFontGetGlyphForChar(dj, 'H') != 0, "DejaVu glyph H");
            unsigned char dfb[64 * 64 * 4];
            memset(dfb, 0, sizeof(dfb));
            CGContextRef dctx = CGContextCreateWithBitmap(64, 64, 256, dfb);
            if (dctx) {
                CGColorComponents white = { 1, 1, 1, 1 };
                CGContextSetRGBFillColor(dctx, &white);
                CTLineRef dl = CTLineCreateWithString(dj, "HH");
                CHECK(dl != NULL, "DejaVu line");
                if (dl) {
                    CGFloat a = 0, d = 0, l = 0, w = 0;
                    CTLineGetTypographicBounds(dl, &a, &d, &l, &w);
                    CHECK(a > 0 && d > 0 && w > 0, "DejaVu bounds");
                    CGPoint o = { 2.5, 4.5 };
                    CTLineDraw(dctx, dl, &o);
                    CHECK(count_px(dfb, 256, 64, 64, 255, 255, 255, 255) > 0,
                          "DejaVu opaque glyph pixels");
                    CHECK(count_partial_alpha(dfb, 256, 64, 64) > 0,
                          "DejaVu antialiased edge pixels");
                    CHECK(count_nonzero_alpha(dfb, 256, 64, 64) > 0,
                          "DejaVu coverage present");
                    CTLineRelease(dl);
                }
                CGContextRelease(dctx);
            }
            CTFontRelease(dj);
        }
    } else {
        printf("note: DejaVu font not found; synthetic real-font checks only\n");
    }
}

int main(void) {
    test_rects();
    test_stroke_and_paths();
    test_alpha_and_images();
    test_text();
    test_present_hook();
    test_ctm_and_state();
    test_clip_and_paths();
    test_line_style();
    test_blend_offscreen_colors();
    test_gradients();
    test_attributed_framesetter();
    test_real_fonts();
    if (failures) {
        fprintf(stderr, "cg-host-test: %d failure(s)\n", failures);
        return 1;
    }
    printf("OK cg-host-test\n");
    return 0;
}
