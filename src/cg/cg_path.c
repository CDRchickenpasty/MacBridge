/*
 * cg_path.c — path construction, bezier flattening, scanline fill, round
 * stroke expansion and rectangle stroke (agent F).
 *
 * Rasterization is pixel-center binary coverage (no anti-aliasing) with the
 * non-zero winding rule, sampled in CG user space (origin bottom-left, +y up).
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
    return p.x == p.x && p.y == p.y && isfinite(p.x) && isfinite(p.y);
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

/* ---------------------------------------------------------------- path API */

void CGContextMoveToPoint(CGContextRef ctx, const CGPoint *point) {
    if (!ctx || !point) return;
    mb_cg_point_t p;
    p.x = point->x;
    p.y = point->y;
    if (!point_finite(p)) return;
    (void)path_add_sub(&ctx->path, p);
}

void CGContextAddLineToPoint(CGContextRef ctx, const CGPoint *point) {
    if (!ctx || !point) return;
    mb_cg_point_t p;
    p.x = point->x;
    p.y = point->y;
    if (!point_finite(p)) return;
    if (!ctx->path.has_current || ctx->path.count == 0) {
        (void)path_add_sub(&ctx->path, p);
        return;
    }
    if (!path_ensure_open(&ctx->path)) return;
    mb_cg_subpath_t *last = &ctx->path.subs[ctx->path.count - 1];
    if (!sub_append(last, p)) return;
    ctx->path.current = p;
}

void CGContextAddCurveToPoint(CGContextRef ctx, const CGPoint *cp1,
                              const CGPoint *cp2, const CGPoint *end) {
    if (!ctx || !cp1 || !cp2 || !end) return;
    mb_cg_point_t c1;
    mb_cg_point_t c2;
    mb_cg_point_t e;
    c1.x = cp1->x; c1.y = cp1->y;
    c2.x = cp2->x; c2.y = cp2->y;
    e.x = end->x; e.y = end->y;
    if (!point_finite(c1) || !point_finite(c2) || !point_finite(e)) return;
    if (!ctx->path.has_current || ctx->path.count == 0)
        (void)path_add_sub(&ctx->path, c1);
    else if (!path_ensure_open(&ctx->path))
        return;
    if (!ctx->path.has_current || ctx->path.count == 0) return;
    mb_cg_point_t p0 = ctx->path.current;
    flatten_cubic(&ctx->path, p0, c1, c2, e, 0);
    ctx->path.current = e;
}

void CGContextClosePath(CGContextRef ctx) {
    if (!ctx || !ctx->path.has_current || ctx->path.count == 0) return;
    mb_cg_subpath_t *last = &ctx->path.subs[ctx->path.count - 1];
    if (last->count == 0) return;
    last->closed = 1;
    ctx->path.current = last->pts[0];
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
    if (el->count == el->cap) {
        size_t ncap = el->cap ? el->cap * 2 : 32;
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
 * (segment quads and round joins/caps) union under the non-zero rule. */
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

static void add_stroke_segment(mb_edge_list_t *el, mb_cg_point_t a,
                               mb_cg_point_t b, double half) {
    double dx = b.x - a.x;
    double dy = b.y - a.y;
    double len = sqrt(dx * dx + dy * dy);
    if (!(len > 1e-9)) return;
    double nx = -dy / len * half;
    double ny = dx / len * half;
    mb_cg_point_t q[4];
    q[0].x = a.x + nx; q[0].y = a.y + ny;
    q[1].x = b.x + nx; q[1].y = b.y + ny;
    q[2].x = b.x - nx; q[2].y = b.y - ny;
    q[3].x = a.x - nx; q[3].y = a.y - ny;
    (void)append_oriented_polygon(el, q, 4);
}

static void add_stroke_disc(mb_edge_list_t *el, mb_cg_point_t c, double r) {
    if (!(r > 0.0)) return;
    mb_cg_point_t q[MB_STROKE_SEGMENTS];
    for (int i = 0; i < MB_STROKE_SEGMENTS; i++) {
        double ang = 2.0 * MB_PI * (double)i / (double)MB_STROKE_SEGMENTS;
        q[i].x = c.x + r * cos(ang);
        q[i].y = c.y + r * sin(ang);
    }
    (void)append_oriented_polygon(el, q, MB_STROKE_SEGMENTS);
}

/* ---------------------------------------------------------------- scanline fill */

typedef struct {
    double x;
    int dir;
} mb_cross_t;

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
            if (xint != xint) continue;
            cross[nc].x = xint;
            cross[nc].dir = (e->y1 > e->y0) ? 1 : -1;
            nc++;
        }
        /* Insertion sort; crossings are usually few per scanline. */
        for (size_t i = 1; i < nc; i++) {
            mb_cross_t key = cross[i];
            size_t k = i;
            while (k > 0 && cross[k - 1].x > key.x) {
                cross[k] = cross[k - 1];
                k--;
            }
            cross[k] = key;
        }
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

/* ---------------------------------------------------------------- fill / stroke */

void CGContextFillPath(CGContextRef ctx) {
    if (!ctx) return;
    if (ctx->path.count > 0) {
        mb_edge_list_t el;
        memset(&el, 0, sizeof(el));
        for (size_t s = 0; s < ctx->path.count; s++) {
            mb_cg_subpath_t *sub = &ctx->path.subs[s];
            if (sub->count < 2) continue;
            for (size_t i = 0; i + 1 < sub->count; i++)
                (void)edge_add(&el, sub->pts[i].x, sub->pts[i].y,
                               sub->pts[i + 1].x, sub->pts[i + 1].y);
            /* Fill implicitly closes every subpath. */
            (void)edge_add(&el, sub->pts[sub->count - 1].x,
                           sub->pts[sub->count - 1].y,
                           sub->pts[0].x, sub->pts[0].y);
        }
        if (el.count > 0)
            rasterize_edges(ctx, el.edges, el.count, ctx->fill.r,
                            ctx->fill.g, ctx->fill.b, ctx->fill.a);
        edge_list_free(&el);
    }
    mb_cg_path_clear(&ctx->path);
}

void CGContextStrokePath(CGContextRef ctx) {
    if (!ctx) return;
    double lw = ctx->line_width;
    if (lw > 0.0 && ctx->path.count > 0 && ctx->pixels) {
        double half = lw * 0.5;
        mb_edge_list_t el;
        memset(&el, 0, sizeof(el));
        for (size_t s = 0; s < ctx->path.count; s++) {
            mb_cg_subpath_t *sub = &ctx->path.subs[s];
            if (sub->count == 0) continue;
            if (sub->count == 1) {
                add_stroke_disc(&el, sub->pts[0], half);
                continue;
            }
            for (size_t i = 0; i + 1 < sub->count; i++)
                add_stroke_segment(&el, sub->pts[i], sub->pts[i + 1], half);
            if (sub->closed)
                add_stroke_segment(&el, sub->pts[sub->count - 1],
                                   sub->pts[0], half);
            for (size_t i = 0; i < sub->count; i++)
                add_stroke_disc(&el, sub->pts[i], half);
        }
        if (el.count > 0)
            rasterize_edges(ctx, el.edges, el.count, ctx->stroke.r,
                            ctx->stroke.g, ctx->stroke.b, ctx->stroke.a);
        edge_list_free(&el);
    }
    mb_cg_path_clear(&ctx->path);
}

void CGContextStrokeRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !rect) return;
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (w != w || h != h) return;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) return;
    double lw = ctx->line_width;
    if (!(lw > 0.0)) return;
    double half = lw * 0.5;
    mb_cg_point_t q[4];
    q[0].x = x0;         q[0].y = y0;
    q[1].x = x0 + w;     q[1].y = y0;
    q[2].x = x0 + w;     q[2].y = y0 + h;
    q[3].x = x0;         q[3].y = y0 + h;
    mb_edge_list_t el;
    memset(&el, 0, sizeof(el));
    for (int i = 0; i < 4; i++)
        add_stroke_segment(&el, q[i], q[(i + 1) % 4], half);
    for (int i = 0; i < 4; i++) add_stroke_disc(&el, q[i], half);
    if (el.count > 0)
        rasterize_edges(ctx, el.edges, el.count, ctx->stroke.r,
                        ctx->stroke.g, ctx->stroke.b, ctx->stroke.a);
    edge_list_free(&el);
}
