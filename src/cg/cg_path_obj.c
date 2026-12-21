/*
 * cg_path_obj.c — retained CGPath objects (+1 create/retain, release) for
 * agent F Wave 3.  Points are stored in user space; an optional affine
 * transform is applied to the supplied points before they are stored.
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

CGPathRef CGPathCreateMutable(void) {
    struct mb_cg_path_obj *obj =
        (struct mb_cg_path_obj *)calloc(1, sizeof(*obj));
    if (!obj) return NULL;
    obj->refcount = 1;
    mb_cg_path_init(&obj->path);
    return obj;
}

CGPathRef CGPathRetain(CGPathRef path) {
    if (path) path->refcount++;
    return path;
}

void CGPathRelease(CGPathRef path) {
    if (!path) return;
    if (--path->refcount > 0) return;
    mb_cg_path_free(&path->path);
    free(path);
}

static void map_point(const CGAffineTransform *transform, double x, double y,
                      double *ox, double *oy) {
    if (transform)
        mb_cg_transform_point(transform, x, y, ox, oy);
    else {
        *ox = x;
        *oy = y;
    }
}

void CGPathMoveToPoint(CGPathRef path, const CGAffineTransform *transform,
                       const CGPoint *point) {
    if (!path || !point) return;
    double x;
    double y;
    map_point(transform, point->x, point->y, &x, &y);
    (void)mb_cg_path_move_to(&path->path, x, y);
}

void CGPathAddLineToPoint(CGPathRef path, const CGAffineTransform *transform,
                          const CGPoint *point) {
    if (!path || !point) return;
    double x;
    double y;
    map_point(transform, point->x, point->y, &x, &y);
    (void)mb_cg_path_line_to(&path->path, x, y);
}

void CGPathAddCurveToPoint(CGPathRef path, const CGAffineTransform *transform,
                           const CGPoint *cp1, const CGPoint *cp2,
                           const CGPoint *end) {
    if (!path || !cp1 || !cp2 || !end) return;
    double c1x, c1y, c2x, c2y, ex, ey;
    map_point(transform, cp1->x, cp1->y, &c1x, &c1y);
    map_point(transform, cp2->x, cp2->y, &c2x, &c2y);
    map_point(transform, end->x, end->y, &ex, &ey);
    (void)mb_cg_path_curve_to(&path->path, c1x, c1y, c2x, c2y, ex, ey);
}

void CGPathAddRect(CGPathRef path, const CGAffineTransform *transform,
                   const CGRect *rect) {
    if (!path || !rect) return;
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (isnan(w) || isnan(h) || isnan(x0) || isnan(y0)) return;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) return;
    double x1 = x0 + w;
    double y1 = y0 + h;
    if (!transform) {
        (void)mb_cg_path_add_rect(&path->path, x0, y0, x1, y1);
        return;
    }
    const double cx[4] = { x0, x1, x1, x0 };
    const double cy[4] = { y0, y0, y1, y1 };
    double px[4];
    double py[4];
    for (int i = 0; i < 4; i++) {
        mb_cg_transform_point(transform, cx[i], cy[i], &px[i], &py[i]);
        if (!isfinite(px[i]) || !isfinite(py[i])) return;
    }
    if (!mb_cg_path_move_to(&path->path, px[0], py[0])) return;
    for (int i = 1; i < 4; i++)
        if (!mb_cg_path_line_to(&path->path, px[i], py[i])) return;
    (void)mb_cg_path_close(&path->path);
}

void CGPathCloseSubpath(CGPathRef path) {
    if (!path) return;
    (void)mb_cg_path_close(&path->path);
}

int CGPathIsEmpty(CGPathRef path) {
    return !path || path->path.count == 0;
}

void CGPathGetBoundingBox(CGPathRef path, CGRect *out) {
    if (!out) return;
    out->origin.x = 0.0;
    out->origin.y = 0.0;
    out->size.width = 0.0;
    out->size.height = 0.0;
    if (!path || path->path.count == 0) return;
    int have = 0;
    double minx = 0.0, miny = 0.0, maxx = 0.0, maxy = 0.0;
    for (size_t s = 0; s < path->path.count; s++) {
        const mb_cg_subpath_t *sub = &path->path.subs[s];
        for (size_t i = 0; i < sub->count; i++) {
            double x = sub->pts[i].x;
            double y = sub->pts[i].y;
            if (!isfinite(x) || !isfinite(y)) continue;
            if (!have) {
                minx = x;
                maxx = x;
                miny = maxy = y;
                have = 1;
            } else {
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
            }
        }
    }
    if (!have) return;
    out->origin.x = minx;
    out->origin.y = miny;
    out->size.width = maxx - minx;
    out->size.height = maxy - miny;
}
