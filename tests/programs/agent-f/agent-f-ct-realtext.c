/*
 * agent-f-ct-realtext.c — guest test: synthetic TrueType glyf font
 * registration, glyph cmap lookup, metrics/advance queries, antialiased
 * outline coverage (including a composite glyph), explicit CFF failure
 * and optional DejaVu Sans system-font coverage.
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
    put16(s + 34, 0);
    put16(s + 36, 0);
    put16(s + 38, 0);

    for (mb_size i = 0; i < cap; i++) out[i] = 0;
    put32(out, 0x00010000u);
    put16(out + 4, 7);
    mb_size off = 12 + 7 * 16;
    for (int t = 0; t < 7; t++) {
        unsigned tag;
        const unsigned char *data;
        mb_size len;
        if (t == 0) { tag = 0x636D6170u; data = cmap; len = 52; }
        else if (t == 1) { tag = 0x676C7966u; data = glyf; len = gl; }
        else if (t == 2) { tag = 0x68656164u; data = head; len = 54; }
        else if (t == 3) { tag = 0x68686561u; data = hhea; len = 36; }
        else if (t == 4) { tag = 0x686D7478u; data = hmtx; len = 12; }
        else if (t == 5) { tag = 0x6C6F6361u; data = loca; len = 16; }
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
static unsigned char g_dfb[64 * 64 * 4];

int main(void) {
    const int W = 32, H = 32;
    const mb_size stride = 128;
    unsigned char fb[32 * 32 * 4];
    af_zero(fb, sizeof(fb));
    unsigned char *ttf = g_ttf;
    mb_size n = build_synth_ttf(ttf, sizeof(g_ttf));
    if (!n) mb_fail("agent-f-ct-realtext", 1);
    if (!CTFontManagerRegisterFontData("SynthTest", ttf, n))
        mb_fail("agent-f-ct-realtext", 2);
    CGFloat size20 = 20.0;
    CTFontRef font = CTFontCreateWithNameAndSize("SynthTest", &size20);
    if (!font) mb_fail("agent-f-ct-realtext", 3);
    if (CTFontGetGlyphForChar(font, 'A') != 1 ||
        CTFontGetGlyphForChar(font, 'B') != 2 ||
        CTFontGetGlyphForChar(font, 'C') != 0)
        mb_fail("agent-f-ct-realtext", 4);
    CGFloat v = 0.0;
    CTFontGetAscent(font, &v);
    if (v != 16.0) mb_fail("agent-f-ct-realtext", 5);
    CTFontGetDescent(font, &v);
    if (v != 4.0) mb_fail("agent-f-ct-realtext", 6);
    CTFontGetLeading(font, &v);
    if (v != 0.0) mb_fail("agent-f-ct-realtext", 7);
    CTFontGetSize(font, &v);
    if (v != 20.0) mb_fail("agent-f-ct-realtext", 8);
    CTFontGetAdvanceForGlyph(font, 1, &v);
    if (v != 12.0) mb_fail("agent-f-ct-realtext", 9);

    CGContextRef ctx = CGContextCreateWithBitmap(32, 32, 128, fb);
    if (!ctx) mb_fail("agent-f-ct-realtext", 10);
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);
    CTLineRef line = CTLineCreateWithString(font, "A");
    if (!line) mb_fail("agent-f-ct-realtext", 11);
    CGFloat asc = 0.0, desc = 0.0, lead = 0.0, width = 0.0;
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (asc != 16.0 || desc != 4.0 || lead != 0.0 || width != 12.0)
        mb_fail("agent-f-ct-realtext", 12);
    CGPoint o1 = { 2.25, 2.25 };
    CTLineDraw(ctx, line, &o1);
    af_expect_px("agent-f-ct-realtext", 13, fb, stride, W, H,
                 4, 29, 0, 0, 143, 143);
    af_expect_px("agent-f-ct-realtext", 14, fb, stride, W, H,
                 5, 29, 0, 0, 191, 191);
    af_expect_px("agent-f-ct-realtext", 15, fb, stride, W, H,
                 10, 20, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-realtext", 16, fb, stride, W, H,
                 21, 29, 0, 0, 0, 0);
    CTLineRelease(line);

    CGRect all = { { 0.0, 0.0 }, { 32.0, 32.0 } };
    CGContextClearRect(ctx, &all);
    line = CTLineCreateWithString(font, "B");
    if (!line) mb_fail("agent-f-ct-realtext", 17);
    CGPoint o2 = { 2.0, 2.0 };
    CTLineDraw(ctx, line, &o2);
    af_expect_count("agent-f-ct-realtext", 18, fb, stride, W, H,
                    0, 0, 255, 255, 224);
    af_expect_px("agent-f-ct-realtext", 19, fb, stride, W, H,
                 10, 25, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-realtext", 20, fb, stride, W, H,
                 9, 25, 0, 0, 0, 0);
    CTLineRelease(line);
    CTFontRelease(font);

    unsigned char otto[28];
    for (int i = 0; i < 28; i++) otto[i] = 0;
    otto[0] = 'O'; otto[1] = 'T'; otto[2] = 'T'; otto[3] = 'O';
    put16(otto + 4, 1);
    put32(otto + 12, 0x68656164u);
    put32(otto + 20, 28);
    put32(otto + 24, 0);
    if (CTFontManagerRegisterFontData("OttoTest", otto, sizeof(otto)) != 0)
        mb_fail("agent-f-ct-realtext", 21);
    if (!mb_cg_has_error()) mb_fail("agent-f-ct-realtext", 22);

    CGFloat size24 = 24.0;
    CTFontRef dj = CTFontCreateWithNameAndSize("DejaVu Sans", &size24);
    if (dj) {
        if (CTFontGetGlyphForChar(dj, 'H') == 0)
            mb_fail("agent-f-ct-realtext", 23);
        unsigned char *dfb = g_dfb;
        af_zero(dfb, sizeof(g_dfb));
        CGContextRef dctx = CGContextCreateWithBitmap(64, 64, 256, dfb);
        if (!dctx) mb_fail("agent-f-ct-realtext", 24);
        CGColorComponents white = { 1.0, 1.0, 1.0, 1.0 };
        CGContextSetRGBFillColor(dctx, &white);
        CTLineRef dl = CTLineCreateWithString(dj, "HH");
        if (!dl) mb_fail("agent-f-ct-realtext", 25);
        CTLineGetTypographicBounds(dl, &asc, &desc, &lead, &width);
        if (!(asc > 0.0) || !(desc > 0.0) || !(width > 0.0))
            mb_fail("agent-f-ct-realtext", 26);
        CGPoint od = { 2.5, 4.5 };
        CTLineDraw(dctx, dl, &od);
        unsigned int full = af_count_px(dfb, 256, 64, 64, 255, 255, 255, 255);
        unsigned int partial = 0;
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) {
                unsigned char a = dfb[(mb_size)y * 256 + (mb_size)x * 4 + 3];
                if (a > 0 && a < 255) partial++;
            }
        if (full == 0 || partial == 0) mb_fail("agent-f-ct-realtext", 27);
        CTLineRelease(dl);
        CGContextRelease(dctx);
        CTFontRelease(dj);
    }

    CGContextClearRect(ctx, &all);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGRect mark = { { 0.0, 0.0 }, { 1.0, 1.0 } };
    CGContextFillRect(ctx, &mark);
    af_expect_px("agent-f-ct-realtext", 28, fb, stride, W, H,
                 0, 31, 255, 0, 0, 255);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-ct-realtext", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
