/*
 * cg_gradient.c — linear and two-circle radial gradients with stop
 * locations, CTM/clip/global-alpha/blend-mode compositing (agent F
 * Wave 3, DF3.4 option a; shadows are deferred).
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

CGGradientRef CGGradientCreateWithColors(CGColorSpaceRef space,
                                         const CGColorRef *colors,
                                         const CGFloat *locations,
                                         size_t count) {
    if (space && space->kind != 0) {
        mb_cg_set_error("CGGradientCreateWithColors: only device RGB");
        return NULL;
    }
    if (!colors || count < 2 || count > SIZE_MAX / sizeof(CGColorComponents)) {
        mb_cg_set_error("CGGradientCreateWithColors: need two colors");
        return NULL;
    }
    struct mb_cg_gradient *g =
        (struct mb_cg_gradient *)calloc(1, sizeof(*g));
    if (!g) return NULL;
    g->stops = (CGColorComponents *)calloc(count, sizeof(*g->stops));
    g->locations = (double *)calloc(count, sizeof(*g->locations));
    if (!g->stops || !g->locations) {
        free(g->stops);
        free(g->locations);
        free(g);
        return NULL;
    }
    g->count = count;
    double prev = 0.0;
    for (size_t i = 0; i < count; i++) {
        if (!colors[i]) {
            free(g->stops);
            free(g->locations);
            free(g);
            mb_cg_set_error("CGGradientCreateWithColors: NULL color");
            return NULL;
        }
        g->stops[i] = colors[i]->rgba;
        double loc;
        if (locations)
            loc = locations[i];
        else
            loc = (double)i / (double)(count - 1);
        if (!(loc > 0.0)) loc = 0.0;
        if (loc > 1.0) loc = 1.0;
        if (i > 0 && loc < prev) loc = prev;
        g->locations[i] = loc;
        prev = loc;
    }
    return g;
}

void CGGradientRelease(CGGradientRef gradient) {
    if (!gradient) return;
    free(gradient->stops);
    free(gradient->locations);
    free(gradient);
}

static void gradient_sample(const CGGradientRef g, double t,
                            CGColorComponents *out) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    if (t <= g->locations[0]) {
        *out = g->stops[0];
        return;
    }
    if (t >= g->locations[g->count - 1]) {
        *out = g->stops[g->count - 1];
        return;
    }
    for (size_t i = 0; i + 1 < g->count; i++) {
        double a = g->locations[i];
        double b = g->locations[i + 1];
        if (t >= a && t <= b) {
            if (b <= a) {
                *out = g->stops[i + 1];
                return;
            }
            double f = (t - a) / (b - a);
            const CGColorComponents *c0 = &g->stops[i];
            const CGColorComponents *c1 = &g->stops[i + 1];
            out->r = c0->r + (c1->r - c0->r) * f;
            out->g = c0->g + (c1->g - c0->g) * f;
            out->b = c0->b + (c1->b - c0->b) * f;
            out->a = c0->a + (c1->a - c0->a) * f;
            return;
        }
    }
    *out = g->stops[g->count - 1];
}

static void blend_gradient_pixel(CGContextRef ctx, long x, long y,
                                 const CGColorComponents *c) {
    mb_cg_blend_rgba(ctx, (int)x, (int)y, c->r, c->g, c->b, c->a);
}

void CGContextDrawLinearGradient(CGContextRef ctx, CGGradientRef gradient,
                                 const CGPoint *start, const CGPoint *end,
                                 uint32_t options) {
    if (!ctx || !ctx->pixels || !gradient || !start || !end) return;
    if (!isfinite(start->x) || !isfinite(start->y) || !isfinite(end->x) ||
        !isfinite(end->y))
        return;
    double dx = end->x - start->x;
    double dy = end->y - start->y;
    double len2 = dx * dx + dy * dy;
    if (!(len2 > 1e-18)) return;
    CGAffineTransform inv;
    if (!mb_cg_affine_invert(&ctx->ctm, &inv)) return;
    int sg = mb_cg_shadow_begin(ctx);
    double height = (double)ctx->height;
    for (long y = 0; y < (long)ctx->height; y++) {
        double yc = height - (double)y - 0.5;
        for (long x = 0; x < (long)ctx->width; x++) {
            double xc = (double)x + 0.5;
            double ux;
            double uy;
            mb_cg_transform_point(&inv, xc, yc, &ux, &uy);
            double t = ((ux - start->x) * dx + (uy - start->y) * dy) / len2;
            if (!isfinite(t)) continue;
            if (t < 0.0) {
                if (!(options & kCGGradientDrawsBeforeStartLocation)) continue;
                t = 0.0;
            } else if (t > 1.0) {
                if (!(options & kCGGradientDrawsAfterEndLocation)) continue;
                t = 1.0;
            }
            CGColorComponents c;
            gradient_sample(gradient, t, &c);
            blend_gradient_pixel(ctx, x, y, &c);
        }
    }
    if (sg) mb_cg_shadow_end(ctx);
}

void CGContextDrawRadialGradient(CGContextRef ctx, CGGradientRef gradient,
                                 const mb_cg_radial_gradient_t *params,
                                 uint32_t options) {
    if (!ctx || !ctx->pixels || !gradient || !params ||
        !params->start_center || !params->start_radius ||
        !params->end_center || !params->end_radius)
        return;
    const CGPoint *c0 = params->start_center;
    const CGPoint *c1 = params->end_center;
    double r0 = *params->start_radius;
    double r1 = *params->end_radius;
    if (!isfinite(c0->x) || !isfinite(c0->y) || !isfinite(c1->x) ||
        !isfinite(c1->y) || !isfinite(r0) || !isfinite(r1))
        return;
    if (r0 < 0.0) r0 = 0.0;
    if (r1 < 0.0) r1 = 0.0;
    double dx = c1->x - c0->x;
    double dy = c1->y - c0->y;
    double dr = r1 - r0;
    double A = dx * dx + dy * dy - dr * dr;
    CGAffineTransform inv;
    if (!mb_cg_affine_invert(&ctx->ctm, &inv)) return;
    int sg = mb_cg_shadow_begin(ctx);
    double height = (double)ctx->height;
    int has_before = (options & kCGGradientDrawsBeforeStartLocation) != 0;
    int has_after = (options & kCGGradientDrawsAfterEndLocation) != 0;
    for (long y = 0; y < (long)ctx->height; y++) {
        double yc = height - (double)y - 0.5;
        for (long x = 0; x < (long)ctx->width; x++) {
            double xc = (double)x + 0.5;
            double ux;
            double uy;
            mb_cg_transform_point(&inv, xc, yc, &ux, &uy);
            double wx = ux - c0->x;
            double wy = uy - c0->y;
            double B = -2.0 * (wx * dx + wy * dy + r0 * dr);
            double C = wx * wx + wy * wy - r0 * r0;
            double t = 0.0;
            int have = 0;
            int before = 0;
            int after = 0;
            if (fabs(A) < 1e-12) {
                if (fabs(B) > 1e-12) {
                    t = -C / B;
                    if (!isfinite(t)) continue;
                    if (t < 0.0) before = 1;
                    else if (t > 1.0) after = 1;
                    have = 1;
                } else {
                    if (C < 0.0) { before = 1; t = 0.0; have = 1; }
                    else { after = 1; t = 1.0; have = 1; }
                }
            } else {
                double disc = B * B - 4.0 * A * C;
                if (disc < 0.0) {
                    if (C < 0.0) { before = 1; t = 0.0; }
                    else { after = 1; t = 1.0; }
                    have = 1;
                } else {
                    double sd = sqrt(disc);
                    double t0 = (-B - sd) / (2.0 * A);
                    double t1 = (-B + sd) / (2.0 * A);
                    if (t1 < t0) {
                        double tmp = t0;
                        t0 = t1;
                        t1 = tmp;
                    }
                    if (t0 >= 0.0 && t0 <= 1.0) {
                        t = t0;
                    } else if (t1 >= 0.0 && t1 <= 1.0) {
                        t = t1;
                    } else if (C < 0.0 || t1 < 0.0) {
                        before = 1;
                        t = 0.0;
                    } else {
                        after = 1;
                        t = 1.0;
                    }
                    have = 1;
                }
            }
            if (!have) continue;
            if (before) {
                if (!has_before) continue;
                t = 0.0;
            } else if (after) {
                if (!has_after) continue;
                t = 1.0;
            }
            if (!isfinite(t)) continue;
            CGColorComponents c;
            gradient_sample(gradient, t, &c);
            blend_gradient_pixel(ctx, x, y, &c);
        }
    }
    if (sg) mb_cg_shadow_end(ctx);
}
