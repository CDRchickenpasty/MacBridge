/*
 * agent-f-ct-measure.c — guest test: glyph IDs and typographic bounds for
 * the built-in bitmap face (scale 1/2, empty string, non-ASCII fallback).
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"
#include "../../../src/mb_ct.h"

static int same(double a, double b) {
    return a == b;
}

int main(void) {
    unsigned int h = 2166136261u;
    CGFloat size7 = 7.0;
    CGFloat size14 = 14.0;
    CTFontRef font = CTFontCreateWithName("Helvetica", &size7);
    if (!font) mb_fail("agent-f-ct-measure", 1);
    CTFontRef big = CTFontCreateWithName("Helvetica", &size14);
    if (!big) mb_fail("agent-f-ct-measure", 2);
    CTFontRef dflt = CTFontCreateWithName("Helvetica", 0);
    if (!dflt) mb_fail("agent-f-ct-measure", 3);

    uint32_t g;
    g = CTFontGetGlyphForChar(font, 'H');
    if (g != 41) mb_fail("agent-f-ct-measure", 4);
    h = af_fnv_u32(h, g);
    g = CTFontGetGlyphForChar(font, ' ');
    if (g != 1) mb_fail("agent-f-ct-measure", 5);
    g = CTFontGetGlyphForChar(font, '~');
    if (g != 95) mb_fail("agent-f-ct-measure", 6);
    g = CTFontGetGlyphForChar(font, '!');
    if (g != 2) mb_fail("agent-f-ct-measure", 7);
    if (CTFontGetGlyphForChar(font, 0x7F) != 0)
        mb_fail("agent-f-ct-measure", 8);
    if (CTFontGetGlyphForChar(font, 0xE9) != 0)
        mb_fail("agent-f-ct-measure", 9);
    if (CTFontGetGlyphForChar(0, 'A') != 0)
        mb_fail("agent-f-ct-measure", 10);

    CGFontRef cgfont = CGFontCreateWithName("Helvetica");
    if (!cgfont) mb_fail("agent-f-ct-measure", 11);
    g = CGFontGetGlyphForChar(cgfont, 'A');
    if (g != 34) mb_fail("agent-f-ct-measure", 12);
    h = af_fnv_u32(h, g);
    CGFontRelease(cgfont);

    CGFloat a = 0.0, d = 0.0, l = 0.0, w = 0.0;
    CTLineRef line = CTLineCreateWithString(font, "Hello");
    if (!line) mb_fail("agent-f-ct-measure", 13);
    CTLineGetTypographicBounds(line, &a, &d, &l, &w);
    if (!same(a, 7.0) || !same(d, 1.0) || !same(l, 2.0) || !same(w, 30.0))
        mb_fail("agent-f-ct-measure", 14);
    h = af_fnv_u32(h, 300u);
    CTLineRelease(line);

    line = CTLineCreateWithString(font, "HH");
    if (!line) mb_fail("agent-f-ct-measure", 15);
    CTLineGetTypographicBounds(line, 0, 0, 0, &w);
    if (!same(w, 12.0)) mb_fail("agent-f-ct-measure", 16);
    CTLineRelease(line);

    line = CTLineCreateWithString(font, "");
    if (!line) mb_fail("agent-f-ct-measure", 17);
    CTLineGetTypographicBounds(line, &a, &d, &l, &w);
    if (!same(a, 7.0) || !same(w, 0.0)) mb_fail("agent-f-ct-measure", 18);
    CTLineRelease(line);

    line = CTLineCreateWithString(font, "\xC3\xA9");
    if (!line) mb_fail("agent-f-ct-measure", 19);
    CTLineGetTypographicBounds(line, 0, 0, 0, &w);
    if (!same(w, 6.0)) mb_fail("agent-f-ct-measure", 20);
    CTLineRelease(line);

    line = CTLineCreateWithString(font, "A B");
    if (!line) mb_fail("agent-f-ct-measure", 21);
    CTLineGetTypographicBounds(line, 0, 0, 0, &w);
    if (!same(w, 18.0)) mb_fail("agent-f-ct-measure", 22);
    CTLineRelease(line);

    line = CTLineCreateWithString(big, "Hello");
    if (!line) mb_fail("agent-f-ct-measure", 23);
    CTLineGetTypographicBounds(line, &a, &d, &l, &w);
    if (!same(a, 14.0) || !same(d, 2.0) || !same(l, 4.0) || !same(w, 60.0))
        mb_fail("agent-f-ct-measure", 24);
    CTLineRelease(line);

    line = CTLineCreateWithString(dflt, "Hello");
    if (!line) mb_fail("agent-f-ct-measure", 25);
    CTLineGetTypographicBounds(line, 0, 0, 0, &w);
    if (!same(w, 30.0)) mb_fail("agent-f-ct-measure", 26);
    CTLineRelease(line);

    CTLineGetTypographicBounds(0, &a, &d, &l, &w);
    if (!same(a, 0.0) || !same(d, 0.0) || !same(l, 0.0) || !same(w, 0.0))
        mb_fail("agent-f-ct-measure", 27);

    CTFontRelease(dflt);
    CTFontRelease(big);
    CTFontRelease(font);
    af_print_ok_hash("agent-f-ct-measure", h);
    return 0;
}
