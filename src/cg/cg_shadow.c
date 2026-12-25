/*
 * cg_shadow.c — CGContext shadow state and box-blur shadow compositing
 * (agent F Wave 4, DF4.3 option a).
 *
 * A drawing operation renders into an internal RGBA layer; its alpha is
 * shifted by the offset and blurred with one separable box pass
 * (radius = ceil(blur) pixels), then the shadow and layer content are
 * composited into the destination with the context clip/blend mode.
 * This is a documented approximation, not a Gaussian shadow.
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MB_SHADOW_MAX_BLUR 64

void CGContextSetShadowWithColor(CGContextRef ctx, const CGSize *offset,
                                 const CGFloat *blur, CGColorRef color) {
    if (!ctx) return;
    double dx = 0.0;
    double dy = 0.0;
    if (offset) {
        dx = offset->width;
        dy = offset->height;
        if (!isfinite(dx)) dx = 0.0;
        if (!isfinite(dy)) dy = 0.0;
    }
    double b = 0.0;
    if (blur) {
        b = *blur;
        if (!(b > 0.0) || !isfinite(b)) b = 0.0;
        if (b > MB_SHADOW_MAX_BLUR) b = MB_SHADOW_MAX_BLUR;
    }
    ctx->shadow_enabled = 1;
    ctx->shadow_dx = dx;
    ctx->shadow_dy = dy;
    ctx->shadow_blur = b;
    if (color) {
        ctx->shadow_color = color->rgba;
        mb_cg_clamp_color(&ctx->shadow_color);
    } else {
        ctx->shadow_color.r = 0.0;
        ctx->shadow_color.g = 0.0;
        ctx->shadow_color.b = 0.0;
        ctx->shadow_color.a = 1.0 / 3.0;
    }
}

void CGContextSetShadow(CGContextRef ctx, const CGSize *offset,
                        const CGFloat *blur) {
    CGContextSetShadowWithColor(ctx, offset, blur, NULL);
}

void mb_cg_shadow_free(CGContextRef ctx) {
    if (!ctx) return;
    free(ctx->shadow_pixels);
    free(ctx->shadow_alpha);
    free(ctx->shadow_tmp);
    ctx->shadow_pixels = NULL;
    ctx->shadow_alpha = NULL;
    ctx->shadow_tmp = NULL;
    ctx->shadow_pixels_cap = 0;
    ctx->shadow_active = 0;
    ctx->shadow_saved_pixels = NULL;
    ctx->shadow_saved_clip = NULL;
}

int mb_cg_shadow_begin(CGContextRef ctx) {
    if (!ctx || !ctx->shadow_enabled || ctx->shadow_active || !ctx->pixels)
        return 0;
    if (ctx->width == 0 || ctx->height == 0) return 0;
    if (ctx->width > SIZE_MAX / ctx->height) return 0;
    size_t pixels = ctx->width * ctx->height;
    if (ctx->bytes_per_row != 0 && ctx->height > SIZE_MAX / ctx->bytes_per_row)
        return 0;
    size_t bytes = ctx->bytes_per_row * ctx->height;
    if (ctx->shadow_pixels_cap < bytes) {
        uint8_t *np = (uint8_t *)realloc(ctx->shadow_pixels, bytes);
        double *na = (double *)realloc(ctx->shadow_alpha,
                                        pixels * sizeof(double));
        double *nt = (double *)realloc(ctx->shadow_tmp,
                                        pixels * sizeof(double));
        if (np) ctx->shadow_pixels = np;
        if (na) ctx->shadow_alpha = na;
        if (nt) ctx->shadow_tmp = nt;
        if (!np || !na || !nt) return 0;
        ctx->shadow_pixels_cap = bytes;
    }
    memset(ctx->shadow_pixels, 0, bytes);
    ctx->shadow_saved_pixels = ctx->pixels;
    ctx->shadow_saved_clip = ctx->clip_mask;
    ctx->pixels = ctx->shadow_pixels;
    ctx->clip_mask = NULL;
    ctx->shadow_active = 1;
    return 1;
}

static void shadow_blur_alpha(CGContextRef ctx, int radius) {
    size_t w = ctx->width;
    size_t h = ctx->height;
    double *src = ctx->shadow_alpha;
    double *tmp = ctx->shadow_tmp;
    if (radius <= 0) return;
    double scale = 1.0 / (double)(2 * radius + 1);
    for (size_t y = 0; y < h; y++) {
        const double *row = src + y * w;
        double *out = tmp + y * w;
        for (size_t x = 0; x < w; x++) {
            double sum = 0.0;
            for (int k = -radius; k <= radius; k++) {
                long xx = (long)x + k;
                if (xx < 0) xx = 0;
                if ((size_t)xx >= w) xx = (long)w - 1;
                sum += row[xx];
            }
            out[x] = sum * scale;
        }
    }
    for (size_t x = 0; x < w; x++) {
        for (size_t y = 0; y < h; y++) {
            double sum = 0.0;
            for (int k = -radius; k <= radius; k++) {
                long yy = (long)y + k;
                if (yy < 0) yy = 0;
                if ((size_t)yy >= h) yy = (long)h - 1;
                sum += tmp[(size_t)yy * w + x];
            }
            src[y * w + x] = sum * scale;
        }
    }
}

void mb_cg_shadow_end(CGContextRef ctx) {
    if (!ctx || !ctx->shadow_active) return;
    uint8_t *layer = ctx->pixels;
    ctx->pixels = ctx->shadow_saved_pixels;
    ctx->clip_mask = ctx->shadow_saved_clip;
    ctx->shadow_saved_pixels = NULL;
    ctx->shadow_saved_clip = NULL;
    ctx->shadow_active = 0;
    if (!ctx->pixels || !layer) return;
    size_t w = ctx->width;
    size_t h = ctx->height;
    size_t count = w * h;
    if (count == 0) return;
    for (size_t i = 0; i < count; i++) {
        const uint8_t *px = layer + (i / w) * ctx->bytes_per_row + (i % w) * 4;
        ctx->shadow_alpha[i] = (double)px[3] / 255.0;
    }
    int radius = (int)ceil(ctx->shadow_blur);
    if (radius > MB_SHADOW_MAX_BLUR) radius = MB_SHADOW_MAX_BLUR;
    if (radius < 0) radius = 0;
    shadow_blur_alpha(ctx, radius);
    long off_x = (long)lround(ctx->shadow_dx);
    long off_row = -(long)lround(ctx->shadow_dy);
    /* Compute the shifted shadow bounding box from nonzero source alpha. */
    int have = 0;
    long minx = 0, maxx = 0, miny = 0, maxy = 0;
    for (size_t y = 0; y < h; y++) {
        for (size_t x = 0; x < w; x++) {
            if (ctx->shadow_alpha[y * w + x] <= 0.0) continue;
            long dx = (long)x + off_x;
            long dy = (long)y + off_row;
            if (!have) {
                minx = maxx = dx;
                miny = maxy = dy;
                have = 1;
            } else {
                if (dx < minx) minx = dx;
                if (dx > maxx) maxx = dx;
                if (dy < miny) miny = dy;
                if (dy > maxy) maxy = dy;
            }
        }
    }
    if (have) {
        if (minx < 0) minx = 0;
        if (miny < 0) miny = 0;
        if (maxx >= (long)w) maxx = (long)w - 1;
        if (maxy >= (long)h) maxy = (long)h - 1;
        for (long dy = miny; dy <= maxy; dy++) {
            long sy = dy - off_row;
            if (sy < 0 || sy >= (long)h) continue;
            for (long dx = minx; dx <= maxx; dx++) {
                long sx = dx - off_x;
                if (sx < 0 || sx >= (long)w) continue;
                double m = ctx->shadow_alpha[(size_t)sy * w + (size_t)sx] *
                           ctx->shadow_color.a;
                if (!(m > 0.0)) continue;
                if (m > 1.0) m = 1.0;
                mb_cg_blend_premult(ctx, (int)dx, (int)dy,
                                    ctx->shadow_color.r * m,
                                    ctx->shadow_color.g * m,
                                    ctx->shadow_color.b * m, m);
            }
        }
    }
    /* Composite the rendered content layer over the shadow. */
    for (size_t y = 0; y < h; y++) {
        const uint8_t *srow = layer + y * ctx->bytes_per_row;
        for (size_t x = 0; x < w; x++) {
            const uint8_t *sp = srow + x * 4;
            double a = (double)sp[3] / 255.0;
            if (!(a > 0.0)) continue;
            mb_cg_blend_premult(ctx, (int)x, (int)y,
                                (double)sp[0] / 255.0,
                                (double)sp[1] / 255.0,
                                (double)sp[2] / 255.0, a);
        }
    }
}
