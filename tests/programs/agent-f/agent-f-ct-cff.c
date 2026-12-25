/*
 * agent-f-ct-cff.c — guest test: OpenType CFF ('OTTO') loading, Type 2
 * charstring outlines (local/global subrs, cubic curves), explicit CFF
 * load errors, seac rejection and optional URW Nimbus Sans CFF coverage.
 * Prints "OK agent-f-ct-cff fnv=<hash>".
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

static mb_size w4_index(unsigned char *out, mb_size cap,
                        const unsigned char *const *items,
                        const mb_size *lens, int count) {
    if (cap < 2) return 0;
    put16(out, (unsigned)count);
    mb_size pos = 2;
    if (count == 0) return pos;
    if (cap < 3) return 0;
    out[pos++] = 1;
    mb_size off = 1;
    for (int i = 0; i < count; i++) {
        if (off > 255 || cap < pos + 1) return 0;
        out[pos++] = (unsigned char)off;
        off += lens[i];
        if (off > 255) return 0;
    }
    if (cap < pos + 1) return 0;
    out[pos++] = (unsigned char)off;
    for (int i = 0; i < count; i++) {
        if (cap < pos + lens[i]) return 0;
        for (mb_size k = 0; k < lens[i]; k++) out[pos + k] = items[i][k];
        pos += lens[i];
    }
    return pos;
}

static mb_size build_cff(unsigned char *out, mb_size cap, int variant) {
    static const unsigned char name_data[8] = { 'W', 'a', 'v', 'e', '4',
                                                'C', 'F', 'F' };
    unsigned char cs0[1] = { 14 };
    unsigned char cs1[12] = { 239, 139, 21, 32, 10, 32, 29,
                              253, 180, 139, 5, 14 };
    if (variant == 1) {
        cs1[0] = 139;
        cs1[1] = 139;
        cs1[2] = 139;
        cs1[3] = 139;
        cs1[4] = 14;
        for (int i = 5; i < 12; i++) cs1[i] = 14;
    }
    unsigned char cs2[21] = {
        247, 92, 239, 21,
        139, 247, 42, 247, 42, 247, 92, 247, 192, 247, 92, 8,
        139, 252, 236, 5, 14
    };
    unsigned char gsubr[5] = { 139, 249, 80, 5, 11 };
    unsigned char lsubr[5] = { 249, 180, 139, 5, 11 };
    const unsigned char *name_items[1] = { name_data };
    mb_size name_lens[1] = { 8 };
    const unsigned char *gsubr_items[1] = { gsubr };
    mb_size gsubr_lens[1] = { 5 };
    const unsigned char *lsubr_items[1] = { lsubr };
    mb_size lsubr_lens[1] = { 5 };
    const unsigned char *cs_items[3] = { cs0, cs1, cs2 };
    mb_size cs_lens[3] = { 1, 12, 21 };
    unsigned char name_idx[32];
    unsigned char gsubr_idx[32];
    unsigned char lsubr_idx[32];
    unsigned char cs_idx[80];
    mb_size name_len = w4_index(name_idx, sizeof(name_idx), name_items,
                                name_lens, 1);
    mb_size gsubr_len = w4_index(gsubr_idx, sizeof(gsubr_idx), gsubr_items,
                                 gsubr_lens, 1);
    mb_size lsubr_len = w4_index(lsubr_idx, sizeof(lsubr_idx), lsubr_items,
                                 lsubr_lens, 1);
    mb_size cs_len = w4_index(cs_idx, sizeof(cs_idx), cs_items, cs_lens, 3);
    if (!name_len || !gsubr_len || !lsubr_len || !cs_len) return 0;
    unsigned char top[32];
    mb_size tl = 0;
    top[tl++] = 29;
    put32(top + tl, 0);
    tl += 4;
    top[tl++] = 17;
    top[tl++] = 29;
    put32(top + tl, 6);
    tl += 4;
    top[tl++] = 29;
    put32(top + tl, 0);
    tl += 4;
    top[tl++] = 18;
    {
        static const unsigned char fm[10] = { 0x0A, 0x00, 0x1F, 139, 139,
                                              0x0A, 0x00, 0x1F, 139, 139 };
        for (mb_size i = 0; i < 10; i++) top[tl + i] = fm[i];
        tl += 10;
    }
    top[tl++] = 12;
    top[tl++] = 7;
    const unsigned char *top_items[1] = { top };
    mb_size top_lens[1] = { tl };
    unsigned char top_idx[64];
    mb_size top_len = w4_index(top_idx, sizeof(top_idx), top_items, top_lens,
                               1);
    if (!top_len) return 0;
    mb_size cs_off = 4 + name_len + top_len + 2 + gsubr_len;
    mb_size priv_off = cs_off + cs_len;
    if (variant == 3) {
        put32(top + 1, 0x00FFFFFFu);
    } else {
        put32(top + 1, (unsigned)cs_off);
        put32(top + 12, (unsigned)priv_off);
    }
    top_len = w4_index(top_idx, sizeof(top_idx), top_items, top_lens, 1);
    if (!top_len) return 0;
    unsigned char priv[6];
    priv[0] = 29;
    put32(priv + 1, 6);
    priv[5] = 19;
    mb_size total = 4 + name_len + top_len + 2 + gsubr_len + cs_len + 6 +
                    lsubr_len;
    if (total > cap) return 0;
    mb_size p = 0;
    out[p++] = (variant == 2) ? 2 : 1;
    out[p++] = 0;
    out[p++] = 4;
    out[p++] = 4;
    for (mb_size i = 0; i < name_len; i++) out[p + i] = name_idx[i];
    p += name_len;
    for (mb_size i = 0; i < top_len; i++) out[p + i] = top_idx[i];
    p += top_len;
    put16(out + p, 0);
    p += 2;
    for (mb_size i = 0; i < gsubr_len; i++) out[p + i] = gsubr_idx[i];
    p += gsubr_len;
    for (mb_size i = 0; i < cs_len; i++) out[p + i] = cs_idx[i];
    p += cs_len;
    for (mb_size i = 0; i < 6; i++) out[p + i] = priv[i];
    p += 6;
    for (mb_size i = 0; i < lsubr_len; i++) out[p + i] = lsubr_idx[i];
    p += lsubr_len;
    return p;
}

static mb_size build_otto(unsigned char *out, mb_size cap, int variant,
                          unsigned nglyphs) {
    unsigned char cff[256];
    mb_size cff_len = build_cff(cff, sizeof(cff), variant);
    if (!cff_len) return 0;
    unsigned char hmtx[12];
    for (int i = 0; i < 12; i++) hmtx[i] = 0;
    for (int i = 0; i < 3; i++) {
        put16(hmtx + i * 4, 600);
        put16(hmtx + i * 4 + 2, 0);
    }
    unsigned char hhea[36];
    for (int i = 0; i < 36; i++) hhea[i] = 0;
    put32(hhea, 0x00010000u);
    put16(hhea + 4, 800);
    put16(hhea + 6, (unsigned)(unsigned short)(short)-200);
    put16(hhea + 34, 3);
    unsigned char maxp[6];
    put32(maxp, 0x00005000u);
    put16(maxp + 4, (unsigned)nglyphs);
    unsigned char head[54];
    for (int i = 0; i < 54; i++) head[i] = 0;
    put32(head, 0x00010000u);
    put16(head + 18, 1000);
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
    mb_size nt = 6;
    if (12 + nt * 16 > cap) return 0;
    for (mb_size i = 0; i < cap; i++) out[i] = 0;
    put32(out, 0x4F54544Fu);
    put16(out + 4, (unsigned)nt);
    mb_size off = 12 + nt * 16;
    for (mb_size t = 0; t < nt; t++) {
        unsigned tag;
        const unsigned char *data;
        mb_size len;
        if (t == 0) { tag = 0x43464620u; data = cff; len = cff_len; }
        else if (t == 1) { tag = 0x636D6170u; data = cmap; len = 52; }
        else if (t == 2) { tag = 0x68656164u; data = head; len = 54; }
        else if (t == 3) { tag = 0x68686561u; data = hhea; len = 36; }
        else if (t == 4) { tag = 0x686D7478u; data = hmtx; len = 12; }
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

static unsigned int count_alpha_range(const unsigned char *fb, mb_size stride,
                                      int w, int h, unsigned char lo,
                                      unsigned char hi) {
    unsigned int count = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned char a = fb[(mb_size)y * stride + (mb_size)x * 4 + 3];
            if (a >= lo && a <= hi) count++;
        }
    return count;
}

static unsigned char g_otto[512];

int main(void) {
    const int W = 32, H = 32;
    const mb_size stride = 128;
    unsigned char fb[32 * 32 * 4];
    af_zero(fb, sizeof(fb));
    unsigned char *otto = g_otto;
    mb_size n = build_otto(otto, sizeof(g_otto), 0, 3);
    if (!n) mb_fail("agent-f-ct-cff", 1);
    if (!CTFontManagerRegisterFontData("Wave4CFF", otto, n))
        mb_fail("agent-f-ct-cff", 2);
    CGFloat size20 = 20.0;
    CTFontRef font = CTFontCreateWithNameAndSize("Wave4CFF", &size20);
    if (!font) mb_fail("agent-f-ct-cff", 3);
    if (CTFontGetGlyphForChar(font, 'A') != 1 ||
        CTFontGetGlyphForChar(font, 'B') != 2 ||
        CTFontGetGlyphForChar(font, 'C') != 0)
        mb_fail("agent-f-ct-cff", 4);
    CGFloat v = 0.0;
    CTFontGetAscent(font, &v);
    if (v != 16.0) mb_fail("agent-f-ct-cff", 5);
    CTFontGetDescent(font, &v);
    if (v != 4.0) mb_fail("agent-f-ct-cff", 6);
    CTFontGetAdvanceForGlyph(font, 1, &v);
    if (v != 12.0) mb_fail("agent-f-ct-cff", 7);

    CGContextRef ctx = CGContextCreateWithBitmap(32, 32, 128, fb);
    if (!ctx) mb_fail("agent-f-ct-cff", 8);
    CGColorComponents blue = { 0.0, 0.0, 1.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &blue);
    CTLineRef line = CTLineCreateWithString(font, "A");
    if (!line) mb_fail("agent-f-ct-cff", 9);
    CGFloat asc = 0.0, desc = 0.0, lead = 0.0, width = 0.0;
    CTLineGetTypographicBounds(line, &asc, &desc, &lead, &width);
    if (width != 12.0) mb_fail("agent-f-ct-cff", 10);
    CGPoint o1 = { 2.25, 2.25 };
    CTLineDraw(ctx, line, &o1);
    af_expect_px("agent-f-ct-cff", 11, fb, stride, W, H,
                 4, 29, 0, 0, 143, 143);
    af_expect_px("agent-f-ct-cff", 12, fb, stride, W, H,
                 5, 29, 0, 0, 191, 191);
    af_expect_px("agent-f-ct-cff", 13, fb, stride, W, H,
                 10, 20, 0, 0, 255, 255);
    af_expect_px("agent-f-ct-cff", 14, fb, stride, W, H,
                 21, 29, 0, 0, 0, 0);
    CTLineRelease(line);

    CGRect all = { { 0.0, 0.0 }, { 32.0, 32.0 } };
    CGContextClearRect(ctx, &all);
    line = CTLineCreateWithString(font, "B");
    if (!line) mb_fail("agent-f-ct-cff", 15);
    CGPoint o2 = { 2.0, 2.0 };
    CTLineDraw(ctx, line, &o2);
    if (af_count_px(fb, stride, W, H, 0, 0, 255, 255) == 0)
        mb_fail("agent-f-ct-cff", 16);
    if (count_alpha_range(fb, stride, W, H, 1, 254) == 0)
        mb_fail("agent-f-ct-cff", 17);
    CTLineRelease(line);
    CTFontRelease(font);

    /* seac (4-argument endchar) must not draw. */
    n = build_otto(otto, sizeof(g_otto), 1, 3);
    if (!n) mb_fail("agent-f-ct-cff", 18);
    if (!CTFontManagerRegisterFontData("Wave4Seac", otto, n))
        mb_fail("agent-f-ct-cff", 19);
    CTFontRef sf = CTFontCreateWithNameAndSize("Wave4Seac", &size20);
    if (!sf) mb_fail("agent-f-ct-cff", 20);
    CGContextClearRect(ctx, &all);
    line = CTLineCreateWithString(sf, "A");
    if (!line) mb_fail("agent-f-ct-cff", 21);
    CGPoint o3 = { 2.0, 2.0 };
    CTLineDraw(ctx, line, &o3);
    CTLineRelease(line);
    CTFontRelease(sf);
    if (count_alpha_range(fb, stride, W, H, 1, 255) != 0)
        mb_fail("agent-f-ct-cff", 22);

    /* Explicit load-time errors. */
    n = build_otto(otto, sizeof(g_otto), 2, 3);
    if (!n) mb_fail("agent-f-ct-cff", 23);
    if (CTFontManagerRegisterFontData("Wave4BadHdr", otto, n) != 0)
        mb_fail("agent-f-ct-cff", 24);
    if (!mb_cg_has_error()) mb_fail("agent-f-ct-cff", 25);
    n = build_otto(otto, sizeof(g_otto), 3, 3);
    if (!n) mb_fail("agent-f-ct-cff", 26);
    if (CTFontManagerRegisterFontData("Wave4BadOff", otto, n) != 0)
        mb_fail("agent-f-ct-cff", 27);
    if (!mb_cg_has_error()) mb_fail("agent-f-ct-cff", 28);
    n = build_otto(otto, sizeof(g_otto), 0, 4);
    if (!n) mb_fail("agent-f-ct-cff", 29);
    if (CTFontManagerRegisterFontData("Wave4Mismatch", otto, n) != 0)
        mb_fail("agent-f-ct-cff", 30);
    if (!mb_cg_has_error()) mb_fail("agent-f-ct-cff", 31);

    /* Optional real system CFF font (URW Nimbus Sans when installed). */
    CGFloat size24 = 24.0;
    CTFontRef urw = CTFontCreateWithNameAndSize("Nimbus Sans", &size24);
    if (urw) {
        if (CTFontGetGlyphForChar(urw, 'A') == 0)
            mb_fail("agent-f-ct-cff", 32);
        CGContextClearRect(ctx, &all);
        line = CTLineCreateWithString(urw, "A");
        if (!line) mb_fail("agent-f-ct-cff", 33);
        CGPoint o4 = { 2.0, 2.0 };
        CTLineDraw(ctx, line, &o4);
        if (count_alpha_range(fb, stride, W, H, 1, 255) == 0)
            mb_fail("agent-f-ct-cff", 34);
        CTLineRelease(line);
        CTFontRelease(urw);
    }

    CGContextClearRect(ctx, &all);
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGRect mark = { { 0.0, 0.0 }, { 1.0, 1.0 } };
    CGContextFillRect(ctx, &mark);
    af_expect_px("agent-f-ct-cff", 35, fb, stride, W, H,
                 0, 31, 255, 0, 0, 255);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-ct-cff", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
