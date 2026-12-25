/*
 * agent-f-cg-png.c — guest test: own inflate + PNG decoder (stored and
 * fixed-Huffman deflate, gray/RGB/gray+alpha/RGBA, filters 0..4),
 * CGImageSource over one PNG buffer and explicit invalid-PNG errors.
 * Prints "OK agent-f-cg-png fnv=<hash>".
 */
#include "agent_f_test.h"
#include "../../../src/mb_cg.h"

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

typedef struct {
    unsigned char *buf;
    mb_size cap;
    mb_size len;
    unsigned bitbuf;
    int bitcnt;
    int failed;
} bw_t;

static void bw_bit(bw_t *b, unsigned bit) {
    if (b->failed) return;
    b->bitbuf |= (bit & 1u) << b->bitcnt;
    b->bitcnt++;
    if (b->bitcnt == 8) {
        if (b->len >= b->cap) {
            b->failed = 1;
            return;
        }
        b->buf[b->len++] = (unsigned char)b->bitbuf;
        b->bitbuf = 0;
        b->bitcnt = 0;
    }
}

static void bw_bits(bw_t *b, unsigned v, int n) {
    for (int i = 0; i < n; i++) bw_bit(b, (v >> i) & 1u);
}

static void bw_code(bw_t *b, unsigned code, int n) {
    for (int i = n - 1; i >= 0; i--) bw_bit(b, (code >> i) & 1u);
}

static void bw_align(bw_t *b) {
    if (b->failed || b->bitcnt == 0) return;
    if (b->len >= b->cap) {
        b->failed = 1;
        return;
    }
    b->buf[b->len++] = (unsigned char)b->bitbuf;
    b->bitbuf = 0;
    b->bitcnt = 0;
}

static mb_size zlib_stored(unsigned char *out, mb_size cap,
                           const unsigned char *raw, mb_size rawlen) {
    if (rawlen > 65535 || cap < rawlen + 10) return 0;
    mb_size p = 0;
    out[p++] = 0x78;
    out[p++] = 0x01;
    out[p++] = 0x01;
    out[p++] = (unsigned char)(rawlen & 0xFF);
    out[p++] = (unsigned char)((rawlen >> 8) & 0xFF);
    unsigned nlen = ~(unsigned)rawlen & 0xFFFFu;
    out[p++] = (unsigned char)(nlen & 0xFF);
    out[p++] = (unsigned char)((nlen >> 8) & 0xFF);
    for (mb_size i = 0; i < rawlen; i++) out[p + i] = raw[i];
    p += rawlen;
    out[p++] = 0;
    out[p++] = 0;
    out[p++] = 0;
    out[p++] = 0;
    return p;
}

static mb_size zlib_fixed(unsigned char *out, mb_size cap,
                          const unsigned char *raw, mb_size rawlen) {
    if (cap < 8) return 0;
    out[0] = 0x78;
    out[1] = 0x01;
    bw_t b;
    b.buf = out;
    b.cap = cap - 4;
    b.len = 2;
    b.bitbuf = 0;
    b.bitcnt = 0;
    b.failed = 0;
    bw_bits(&b, 1, 1);
    bw_bits(&b, 1, 2);
    for (mb_size i = 0; i < rawlen; i++) {
        unsigned c = raw[i];
        if (c <= 143) bw_code(&b, 0x30u + c, 8);
        else bw_code(&b, 0x190u + (c - 144u), 9);
    }
    bw_code(&b, 0, 7);
    bw_align(&b);
    if (b.failed) return 0;
    mb_size p = b.len;
    out[p++] = 0;
    out[p++] = 0;
    out[p++] = 0;
    out[p++] = 0;
    return p;
}

static int paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = p >= a ? p - a : a - p;
    int pb = p >= b ? p - b : b - p;
    int pc = p >= c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

static mb_size png_chunk(unsigned char *out, mb_size cap, mb_size pos,
                         const char *type, const unsigned char *data,
                         mb_size len) {
    if (pos > cap || cap - pos < 12 + len) return 0;
    put32(out + pos, (unsigned)len);
    for (int i = 0; i < 4; i++) out[pos + 4 + (mb_size)i] = (unsigned char)type[i];
    if (len) for (mb_size i = 0; i < len; i++) out[pos + 8 + i] = data[i];
    put32(out + pos + 8 + len, 0);
    return pos + 12 + len;
}

static mb_size build_png(unsigned char *out, mb_size cap, int w, int h,
                         int channels, int color_type,
                         const unsigned char *pixels, int filter,
                         int ztype) {
    unsigned char raw[128];
    mb_size stride = (mb_size)w * (mb_size)channels;
    if (w <= 0 || h <= 0 || stride == 0) return 0;
    if ((mb_size)h * (stride + 1) > sizeof(raw)) return 0;
    for (int y = 0; y < h; y++) {
        const unsigned char *cur = pixels + (mb_size)y * stride;
        const unsigned char *up =
            (y > 0) ? pixels + (mb_size)(y - 1) * stride : 0;
        unsigned char *dst = raw + (mb_size)y * (stride + 1);
        dst[0] = (unsigned char)filter;
        for (mb_size i = 0; i < stride; i++) {
            int a = (i >= (mb_size)channels) ? cur[i - (mb_size)channels] : 0;
            int b = up ? up[i] : 0;
            int c = (up && i >= (mb_size)channels)
                        ? up[i - (mb_size)channels] : 0;
            int v = cur[i];
            if (filter == 1) v -= a;
            else if (filter == 2) v -= b;
            else if (filter == 3) v -= (a + b) >> 1;
            else if (filter == 4) v -= paeth(a, b, c);
            dst[i + 1] = (unsigned char)v;
        }
    }
    mb_size rawlen = (mb_size)h * (stride + 1);
    unsigned char zded[256];
    mb_size zlen = 0;
    if (ztype == 0) zlen = zlib_stored(zded, sizeof(zded), raw, rawlen);
    else zlen = zlib_fixed(zded, sizeof(zded), raw, rawlen);
    if (!zlen) return 0;
    static const unsigned char sig[8] = { 0x89, 'P', 'N', 'G',
                                          0x0D, 0x0A, 0x1A, 0x0A };
    mb_size pos = 0;
    for (mb_size i = 0; i < 8; i++) out[i] = sig[i];
    pos = 8;
    unsigned char ihdr[13];
    put32(ihdr, (unsigned)w);
    put32(ihdr + 4, (unsigned)h);
    ihdr[8] = 8;
    ihdr[9] = (unsigned char)color_type;
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    pos = png_chunk(out, cap, pos, "IHDR", ihdr, 13);
    if (!pos) return 0;
    pos = png_chunk(out, cap, pos, "IDAT", zded, zlen);
    if (!pos) return 0;
    pos = png_chunk(out, cap, pos, "IEND", raw, 0);
    return pos;
}

static int png_draw(const unsigned char *png, mb_size len, int w, int h,
                    unsigned char *fb) {
    CGImageRef img = CGImageCreateWithPNGData(png, len);
    if (!img) return 0;
    for (mb_size i = 0; i < (mb_size)w * (mb_size)h * 4; i++) fb[i] = 0;
    CGContextRef ctx = CGContextCreateWithBitmap((mb_size)w, (mb_size)h,
                                                 (mb_size)w * 4, fb);
    if (!ctx) {
        CGImageRelease(img);
        return 0;
    }
    CGContextDrawImage(ctx, 0, img);
    CGContextRelease(ctx);
    CGImageRelease(img);
    return 1;
}

static unsigned char g_png[1024];
static unsigned char g_bad[1024];

int main(void) {
    unsigned char fb[16 * 16 * 4];
    af_zero(fb, sizeof(fb));
    unsigned char *png = g_png;
    unsigned char gray[8] = { 10, 20, 30, 40, 50, 60, 70, 80 };
    for (int f = 0; f <= 4; f++) {
        mb_size n = build_png(png, sizeof(g_png), 4, 2, 1, 0, gray, f, 0);
        if (!n) mb_fail("agent-f-cg-png", 1);
        if (!png_draw(png, n, 4, 2, fb)) mb_fail("agent-f-cg-png", 2);
        af_expect_px("agent-f-cg-png", 3, fb, 16, 4, 2, 0, 0, 10, 10, 10, 255);
        af_expect_px("agent-f-cg-png", 4, fb, 16, 4, 2, 3, 0, 40, 40, 40, 255);
        af_expect_px("agent-f-cg-png", 5, fb, 16, 4, 2, 0, 1, 50, 50, 50, 255);
        af_expect_px("agent-f-cg-png", 6, fb, 16, 4, 2, 3, 1, 80, 80, 80, 255);
    }
    mb_size n = build_png(png, sizeof(g_png), 4, 2, 1, 0, gray, 3, 1);
    if (!n) mb_fail("agent-f-cg-png", 7);
    if (!png_draw(png, n, 4, 2, fb)) mb_fail("agent-f-cg-png", 8);
    af_expect_px("agent-f-cg-png", 9, fb, 16, 4, 2, 2, 1, 70, 70, 70, 255);

    unsigned char ga[4] = { 200, 128, 100, 255 };
    n = build_png(png, sizeof(g_png), 2, 1, 2, 4, ga, 0, 0);
    if (!n) mb_fail("agent-f-cg-png", 10);
    if (!png_draw(png, n, 2, 1, fb)) mb_fail("agent-f-cg-png", 11);
    af_expect_px("agent-f-cg-png", 12, fb, 8, 2, 1, 0, 0, 100, 100, 100, 128);
    af_expect_px("agent-f-cg-png", 13, fb, 8, 2, 1, 1, 0, 100, 100, 100, 255);

    unsigned char rgb[12] = { 10, 20, 30, 40, 50, 60,
                              70, 80, 90, 100, 110, 120 };
    n = build_png(png, sizeof(g_png), 2, 2, 3, 2, rgb, 4, 0);
    if (!n) mb_fail("agent-f-cg-png", 14);
    if (!png_draw(png, n, 2, 2, fb)) mb_fail("agent-f-cg-png", 15);
    af_expect_px("agent-f-cg-png", 16, fb, 8, 2, 2, 0, 0, 10, 20, 30, 255);
    af_expect_px("agent-f-cg-png", 17, fb, 8, 2, 2, 1, 1, 100, 110, 120, 255);

    unsigned char rgba[8] = { 255, 0, 0, 128, 0, 200, 100, 255 };
    n = build_png(png, sizeof(g_png), 2, 1, 4, 6, rgba, 1, 0);
    if (!n) mb_fail("agent-f-cg-png", 18);
    if (!png_draw(png, n, 2, 1, fb)) mb_fail("agent-f-cg-png", 19);
    af_expect_px("agent-f-cg-png", 20, fb, 8, 2, 1, 0, 0, 128, 0, 0, 128);
    af_expect_px("agent-f-cg-png", 21, fb, 8, 2, 1, 1, 0, 0, 200, 100, 255);

    /* CGImageSource over one copied PNG buffer. */
    n = build_png(png, sizeof(g_png), 4, 2, 1, 0, gray, 0, 0);
    if (!n) mb_fail("agent-f-cg-png", 22);
    if (CGImageSourceCreateWithData(0, 0) != 0)
        mb_fail("agent-f-cg-png", 23);
    if (!mb_cg_has_error()) mb_fail("agent-f-cg-png", 24);
    CGImageSourceRef src = CGImageSourceCreateWithData(png, n);
    if (!src) mb_fail("agent-f-cg-png", 25);
    if (CGImageSourceGetCount(src) != 1) mb_fail("agent-f-cg-png", 26);
    if (CGImageSourceGetCount(0) != 0) mb_fail("agent-f-cg-png", 27);
    CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0);
    if (!img) mb_fail("agent-f-cg-png", 28);
    for (mb_size i = 0; i < sizeof(fb); i++) fb[i] = 0;
    CGContextRef ctx = CGContextCreateWithBitmap(4, 2, 16, fb);
    if (!ctx) mb_fail("agent-f-cg-png", 29);
    CGContextDrawImage(ctx, 0, img);
    af_expect_px("agent-f-cg-png", 30, fb, 16, 4, 2, 3, 1, 80, 80, 80, 255);
    CGImageRelease(img);
    if (CGImageSourceCreateImageAtIndex(src, 1) != 0)
        mb_fail("agent-f-cg-png", 31);
    if (!mb_cg_has_error()) mb_fail("agent-f-cg-png", 32);
    CGImageSourceRelease(src);

    /* Invalid/unsupported PNGs return NULL with an error. */
    if (CGImageCreateWithPNGData(0, 0) != 0) mb_fail("agent-f-cg-png", 33);
    if (!mb_cg_has_error()) mb_fail("agent-f-cg-png", 34);
    if (CGImageCreateWithPNGData((const unsigned char *)"x", 1) != 0)
        mb_fail("agent-f-cg-png", 35);
    if (!mb_cg_has_error()) mb_fail("agent-f-cg-png", 36);
    unsigned char *bad = g_bad;
    for (mb_size i = 0; i < n; i++) bad[i] = png[i];
    bad[0] = 0;
    if (CGImageCreateWithPNGData(bad, n) != 0) mb_fail("agent-f-cg-png", 37);
    if (!mb_cg_has_error()) mb_fail("agent-f-cg-png", 38);
    for (mb_size i = 0; i < n; i++) bad[i] = png[i];
    bad[25] = 3;
    if (CGImageCreateWithPNGData(bad, n) != 0) mb_fail("agent-f-cg-png", 39);
    for (mb_size i = 0; i < n; i++) bad[i] = png[i];
    bad[24] = 16;
    if (CGImageCreateWithPNGData(bad, n) != 0) mb_fail("agent-f-cg-png", 40);
    for (mb_size i = 0; i < n; i++) bad[i] = png[i];
    bad[28] = 1;
    if (CGImageCreateWithPNGData(bad, n) != 0) mb_fail("agent-f-cg-png", 41);
    if (CGImageCreateWithPNGData(png, n - 5) != 0) mb_fail("agent-f-cg-png", 42);
    if (!mb_cg_has_error()) mb_fail("agent-f-cg-png", 43);
    mb_size f5 = build_png(png, sizeof(g_png), 4, 2, 1, 0, gray, 5, 0);
    if (f5 && CGImageCreateWithPNGData(png, f5) != 0)
        mb_fail("agent-f-cg-png", 44);

    CGContextClearRect(ctx, &(CGRect){ { 0, 0 }, { 4, 2 } });
    CGColorComponents red = { 1.0, 0.0, 0.0, 1.0 };
    CGContextSetRGBFillColor(ctx, &red);
    CGContextFillRect(ctx, &(CGRect){ { 0, 0 }, { 1, 1 } });
    af_expect_px("agent-f-cg-png", 45, fb, 16, 4, 2, 0, 1, 255, 0, 0, 255);
    CGContextRelease(ctx);
    af_print_ok_hash("agent-f-cg-png", af_fnv1a(fb, sizeof(fb)));
    return 0;
}
