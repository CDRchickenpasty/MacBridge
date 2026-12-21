/*
 * agent_f_test.h — shared pixel/checksum helpers for agent F guest tests.
 * Freestanding ARM64; uses only direct Darwin write/exit syscalls.
 */
#ifndef AGENT_F_TEST_H
#define AGENT_F_TEST_H

#include "../arm64_test.h"

static void af_zero(unsigned char *p, mb_size n) {
    for (mb_size i = 0; i < n; i++) p[i] = 0;
}

static int af_px_eq(const unsigned char *fb, mb_size stride, int w, int h,
                    int x, int y, unsigned char r, unsigned char g,
                    unsigned char b, unsigned char a) {
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    const unsigned char *p = fb + (mb_size)y * stride + (mb_size)x * 4;
    return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}

static void af_expect_px(const char *name, int code, const unsigned char *fb,
                         mb_size stride, int w, int h, int x, int y,
                         unsigned char r, unsigned char g, unsigned char b,
                         unsigned char a) {
    if (!af_px_eq(fb, stride, w, h, x, y, r, g, b, a))
        mb_fail(name, code);
}

static unsigned int af_count_px(const unsigned char *fb, mb_size stride,
                                int w, int h, unsigned char r,
                                unsigned char g, unsigned char b,
                                unsigned char a) {
    unsigned int count = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (af_px_eq(fb, stride, w, h, x, y, r, g, b, a)) count++;
    return count;
}

static void af_expect_count(const char *name, int code,
                            const unsigned char *fb, mb_size stride,
                            int w, int h, unsigned char r, unsigned char g,
                            unsigned char b, unsigned char a,
                            unsigned int want) {
    if (af_count_px(fb, stride, w, h, r, g, b, a) != want)
        mb_fail(name, code);
}

static unsigned int af_fnv1a(const unsigned char *p, mb_size n) {
    unsigned int h = 2166136261u;
    for (mb_size i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static unsigned int af_fnv_u32(unsigned int h, unsigned int v) {
    for (int i = 0; i < 4; i++) {
        h ^= (v >> (8 * i)) & 0xffu;
        h *= 16777619u;
    }
    return h;
}

static void af_print_ok_hash(const char *name, unsigned int h) {
    static const char hexdigits[] = "0123456789abcdef";
    char hex[9];
    for (int i = 7; i >= 0; i--) {
        hex[i] = hexdigits[h & 15u];
        h >>= 4;
    }
    hex[8] = '\0';
    mb_puts("OK ");
    mb_puts(name);
    mb_puts(" fnv=");
    mb_puts(hex);
    mb_puts("\n");
}

#endif /* AGENT_F_TEST_H */
