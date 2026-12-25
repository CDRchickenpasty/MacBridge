/*
 * agent-f-ct-kerning.c — guest test: legacy kern format 0 table parsing
 * (TrueType version 0), CTFontGetKerningForGlyphs, CTLine width/draw
 * cursor advance, attributed run-boundary behavior and bitmap fallback.
 * Prints "OK agent-f-ct-kerning fnv=<hash>".
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"
#include "../../../src/mb_ct.h"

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

/* Synthetic TTF with kern pairs gid1->gid2 = -100, gid2->gid1 = +50. */
static mb_size build_synth_ttf(unsigned char *out, mb_size cap) {
    unsigned char glyf[64];
    mb_size gl = 0;
    for (mb_size i = 0; i < sizeof(glyf); i++) glyf[i] = 0;
    put16(glyf + gl, 1); gl += 2;
    put16(glyf + gl, 100); gl += 2;
    put16(glyf + gl, 0); gl += 2;
    put16(glyf + gl, 900); gl += 2;
    put16(glyf + gl, 700); gl += 2;
    put16(glyf + gl, 3); gl += 2;
    put16(glyf + gl, 0); gl += 2;
    glyf[gl++] = 0x21;
    glyf[gl++] = 0x21;
    glyf[gl++] = 0x11;
    glyf[gl++] = 0x21;
    put16(glyf + gl, 100); gl += 2;
    put16(glyf + gl, 800); gl += 2;
    put16(glyf + gl, (unsigned)(unsigned short)(short)-800); gl += 2;
    put16(glyf + gl, 700); gl += 2;
    put16(glyf + gl, (unsigned)(unsigned short)(short)-1); gl += 2;
    for (int i = 0; i < 8; i++) glyf[gl++] = 0;
    put16(glyf + gl, 0x0003); gl += 2;
    put16(glyf + gl, 1); gl += 2;
    put16(glyf + gl, 300); gl += 2;
    put16(glyf + gl, 200); gl += 2;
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
    for (int i = 0; i < 36; i++) hhea[i] = 0;
    put32(hhea, 0x00010000u);
    put16(hhea + 4, 800);
    put16(hhea + 6, (unsigned)(unsigned short)(short)-200);
    put16(hhea + 8, 0);
    put16(hhea + 34, 3);
    unsigned char maxp[6];
    put32(maxp, 0x00010000u);
    put16(maxp + 4, 3);
    unsigned char head[54];
    for (int i = 0; i < 54; i++) head[i] = 0;
    put32(head, 0x00010000u);
    put16(head + 18, 1000);
    put16(head + 50, 1);
    unsigned char cmap[52];
    for (int i = 0; i < 52; i++) cmap[i] = 0;
    put16(cmap, 0);
    put16(cmap + 2, 1);
    put16(cmap + 4, 3);
    put16(cmap + 6, 1);
    put32(cmap + 8, 12);
    unsigned char *s = cmap + 12;
    put16(s, 4);
    put16(s + 2, 40);
    put16(s + 4, 0);
    put16(s + 6, 6);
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
    unsigned char kern[30];
    for (int i = 0; i < 30; i++) kern[i] = 0;
    put16(kern + 0, 0);
    put16(kern + 2, 1);
    put16(kern + 4, 0);
    put16(kern + 6, 26);
    put16(kern + 8, 0x0001);
    put16(kern + 10, 2);
    put16(kern + 18, 1);
    put16(kern + 20, 2);
    put16(kern + 22, (unsigned)(unsigned short)(short)-100);
    put16(kern + 24, 2);
    put16(kern + 26, 1);
    put16(kern + 28, 50);
    mb_size nt = 8;
    for (mb_size i = 0; i < cap; i++) out[i] = 0;
    put32(out, 0x00010000u);
    put16(out + 4, (unsigned)nt);
    mb_size off = 12 + nt * 16;
    for (mb_size t = 0; t < nt; t++) {
        unsigned tag;
        const unsigned char *data;
        mb_size len;
        if (t == 0) { tag = 0x636D6170u; data = cmap; len = 52; }
        else if (t == 1) { tag = 0x676C7966u; data = glyf; len = gl; }
        else if (t == 2) { tag = 0x68656164u; data = head; len = 54; }
        else if (t == 3) { tag = 0x68686561u; data = hhea; len = 36; }
        else if (t == 4) { tag = 0x686D7478u; data = hmtx; len = 12; }
        else if (t == 5) { tag = 0x6B65726Eu; data = kern; len = 30; }
        else if (t == 6) { tag = 0x6C6F6361u; data = loca; len = 16; }
        else { tag = 0x6D617870u; data = maxp; len = 6; }
        off = (off + 3) & ~(mb_size)3;
        if (off + len > cap) return 0;
        put32(out + 12 + t * 16, tag);
        put32(out + 12 + t * 16 + 8, (unsigned)off);
        put32(out + 12 + t * 16 + 12, (unsigned)len);
        for (mb_size i = 0; i < len; i++) out[off + i] = data[i];
        off += len;
    }
    return off;
}

static unsigned char g_ttf[1024];

int main(void) {
    const int W = 32, H = 32;
    const mb_size stride = 128;
    unsigned char fb1[32 * 32 * 4];
    unsigned char fb2[32 * 32 * 4];
    af_zero(fb1, sizeof(fb1));
    af_zero(fb2, sizeof(fb2));
    mb_size n = build_synth_ttf(g_ttf, sizeof(g_ttf));
    if (!n) mb_fail("agent-f-ct-kerning", 1);
    if (!CTFontManagerRegisterFontData("Wave4Kern", g_ttf, n))
        mb_fail("agent-f-ct-kerning", 2);
    CGFloat size20 = 20.0;
    CTFontRef font = CTFontCreateWithNameAndSize("Wave4Kern", &size20);
    if (!font) mb_fail("agent-f-ct-kerning", 3);
    CGFloat k = 0.0;
    if (CTFontGetKerningForGlyphs(font, 1, 2, &k) != 1 || k != -2.0)
        mb_fail("agent-f-ct-kerning", 4);
    if (CTFontGetKerningForGlyphs(font, 2, 1, &k) != 1 || k != 1.0)
        mb_fail("agent-f-ct-kerning", 5);
    if (CTFontGetKerningForGlyphs(font, 1, 1, &k) != 0 || k != 0.0)
        mb_fail("agent-f-ct-kerning", 6);
    CTLineRef line = CTLineCreateWithString(font, "AB");
    if (!line) mb_fail("agent-f-ct-kerning", 7);
    CGFloat asc = 0.0, desc = 0.0, lead = 0.0, width = 0.0;
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (width != 22.0) mb_fail("agent-f-ct-kerning", 8);

    CGContextRef c1 = CGContextCreateWithBitmap(32, 32, 128, fb1);
    CGContextRef c2 = CGContextCreateWithBitmap(32, 32, 128, fb2);
    if (!c1 || !c2) mb_fail("agent-f-ct-kerning", 9);
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(c1, &blue);
    CGContextSetRGBFillColor(c2, &blue);
    CGPoint o = { 2.25, 2.25 };
    CTLineDraw(c1, line, &o);
    CTLineRelease(line);

    CTLineRef la = CTLineCreateWithString(font, "A");
    CTLineRef lb = CTLineCreateWithString(font, "B");
    if (!la || !lb) mb_fail("agent-f-ct-kerning", 10);
    CGPoint oa = { 2.25, 2.25 };
    CGPoint ob = { 12.25, 2.25 };
    CTLineDraw(c2, la, &oa);
    CTLineDraw(c2, lb, &ob);
    CTLineRelease(la);
    CTLineRelease(lb);
    for (mb_size i = 0; i < sizeof(fb1); i++)
        if (fb1[i] != fb2[i]) mb_fail("agent-f-ct-kerning", 11);
    af_expect_px("agent-f-ct-kerning", 12, fb1, stride, W, H,
                 4, 29, 0, 0, 143, 143);
    CGContextRelease(c1);
    CGContextRelease(c2);

    /* Bitmap face has no kern table. */
    CTFontRef bmp = CTFontCreateWithName("Helvetica", &size20);
    if (!bmp) mb_fail("agent-f-ct-kerning", 13);
    if (CTFontGetKerningForGlyphs(bmp, 1, 2, &k) != 0 || k != 0.0)
        mb_fail("agent-f-ct-kerning", 14);
    line = CTLineCreateWithString(bmp, "AB");
    if (!line) mb_fail("agent-f-ct-kerning", 15);
    CTLineGetTypographicBounds(line, NULL, NULL, NULL, &width);
    if (width != 24.0) mb_fail("agent-f-ct-kerning", 16);
    CTLineRelease(line);

    /* Attributed runs: kern within one run only. */
    CFAttributedStringRef attr = mb_ct_attributed_create("AB");
    if (!attr) mb_fail("agent-f-ct-kerning", 17);
    mb_ct_attributed_set_font(attr, font, 0, 2);
    line = CTLineCreateWithAttributedString(attr);
    if (!line) mb_fail("agent-f-ct-kerning", 18);
    CTLineGetTypographicBounds(line, NULL, NULL, NULL, &width);
    if (width != 22.0) mb_fail("agent-f-ct-kerning", 19);
    CTLineRelease(line);
    mb_ct_attributed_set_font(attr, bmp, 1, 1);
    line = CTLineCreateWithAttributedString(attr);
    if (!line) mb_fail("agent-f-ct-kerning", 20);
    CTLineGetTypographicBounds(line, NULL, NULL, NULL, &width);
    if (width != 24.0) mb_fail("agent-f-ct-kerning", 21);
    CTLineRelease(line);
    mb_ct_attributed_release(attr);
    CTFontRelease(bmp);
    CTFontRelease(font);

    for (mb_size i = 0; i < sizeof(fb1); i++) fb1[i] = 0;
    CGContextRef c3 = CGContextCreateWithBitmap(32, 32, 128, fb1);
    if (!c3) mb_fail("agent-f-ct-kerning", 22);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(c3, &red);
    CGContextFillRect(c3, &(CGRect){ { 0.0, 0.0 }, { 1.0, 1.0 } });
    af_expect_px("agent-f-ct-kerning", 23, fb1, stride, W, H,
                 0, 31, 255, 0, 0, 255);
    CGContextRelease(c3);
    af_print_ok_hash("agent-f-ct-kerning", af_fnv1a(fb1, sizeof(fb1)));
    return 0;
}
