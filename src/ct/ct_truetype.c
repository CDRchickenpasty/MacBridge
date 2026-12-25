/*
 * ct_truetype.c — own TrueType `glyf` subset parser for agent F Wave 3 /
 * Wave 4.  Reads sfnt/ttcf table directories, head, maxp, hhea, hmtx,
 * loca, glyf, cmap (formats 0, 4, 6 and 12) and name (family/full/
 * PostScript).  Simple and XY-offset composite glyphs are expanded into
 * quadratic contours in font units.  OpenType CFF ('OTTO') fonts load
 * through the `CFF ` table (ct_cff.c) and inherit metrics from hhea/hmtx;
 * legacy `kern` format 0 pairs are parsed for CTLine kerning.  No
 * FreeType, fontconfig or other external font library is used.
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TT_MAX_CONTOURS 1024
#define TT_MAX_POINTS 16384
#define TT_MAX_DEPTH 8

struct mb_kern_pair {
    uint32_t key;         /* (left << 16) | right */
    double value;         /* font units */
};

struct mb_ct_ttf {
    int refcount;
    uint8_t *data;
    size_t len;
    uint16_t units_per_em;
    uint16_t num_glyphs;
    int loca_format;
    const uint8_t *loca;
    size_t loca_len;
    const uint8_t *glyf;
    size_t glyf_len;
    const uint8_t *hmtx;
    size_t hmtx_len;
    uint16_t num_h_metrics;
    int16_t ascender;
    int16_t descender;
    int16_t line_gap;
    const uint8_t *cmap_sub;
    size_t cmap_len;
    uint16_t cmap_format;
    char family[64];
    char full[64];
    char ps[64];
    char filename[64];
    struct mb_ct_cff *cff;    /* CFF ('OTTO') outlines, NULL for glyf */
    const uint8_t *kern;
    size_t kern_len;
    struct mb_kern_pair *kern_pairs;
    size_t kern_count;
    size_t kern_cap;
};

/* ---------------------------------------------------------------- byte reads */

static int rd_u8(const uint8_t *d, size_t len, size_t off, uint8_t *out) {
    if (!d || off + 1 > len) return 0;
    *out = d[off];
    return 1;
}

static int rd_u16(const uint8_t *d, size_t len, size_t off, uint16_t *out) {
    if (!d || off + 2 > len) return 0;
    *out = (uint16_t)(((uint16_t)d[off] << 8) | (uint16_t)d[off + 1]);
    return 1;
}

static int rd_s16(const uint8_t *d, size_t len, size_t off, int16_t *out) {
    uint16_t v;
    if (!rd_u16(d, len, off, &v)) return 0;
    *out = (int16_t)v;
    return 1;
}

static int rd_u32(const uint8_t *d, size_t len, size_t off, uint32_t *out) {
    if (!d || off + 4 > len) return 0;
    *out = ((uint32_t)d[off] << 24) | ((uint32_t)d[off + 1] << 16) |
           ((uint32_t)d[off + 2] << 8) | (uint32_t)d[off + 3];
    return 1;
}

/* ---------------------------------------------------------------- names */

static void copy_ascii(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < cap) {
            unsigned char c = (unsigned char)src[i];
            dst[i] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
            i++;
        }
    }
    dst[i] = '\0';
}

static void basename_ascii(char *dst, size_t cap, const char *path) {
    if (!dst || cap == 0) return;
    const char *base = path ? path : "";
    for (const char *p = base; *p; p++)
        if (*p == '/') base = p + 1;
    size_t i = 0;
    while (base[i] && base[i] != '.' && i + 1 < cap) {
        unsigned char c = (unsigned char)base[i];
        dst[i] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        i++;
    }
    dst[i] = '\0';
}

static void decode_name_string(const uint8_t *d, size_t len, size_t off,
                               size_t n, int utf16, char *dst, size_t cap) {
    size_t i = 0;
    size_t out = 0;
    if (!dst || cap == 0) return;
    if (utf16) {
        while (i + 1 < n && out + 1 < cap) {
            unsigned char hi = d[off + i];
            unsigned char lo = d[off + i + 1];
            unsigned char c = hi ? '?' : lo;
            if (c < 0x20 || c >= 0x7F) c = '?';
            dst[out++] = (char)c;
            i += 2;
        }
    } else {
        while (i < n && out + 1 < cap) {
            unsigned char c = d[off + i];
            if (c < 0x20 || c >= 0x7F) c = '?';
            dst[out++] = (char)c;
            i++;
        }
    }
    dst[out] = '\0';
}

static void parse_name_table(struct mb_ct_ttf *ttf, const uint8_t *name,
                             size_t len) {
    uint16_t count = 0;
    uint16_t string_off = 0;
    if (!name || len < 6) return;
    if (!rd_u16(name, len, 2, &count)) return;
    if (!rd_u16(name, len, 4, &string_off)) return;
    for (uint16_t i = 0; i < count; i++) {
        size_t rec = 6 + (size_t)i * 12;
        uint16_t platform, encoding, name_id, nlen, noff;
        if (!rd_u16(name, len, rec + 0, &platform) ||
            !rd_u16(name, len, rec + 2, &encoding) ||
            !rd_u16(name, len, rec + 6, &name_id) ||
            !rd_u16(name, len, rec + 8, &nlen) ||
            !rd_u16(name, len, rec + 10, &noff))
            break;
        (void)encoding;
        if (name_id != 1 && name_id != 4 && name_id != 6) continue;
        if (platform != 3 && platform != 1 && platform != 0) continue;
        size_t start = (size_t)string_off + noff;
        if (start > len || nlen > len - start) continue;
        int utf16 = (platform == 3 || platform == 0);
        char *dst = (name_id == 1) ? ttf->family
                   : (name_id == 4) ? ttf->full
                                    : ttf->ps;
        if (dst[0] == '\0' || platform == 3) {
            char tmp[64];
            decode_name_string(name, len, start, nlen, utf16, tmp,
                               sizeof(tmp));
            if (tmp[0]) copy_ascii(dst, 64, tmp);
        }
    }
}

static void normalize_name(const char *src, char *dst, size_t cap) {
    size_t out = 0;
    if (!dst || cap == 0) return;
    if (src) {
        for (size_t i = 0; src[i] && out + 1 < cap; i++) {
            unsigned char c = (unsigned char)src[i];
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                dst[out++] = (char)c;
        }
    }
    dst[out] = '\0';
}

int mb_ct_ttf_matches_name(struct mb_ct_ttf *ttf, const char *name) {
    if (!ttf || !name) return 0;
    char want[96];
    normalize_name(name, want, sizeof(want));
    if (!want[0]) return 0;
    const char *cands[4] = { ttf->family, ttf->full, ttf->ps, ttf->filename };
    for (int i = 0; i < 4; i++) {
        char have[96];
        normalize_name(cands[i], have, sizeof(have));
        if (have[0] && strcmp(have, want) == 0) return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- cmap */

static int cmap_score(uint16_t platform, uint16_t encoding, uint16_t format) {
    if (format == 12) {
        if (platform == 3 && encoding == 10) return 6;
        if (platform == 0) return 5;
        return 2;
    }
    if (format == 4) {
        if (platform == 3 && encoding == 1) return 5;
        if (platform == 0) return 5;
        if (platform == 3 && encoding == 0) return 3;
        return 1;
    }
    if (format == 6) {
        if (platform == 3 && encoding == 1) return 4;
        if (platform == 0) return 4;
        return 1;
    }
    if (format == 0) {
        if (platform == 1 && encoding == 0) return 2;
        return 1;
    }
    return -1;
}

static void choose_cmap(struct mb_ct_ttf *ttf, const uint8_t *cmap,
                        size_t len) {
    uint16_t n = 0;
    if (!cmap || len < 4) return;
    if (!rd_u16(cmap, len, 2, &n)) return;
    int best = -1;
    for (uint16_t i = 0; i < n; i++) {
        size_t rec = 4 + (size_t)i * 8;
        uint16_t platform, encoding, format;
        uint32_t off;
        if (!rd_u16(cmap, len, rec, &platform) ||
            !rd_u16(cmap, len, rec + 2, &encoding) ||
            !rd_u32(cmap, len, rec + 4, &off))
            break;
        if ((size_t)off + 2 > len) continue;
        if (!rd_u16(cmap, len, off, &format)) continue;
        int score = cmap_score(platform, encoding, format);
        if (score < 0) continue;
        if (score > best) {
            best = score;
            ttf->cmap_sub = cmap + off;
            ttf->cmap_len = len - off;
            ttf->cmap_format = format;
        }
    }
}

uint32_t mb_ct_ttf_lookup_glyph(struct mb_ct_ttf *ttf, uint32_t cp) {
    if (!ttf || !ttf->cmap_sub) return 0;
    const uint8_t *s = ttf->cmap_sub;
    size_t len = ttf->cmap_len;
    uint16_t format = ttf->cmap_format;
    if (format == 0) {
        if (len < 262 || cp >= 256) return 0;
        uint32_t gid = s[6 + cp];
        return gid < ttf->num_glyphs ? gid : 0;
    }
    if (format == 6) {
        uint16_t first = 0, count = 0;
        if (!rd_u16(s, len, 4, &first) || !rd_u16(s, len, 6, &count))
            return 0;
        if (cp < first || cp >= (uint32_t)first + (uint32_t)count) return 0;
        size_t pos = 10 + 2 * (size_t)(cp - first);
        uint16_t gid = 0;
        if (!rd_u16(s, len, pos, &gid)) return 0;
        return gid < ttf->num_glyphs ? gid : 0;
    }
    if (format == 4) {
        if (cp > 0xFFFF) return 0;
        uint16_t seg_x2 = 0;
        if (len < 16 || !rd_u16(s, len, 6, &seg_x2)) return 0;
        size_t segs = seg_x2 / 2;
        if (segs == 0 || segs > (len - 16) / 8) return 0;
        size_t end_off = 14;
        size_t start_off = 16 + 2 * segs;
        size_t delta_off = 16 + 4 * segs;
        size_t range_off = 16 + 6 * segs;
        for (size_t i = 0; i < segs; i++) {
            uint16_t end_code = 0, start_code = 0, delta = 0, ro = 0;
            if (!rd_u16(s, len, end_off + 2 * i, &end_code) ||
                !rd_u16(s, len, start_off + 2 * i, &start_code) ||
                !rd_u16(s, len, delta_off + 2 * i, &delta) ||
                !rd_u16(s, len, range_off + 2 * i, &ro))
                return 0;
            if (cp < start_code || cp > end_code) continue;
            if (ro == 0) {
                uint32_t gid = (cp + delta) & 0xFFFFu;
                return gid < ttf->num_glyphs ? gid : 0;
            }
            size_t addr = range_off + 2 * i + ro +
                          2 * (size_t)(cp - start_code);
            uint16_t gid = 0;
            if (!rd_u16(s, len, addr, &gid)) return 0;
            if (gid != 0) gid = (uint16_t)((gid + delta) & 0xFFFFu);
            return gid < ttf->num_glyphs ? gid : 0;
        }
        return 0;
    }
    if (format == 12) {
        uint32_t groups = 0;
        if (len < 16 || !rd_u32(s, len, 12, &groups)) return 0;
        if (groups > (len - 16) / 12) return 0;
        for (uint32_t i = 0; i < groups; i++) {
            size_t rec = 16 + (size_t)i * 12;
            uint32_t start = 0, end = 0, gid0 = 0;
            if (!rd_u32(s, len, rec, &start) ||
                !rd_u32(s, len, rec + 4, &end) ||
                !rd_u32(s, len, rec + 8, &gid0))
                return 0;
            if (cp < start || cp > end) continue;
            uint32_t gid = gid0 + (cp - start);
            return gid < ttf->num_glyphs ? gid : 0;
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- metrics */

uint16_t mb_ct_ttf_glyph_advance(struct mb_ct_ttf *ttf, uint32_t gid) {
    if (!ttf || !ttf->hmtx || ttf->num_h_metrics == 0) return 0;
    size_t idx = gid;
    if (idx >= ttf->num_h_metrics) idx = ttf->num_h_metrics - 1;
    uint16_t adv = 0;
    if (!rd_u16(ttf->hmtx, ttf->hmtx_len, idx * 4, &adv)) return 0;
    return adv;
}

double mb_ct_ttf_units_per_em(struct mb_ct_ttf *ttf) {
    return (ttf && ttf->units_per_em) ? (double)ttf->units_per_em : 1000.0;
}

double mb_ct_ttf_ascent_units(struct mb_ct_ttf *ttf) {
    return ttf ? (double)ttf->ascender : 0.0;
}

double mb_ct_ttf_descent_units(struct mb_ct_ttf *ttf) {
    return ttf ? -(double)ttf->descender : 0.0;
}

double mb_ct_ttf_leading_units(struct mb_ct_ttf *ttf) {
    if (!ttf || ttf->line_gap < 0) return 0.0;
    return (double)ttf->line_gap;
}

/* ---------------------------------------------------------------- outline storage */

void mb_ct_ttf_outline_free(mb_tt_outline_t *out) {
    if (!out) return;
    for (size_t i = 0; i < out->count; i++) free(out->contours[i].segs);
    free(out->contours);
    memset(out, 0, sizeof(*out));
}

static int contour_add_seg(mb_tt_contour_t *c, int curve, double ctrl_x,
                           double ctrl_y, double x, double y) {
    if (c->count == c->cap) {
        size_t ncap = c->cap ? c->cap * 2 : 16;
        if (ncap > SIZE_MAX / sizeof(mb_tt_seg_t)) return 0;
        mb_tt_seg_t *ns = (mb_tt_seg_t *)realloc(
            c->segs, ncap * sizeof(*ns));
        if (!ns) return 0;
        c->segs = ns;
        c->cap = ncap;
    }
    mb_tt_seg_t *s = &c->segs[c->count++];
    memset(s, 0, sizeof(*s));
    s->curve = curve;
    s->ctrl_x = ctrl_x;
    s->ctrl_y = ctrl_y;
    s->x = x;
    s->y = y;
    return 1;
}

static int outline_add_contour(mb_tt_outline_t *out, mb_tt_contour_t *c) {
    if (out->count >= TT_MAX_CONTOURS) return 0;
    if (out->count == out->cap) {
        size_t ncap = out->cap ? out->cap * 2 : 8;
        if (ncap > SIZE_MAX / sizeof(mb_tt_contour_t)) return 0;
        mb_tt_contour_t *nc = (mb_tt_contour_t *)realloc(
            out->contours, ncap * sizeof(*nc));
        if (!nc) return 0;
        out->contours = nc;
        out->cap = ncap;
    }
    out->contours[out->count++] = *c;
    memset(c, 0, sizeof(*c));
    return 1;
}

typedef struct {
    double x;
    double y;
    int on;
} tt_point_t;

/* Append one TrueType contour (flags/xs/ys) as quadratic segments. */
static int expand_contour(const tt_point_t *pts, size_t count,
                          mb_tt_outline_t *out) {
    if (count == 0) return 1;
    size_t first_on = count;
    for (size_t i = 0; i < count; i++) {
        if (pts[i].on) {
            first_on = i;
            break;
        }
    }
    mb_tt_contour_t c;
    memset(&c, 0, sizeof(c));
    if (first_on < count) {
        const tt_point_t *sp = &pts[first_on];
        c.start_x = sp->x;
        c.start_y = sp->y;
        size_t consumed = 0;
        while (consumed < count) {
            size_t idx = (first_on + 1 + consumed) % count;
            const tt_point_t *p = &pts[idx];
            if (p->on) {
                if (!contour_add_seg(&c, 0, 0.0, 0.0, p->x, p->y)) {
                    free(c.segs);
                    return 0;
                }
                consumed += 1;
            } else {
                size_t nidx = (idx + 1) % count;
                const tt_point_t *q = &pts[nidx];
                if (q->on) {
                    if (!contour_add_seg(&c, 1, p->x, p->y, q->x, q->y)) {
                        free(c.segs);
                        return 0;
                    }
                    consumed += 2;
                } else {
                    double mx = (p->x + q->x) * 0.5;
                    double my = (p->y + q->y) * 0.5;
                    if (!contour_add_seg(&c, 1, p->x, p->y, mx, my)) {
                        free(c.segs);
                        return 0;
                    }
                    consumed += 1;
                }
            }
        }
    } else {
        const tt_point_t *last = &pts[count - 1];
        const tt_point_t *first = &pts[0];
        c.start_x = (last->x + first->x) * 0.5;
        c.start_y = (last->y + first->y) * 0.5;
        size_t consumed = 0;
        while (consumed < count) {
            const tt_point_t *p = &pts[consumed];
            if (consumed + 1 < count) {
                const tt_point_t *q = &pts[consumed + 1];
                double mx = (p->x + q->x) * 0.5;
                double my = (p->y + q->y) * 0.5;
                if (!contour_add_seg(&c, 1, p->x, p->y, mx, my)) {
                    free(c.segs);
                    return 0;
                }
                consumed += 1;
            } else {
                if (!contour_add_seg(&c, 1, p->x, p->y, c.start_x,
                                     c.start_y)) {
                    free(c.segs);
                    return 0;
                }
                consumed += 1;
            }
        }
    }
    if (c.count == 0) {
        free(c.segs);
        return 1;
    }
    if (!outline_add_contour(out, &c)) {
        free(c.segs);
        return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- glyph parsing */

static int parse_simple_glyph(struct mb_ct_ttf *ttf, const uint8_t *g,
                              size_t glen, int ncontours,
                              mb_tt_outline_t *out) {
    (void)ttf;
    if (ncontours <= 0 || ncontours > TT_MAX_CONTOURS) return 0;
    size_t end_off = 10;
    if (end_off + (size_t)ncontours * 2 + 2 > glen) return 0;
    uint16_t last_pt = 0;
    uint16_t prev_end = 0;
    for (int i = 0; i < ncontours; i++) {
        uint16_t e = 0;
        if (!rd_u16(g, glen, end_off + (size_t)i * 2, &e)) return 0;
        if (i > 0 && e <= prev_end) return 0;
        prev_end = e;
        last_pt = e;
    }
    size_t num_points = (size_t)last_pt + 1;
    if (num_points > TT_MAX_POINTS) return 0;
    size_t ins_off = end_off + (size_t)ncontours * 2;
    uint16_t ins_len = 0;
    if (!rd_u16(g, glen, ins_off, &ins_len)) return 0;
    size_t pos = ins_off + 2 + ins_len;
    if (pos > glen) return 0;
    uint8_t *flags = (uint8_t *)calloc(num_points, 1);
    tt_point_t *pts = (tt_point_t *)calloc(num_points, sizeof(*pts));
    if (!flags || !pts) {
        free(flags);
        free(pts);
        return 0;
    }
    for (size_t i = 0; i < num_points; i++) {
        uint8_t f = 0;
        if (!rd_u8(g, glen, pos, &f)) {
            free(flags);
            free(pts);
            return 0;
        }
        pos++;
        flags[i] = f;
        if (f & 0x08) {
            uint8_t rep = 0;
            if (!rd_u8(g, glen, pos, &rep)) {
                free(flags);
                free(pts);
                return 0;
            }
            pos++;
            for (size_t r = 0; r < rep && i + 1 < num_points; r++)
                flags[++i] = f;
        }
    }
    int32_t x = 0;
    for (size_t i = 0; i < num_points; i++) {
        uint8_t f = flags[i];
        int32_t dx = 0;
        if (f & 0x02) {
            uint8_t b = 0;
            if (!rd_u8(g, glen, pos, &b)) goto fail;
            pos++;
            dx = (f & 0x10) ? (int32_t)b : -(int32_t)b;
        } else if (!(f & 0x10)) {
            int16_t d = 0;
            if (!rd_s16(g, glen, pos, &d)) goto fail;
            pos += 2;
            dx = d;
        }
        x += dx;
        pts[i].x = (double)x;
    }
    int32_t y = 0;
    for (size_t i = 0; i < num_points; i++) {
        uint8_t f = flags[i];
        int32_t dy = 0;
        if (f & 0x04) {
            uint8_t b = 0;
            if (!rd_u8(g, glen, pos, &b)) goto fail;
            pos++;
            dy = (f & 0x20) ? (int32_t)b : -(int32_t)b;
        } else if (!(f & 0x20)) {
            int16_t d = 0;
            if (!rd_s16(g, glen, pos, &d)) goto fail;
            pos += 2;
            dy = d;
        }
        y += dy;
        pts[i].y = (double)y;
        pts[i].on = (flags[i] & 0x01) ? 1 : 0;
    }
    {
        size_t start = 0;
        for (int c = 0; c < ncontours; c++) {
            uint16_t end = 0;
            if (!rd_u16(g, glen, end_off + (size_t)c * 2, &end)) goto fail;
            size_t count = (size_t)end - start + 1;
            if (!expand_contour(pts + start, count, out)) goto fail;
            start = (size_t)end + 1;
        }
    }
    free(flags);
    free(pts);
    return 1;
fail:
    free(flags);
    free(pts);
    return 0;
}

static int glyph_range(struct mb_ct_ttf *ttf, uint32_t gid,
                       const uint8_t **g, size_t *glen) {
    if (!ttf || gid >= ttf->num_glyphs) return 0;
    size_t off0;
    size_t off1;
    if (ttf->loca_format == 0) {
        uint16_t a = 0, b = 0;
        if (!rd_u16(ttf->loca, ttf->loca_len, (size_t)gid * 2, &a) ||
            !rd_u16(ttf->loca, ttf->loca_len, ((size_t)gid + 1) * 2, &b))
            return 0;
        off0 = (size_t)a * 2;
        off1 = (size_t)b * 2;
    } else {
        uint32_t a = 0, b = 0;
        if (!rd_u32(ttf->loca, ttf->loca_len, (size_t)gid * 4, &a) ||
            !rd_u32(ttf->loca, ttf->loca_len, ((size_t)gid + 1) * 4, &b))
            return 0;
        off0 = a;
        off1 = b;
    }
    if (off1 <= off0) {
        *g = NULL;
        *glen = 0;
        return 1;
    }
    if (off0 > ttf->glyf_len || off1 > ttf->glyf_len) return 0;
    *g = ttf->glyf + off0;
    *glen = off1 - off0;
    return 1;
}

static int parse_glyph(struct mb_ct_ttf *ttf, uint32_t gid, int depth,
                       mb_tt_outline_t *out);

static void transform_contour(mb_tt_contour_t *c, double m0, double m1,
                              double m2, double m3, double dx, double dy) {
    double x = c->start_x;
    double y = c->start_y;
    c->start_x = m0 * x + m2 * y + dx;
    c->start_y = m1 * x + m3 * y + dy;
    for (size_t i = 0; i < c->count; i++) {
        mb_tt_seg_t *s = &c->segs[i];
        if (s->curve >= 1) {
            x = s->ctrl_x;
            y = s->ctrl_y;
            s->ctrl_x = m0 * x + m2 * y + dx;
            s->ctrl_y = m1 * x + m3 * y + dy;
        }
        if (s->curve == 2) {
            x = s->ctrl2_x;
            y = s->ctrl2_y;
            s->ctrl2_x = m0 * x + m2 * y + dx;
            s->ctrl2_y = m1 * x + m3 * y + dy;
        }
        x = s->x;
        y = s->y;
        s->x = m0 * x + m2 * y + dx;
        s->y = m1 * x + m3 * y + dy;
    }
}

static int parse_composite_glyph(struct mb_ct_ttf *ttf, const uint8_t *g,
                                 size_t glen, int depth,
                                 mb_tt_outline_t *out) {
    if (depth >= TT_MAX_DEPTH) return 0;
    size_t pos = 10;
    for (;;) {
        uint16_t flags = 0, comp = 0;
        if (!rd_u16(g, glen, pos, &flags) ||
            !rd_u16(g, glen, pos + 2, &comp))
            return 0;
        pos += 4;
        if (comp >= ttf->num_glyphs) return 0;
        int dx = 0;
        int dy = 0;
        if (flags & 0x0001) {
            int16_t vx = 0, vy = 0;
            if (!rd_s16(g, glen, pos, &vx) ||
                !rd_s16(g, glen, pos + 2, &vy))
                return 0;
            dx = vx;
            dy = vy;
            pos += 4;
        } else {
            uint8_t bx = 0, by = 0;
            if (!rd_u8(g, glen, pos, &bx) || !rd_u8(g, glen, pos + 1, &by))
                return 0;
            dx = (int8_t)bx;
            dy = (int8_t)by;
            pos += 2;
        }
        if (!(flags & 0x0002)) {
            /* Point matching is replaced by (0,0); documented gap. */
            dx = 0;
            dy = 0;
        }
        double m0 = 1.0;
        double m1 = 0.0;
        double m2 = 0.0;
        double m3 = 1.0;
        if (flags & 0x0008) {
            int16_t s = 0;
            if (!rd_s16(g, glen, pos, &s)) return 0;
            pos += 2;
            m0 = m3 = (double)s / 16384.0;
        } else if (flags & 0x0040) {
            int16_t sx = 0, sy = 0;
            if (!rd_s16(g, glen, pos, &sx) || !rd_s16(g, glen, pos + 2, &sy))
                return 0;
            pos += 4;
            m0 = (double)sx / 16384.0;
            m3 = (double)sy / 16384.0;
        } else if (flags & 0x0080) {
            int16_t v[4];
            for (int i = 0; i < 4; i++)
                if (!rd_s16(g, glen, pos + (size_t)i * 2, &v[i]))
                    return 0;
            pos += 8;
            m0 = (double)v[0] / 16384.0;
            m1 = (double)v[1] / 16384.0;
            m2 = (double)v[2] / 16384.0;
            m3 = (double)v[3] / 16384.0;
        }
        mb_tt_outline_t part;
        memset(&part, 0, sizeof(part));
        if (!parse_glyph(ttf, comp, depth + 1, &part)) {
            mb_ct_ttf_outline_free(&part);
            return 0;
        }
        for (size_t ci = 0; ci < part.count; ci++) {
            transform_contour(&part.contours[ci], m0, m1, m2, m3, dx, dy);
            if (!outline_add_contour(out, &part.contours[ci])) {
                mb_ct_ttf_outline_free(&part);
                return 0;
            }
        }
        free(part.contours);
        if (!(flags & 0x0020)) break;
    }
    return 1;
}

static int parse_glyph(struct mb_ct_ttf *ttf, uint32_t gid, int depth,
                       mb_tt_outline_t *out) {
    if (ttf->cff) return mb_ct_cff_glyph_outline(ttf->cff, gid, out);
    const uint8_t *g = NULL;
    size_t glen = 0;
    if (!glyph_range(ttf, gid, &g, &glen)) return 0;
    if (!g || glen == 0) return 1;
    int16_t ncontours = 0;
    if (!rd_s16(g, glen, 0, &ncontours)) return 0;
    if (ncontours == 0) return 1;
    if (ncontours < 0)
        return parse_composite_glyph(ttf, g, glen, depth, out);
    return parse_simple_glyph(ttf, g, glen, ncontours, out);
}

int mb_ct_ttf_glyph_outline(struct mb_ct_ttf *ttf, uint32_t gid,
                            mb_tt_outline_t *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!ttf) return 0;
    if (!parse_glyph(ttf, gid, 0, out)) {
        mb_ct_ttf_outline_free(out);
        return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- legacy kern */

#define TT_KERN_MAX_PAIRS 200000u

static void kern_add(struct mb_ct_ttf *ttf, uint32_t left, uint32_t right,
                     int16_t value) {
    if (value == 0) return;
    if (ttf->kern_count >= TT_KERN_MAX_PAIRS) return;
    if (ttf->kern_count == ttf->kern_cap) {
        size_t ncap = ttf->kern_cap ? ttf->kern_cap * 2 : 64;
        if (ncap > TT_KERN_MAX_PAIRS) ncap = TT_KERN_MAX_PAIRS;
        if (ncap > SIZE_MAX / sizeof(*ttf->kern_pairs)) return;
        struct mb_kern_pair *np = (struct mb_kern_pair *)realloc(
            ttf->kern_pairs, ncap * sizeof(*np));
        if (!np) return;
        ttf->kern_pairs = np;
        ttf->kern_cap = ncap;
    }
    ttf->kern_pairs[ttf->kern_count].key = (left << 16) | right;
    ttf->kern_pairs[ttf->kern_count].value = (double)value;
    ttf->kern_count++;
}

static void kern_read_pairs(struct mb_ct_ttf *ttf, const uint8_t *d,
                            size_t len, size_t sub_off, size_t sub_len,
                            size_t pairs_off) {
    uint16_t npairs = 0;
    if (pairs_off < sub_off || pairs_off - sub_off + 8 > sub_len) return;
    if (!rd_u16(d, len, pairs_off, &npairs)) return;
    size_t data_off = pairs_off + 8;
    size_t rel = data_off - sub_off;
    if (rel > sub_len) return;
    size_t avail = (sub_len - rel) / 6;
    uint32_t count = npairs;
    if ((size_t)count > avail) count = (uint32_t)avail;
    for (uint32_t i = 0; i < count; i++) {
        size_t rec = data_off + (size_t)i * 6;
        uint16_t left = 0, right = 0;
        int16_t value = 0;
        if (!rd_u16(d, len, rec, &left) ||
            !rd_u16(d, len, rec + 2, &right) ||
            !rd_s16(d, len, rec + 4, &value))
            break;
        kern_add(ttf, left, right, value);
    }
}

static void parse_kern_table(struct mb_ct_ttf *ttf) {
    const uint8_t *d = ttf->kern;
    size_t len = ttf->kern_len;
    if (!d || len < 4) return;
    uint16_t ver = 0, nt16 = 0;
    if (!rd_u16(d, len, 0, &ver) || !rd_u16(d, len, 2, &nt16)) return;
    if (ver == 0) {
        size_t pos = 4;
        for (uint32_t i = 0; i < (uint32_t)nt16; i++) {
            uint16_t cov = 0, slen = 0;
            if (pos > len || len - pos < 6) break;
            if (!rd_u16(d, len, pos + 2, &slen) ||
                !rd_u16(d, len, pos + 4, &cov))
                break;
            if (slen < 6 || (size_t)slen > len - pos) break;
            uint16_t format = (uint16_t)(cov >> 8);
            int horizontal = (cov & 1u) != 0;
            if (format == 0 && horizontal)
                kern_read_pairs(ttf, d, len, pos, (size_t)slen, pos + 6);
            pos += (size_t)slen;
        }
    } else if (ver == 1) {
        uint32_t ver32 = 0, ntab = 0;
        if (!rd_u32(d, len, 0, &ver32) || ver32 != 0x00010000u) return;
        if (!rd_u32(d, len, 4, &ntab)) return;
        size_t pos = 8;
        for (uint32_t i = 0; i < ntab; i++) {
            uint32_t slen = 0;
            if (pos > len || len - pos < 8) break;
            if (!rd_u32(d, len, pos, &slen) || slen < 8 ||
                (size_t)slen > len - pos)
                break;
            uint8_t coverage = d[pos + 4];
            uint8_t format = d[pos + 5];
            int horizontal = (coverage & 0x80u) == 0;
            if (format == 0 && horizontal)
                kern_read_pairs(ttf, d, len, pos, (size_t)slen, pos + 8);
            pos += (size_t)slen;
        }
    }
}

static int kern_cmp(const void *a, const void *b) {
    const struct mb_kern_pair *pa = (const struct mb_kern_pair *)a;
    const struct mb_kern_pair *pb = (const struct mb_kern_pair *)b;
    if (pa->key < pb->key) return -1;
    if (pa->key > pb->key) return 1;
    return 0;
}

static void kern_finish(struct mb_ct_ttf *ttf) {
    if (!ttf->kern_pairs || ttf->kern_count == 0) return;
    qsort(ttf->kern_pairs, ttf->kern_count, sizeof(*ttf->kern_pairs),
          kern_cmp);
    size_t out = 0;
    for (size_t i = 0; i < ttf->kern_count; i++) {
        if (out > 0 && ttf->kern_pairs[out - 1].key == ttf->kern_pairs[i].key)
            continue;
        ttf->kern_pairs[out++] = ttf->kern_pairs[i];
    }
    ttf->kern_count = out;
}

int mb_ct_ttf_kern_pair(struct mb_ct_ttf *ttf, uint32_t left, uint32_t right,
                        double *out_units) {
    if (!out_units) return 0;
    *out_units = 0.0;
    if (!ttf || !ttf->kern_pairs || ttf->kern_count == 0) return 0;
    if (left > 0xFFFFu || right > 0xFFFFu) return 0;
    uint32_t key = (left << 16) | right;
    size_t lo = 0, hi = ttf->kern_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        uint32_t k = ttf->kern_pairs[mid].key;
        if (k == key) {
            *out_units = ttf->kern_pairs[mid].value;
            return 1;
        }
        if (k < key) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

/* ---------------------------------------------------------------- load / parse */

struct mb_ct_ttf *mb_ct_ttf_retain(struct mb_ct_ttf *ttf) {
    if (ttf) ttf->refcount++;
    return ttf;
}

void mb_ct_ttf_release(struct mb_ct_ttf *ttf) {
    if (!ttf) return;
    if (--ttf->refcount > 0) return;
    if (ttf->cff) mb_ct_cff_release(ttf->cff);
    free(ttf->kern_pairs);
    free(ttf->data);
    free(ttf);
}

static void set_err(char *err, size_t errlen, const char *msg) {
    if (!err || errlen == 0) return;
    size_t i = 0;
    while (msg && msg[i] && i + 1 < errlen) {
        err[i] = msg[i];
        i++;
    }
    err[i] = '\0';
}

static int table_in_file(size_t base, size_t off, size_t len, size_t total,
                         size_t *abs_off) {
    if (off > total || len > total - off) return 0;
    if (base > SIZE_MAX - off) return 0;
    size_t pos = base + off;
    if (pos > total || len > total - pos) return 0;
    *abs_off = pos;
    return 1;
}

struct mb_ct_ttf *mb_ct_ttf_parse(const uint8_t *data, size_t len,
                                  const char *fallback_name, char *err,
                                  size_t errlen) {
    if (err && errlen) err[0] = '\0';
    if (!data || len < 12) {
        set_err(err, errlen, "font data too short");
        return NULL;
    }
    uint32_t version = 0;
    if (!rd_u32(data, len, 0, &version)) {
        set_err(err, errlen, "font data too short");
        return NULL;
    }
    size_t base = 0;
    if (version == 0x74746366u) { /* 'ttcf' */
        uint32_t nfonts = 0;
        if (!rd_u32(data, len, 8, &nfonts) || nfonts == 0) {
            set_err(err, errlen, "empty font collection");
            return NULL;
        }
        uint32_t off = 0;
        if (!rd_u32(data, len, 12, &off) || (size_t)off + 12 > len) {
            set_err(err, errlen, "bad collection entry");
            return NULL;
        }
        base = off;
        if (!rd_u32(data, len, base, &version)) {
            set_err(err, errlen, "bad collection font");
            return NULL;
        }
    }
    int is_cff = (version == 0x4F54544Fu); /* 'OTTO' */
    if (!is_cff && version != 0x00010000u && version != 0x74727565u) {
        set_err(err, errlen, "unsupported sfnt version");
        return NULL;
    }
    uint16_t num_tables = 0;
    if (!rd_u16(data, len, base + 4, &num_tables) || num_tables == 0 ||
        num_tables > 64) {
        set_err(err, errlen, "bad table count");
        return NULL;
    }
    if (base + 12 + (size_t)num_tables * 16 > len) {
        set_err(err, errlen, "truncated table directory");
        return NULL;
    }
    struct mb_ct_ttf *ttf = (struct mb_ct_ttf *)calloc(1, sizeof(*ttf));
    if (!ttf) {
        set_err(err, errlen, "out of memory");
        return NULL;
    }
    ttf->data = (uint8_t *)malloc(len);
    if (!ttf->data) {
        free(ttf);
        set_err(err, errlen, "out of memory");
        return NULL;
    }
    memcpy(ttf->data, data, len);
    ttf->len = len;
    ttf->refcount = 1;
    data = ttf->data;
    const uint8_t *head = NULL;
    size_t head_len = 0;
    const uint8_t *maxp = NULL;
    size_t maxp_len = 0;
    const uint8_t *hhea = NULL;
    size_t hhea_len = 0;
    const uint8_t *cmap = NULL;
    size_t cmap_len = 0;
    const uint8_t *name = NULL;
    size_t name_len = 0;
    const uint8_t *cff = NULL;
    size_t cff_len = 0;
    for (uint16_t i = 0; i < num_tables; i++) {
        size_t rec = base + 12 + (size_t)i * 16;
        uint32_t tag = 0, off = 0, tlen = 0;
        if (!rd_u32(data, len, rec, &tag) ||
            !rd_u32(data, len, rec + 8, &off) ||
            !rd_u32(data, len, rec + 12, &tlen))
            continue;
        size_t abs = 0;
        if (!table_in_file(0, off, tlen, len, &abs)) continue;
        const uint8_t *tp = data + abs;
        if (tag == 0x68656164u) { head = tp; head_len = tlen; }
        else if (tag == 0x6D617870u) { maxp = tp; maxp_len = tlen; }
        else if (tag == 0x68686561u) { hhea = tp; hhea_len = tlen; }
        else if (tag == 0x686D7478u) { ttf->hmtx = tp; ttf->hmtx_len = tlen; }
        else if (tag == 0x6C6F6361u) { ttf->loca = tp; ttf->loca_len = tlen; }
        else if (tag == 0x676C7966u) { ttf->glyf = tp; ttf->glyf_len = tlen; }
        else if (tag == 0x636D6170u) { cmap = tp; cmap_len = tlen; }
        else if (tag == 0x6E616D65u) { name = tp; name_len = tlen; }
        else if (tag == 0x43464620u) { cff = tp; cff_len = tlen; }
        else if (tag == 0x6B65726Eu) { ttf->kern = tp; ttf->kern_len = tlen; }
    }
    if (!head || head_len < 54 || !maxp || maxp_len < 6 || !hhea ||
        hhea_len < 36 || !ttf->hmtx || !cmap) {
        set_err(err, errlen, "missing required TrueType tables");
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    int16_t loca_fmt = 0;
    uint16_t upem = 0, nglyphs = 0, nhmetrics = 0;
    if (!rd_u16(head, head_len, 18, &upem) ||
        !rd_s16(head, head_len, 50, &loca_fmt) ||
        !rd_u16(maxp, maxp_len, 4, &nglyphs) ||
        !rd_u16(hhea, hhea_len, 34, &nhmetrics) ||
        !rd_s16(hhea, hhea_len, 4, &ttf->ascender) ||
        !rd_s16(hhea, hhea_len, 6, &ttf->descender) ||
        !rd_s16(hhea, hhea_len, 8, &ttf->line_gap)) {
        set_err(err, errlen, "truncated required table");
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    if (loca_fmt != 0 && loca_fmt != 1) {
        set_err(err, errlen, "bad indexToLocFormat");
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    if (upem < 16 || upem > 16384 || nglyphs == 0 || nhmetrics == 0 ||
        nhmetrics > nglyphs) {
        set_err(err, errlen, "bad head/maxp/hhea values");
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    if (ttf->hmtx_len < (size_t)nhmetrics * 4) {
        set_err(err, errlen, "truncated hmtx");
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    ttf->units_per_em = upem;
    ttf->num_glyphs = nglyphs;
    ttf->num_h_metrics = nhmetrics;
    int use_glyf = (ttf->glyf && ttf->loca) ? 1 : 0;
    if (use_glyf) {
        size_t loca_need = ((size_t)nglyphs + 1) * (loca_fmt ? 4 : 2);
        if (ttf->loca_len < loca_need) {
            set_err(err, errlen, "truncated loca/hmtx");
            mb_ct_ttf_release(ttf);
            return NULL;
        }
        ttf->loca_format = loca_fmt;
    } else if (cff) {
        ttf->cff = mb_ct_cff_parse(cff, cff_len, nglyphs, upem, err, errlen);
        if (!ttf->cff) {
            mb_ct_ttf_release(ttf);
            return NULL;
        }
    } else {
        if (is_cff)
            set_err(err, errlen, "missing CFF table");
        else
            set_err(err, errlen, "missing glyf table");
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    choose_cmap(ttf, cmap, cmap_len);
    if (!ttf->cmap_sub) {
        set_err(err, errlen, "no supported cmap subtable (0/4/6/12)");
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    if (name && name_len >= 6) parse_name_table(ttf, name, name_len);
    char fb[64];
    basename_ascii(fb, sizeof(fb), fallback_name ? fallback_name : "font");
    if (fb[0]) {
        if (!ttf->filename[0]) copy_ascii(ttf->filename, sizeof(ttf->filename), fb);
        if (!ttf->family[0]) copy_ascii(ttf->family, sizeof(ttf->family), fb);
        if (!ttf->full[0]) copy_ascii(ttf->full, sizeof(ttf->full), fb);
        if (!ttf->ps[0]) copy_ascii(ttf->ps, sizeof(ttf->ps), fb);
    }
    if (ttf->kern) {
        parse_kern_table(ttf);
        kern_finish(ttf);
    }
    /* Table pointers already refer into the owned copy ttf->data. */
    return ttf;
}
