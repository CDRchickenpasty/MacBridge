/*
 * agent-a-ct-byvalue.c — guest test: Apple by-value CoreText spelling.
 *
 * CTFontCreateWithName(CFStringRef, CGFloat size in d0, matrix) resolves
 * the name through CFStringGetCStringPtr; CTLineGetTypographicBounds
 * returns the width in v0 with ascent/descent/leading out pointers in
 * x1-x3; CTLineDraw(line, ctx) draws the built-in 5x7 'H' at origin
 * (0,0).  Expectations mirror agent-f-ct-text shifted by (-2, -2).
 * The double comparisons are kept one per if so clang emits no FCCMP
 * (the arm64 engine implements FCMP/FCMPE only).  x4 is zeroed before
 * the bounds call so the adapter sees no stale pointer-form width out
 * pointer.  Prints "OK agent-a-ct-byvalue" on success.
 */
#include "agent_a_test.h"

extern void *CGContextCreateWithBitmap(unsigned long width,
                                       unsigned long height,
                                       unsigned long bytes_per_row,
                                       unsigned char *rgba);
extern void CGContextRelease(void *ctx);
extern void CGContextSetRGBFillColor(void *ctx, double r, double g,
                                     double b, double a);
extern void *CFStringCreateWithCString(void *alloc, const char *s,
                                       unsigned long encoding);
extern void CFRelease(const void *obj);
extern void *CTFontCreateWithName(void *name, double size,
                                  const void *matrix);
extern void CTFontRelease(void *font);
extern void *CTLineCreateWithString(void *font, const char *utf8);
extern void CTLineRelease(void *line);
extern double CTLineGetTypographicBounds(void *line, double *ascent,
                                         double *descent, double *leading);
extern void CTLineDraw(void *line, void *ctx);

static const char *const kName = "agent-a-ct-byvalue";

#define AA_ZERO_X4() __asm__ volatile("mov x4, #0" ::: "x4")

static void expect_px(int code, const unsigned char *fb, int x, int y,
                      unsigned char r, unsigned char g, unsigned char b,
                      unsigned char a) {
    const unsigned char *p = fb + (unsigned long)y * 128UL +
                             (unsigned long)x * 4UL;
    if (p[0] != r || p[1] != g || p[2] != b || p[3] != a)
        aa_fail(kName, code);
}

static unsigned int count_blue(const unsigned char *fb) {
    const volatile unsigned char *p = (const volatile unsigned char *)fb;
    unsigned int n = 0;
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 32; x++) {
            unsigned long o = (unsigned long)y * 128UL +
                              (unsigned long)x * 4UL;
            if (p[o] == 0 && p[o + 1] == 0 && p[o + 2] == 255 &&
                p[o + 3] == 255)
                n++;
        }
    }
    return n;
}

int main(void) {
    unsigned char fb[32 * 16 * 4];
    aa_zero(fb, sizeof(fb));

    void *ctx = CGContextCreateWithBitmap(32, 16, 128, fb);
    if (!ctx) aa_fail(kName, 1);
    CGContextSetRGBFillColor(ctx, 0.0, 0.0, 1.0, 1.0);

    void *cfname = CFStringCreateWithCString(0, "Helvetica", 0x08000100UL);
    if (!cfname) aa_fail(kName, 2);
    void *font = CTFontCreateWithName(cfname, 7.0, 0);
    if (!font) aa_fail(kName, 3);
    void *line = CTLineCreateWithString(font, "H");
    if (!line) aa_fail(kName, 4);

    double asc = 0.0, desc = 0.0, lead = 0.0;
    AA_ZERO_X4();
    double width = CTLineGetTypographicBounds(line, &asc, &desc, &lead);
    if (width != 6.0) aa_fail(kName, 5);
    if (asc != 7.0) aa_fail(kName, 6);
    if (desc != 1.0) aa_fail(kName, 7);
    if (lead != 2.0) aa_fail(kName, 8);
    AA_ZERO_X4();
    if (CTLineGetTypographicBounds(line, 0, 0, 0) != 6.0)
        aa_fail(kName, 9);

    CTLineDraw(line, ctx);
    expect_px(10, fb, 0, 9, 0, 0, 255, 255);
    expect_px(11, fb, 0, 15, 0, 0, 255, 255);
    expect_px(12, fb, 4, 9, 0, 0, 255, 255);
    expect_px(13, fb, 4, 15, 0, 0, 255, 255);
    expect_px(14, fb, 2, 12, 0, 0, 255, 255);
    expect_px(15, fb, 2, 9, 0, 0, 0, 0);
    expect_px(16, fb, 2, 15, 0, 0, 0, 0);
    expect_px(17, fb, 2, 8, 0, 0, 0, 0);
    expect_px(18, fb, 5, 12, 0, 0, 0, 0);
    if (count_blue(fb) != 17) aa_fail(kName, 19);

    CTLineRelease(line);
    CTFontRelease(font);
    CFRelease(cfname);
    CGContextRelease(ctx);
    return aa_pass(kName);
}
