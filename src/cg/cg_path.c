/*
 * cg_path.c — path construction, bezier flattening, scanline fill, line
 * caps/joins/dashes, antialiased coverage, clip paths and rectangle
 * stroke (agent F, Wave 2 + Wave 3).
 *
 * Wave 2 binary fill/stroke is preserved byte-for-byte for the initial
 * state (identity CTM, no clip, normal blend mode, round cap/join, solid
 * stroke).  Wave 3 adds CTM transforms, cap/join/miter/dash state and
 * 4x4-quality 8-bit coverage for anti-aliased fills, clip masks and real
 * font glyph outlines.
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MB_PI 3.14159265358979323846
#define MB_FLATTEN_TOLERANCE 0.25
#define MB_FLATTEN_MAX_DEPTH 16
#define MB_STROKE_SEGMENTS 16

/* ---------------------------------------------------------------- path storage */

void mb_cg_path_init(mb_cg_path_t *path) {
    if (path) memset(path, 0, sizeof(*path));
}

void mb_cg_path_clear(mb_cg_path_t *path) {
    if (!path) return;
    for (size_t i = 0; i < path->count; i++) free(path->subs[i].pts);
    free(path->subs);
    memset(path, 0, sizeof(*path));
}

void mb_cg_path_free(mb_cg_path_t *path) {
    mb_cg_path_clear(path);
}

static int sub_reserve(mb_cg_subpath_t *sub) {
    if (sub->count < sub->cap) return 1;
    size_t ncap = sub->cap ? sub->cap * 2 : 8;
    if (ncap > SIZE_MAX / sizeof(mb_cg_point_t)) return 0;
    mb_cg_point_t *pts = (mb_cg_point_t *)realloc(
        sub->pts, ncap * sizeof(*pts));
    if (!pts) return 0;
    sub->pts = pts;
    sub->cap = ncap;
    return 1;
}

static int sub_append(mb_cg_subpath_t *sub, mb_cg_point_t p) {
    if (!sub_reserve(sub)) return 0;
    sub->pts[sub->count++] = p;
    return 1;
}

static int path_reserve_subs(mb_cg_path_t *path) {
    if (path->count < path->cap) return 1;
    size_t ncap = path->cap ? path->cap * 2 : 4;
    if (ncap > SIZE_MAX / sizeof(mb_cg_subpath_t)) return 0;
    mb_cg_subpath_t *subs = (mb_cg_subpath_t *)realloc(
        path->subs, ncap * sizeof(*subs));
    if (!subs) return 0;
    path->subs = subs;
    path->cap = ncap;
    return 1;
}

static int path_add_sub(mb_cg_path_t *path, mb_cg_point_t p) {
    if (!path_reserve_subs(path)) return 0;
    mb_cg_subpath_t *sub = &path->subs[path->count];
    memset(sub, 0, sizeof(*sub));
    if (!sub_append(sub, p)) return 0;
    path->count++;
    path->has_current = 1;
    path->current = p;
    return 1;
}

static int path_ensure_open(mb_cg_path_t *path) {
    if (!path->has_current || path->count == 0) return 0;
    mb_cg_subpath_t *last = &path->subs[path->count - 1];
    if (!last->closed) return 1;
    mb_cg_point_t start = (last->count > 0) ? last->pts[0] : path->current;
    return path_add_sub(path, start);
}

static int point_finite(mb_cg_point_t p) {
    return isfinite(p.x) && isfinite(p.y);
}

/* ---------------------------------------------------------------- bezier flattening */

static double point_line_distance(mb_cg_point_t p, mb_cg_point_t a,
                                  mb_cg_point_t b) {
    double dx = b.x - a.x;
    double dy = b.y - a.y;
    double len2 = dx * dx + dy * dy;
    if (len2 < 1e-12) {
        double ex = p.x - a.x;
        double ey = p.y - a.y;
        return sqrt(ex * ex + ey * ey);
    }
    double cross = (p.x - a.x) * dy - (p.y - a.y) * dx;
    return fabs(cross) / sqrt(len2);
}

static mb_cg_point_t point_mid(mb_cg_point_t a, mb_cg_point_t b) {
    mb_cg_point_t m;
    m.x = (a.x + b.x) * 0.5;
    m.y = (a.y + b.y) * 0.5;
    return m;
}

static void flatten_cubic(mb_cg_path_t *path, mb_cg_point_t p0,
                          mb_cg_point_t p1, mb_cg_point_t p2,
                          mb_cg_point_t p3, int depth) {
    if (depth >= MB_FLATTEN_MAX_DEPTH ||
        (point_line_distance(p1, p0, p3) <= MB_FLATTEN_TOLERANCE &&
         point_line_distance(p2, p0, p3) <= MB_FLATTEN_TOLERANCE)) {
        mb_cg_subpath_t *sub = &path->subs[path->count - 1];
        (void)sub_append(sub, p3);
        return;
    }
    mb_cg_point_t p01 = point_mid(p0, p1);
    mb_cg_point_t p12 = point_mid(p1, p2);
    mb_cg_point_t p23 = point_mid(p2, p3);
    mb_cg_point_t p012 = point_mid(p01, p12);
    mb_cg_point_t p123 = point_mid(p12, p23);
    mb_cg_point_t p0123 = point_mid(p012, p123);
    flatten_cubic(path, p0, p01, p012, p0123, depth + 1);
    flatten_cubic(path, p0123, p123, p23, p3, depth + 1);
}

/* ---------------------------------------------------------------- internal path helpers */

int mb_cg_path_move_to(mb_cg_path_t *path, double x, double y) {
    if (!path) return 0;
    mb_cg_point_t p = { x, y };
    if (!point_finite(p)) return 0;
    return path_add_sub(path, p);
}

int mb_cg_path_line_to(mb_cg_path_t *path, double x, double y) {
    if (!path) return 0;
    mb_cg_point_t p = { x, y };
    if (!point_finite(p)) return 0;
    if (!path->has_current || path->count == 0)
        return path_add_sub(path, p);
    if (!path_ensure_open(path)) return 0;
    mb_cg_subpath_t *last = &path->subs[path->count - 1];
    if (!sub_append(last, p)) return 0;
    path->current = p;
    return 1;
}

int mb_cg_path_curve_to(mb_cg_path_t *path, double c1x, double c1y,
                        double c2x, double c2y, double ex, double ey) {
    if (!path) return 0;
    mb_cg_point_t c1 = { c1x, c1y };
    mb_cg_point_t c2 = { c2x, c2y };
    mb_cg_point_t e = { ex, ey };
    if (!point_finite(c1) || !point_finite(c2) || !point_finite(e)) return 0;
    if (!path->has_current || path->count == 0) {
        if (!path_add_sub(path, c1)) return 0;
    } else if (!path_ensure_open(path)) {
        return 0;
    }
    if (!path->has_current || path->count == 0) return 0;
    mb_cg_point_t p0 = path->current;
    flatten_cubic(path, p0, c1, c2, e, 0);
    path->current = e;
    return 1;
}

int mb_cg_path_close(mb_cg_path_t *path) {
    if (!path || !path->has_current || path->count == 0) return 0;
    mb_cg_subpath_t *last = &path->subs[path->count - 1];
    if (last->count == 0) return 0;
    last->closed = 1;
    path->current = last->pts[0];
    return 1;
}

int mb_cg_path_add_rect(mb_cg_path_t *path, double x0, double y0,
                        double x1, double y1) {
    if (!path || !isfinite(x0) || !isfinite(y0) || !isfinite(x1) ||
        !isfinite(y1))
        return 0;
    if (!(x1 > x0) || !(y1 > y0)) return 0;
    mb_cg_point_t p0 = { x0, y0 };
    if (!path_add_sub(path, p0)) return 0;
    mb_cg_subpath_t *last = &path->subs[path->count - 1];
    mb_cg_point_t p1 = { x1, y0 };
    mb_cg_point_t p2 = { x1, y1 };
    mb_cg_point_t p3 = { x0, y1 };
    if (!sub_append(last, p1) || !sub_append(last, p2) ||
        !sub_append(last, p3))
        return 0;
    last->closed = 1;
    path->current = p0;
    path->has_current = 1;
    return 1;
}

int mb_cg_path_append(mb_cg_path_t *dst, const mb_cg_path_t *src) {
    if (!dst || !src) return 0;
    for (size_t s = 0; s < src->count; s++) {
        const mb_cg_subpath_t *sp = &src->subs[s];
        if (sp->count == 0) continue;
        if (!path_add_sub(dst, sp->pts[0])) return 0;
        mb_cg_subpath_t *dp = &dst->subs[dst->count - 1];
        for (size_t i = 1; i < sp->count; i++) {
            if (!sub_append(dp, sp->pts[i])) return 0;
        }
        dp->closed = sp->closed;
    }
    dst->has_current = src->has_current;
    if (src->has_current) dst->current = src->current;
    return 1;
}

/* ---------------------------------------------------------------- context path API */

void CGContextBeginPath(CGContextRef ctx) {
    if (!ctx) return;
    mb_cg_path_clear(&ctx->path);
}

void CGContextAddRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !rect) return;
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (isnan(w) || isnan(h)) return;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) return;
    (void)mb_cg_path_add_rect(&ctx->path, x0, y0, x0 + w, y0 + h);
}

void CGContextMoveToPoint(CGContextRef ctx, const CGPoint *point) {
    if (!ctx || !point) return;
    (void)mb_cg_path_move_to(&ctx->path, point->x, point->y);
}

void CGContextAddLineToPoint(CGContextRef ctx, const CGPoint *point) {
    if (!ctx || !point) return;
    (void)mb_cg_path_line_to(&ctx->path, point->x, point->y);
}

void CGContextAddCurveToPoint(CGContextRef ctx, const CGPoint *cp1,
                              const CGPoint *cp2, const CGPoint *end) {
    if (!ctx || !cp1 || !cp2 || !end) return;
    (void)mb_cg_path_curve_to(&ctx->path, cp1->x, cp1->y, cp2->x, cp2->y,
                              end->x, end->y);
}

void CGContextClosePath(CGContextRef ctx) {
    if (!ctx) return;
    (void)mb_cg_path_close(&ctx->path);
}

void CGContextAddPath(CGContextRef ctx, CGPathRef path) {
    if (!ctx || !path) return;
    (void)mb_cg_path_append(&ctx->path, &path->path);
}

/* ---------------------------------------------------------------- edges */

typedef struct {
    double x0;
    double y0;
    double x1;
    double y1;
} mb_edge_t;

typedef struct {
    mb_edge_t *edges;
    size_t count;
    size_t cap;
} mb_edge_list_t;

static void edge_list_free(mb_edge_list_t *el) {
    if (!el) return;
    free(el->edges);
    el->edges = NULL;
    el->count = 0;
    el->cap = 0;
}

static int edge_add(mb_edge_list_t *el, double x0, double y0,
                    double x1, double y1) {
    if (x0 == x1 && y0 == y1) return 1;
    if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1))
        return 1;
    if (el->count == el->cap) {
        size_t ncap = el->cap ? el->cap * 2 : 32;
        if (ncap > SIZE_MAX / sizeof(mb_edge_t)) return 0;
        mb_edge_t *edges = (mb_edge_t *)realloc(
            el->edges, ncap * sizeof(*edges));
        if (!edges) return 0;
        el->edges = edges;
        el->cap = ncap;
    }
    mb_edge_t *e = &el->edges[el->count++];
    e->x0 = x0;
    e->y0 = y0;
    e->x1 = x1;
    e->y1 = y1;
    return 1;
}

/* Append a polygon with positive orientation so overlapping stroke pieces
 * (segment quads, caps and joins) union under the non-zero rule. */
static int append_oriented_polygon(mb_edge_list_t *el,
                                   const mb_cg_point_t *pts, size_t n) {
    if (n < 3) return 0;
    double area2 = 0.0;
    for (size_t i = 0; i < n; i++) {
        const mb_cg_point_t *a = &pts[i];
        const mb_cg_point_t *b = &pts[(i + 1) % n];
        area2 += a->x * b->y - b->x * a->y;
    }
    if (fabs(area2) < 1e-12) return 0;
    for (size_t i = 0; i < n; i++) {
        size_t ia;
        size_t ib;
        if (area2 > 0.0) {
            ia = i;
            ib = (i + 1) % n;
        } else {
            ia = n - 1 - i;
            ib = (i + 1 == n) ? n - 1 : n - 2 - i;
        }
        if (!edge_add(el, pts[ia].x, pts[ia].y, pts[ib].x, pts[ib].y))
            return 0;
    }
    return 1;
}

static int append_polygon_xf(mb_edge_list_t *el,
                             const CGAffineTransform *ctm,
                             const mb_cg_point_t *pts, size_t n) {
    if (n < 3 || n > 16) return 0;
    mb_cg_point_t tmp[16];
    for (size_t i = 0; i < n; i++) {
        double x;
        double y;
        mb_cg_transform_point(ctm, pts[i].x, pts[i].y, &x, &y);
        if (!isfinite(x) || !isfinite(y)) return 1;
        tmp[i].x = x;
        tmp[i].y = y;
    }
    (void)append_oriented_polygon(el, tmp, n);
    return 1;
}

/* Build device edges from a user-space path.  close_all forces every
 * subpath closed (fill/clip); otherwise a subpath closes only when its
 * closed flag is set. */
static int edges_from_path(const mb_cg_path_t *path,
                           const CGAffineTransform *ctm, int close_all,
                           mb_edge_list_t *el) {
    if (!path || !el) return 0;
    for (size_t s = 0; s < path->count; s++) {
        const mb_cg_subpath_t *sub = &path->subs[s];
        if (sub->count < 2) continue;
        mb_cg_point_t prev;
        double px;
        double py;
        mb_cg_transform_point(ctm, sub->pts[0].x, sub->pts[0].y, &px, &py);
        prev.x = px;
        prev.y = py;
        for (size_t i = 1; i < sub->count; i++) {
            double x;
            double y;
            mb_cg_transform_point(ctm, sub->pts[i].x, sub->pts[i].y, &x, &y);
            if (isfinite(prev.x) && isfinite(prev.y) && isfinite(x) &&
                isfinite(y))
                (void)edge_add(el, prev.x, prev.y, x, y);
            prev.x = x;
            prev.y = y;
        }
        if (close_all || sub->closed) {
            double x;
            double y;
            mb_cg_transform_point(ctm, sub->pts[0].x, sub->pts[0].y, &x, &y);
            if (isfinite(prev.x) && isfinite(prev.y) && isfinite(x) &&
                isfinite(y))
                (void)edge_add(el, prev.x, prev.y, x, y);
        }
    }
    return 1;
}

/* ---------------------------------------------------------------- scanline fill */

typedef struct {
    double x;
    int dir;
} mb_cross_t;

static void sort_crossings(mb_cross_t *cross, size_t nc) {
    for (size_t i = 1; i < nc; i++) {
        mb_cross_t key = cross[i];
        size_t k = i;
        while (k > 0 && cross[k - 1].x > key.x) {
            cross[k] = cross[k - 1];
            k--;
        }
        cross[k] = key;
    }
}

/* Wave 2 binary pixel-center fill (preserved exactly). */
static void rasterize_edges(CGContextRef ctx, const mb_edge_t *edges,
                            size_t n, double r, double g, double b,
                            double a) {
    if (!ctx || !ctx->pixels || !edges || n == 0) return;
    double alpha = a;
    if (!(alpha > 0.0)) return;
    if (alpha > 1.0) alpha = 1.0;
    double global = ctx->global_alpha;
    if (!(global > 0.0)) return;
    double miny = edges[0].y0;
    double maxy = edges[0].y0;
    for (size_t i = 0; i < n; i++) {
        if (edges[i].y0 < miny) miny = edges[i].y0;
        if (edges[i].y0 > maxy) maxy = edges[i].y0;
        if (edges[i].y1 < miny) miny = edges[i].y1;
        if (edges[i].y1 > maxy) maxy = edges[i].y1;
    }
    if (!(maxy > miny)) return;
    mb_cross_t *cross = (mb_cross_t *)malloc(n * sizeof(*cross));
    if (!cross) return;
    int height = (int)ctx->height;
    int width = (int)ctx->width;
    for (int j = 0; j < height; j++) {
        double yc = (double)height - (double)j - 0.5;
        if (yc < miny || yc >= maxy) continue;
        size_t nc = 0;
        for (size_t i = 0; i < n; i++) {
            const mb_edge_t *e = &edges[i];
            int crosses =
                (e->y0 <= yc && yc < e->y1) ||
                (e->y1 <= yc && yc < e->y0);
            if (!crosses) continue;
            double xint = e->x0 + (yc - e->y0) * (e->x1 - e->x0) /
                                         (e->y1 - e->y0);
            if (isnan(xint)) continue;
            cross[nc].x = xint;
            cross[nc].dir = (e->y1 > e->y0) ? 1 : -1;
            nc++;
        }
        sort_crossings(cross, nc);
        int winding = 0;
        size_t ci = 0;
        for (int x = 0; x < width; x++) {
            double xc = (double)x + 0.5;
            while (ci < nc && cross[ci].x <= xc) {
                winding += cross[ci].dir;
                ci++;
            }
            if (winding != 0)
                mb_cg_blend_rgba(ctx, x, j, r, g, b, alpha);
        }
    }
    free(cross);
}

/* ---------------------------------------------------------------- AA coverage */

/* 4 sub-scanlines per pixel row with analytic horizontal span overlap;
 * non-zero winding; output coverage is rounded to 0..255. */
int mb_cg_rasterize_coverage(const mb_cg_path_t *path,
                             const CGAffineTransform *ctm,
                             size_t width, size_t height, uint8_t *coverage) {
    if (!coverage) return 0;
    if (width == 0 || height == 0) return 1;
    if (width > SIZE_MAX / height) return 0;
    size_t count = width * height;
    memset(coverage, 0, count);
    if (!path || path->count == 0) return 1;
    mb_edge_list_t el;
    memset(&el, 0, sizeof(el));
    if (!edges_from_path(path, ctm, 1, &el)) {
        edge_list_free(&el);
        return 0;
    }
    if (el.count == 0) {
        edge_list_free(&el);
        return 1;
    }
    mb_cross_t *cross = (mb_cross_t *)malloc(el.count * sizeof(*cross));
    double *row_cov = (double *)malloc(width * sizeof(double));
    if (!cross || !row_cov) {
        free(cross);
        free(row_cov);
        edge_list_free(&el);
        return 0;
    }
    for (size_t j = 0; j < height; j++) {
        double y_bot = (double)height - (double)j - 1.0;
        memset(row_cov, 0, width * sizeof(double));
        for (int sub = 0; sub < 4; sub++) {
            double yc = y_bot + ((double)sub + 0.5) / 4.0;
            size_t nc = 0;
            for (size_t i = 0; i < el.count; i++) {
                const mb_edge_t *e = &el.edges[i];
                int crosses =
                    (e->y0 <= yc && yc < e->y1) ||
                    (e->y1 <= yc && yc < e->y0);
                if (!crosses) continue;
                double xint = e->x0 + (yc - e->y0) * (e->x1 - e->x0) /
                                             (e->y1 - e->y0);
                if (!isfinite(xint)) continue;
                cross[nc].x = xint;
                cross[nc].dir = (e->y1 > e->y0) ? 1 : -1;
                nc++;
            }
            sort_crossings(cross, nc);
            int winding = 0;
            int in_span = 0;
            double span_start = 0.0;
            for (size_t ci = 0; ci < nc; ci++) {
                int prev = winding;
                winding += cross[ci].dir;
                if (prev == 0 && winding != 0) {
                    span_start = cross[ci].x;
                    in_span = 1;
                } else if (prev != 0 && winding == 0 && in_span) {
                    double xa = span_start;
                    double xb = cross[ci].x;
                    if (xb < xa) {
                        double t = xa;
                        xa = xb;
                        xb = t;
                    }
                    if (xb > 0.0 && xa < (double)width) {
                        if (xa < 0.0) xa = 0.0;
                        if (xb > (double)width) xb = (double)width;
                        long ix0 = (long)floor(xa);
                        long ix1 = (long)floor(xb);
                        if (ix1 >= (long)width) ix1 = (long)width - 1;
                        for (long ix = ix0; ix <= ix1; ix++) {
                            double l = (double)ix;
                            double r = l + 1.0;
                            double a = xa > l ? xa : l;
                            double b = xb < r ? xb : r;
                            if (b > a) row_cov[ix] += (b - a) * 0.25;
                        }
                    }
                    in_span = 0;
                }
            }
        }
        uint8_t *out = coverage + j * width;
        for (size_t x = 0; x < width; x++) {
            double v = row_cov[x];
            if (v > 1.0) v = 1.0;
            out[x] = (uint8_t)(v * 255.0 + 0.5);
        }
    }
    free(cross);
    free(row_cov);
    edge_list_free(&el);
    return 1;
}

/* ---------------------------------------------------------------- fill / clip */

int mb_cg_fill_path_color(CGContextRef ctx, const mb_cg_path_t *path,
                          const CGColorComponents *color, int antialias) {
    if (!ctx || !path || !color) return 0;
    if (!ctx->pixels) return 1;
    double alpha = color->a * ctx->global_alpha;
    if (!(alpha > 0.0)) return 1;
    if (antialias) {
        if (ctx->width > SIZE_MAX / ctx->height) return 0;
        size_t count = ctx->width * ctx->height;
        uint8_t *cov = (uint8_t *)malloc(count);
        if (!cov) return 0;
        if (!mb_cg_rasterize_coverage(path, &ctx->ctm, ctx->width,
                                      ctx->height, cov)) {
            free(cov);
            return 0;
        }
        for (size_t y = 0; y < ctx->height; y++) {
            const uint8_t *crow = cov + y * ctx->width;
            for (size_t x = 0; x < ctx->width; x++) {
                if (!crow[x]) continue;
                mb_cg_blend_rgba(ctx, (int)x, (int)y, color->r, color->g,
                                 color->b,
                                 color->a * ((double)crow[x] / 255.0));
            }
        }
        free(cov);
        return 1;
    }
    mb_edge_list_t el;
    memset(&el, 0, sizeof(el));
    (void)edges_from_path(path, &ctx->ctm, 1, &el);
    if (el.count > 0)
        rasterize_edges(ctx, el.edges, el.count, color->r, color->g,
                        color->b, color->a);
    edge_list_free(&el);
    return 1;
}

int mb_cg_clip_intersect_path(CGContextRef ctx, const mb_cg_path_t *path) {
    if (!ctx || !path) return 0;
    if (ctx->width == 0 || ctx->height == 0) return 0;
    if (ctx->width > SIZE_MAX / ctx->height) return 0;
    size_t count = ctx->width * ctx->height;
    uint8_t *cov = (uint8_t *)calloc(count, 1);
    if (!cov) return 0;
    if (!mb_cg_rasterize_coverage(path, &ctx->ctm, ctx->width, ctx->height,
                                  cov)) {
        free(cov);
        return 0;
    }
    if (!ctx->clip_mask) {
        ctx->clip_mask = cov;
        return 1;
    }
    for (size_t i = 0; i < count; i++) {
        double v = ((double)ctx->clip_mask[i] / 255.0) *
                   ((double)cov[i] / 255.0);
        ctx->clip_mask[i] = (uint8_t)(v * 255.0 + 0.5);
    }
    free(cov);
    return 1;
}

void CGContextClip(CGContextRef ctx) {
    if (!ctx) return;
    if (ctx->path.count > 0)
        (void)mb_cg_clip_intersect_path(ctx, &ctx->path);
    mb_cg_path_clear(&ctx->path);
}

void CGContextClipToRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !rect) return;
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (isnan(w) || isnan(h) || isnan(x0) || isnan(y0)) return;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) {
        if (ctx->width && ctx->height &&
            ctx->width <= SIZE_MAX / ctx->height) {
            uint8_t *mask = (uint8_t *)calloc(ctx->width * ctx->height, 1);
            if (mask) {
                free(ctx->clip_mask);
                ctx->clip_mask = mask;
            }
        }
        return;
    }
    mb_cg_path_t tmp;
    mb_cg_path_init(&tmp);
    if (mb_cg_path_add_rect(&tmp, x0, y0, x0 + w, y0 + h))
        (void)mb_cg_clip_intersect_path(ctx, &tmp);
    mb_cg_path_free(&tmp);
}

/* ---------------------------------------------------------------- stroke geometry */

static void add_stroke_disc(mb_edge_list_t *el,
                            const CGAffineTransform *ctm, mb_cg_point_t c,
                            double r) {
    if (!(r > 0.0)) return;
    mb_cg_point_t q[MB_STROKE_SEGMENTS];
    for (int i = 0; i < MB_STROKE_SEGMENTS; i++) {
        double ang = 2.0 * MB_PI * (double)i / (double)MB_STROKE_SEGMENTS;
        q[i].x = c.x + r * cos(ang);
        q[i].y = c.y + r * sin(ang);
    }
    (void)append_polygon_xf(el, ctm, q, MB_STROKE_SEGMENTS);
}

static void add_stroke_segment(mb_edge_list_t *el,
                               const CGAffineTransform *ctm, mb_cg_point_t a,
                               mb_cg_point_t b, double half) {
    double dx = b.x - a.x;
    double dy = b.y - a.y;
    double len = sqrt(dx * dx + dy * dy);
    if (!(len > 1e-9)) return;
    double ux = dx / len;
    double uy = dy / len;
    double nx = -uy * half;
    double ny = ux * half;
    mb_cg_point_t q[4];
    q[0].x = a.x + nx; q[0].y = a.y + ny;
    q[1].x = b.x + nx; q[1].y = b.y + ny;
    q[2].x = b.x - nx; q[2].y = b.y - ny;
    q[3].x = a.x - nx; q[3].y = a.y - ny;
    (void)append_polygon_xf(el, ctm, q, 4);
}

static void add_stroke_cap(mb_edge_list_t *el,
                           const CGAffineTransform *ctm, mb_cg_point_t p,
                           mb_cg_point_t dir_point, int cap, double half) {
    if (cap == kCGLineCapButt) return;
    if (cap == kCGLineCapRound) {
        add_stroke_disc(el, ctm, p, half);
        return;
    }
    if (cap != kCGLineCapSquare) return;
    double dx = dir_point.x - p.x;
    double dy = dir_point.y - p.y;
    double len = sqrt(dx * dx + dy * dy);
    if (!(len > 1e-9)) {
        mb_cg_point_t q[4];
        q[0].x = p.x - half; q[0].y = p.y - half;
        q[1].x = p.x + half; q[1].y = p.y - half;
        q[2].x = p.x + half; q[2].y = p.y + half;
        q[3].x = p.x - half; q[3].y = p.y + half;
        (void)append_polygon_xf(el, ctm, q, 4);
        return;
    }
    double ux = dx / len;
    double uy = dy / len;
    double nx = -uy * half;
    double ny = ux * half;
    double ex = ux * half;
    double ey = uy * half;
    mb_cg_point_t q[4];
    q[0].x = p.x + nx;      q[0].y = p.y + ny;
    q[1].x = p.x - ex + nx; q[1].y = p.y - ey + ny;
    q[2].x = p.x - ex - nx; q[2].y = p.y - ey - ny;
    q[3].x = p.x - nx;      q[3].y = p.y - ny;
    (void)append_polygon_xf(el, ctm, q, 4);
}

static void add_stroke_join(mb_edge_list_t *el,
                            const CGAffineTransform *ctm, mb_cg_point_t prev,
                            mb_cg_point_t cur, mb_cg_point_t next,
                            double half, int join, double miter_limit) {
    if (join == kCGLineJoinRound) {
        add_stroke_disc(el, ctm, cur, half);
        return;
    }
    double d1x = cur.x - prev.x;
    double d1y = cur.y - prev.y;
    double l1 = sqrt(d1x * d1x + d1y * d1y);
    double d2x = next.x - cur.x;
    double d2y = next.y - cur.y;
    double l2 = sqrt(d2x * d2x + d2y * d2y);
    if (!(l1 > 1e-9) || !(l2 > 1e-9)) return;
    double u1x = d1x / l1;
    double u1y = d1y / l1;
    double u2x = d2x / l2;
    double u2y = d2y / l2;
    double cross = u1x * u2y - u1y * u2x;
    if (fabs(cross) < 1e-12) return;
    double s = (cross > 0.0) ? -1.0 : 1.0;
    double n1x = -u1y * s;
    double n1y = u1x * s;
    double n2x = -u2y * s;
    double n2y = u2x * s;
    if (join == kCGLineJoinMiter) {
        double ex = (n2x - n1x) * half;
        double ey = (n2y - n1y) * half;
        double t = (ex * u2y - ey * u2x) / cross;
        double mx = cur.x + n1x * half + t * u1x;
        double my = cur.y + n1y * half + t * u1y;
        double dx = mx - cur.x;
        double dy = my - cur.y;
        double dist = sqrt(dx * dx + dy * dy);
        if (isfinite(dist) && dist <= miter_limit * half) {
            mb_cg_point_t q[4];
            q[0] = cur;
            q[1].x = cur.x + n1x * half; q[1].y = cur.y + n1y * half;
            q[2].x = mx;                 q[2].y = my;
            q[3].x = cur.x + n2x * half; q[3].y = cur.y + n2y * half;
            (void)append_polygon_xf(el, ctm, q, 4);
            return;
        }
    }
    mb_cg_point_t q[3];
    q[0] = cur;
    q[1].x = cur.x + n1x * half; q[1].y = cur.y + n1y * half;
    q[2].x = cur.x + n2x * half; q[2].y = cur.y + n2y * half;
    (void)append_polygon_xf(el, ctm, q, 3);
}

/* Stroke one polyline (no dashing).  Round join/cap over closed/open
 * paths reproduces the Wave 2 edge set exactly. */
static void stroke_polyline(mb_edge_list_t *el, const CGAffineTransform *ctm,
                            const mb_cg_point_t *pts, size_t n, int closed,
                            double half, int cap, int join,
                            double miter_limit) {
    if (!pts || n == 0) return;
    if (n == 1) {
        if (cap == kCGLineCapRound) {
            add_stroke_disc(el, ctm, pts[0], half);
        } else if (cap == kCGLineCapSquare) {
            mb_cg_point_t q[4];
            q[0].x = pts[0].x - half; q[0].y = pts[0].y - half;
            q[1].x = pts[0].x + half; q[1].y = pts[0].y - half;
            q[2].x = pts[0].x + half; q[2].y = pts[0].y + half;
            q[3].x = pts[0].x - half; q[3].y = pts[0].y + half;
            (void)append_polygon_xf(el, ctm, q, 4);
        }
        return;
    }
    size_t segs = closed ? n : n - 1;
    for (size_t i = 0; i < segs; i++) {
        mb_cg_point_t a = pts[i];
        mb_cg_point_t b = pts[(i + 1) % n];
        add_stroke_segment(el, ctm, a, b, half);
    }
    if (closed) {
        for (size_t i = 0; i < n; i++)
            add_stroke_join(el, ctm, pts[(i + n - 1) % n], pts[i],
                            pts[(i + 1) % n], half, join, miter_limit);
    } else {
        for (size_t i = 1; i + 1 < n; i++)
            add_stroke_join(el, ctm, pts[i - 1], pts[i], pts[i + 1], half,
                            join, miter_limit);
        add_stroke_cap(el, ctm, pts[0], pts[1], cap, half);
        add_stroke_cap(el, ctm, pts[n - 1], pts[n - 2], cap, half);
    }
}

/* ---------------------------------------------------------------- dashes */

typedef struct {
    mb_cg_point_t *pts;
    size_t count;
    size_t cap;
} mb_polyline_t;

static void polyline_append(mb_polyline_t *pl, mb_cg_point_t p) {
    if (pl->count > 0) {
        mb_cg_point_t last = pl->pts[pl->count - 1];
        if (last.x == p.x && last.y == p.y) return;
    }
    if (pl->count == pl->cap) {
        size_t ncap = pl->cap ? pl->cap * 2 : 16;
        if (ncap > SIZE_MAX / sizeof(mb_cg_point_t)) return;
        mb_cg_point_t *np = (mb_cg_point_t *)realloc(
            pl->pts, ncap * sizeof(*np));
        if (!np) return;
        pl->pts = np;
        pl->cap = ncap;
    }
    pl->pts[pl->count++] = p;
}

static void dash_advance(const double *dash, size_t count, size_t *idx,
                         double *remain, int *on) {
    size_t guard = 0;
    while (*remain <= 1e-12 && guard <= count) {
        *idx = (*idx + 1) % count;
        *remain = dash[*idx];
        *on = !*on;
        guard++;
    }
}

static void stroke_dashed(mb_edge_list_t *el, const CGAffineTransform *ctm,
                          const mb_cg_subpath_t *sub, const double *dash,
                          size_t dash_count, double phase, double half,
                          int cap, int join, double miter_limit) {
    double total = 0.0;
    for (size_t i = 0; i < dash_count; i++) total += dash[i];
    if (!(total > 0.0)) return;
    double ph = fmod(phase, total);
    if (ph < 0.0) ph += total;
    size_t idx = 0;
    double remain = dash[0];
    int on = 1;
    while (ph > 0.0) {
        if (remain <= 1e-12) {
            dash_advance(dash, dash_count, &idx, &remain, &on);
            continue;
        }
        if (ph >= remain) {
            ph -= remain;
            remain = 0.0;
            dash_advance(dash, dash_count, &idx, &remain, &on);
        } else {
            remain -= ph;
            ph = 0.0;
        }
    }
    if (remain <= 1e-12)
        dash_advance(dash, dash_count, &idx, &remain, &on);
    mb_polyline_t cur;
    memset(&cur, 0, sizeof(cur));
    size_t n = sub->count;
    size_t segs = (sub->closed && n > 1) ? n : (n > 1 ? n - 1 : 0);
    for (size_t si = 0; si < segs; si++) {
        mb_cg_point_t a = sub->pts[si];
        mb_cg_point_t b = sub->pts[(si + 1) % n];
        double dx = b.x - a.x;
        double dy = b.y - a.y;
        double len = sqrt(dx * dx + dy * dy);
        if (!(len > 1e-12)) continue;
        double ux = dx / len;
        double uy = dy / len;
        double pos = 0.0;
        while (pos < len - 1e-12) {
            if (remain <= 1e-12) {
                if (on && cur.count >= 1)
                    stroke_polyline(el, ctm, cur.pts, cur.count, 0, half,
                                     cap, join, miter_limit);
                cur.count = 0;
                dash_advance(dash, dash_count, &idx, &remain, &on);
                continue;
            }
            double step = len - pos;
            if (step > remain) step = remain;
            if (!(step > 1e-12)) break;
            if (on) {
                if (cur.count == 0) {
                    mb_cg_point_t p0;
                    p0.x = a.x + ux * pos;
                    p0.y = a.y + uy * pos;
                    polyline_append(&cur, p0);
                }
                mb_cg_point_t p1;
                p1.x = a.x + ux * (pos + step);
                p1.y = a.y + uy * (pos + step);
                polyline_append(&cur, p1);
            }
            pos += step;
            remain -= step;
            if (remain <= 1e-12) {
                if (on && cur.count >= 1)
                    stroke_polyline(el, ctm, cur.pts, cur.count, 0, half,
                                     cap, join, miter_limit);
                cur.count = 0;
                if (pos < len - 1e-12) {
                    dash_advance(dash, dash_count, &idx, &remain, &on);
                }
            }
        }
        if (remain <= 1e-12 && pos >= len - 1e-12) {
            dash_advance(dash, dash_count, &idx, &remain, &on);
        }
    }
    if (cur.count >= 1)
        stroke_polyline(el, ctm, cur.pts, cur.count, 0, half, cap, join,
                        miter_limit);
    free(cur.pts);
}

/* ---------------------------------------------------------------- stroke / fill API */

int mb_cg_stroke_path_color(CGContextRef ctx, const mb_cg_path_t *path,
                            const CGColorComponents *color) {
    if (!ctx || !path || !color) return 0;
    double lw = ctx->line_width;
    if (!(lw > 0.0) || !ctx->pixels) return 1;
    double half = lw * 0.5;
    mb_edge_list_t el;
    memset(&el, 0, sizeof(el));
    for (size_t s = 0; s < path->count; s++) {
        const mb_cg_subpath_t *sub = &path->subs[s];
        if (sub->count == 0) continue;
        if (ctx->dash && ctx->dash_count) {
            stroke_dashed(&el, &ctx->ctm, sub, ctx->dash, ctx->dash_count,
                          ctx->dash_phase, half, ctx->line_cap,
                          ctx->line_join, ctx->miter_limit);
        } else {
            stroke_polyline(&el, &ctx->ctm, sub->pts, sub->count,
                            sub->closed, half, ctx->line_cap,
                            ctx->line_join, ctx->miter_limit);
        }
    }
    if (el.count > 0)
        rasterize_edges(ctx, el.edges, el.count, color->r, color->g,
                        color->b, color->a);
    edge_list_free(&el);
    return 1;
}

void CGContextFillPath(CGContextRef ctx) {
    if (!ctx) return;
    int sg = mb_cg_shadow_begin(ctx);
    if (ctx->path.count > 0)
        (void)mb_cg_fill_path_color(ctx, &ctx->path, &ctx->fill, 0);
    mb_cg_path_clear(&ctx->path);
    if (sg) mb_cg_shadow_end(ctx);
}

void CGContextStrokePath(CGContextRef ctx) {
    if (!ctx) return;
    int sg = mb_cg_shadow_begin(ctx);
    if (ctx->path.count > 0)
        (void)mb_cg_stroke_path_color(ctx, &ctx->path, &ctx->stroke);
    mb_cg_path_clear(&ctx->path);
    if (sg) mb_cg_shadow_end(ctx);
}

void CGContextStrokeRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !rect) return;
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (isnan(w) || isnan(h) || isnan(x0) || isnan(y0)) return;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) return;
    int sg = mb_cg_shadow_begin(ctx);
    mb_cg_path_t tmp;
    mb_cg_path_init(&tmp);
    if (mb_cg_path_add_rect(&tmp, x0, y0, x0 + w, y0 + h))
        (void)mb_cg_stroke_path_color(ctx, &tmp, &ctx->stroke);
    mb_cg_path_free(&tmp);
    if (sg) mb_cg_shadow_end(ctx);
}
