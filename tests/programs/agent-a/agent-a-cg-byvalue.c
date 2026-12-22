/*
 * agent-a-cg-byvalue.c — guest test: Apple by-value CoreGraphics symbol
 * variants (Wave 3) translated to F's pointer-form core.
 *
 * Calls the Apple spellings: CGRect in d0-d3, four CGFloats in d0-d3,
 * CGFloat in d0, CGPoint/CGCurve in d0-d5, CGContextDrawImage with the
 * image in x1.  x1 (not an argument of the by-value FP calls) is zeroed
 * first so the adapter's legacy pointer-form probe is deterministic.
 * Pixel expectations mirror agent F's pointer-form guest tests
 * (tests/programs/agent-f/agent-f-cg-*.c) on main 054dec2.
 * Prints "OK agent-a-cg-byvalue" on success.
 */
#include "agent_a_test.h"

typedef struct { double x, y; } CGPoint;
typedef struct { double width, height; } CGSize;
typedef struct { CGPoint origin; CGSize size; } CGRect;

extern void *CGContextCreateWithBitmap(unsigned long width,
                                       unsigned long height,
                                       unsigned long bytes_per_row,
                                       unsigned char *rgba);
extern void CGContextRelease(void *ctx);
extern void CGContextSetRGBFillColor(void *ctx, double r, double g,
                                     double b, double a);
extern void CGContextSetRGBStrokeColor(void *ctx, double r, double g,
                                       double b, double a);
extern void CGContextSetAlpha(void *ctx, double alpha);
extern void CGContextSetLineWidth(void *ctx, double width);
extern void CGContextFillRect(void *ctx, CGRect rect);
extern void CGContextStrokeRect(void *ctx, CGRect rect);
extern void CGContextClearRect(void *ctx, CGRect rect);
extern void CGContextMoveToPoint(void *ctx, double x, double y);
extern void CGContextAddLineToPoint(void *ctx, double x, double y);
extern void CGContextAddCurveToPoint(void *ctx, double cp1x, double cp1y,
                                     double cp2x, double cp2y,
                                     double x, double y);
extern void CGContextClosePath(void *ctx);
extern void CGContextFillPath(void *ctx);
extern void CGContextStrokePath(void *ctx);
extern void *CGImageCreateWithRGBA(unsigned long width,
                                   unsigned long height,
                                   unsigned long bytes_per_row,
                                   const unsigned char *rgba);
extern void CGImageRelease(void *image);
extern void CGContextDrawImage(void *ctx, CGRect rect, void *image);

/* x1 is not an argument of the by-value FP calls: clear it so the
 * adapter's legacy pointer-form probe sees no stale guest pointer. */
#define AA_ZERO_X1() __asm__ volatile("mov x1, #0" ::: "x1")

static const char *const kName = "agent-a-cg-byvalue";

static void expect_px(int code, const unsigned char *fb, int x, int y,
                      unsigned char r, unsigned char g, unsigned char b,
                      unsigned char a) {
    const unsigned char *p = fb + (unsigned long)y * 64UL +
                             (unsigned long)x * 4UL;
    if (p[0] != r || p[1] != g || p[2] != b || p[3] != a)
        aa_fail(kName, code);
}

static unsigned int count_px(const unsigned char *fb, unsigned char r,
                             unsigned char g, unsigned char b,
                             unsigned char a) {
    const volatile unsigned char *p = (const volatile unsigned char *)fb;
    unsigned int n = 0;
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            unsigned long o = (unsigned long)y * 64UL +
                              (unsigned long)x * 4UL;
            if (p[o] == r && p[o + 1] == g && p[o + 2] == b && p[o + 3] == a)
                n++;
        }
    }
    return n;
}

int main(void) {
    unsigned char fb[16 * 16 * 4];
    aa_zero(fb, sizeof(fb));

    if (CGContextCreateWithBitmap(16, 16, 63, fb) != 0)
        aa_fail(kName, 1);
    if (CGContextCreateWithBitmap(16, 16, 64, 0) != 0)
        aa_fail(kName, 2);
    void *ctx = CGContextCreateWithBitmap(16, 16, 64, fb);
    if (!ctx) aa_fail(kName, 3);

    /* By-value four-CGFloat fill color and CGRect fill. */
    AA_ZERO_X1();
    CGContextSetRGBFillColor(ctx, 1.0, 0.0, 0.0, 1.0);
    CGRect r = { { 2.0, 3.0 }, { 4.0, 5.0 } };
    AA_ZERO_X1();
    CGContextFillRect(ctx, r);
    expect_px(4, fb, 2, 8, 255, 0, 0, 255);
    expect_px(5, fb, 5, 12, 255, 0, 0, 255);
    if (count_px(fb, 255, 0, 0, 255) != 20) aa_fail(kName, 6);
    expect_px(7, fb, 2, 7, 0, 0, 0, 0);
    expect_px(8, fb, 6, 8, 0, 0, 0, 0);

    AA_ZERO_X1();
    CGContextClearRect(ctx, r);
    if (count_px(fb, 0, 0, 0, 0) != 256) aa_fail(kName, 9);

    AA_ZERO_X1();
    CGContextSetRGBFillColor(ctx, 0.0, 0.0, 1.0, 1.0);
    CGRect r2 = { { 10.0, 10.0 }, { 2.0, 2.0 } };
    AA_ZERO_X1();
    CGContextFillRect(ctx, r2);
    expect_px(10, fb, 10, 4, 0, 0, 255, 255);
    expect_px(11, fb, 11, 5, 0, 0, 255, 255);
    if (count_px(fb, 0, 0, 255, 255) != 4) aa_fail(kName, 12);

    /* By-value CGFloat alpha: opaque blue at 50% over transparent. */
    CGRect all = { { 0.0, 0.0 }, { 16.0, 16.0 } };
    AA_ZERO_X1();
    CGContextClearRect(ctx, all);
    AA_ZERO_X1();
    CGContextSetRGBFillColor(ctx, 0.0, 0.0, 1.0, 1.0);
    AA_ZERO_X1();
    CGContextSetAlpha(ctx, 0.5);
    CGRect quarter = { { 0.0, 0.0 }, { 4.0, 4.0 } };
    AA_ZERO_X1();
    CGContextFillRect(ctx, quarter);
    expect_px(13, fb, 3, 15, 0, 0, 128, 128);
    AA_ZERO_X1();
    CGContextSetAlpha(ctx, 1.0);
    AA_ZERO_X1();
    CGContextClearRect(ctx, all);

    /* By-value DrawImage: rect in d0-d3, image in x1. */
    unsigned char red_px[4] = { 255, 0, 0, 255 };
    void *img = CGImageCreateWithRGBA(1, 1, 4, red_px);
    if (!img) aa_fail(kName, 14);
    CGRect dst = { { 4.0, 4.0 }, { 2.0, 2.0 } };
    CGContextDrawImage(ctx, dst, img);
    expect_px(15, fb, 4, 10, 255, 0, 0, 255);
    expect_px(16, fb, 5, 11, 255, 0, 0, 255);
    if (count_px(fb, 255, 0, 0, 255) != 4) aa_fail(kName, 17);
    CGImageRelease(img);

    /* By-value CGPoint move/line and CGContextStrokePath. */
    AA_ZERO_X1();
    CGContextClearRect(ctx, all);
    AA_ZERO_X1();
    CGContextSetRGBStrokeColor(ctx, 0.0, 1.0, 0.0, 1.0);
    AA_ZERO_X1();
    CGContextSetLineWidth(ctx, 1.0);
    AA_ZERO_X1();
    CGContextMoveToPoint(ctx, 2.5, 2.5);
    AA_ZERO_X1();
    CGContextAddLineToPoint(ctx, 10.5, 2.5);
    CGContextStrokePath(ctx);
    expect_px(18, fb, 2, 13, 0, 255, 0, 255);
    expect_px(19, fb, 6, 13, 0, 255, 0, 255);
    expect_px(20, fb, 10, 13, 0, 255, 0, 255);
    expect_px(21, fb, 1, 13, 0, 0, 0, 0);
    expect_px(22, fb, 6, 12, 0, 0, 0, 0);
    if (count_px(fb, 0, 255, 0, 255) != 9) aa_fail(kName, 23);

    /* By-value curve (six CGFloats in d0-d5) and FillPath. */
    AA_ZERO_X1();
    CGContextClearRect(ctx, all);
    AA_ZERO_X1();
    CGContextSetRGBFillColor(ctx, 1.0, 0.0, 0.0, 1.0);
    AA_ZERO_X1();
    CGContextMoveToPoint(ctx, 2.5, 2.5);
    AA_ZERO_X1();
    CGContextAddCurveToPoint(ctx, 4.5, 12.5, 8.5, 12.5, 10.5, 2.5);
    AA_ZERO_X1();
    CGContextAddLineToPoint(ctx, 2.5, 2.5);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
    expect_px(24, fb, 6, 6, 255, 0, 0, 255);
    expect_px(25, fb, 6, 11, 255, 0, 0, 255);
    expect_px(26, fb, 6, 5, 0, 0, 0, 0);
    expect_px(27, fb, 4, 8, 255, 0, 0, 255);
    expect_px(28, fb, 4, 6, 0, 0, 0, 0);
    expect_px(29, fb, 6, 14, 0, 0, 0, 0);
    expect_px(30, fb, 1, 4, 0, 0, 0, 0);

    /* By-value StrokeRect paints the outline only. */
    AA_ZERO_X1();
    CGContextClearRect(ctx, all);
    AA_ZERO_X1();
    CGContextSetRGBStrokeColor(ctx, 0.0, 1.0, 0.0, 1.0);
    AA_ZERO_X1();
    CGContextSetLineWidth(ctx, 1.0);
    CGRect box = { { 2.0, 3.0 }, { 4.0, 5.0 } };
    AA_ZERO_X1();
    CGContextStrokeRect(ctx, box);
    if (count_px(fb, 0, 255, 0, 255) == 0) aa_fail(kName, 31);
    expect_px(32, fb, 4, 10, 0, 0, 0, 0);

    CGContextRelease(ctx);
    return aa_pass(kName);
}
