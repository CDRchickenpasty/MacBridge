/*
 * cg_png.c — own zlib inflate + PNG decoder and minimal CGImageSource
 * for agent F Wave 4 (DF4.2 option a).
 *
 * Supports stored, fixed-Huffman and dynamic-Huffman deflate blocks,
 * 8-bit gray (0), RGB (2), gray+alpha (4) and RGBA (6) PNGs, filters
 * 0..4, and no interlace.  The result is a premultiplied RGBA8888
 * CGImage.  Invalid or unsupported input returns NULL with
 * mb_cg_last_error() set; no external libpng/zlib is used.
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PNG_MAX_RAW (16u * 1024u * 1024u)
#define PNG_MAX_DIM (1u << 20)

/* ---------------------------------------------------------------- inflate */

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
    size_t max;
} png_out_t;

static int out_byte(png_out_t *out, uint8_t b) {
    if (out->len >= out->max) return 0;
    if (out->len == out->cap) {
        size_t ncap = out->cap ? out->cap * 2 : 256;
        if (ncap > out->max) ncap = out->max;
        if (ncap <= out->cap) return 0;
        uint8_t *nd = (uint8_t *)realloc(out->data, ncap);
        if (!nd) return 0;
        out->data = nd;
        out->cap = ncap;
    }
    out->data[out->len++] = b;
    return 1;
}

typedef struct {
    const uint8_t *in;
    size_t in_len;
    size_t in_pos;
    uint32_t bitbuf;
    int bitcnt;
} zbits_t;

static int z_bits(zbits_t *z, int n, uint32_t *out) {
    if (n == 0) {
        *out = 0;
        return 1;
    }
    while (z->bitcnt < n) {
        if (z->in_pos >= z->in_len) return 0;
        z->bitbuf |= (uint32_t)z->in[z->in_pos++] << z->bitcnt;
        z->bitcnt += 8;
    }
    *out = z->bitbuf & ((1u << n) - 1u);
    z->bitbuf >>= n;
    z->bitcnt -= n;
    return 1;
}

static void z_align(zbits_t *z) {
    int drop = z->bitcnt & 7;
    if (drop > 0) {
        z->bitbuf >>= drop;
        z->bitcnt -= drop;
    }
}

typedef struct {
    uint16_t count[16];
    uint16_t first_code[16];
    uint16_t first_index[16];
    uint16_t *symbols;
    int max_len;
} huff_t;

static void huff_free(huff_t *h) {
    if (!h) return;
    free(h->symbols);
    h->symbols = NULL;
    h->max_len = 0;
}

static int huff_build(huff_t *h, const uint8_t *lengths, int n,
                      int allow_empty) {
    memset(h, 0, sizeof(*h));
    if (n <= 0 || n > 320) return 0;
    for (int i = 0; i < n; i++) {
        if (lengths[i] > 15) return 0;
        if (lengths[i]) h->count[lengths[i]]++;
    }
    int total = 0;
    for (int len = 1; len <= 15; len++) total += h->count[len];
    if (total == 0) return allow_empty ? 1 : 0;
    int left = 1;
    for (int len = 1; len <= 15; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return 0;
    }
    uint32_t code = 0;
    int idx = 0;
    for (int len = 1; len <= 15; len++) {
        h->first_code[len] = (uint16_t)code;
        h->first_index[len] = (uint16_t)idx;
        code = (code + h->count[len]) << 1;
        idx += h->count[len];
        if (h->count[len]) h->max_len = len;
    }
    h->symbols = (uint16_t *)malloc((size_t)total * sizeof(uint16_t));
    if (!h->symbols) return 0;
    uint16_t offs[16];
    int o = 0;
    for (int len = 1; len <= 15; len++) {
        offs[len] = (uint16_t)o;
        o += h->count[len];
    }
    for (int i = 0; i < n; i++) {
        if (lengths[i]) h->symbols[offs[lengths[i]]++] = (uint16_t)i;
    }
    return 1;
}

static int huff_decode(zbits_t *z, const huff_t *h, int *sym_out) {
    if (!h || h->max_len <= 0) return 0;
    uint32_t code = 0;
    for (int len = 1; len <= h->max_len; len++) {
        uint32_t bit = 0;
        if (!z_bits(z, 1, &bit)) return 0;
        code = (code << 1) | bit;
        if (h->count[len] && code >= h->first_code[len]) {
            uint32_t delta = code - h->first_code[len];
            if (delta < h->count[len]) {
                *sym_out = h->symbols[h->first_index[len] + (int)delta];
                return 1;
            }
        }
    }
    return 0;
}

static const uint16_t g_len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43,
    51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const uint8_t g_len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
    4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const uint16_t g_dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257,
    385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289,
    16385, 24577
};
static const uint8_t g_dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
    9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

static int z_decode_block(zbits_t *z, const huff_t *lit, const huff_t *dist,
                          png_out_t *out) {
    for (;;) {
        int sym = 0;
        if (!huff_decode(z, lit, &sym)) {
            mb_cg_set_error("PNG inflate: bad literal/length code");
            return 0;
        }
        if (sym < 256) {
            if (!out_byte(out, (uint8_t)sym)) {
                mb_cg_set_error("PNG image data too large");
                return 0;
            }
            continue;
        }
        if (sym == 256) return 1;
        int li = sym - 257;
        if (li < 0 || li >= 29) {
            mb_cg_set_error("PNG inflate: invalid length code");
            return 0;
        }
        uint32_t extra = 0;
        if (g_len_extra[li] && !z_bits(z, g_len_extra[li], &extra)) {
            mb_cg_set_error("PNG inflate: truncated length");
            return 0;
        }
        size_t mlen = (size_t)g_len_base[li] + (size_t)extra;
        int dsym = 0;
        if (!huff_decode(z, dist, &dsym) || dsym >= 30) {
            mb_cg_set_error("PNG inflate: bad distance code");
            return 0;
        }
        uint32_t dextra = 0;
        if (g_dist_extra[dsym] && !z_bits(z, g_dist_extra[dsym], &dextra)) {
            mb_cg_set_error("PNG inflate: truncated distance");
            return 0;
        }
        size_t d = (size_t)g_dist_base[dsym] + (size_t)dextra;
        if (d == 0 || d > out->len) {
            mb_cg_set_error("PNG inflate: invalid distance");
            return 0;
        }
        for (size_t k = 0; k < mlen; k++) {
            uint8_t b = out->data[out->len - d];
            if (!out_byte(out, b)) {
                mb_cg_set_error("PNG image data too large");
                return 0;
            }
        }
    }
}

static int z_fixed_block(zbits_t *z, png_out_t *out) {
    uint8_t ll[288];
    uint8_t dl[32];
    int i;
    for (i = 0; i <= 143; i++) ll[i] = 8;
    for (; i <= 255; i++) ll[i] = 9;
    for (; i <= 279; i++) ll[i] = 7;
    for (; i <= 287; i++) ll[i] = 8;
    for (i = 0; i < 32; i++) dl[i] = 5;
    huff_t lit, dist;
    memset(&lit, 0, sizeof(lit));
    memset(&dist, 0, sizeof(dist));
    if (!huff_build(&lit, ll, 288, 0) || !huff_build(&dist, dl, 32, 0)) {
        huff_free(&lit);
        huff_free(&dist);
        mb_cg_set_error("PNG inflate: out of memory");
        return 0;
    }
    int ok = z_decode_block(z, &lit, &dist, out);
    huff_free(&lit);
    huff_free(&dist);
    return ok;
}

static const uint8_t g_cl_order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

static int z_dynamic_block(zbits_t *z, png_out_t *out) {
    uint32_t hlit = 0, hdist = 0, hclen = 0;
    if (!z_bits(z, 5, &hlit) || !z_bits(z, 5, &hdist) ||
        !z_bits(z, 4, &hclen)) {
        mb_cg_set_error("PNG inflate: truncated dynamic header");
        return 0;
    }
    int nlit = (int)hlit + 257;
    int ndist = (int)hdist + 1;
    int ncl = (int)hclen + 4;
    if (nlit > 288 || ndist > 32) {
        mb_cg_set_error("PNG inflate: bad dynamic code counts");
        return 0;
    }
    uint8_t cl[19];
    memset(cl, 0, sizeof(cl));
    for (int i = 0; i < ncl; i++) {
        uint32_t v = 0;
        if (!z_bits(z, 3, &v)) {
            mb_cg_set_error("PNG inflate: truncated code lengths");
            return 0;
        }
        cl[g_cl_order[i]] = (uint8_t)v;
    }
    huff_t clh;
    if (!huff_build(&clh, cl, 19, 0)) {
        mb_cg_set_error("PNG inflate: bad code-length tree");
        return 0;
    }
    uint8_t lengths[320];
    memset(lengths, 0, sizeof(lengths));
    int total = nlit + ndist;
    int i = 0;
    while (i < total) {
        int sym = 0;
        if (!huff_decode(z, &clh, &sym)) {
            huff_free(&clh);
            mb_cg_set_error("PNG inflate: bad code-length code");
            return 0;
        }
        if (sym <= 15) {
            lengths[i++] = (uint8_t)sym;
        } else if (sym == 16) {
            if (i == 0) {
                huff_free(&clh);
                mb_cg_set_error("PNG inflate: repeat with no previous");
                return 0;
            }
            uint32_t rep = 0;
            if (!z_bits(z, 2, &rep)) {
                huff_free(&clh);
                mb_cg_set_error("PNG inflate: truncated repeat");
                return 0;
            }
            rep += 3;
            if ((size_t)rep > (size_t)(total - i)) {
                huff_free(&clh);
                mb_cg_set_error("PNG inflate: repeat overflow");
                return 0;
            }
            uint8_t prev = lengths[i - 1];
            while (rep--) lengths[i++] = prev;
        } else if (sym == 17 || sym == 18) {
            uint32_t rep = 0;
            int bits = (sym == 17) ? 3 : 7;
            if (!z_bits(z, bits, &rep)) {
                huff_free(&clh);
                mb_cg_set_error("PNG inflate: truncated zero repeat");
                return 0;
            }
            rep += (sym == 17) ? 3u : 11u;
            if ((size_t)rep > (size_t)(total - i)) {
                huff_free(&clh);
                mb_cg_set_error("PNG inflate: zero repeat overflow");
                return 0;
            }
            while (rep--) lengths[i++] = 0;
        } else {
            huff_free(&clh);
            mb_cg_set_error("PNG inflate: bad code-length symbol");
            return 0;
        }
    }
    huff_free(&clh);
    if (lengths[256] == 0) {
        mb_cg_set_error("PNG inflate: missing end-of-block code");
        return 0;
    }
    huff_t lit, dist;
    memset(&lit, 0, sizeof(lit));
    memset(&dist, 0, sizeof(dist));
    if (!huff_build(&lit, lengths, nlit, 0)) {
        mb_cg_set_error("PNG inflate: bad literal/length tree");
        return 0;
    }
    if (!huff_build(&dist, lengths + nlit, ndist, 1)) {
        huff_free(&lit);
        mb_cg_set_error("PNG inflate: bad distance tree");
        return 0;
    }
    int ok = z_decode_block(z, &lit, &dist, out);
    huff_free(&lit);
    huff_free(&dist);
    return ok;
}

static int z_inflate(const uint8_t *in, size_t in_len, png_out_t *out) {
    if (!in || in_len < 2) {
        mb_cg_set_error("PNG inflate: truncated zlib header");
        return 0;
    }
    uint8_t cmf = in[0];
    uint8_t flg = in[1];
    if ((cmf & 0x0Fu) != 8u || (cmf >> 4) > 7u) {
        mb_cg_set_error("PNG inflate: unsupported zlib compression");
        return 0;
    }
    if ((((uint32_t)cmf << 8) | (uint32_t)flg) % 31u != 0u) {
        mb_cg_set_error("PNG inflate: bad zlib header check");
        return 0;
    }
    if (flg & 0x20u) {
        mb_cg_set_error("PNG inflate: preset dictionary unsupported");
        return 0;
    }
    zbits_t z;
    memset(&z, 0, sizeof(z));
    z.in = in;
    z.in_len = in_len;
    z.in_pos = 2;
    int final = 0;
    while (!final) {
        uint32_t f = 0, type = 0;
        if (!z_bits(&z, 1, &f) || !z_bits(&z, 2, &type)) {
            mb_cg_set_error("PNG inflate: truncated block header");
            return 0;
        }
        final = (int)f;
        if (type == 0) {
            z_align(&z);
            uint32_t len = 0, nlen = 0;
            if (!z_bits(&z, 16, &len) || !z_bits(&z, 16, &nlen)) {
                mb_cg_set_error("PNG inflate: truncated stored header");
                return 0;
            }
            if (((len ^ nlen) & 0xFFFFu) != 0xFFFFu) {
                mb_cg_set_error("PNG inflate: stored length check failed");
                return 0;
            }
            for (uint32_t i = 0; i < len; i++) {
                uint32_t b = 0;
                if (!z_bits(&z, 8, &b)) {
                    mb_cg_set_error("PNG inflate: truncated stored block");
                    return 0;
                }
                if (!out_byte(out, (uint8_t)b)) {
                    mb_cg_set_error("PNG image data too large");
                    return 0;
                }
            }
        } else if (type == 1) {
            if (!z_fixed_block(&z, out)) return 0;
        } else if (type == 2) {
            if (!z_dynamic_block(&z, out)) return 0;
        } else {
            mb_cg_set_error("PNG inflate: invalid block type");
            return 0;
        }
    }
    return 1;
}

/* ---------------------------------------------------------------- PNG */

static uint32_t png_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int png_paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = p >= a ? p - a : a - p;
    int pb = p >= b ? p - b : b - p;
    int pc = p >= c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

static uint8_t png_premul(uint8_t v, uint8_t a) {
    return (uint8_t)(((unsigned)v * (unsigned)a + 127u) / 255u);
}

CGImageRef CGImageCreateWithPNGData(const uint8_t *data, size_t length) {
    mb_cg_clear_last_error();
    if (!data || length == 0) {
        mb_cg_set_error("PNG data is NULL or empty");
        return NULL;
    }
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A,
                                    0x1A, 0x0A };
    if (length < 8 || memcmp(data, sig, 8) != 0) {
        mb_cg_set_error("not a PNG (bad signature)");
        return NULL;
    }
    uint32_t width = 0, height = 0;
    int channels = 0;
    int have_ihdr = 0, have_iend = 0;
    size_t pos = 8;
    int chunk_index = 0;
    uint8_t *idat = NULL;
    size_t idat_len = 0, idat_cap = 0;
    uint8_t *rgba = NULL;
    png_out_t raw;
    memset(&raw, 0, sizeof(raw));
    raw.max = PNG_MAX_RAW;

    while (pos < length) {
        if (length - pos < 12) {
            mb_cg_set_error("truncated PNG chunk header");
            goto fail;
        }
        uint32_t clen = png_be32(data + pos);
        if (clen > 0x7FFFFFFFu) {
            mb_cg_set_error("bad PNG chunk length");
            goto fail;
        }
        if ((size_t)clen > length - pos - 12) {
            mb_cg_set_error("truncated PNG chunk data");
            goto fail;
        }
        const uint8_t *type = data + pos + 4;
        const uint8_t *cdata = data + pos + 8;
        size_t next = pos + 12 + (size_t)clen;
        if (chunk_index == 0 && memcmp(type, "IHDR", 4) != 0) {
            mb_cg_set_error("PNG first chunk is not IHDR");
            goto fail;
        }
        if (memcmp(type, "IHDR", 4) == 0) {
            if (have_ihdr) {
                mb_cg_set_error("duplicate PNG IHDR");
                goto fail;
            }
            if (clen != 13) {
                mb_cg_set_error("bad PNG IHDR length");
                goto fail;
            }
            width = png_be32(cdata);
            height = png_be32(cdata + 4);
            uint8_t depth = cdata[8];
            uint8_t ct = cdata[9];
            uint8_t comp = cdata[10];
            uint8_t filt = cdata[11];
            uint8_t inter = cdata[12];
            if (width == 0 || height == 0) {
                mb_cg_set_error("PNG zero dimension");
                goto fail;
            }
            if (width > PNG_MAX_DIM || height > PNG_MAX_DIM) {
                mb_cg_set_error("PNG dimensions too large");
                goto fail;
            }
            if (depth != 8) {
                mb_cg_set_error("unsupported PNG bit depth (only 8)");
                goto fail;
            }
            if (ct == 0) channels = 1;
            else if (ct == 2) channels = 3;
            else if (ct == 4) channels = 2;
            else if (ct == 6) channels = 4;
            else {
                mb_cg_set_error("unsupported PNG color type");
                goto fail;
            }
            if (comp != 0 || filt != 0) {
                mb_cg_set_error("unsupported PNG compression/filter method");
                goto fail;
            }
            if (inter != 0) {
                mb_cg_set_error("interlaced PNG unsupported");
                goto fail;
            }
            have_ihdr = 1;
        } else if (memcmp(type, "IDAT", 4) == 0) {
            if (!have_ihdr) {
                mb_cg_set_error("PNG IDAT before IHDR");
                goto fail;
            }
            if (clen > 0) {
                if (idat_len > SIZE_MAX - clen) {
                    mb_cg_set_error("PNG IDAT too large");
                    goto fail;
                }
                size_t need = idat_len + (size_t)clen;
                if (need > idat_cap) {
                    size_t ncap = idat_cap ? idat_cap * 2 : 1024;
                    while (ncap < need) {
                        if (ncap > SIZE_MAX / 2) {
                            ncap = need;
                            break;
                        }
                        ncap *= 2;
                    }
                    uint8_t *ni = (uint8_t *)realloc(idat, ncap);
                    if (!ni) {
                        mb_cg_set_error("out of memory");
                        goto fail;
                    }
                    idat = ni;
                    idat_cap = ncap;
                }
                memcpy(idat + idat_len, cdata, (size_t)clen);
                idat_len = need;
            }
        } else if (memcmp(type, "IEND", 4) == 0) {
            if (!have_ihdr) {
                mb_cg_set_error("PNG IEND before IHDR");
                goto fail;
            }
            if (clen != 0) {
                mb_cg_set_error("bad PNG IEND length");
                goto fail;
            }
            have_iend = 1;
            pos = next;
            break;
        } else if (memcmp(type, "PLTE", 4) == 0) {
            if (!have_ihdr) {
                mb_cg_set_error("PNG PLTE before IHDR");
                goto fail;
            }
            if (clen == 0 || clen % 3 != 0 || clen > 768) {
                mb_cg_set_error("bad PNG PLTE");
                goto fail;
            }
        } else if (memcmp(type, "tRNS", 4) == 0) {
            mb_cg_set_error("PNG tRNS transparency unsupported");
            goto fail;
        } else if (type[0] >= 'A' && type[0] <= 'Z') {
            mb_cg_set_error("unknown critical PNG chunk");
            goto fail;
        }
        pos = next;
        chunk_index++;
    }
    if (!have_ihdr) {
        mb_cg_set_error("PNG missing IHDR");
        goto fail;
    }
    if (!have_iend) {
        mb_cg_set_error("PNG missing IEND");
        goto fail;
    }
    if (idat_len == 0) {
        mb_cg_set_error("PNG missing IDAT");
        goto fail;
    }
    size_t row = (size_t)width * (size_t)channels + 1;
    if (row > PNG_MAX_RAW || (size_t)height > PNG_MAX_RAW / row) {
        mb_cg_set_error("PNG image too large");
        goto fail;
    }
    size_t raw_size = row * (size_t)height;
    if (!z_inflate(idat, idat_len, &raw) || raw.len < raw_size) {
        if (!mb_cg_has_error())
            mb_cg_set_error("PNG decompressed data too short");
        goto fail;
    }
    size_t stride = (size_t)width * (size_t)channels;
    size_t bpp = (size_t)channels;
    for (size_t y = 0; y < (size_t)height; y++) {
        uint8_t *rowp = raw.data + y * (stride + 1);
        uint8_t f = rowp[0];
        uint8_t *out = rowp + 1;
        const uint8_t *up =
            (y > 0) ? raw.data + (y - 1) * (stride + 1) + 1 : NULL;
        if (f > 4) {
            mb_cg_set_error("bad PNG filter type");
            goto fail;
        }
        for (size_t i = 0; i < stride; i++) {
            int a = (i >= bpp) ? (int)out[i - bpp] : 0;
            int b = up ? (int)up[i] : 0;
            int c = (up && i >= bpp) ? (int)up[i - bpp] : 0;
            int v = out[i];
            if (f == 1) v += a;
            else if (f == 2) v += b;
            else if (f == 3) v += (a + b) >> 1;
            else if (f == 4) v += png_paeth(a, b, c);
            out[i] = (uint8_t)v;
        }
    }
    size_t pixels = (size_t)width * (size_t)height;
    if (pixels > SIZE_MAX / 4) {
        mb_cg_set_error("PNG image too large");
        goto fail;
    }
    rgba = (uint8_t *)malloc(pixels * 4);
    if (!rgba) {
        mb_cg_set_error("out of memory");
        goto fail;
    }
    for (size_t y = 0; y < (size_t)height; y++) {
        const uint8_t *src = raw.data + y * (stride + 1) + 1;
        uint8_t *dst = rgba + y * (size_t)width * 4;
        for (size_t x = 0; x < (size_t)width; x++) {
            uint8_t *p = dst + x * 4;
            if (channels == 1) {
                uint8_t g = src[x];
                p[0] = g;
                p[1] = g;
                p[2] = g;
                p[3] = 255;
            } else if (channels == 2) {
                uint8_t g = src[x * 2];
                uint8_t a = src[x * 2 + 1];
                uint8_t pg = png_premul(g, a);
                p[0] = pg;
                p[1] = pg;
                p[2] = pg;
                p[3] = a;
            } else if (channels == 3) {
                p[0] = src[x * 3];
                p[1] = src[x * 3 + 1];
                p[2] = src[x * 3 + 2];
                p[3] = 255;
            } else {
                uint8_t r = src[x * 4];
                uint8_t g = src[x * 4 + 1];
                uint8_t b = src[x * 4 + 2];
                uint8_t a = src[x * 4 + 3];
                p[0] = png_premul(r, a);
                p[1] = png_premul(g, a);
                p[2] = png_premul(b, a);
                p[3] = a;
            }
        }
    }
    CGImageRef img = CGImageCreateWithRGBA(width, height, 0, rgba);
    if (!img) {
        mb_cg_set_error("out of memory");
        goto fail;
    }
    free(rgba);
    free(raw.data);
    free(idat);
    return img;

fail:
    free(rgba);
    free(raw.data);
    free(idat);
    return NULL;
}

/* ---------------------------------------------------------------- CGImageSource */

CGImageSourceRef CGImageSourceCreateWithData(const uint8_t *data,
                                             size_t length) {
    mb_cg_clear_last_error();
    if (!data || length == 0) {
        mb_cg_set_error("CGImageSourceCreateWithData: NULL or empty data");
        return NULL;
    }
    struct mb_cg_image_source *src =
        (struct mb_cg_image_source *)calloc(1, sizeof(*src));
    if (!src) {
        mb_cg_set_error("CGImageSourceCreateWithData: out of memory");
        return NULL;
    }
    src->data = (uint8_t *)malloc(length);
    if (!src->data) {
        free(src);
        mb_cg_set_error("CGImageSourceCreateWithData: out of memory");
        return NULL;
    }
    memcpy(src->data, data, length);
    src->length = length;
    return src;
}

CGImageRef CGImageSourceCreateImageAtIndex(CGImageSourceRef source,
                                           size_t index) {
    mb_cg_clear_last_error();
    if (!source) {
        mb_cg_set_error("CGImageSourceCreateImageAtIndex: NULL source");
        return NULL;
    }
    if (index != 0) {
        mb_cg_set_error("CGImageSourceCreateImageAtIndex: index out of range");
        return NULL;
    }
    return CGImageCreateWithPNGData(source->data, source->length);
}

size_t CGImageSourceGetCount(CGImageSourceRef source) {
    return source ? 1 : 0;
}

void CGImageSourceRelease(CGImageSourceRef source) {
    if (!source) return;
    free(source->data);
    free(source);
}
