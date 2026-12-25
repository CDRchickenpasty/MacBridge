/*
 * cg_image.c — RGBA8888 CGImage objects, nearest-neighbor drawing (with
 * CTM inversion), blend/clip-aware compositing, snapshots of offscreen
 * contexts and the DF3.2 PNG-deferred entry point (agent F).
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

CGImageRef CGImageCreateWithRGBA(size_t width, size_t height,
                                 size_t bytes_per_row, const uint8_t *rgba) {
    if (width == 0 || height == 0 || !rgba) return NULL;
    if (width > SIZE_MAX / 4) return NULL;
    if (bytes_per_row == 0) bytes_per_row = width * 4;
    if (bytes_per_row < width * 4) return NULL;
    size_t tight = width * 4;
    if (height > SIZE_MAX / tight) return NULL;
    struct mb_cg_image *img = (struct mb_cg_image *)calloc(1, sizeof(*img));
    if (!img) return NULL;
    img->pixels = (uint8_t *)malloc(tight * height);
    if (!img->pixels) {
        free(img);
        return NULL;
    }
    for (size_t y = 0; y < height; y++)
        memcpy(img->pixels + y * tight, rgba + y * bytes_per_row, tight);
    img->width = width;
    img->height = height;
    img->bytes_per_row = tight;
    return img;
}

CGImageRef CGBitmapContextCreateImage(CGContextRef ctx) {
    if (!ctx || !ctx->pixels) return NULL;
    return CGImageCreateWithRGBA(ctx->width, ctx->height, ctx->bytes_per_row,
                                 ctx->pixels);
}

void CGImageRelease(CGImageRef image) {
    if (!image) return;
    free(image->pixels);
    free(image);
}

static int image_pixel_range(CGContextRef ctx, double x0, double y0,
                              double x1, double y1, int *ix0, int *ix1,
                              int *iy0, int *iy1) {
    if (isnan(x0) || isnan(y0) || isnan(x1) || isnan(y1)) return 0;
    if (!(x1 > x0) || !(y1 > y0)) return 0;
    double w = (double)ctx->width;
    double h = (double)ctx->height;
    double ax0 = ceil(x0 - 0.5);
    double ax1 = ceil(x1 - 0.5);
    double ay0 = floor(h - 0.5 - y1) + 1.0;
    double ay1 = floor(h - 0.5 - y0);
    if (ax0 < 0.0) ax0 = 0.0;
    if (ax0 > w) ax0 = w;
    if (ax1 < 0.0) ax1 = 0.0;
    if (ax1 > w) ax1 = w;
    if (ay0 < 0.0) ay0 = 0.0;
    if (ay0 > h) ay0 = h;
    if (ay1 < -1.0) ay1 = -1.0;
    if (ay1 > h - 1.0) ay1 = h - 1.0;
    if (!(ax1 > ax0) || !(ay1 >= ay0)) return 0;
    *ix0 = (int)ax0;
    *ix1 = (int)ax1;
    *iy0 = (int)ay0;
    *iy1 = (int)ay1;
    return 1;
}

static int standardize_rect(const CGRect *rect, double *x0, double *y0,
                            double *w, double *h) {
    if (!rect) return 0;
    double ox = rect->origin.x;
    double oy = rect->origin.y;
    double rw = rect->size.width;
    double rh = rect->size.height;
    if (isnan(rw) || isnan(rh) || isnan(ox) || isnan(oy)) return 0;
    if (rw < 0.0) { ox += rw; rw = -rw; }
    if (rh < 0.0) { oy += rh; rh = -rh; }
    if (!(rw > 0.0) || !(rh > 0.0)) return 0;
    if (!isfinite(ox) || !isfinite(oy) || !isfinite(ox + rw) ||
        !isfinite(oy + rh))
        return 0;
    *x0 = ox;
    *y0 = oy;
    *w = rw;
    *h = rh;
    return 1;
}

static void draw_image_body(CGContextRef ctx, const CGRect *rect,
                            CGImageRef image) {
    if (!ctx || !ctx->pixels || !image || image->width == 0 ||
        image->height == 0)
        return;
    double x0 = 0.0;
    double y0 = 0.0;
    double w = (double)image->width;
    double h = (double)image->height;
    if (rect) {
        if (!standardize_rect(rect, &x0, &y0, &w, &h)) return;
    }
    double global = ctx->global_alpha;
    if (!(global > 0.0)) return;
    if (global > 1.0) global = 1.0;
    double x1 = x0 + w;
    double y1 = y0 + h;

    if (mb_cg_ctm_is_identity(&ctx->ctm)) {
        int ix0, ix1, iy0, iy1;
        if (!image_pixel_range(ctx, x0, y0, x1, y1,
                               &ix0, &ix1, &iy0, &iy1)) return;
        for (int y = iy0; y <= iy1; y++) {
            double yc = (double)ctx->height - (double)y - 0.5;
            double t = (y1 - yc) / h;
            if (t < 0.0) t = 0.0;
            if (t > 1.0) t = 1.0;
            size_t sy = (size_t)(t * (double)image->height);
            if (sy >= image->height) sy = image->height - 1;
            const uint8_t *srow = image->pixels + sy * image->bytes_per_row;
            for (int x = ix0; x < ix1; x++) {
                double xc = (double)x + 0.5;
                double u = (xc - x0) / w;
                if (u < 0.0) u = 0.0;
                if (u > 1.0) u = 1.0;
                size_t sx = (size_t)(u * (double)image->width);
                if (sx >= image->width) sx = image->width - 1;
                const uint8_t *sp = srow + sx * 4;
                double sr = (sp[0] / 255.0) * global;
                double sg = (sp[1] / 255.0) * global;
                double sb = (sp[2] / 255.0) * global;
                double sa = (sp[3] / 255.0) * global;
                mb_cg_blend_premult(ctx, x, y, sr, sg, sb, sa);
            }
        }
        return;
    }

    /* General affine CTM: inverse-map each destination pixel center to
     * user space, test the standardized rect, and sample nearest. */
    CGAffineTransform inv;
    if (!mb_cg_affine_invert(&ctx->ctm, &inv)) return;
    const double cx[4] = { x0, x1, x1, x0 };
    const double cy[4] = { y0, y0, y1, y1 };
    double bx0 = 0.0, bx1 = 0.0, by0 = 0.0, by1 = 0.0;
    for (int i = 0; i < 4; i++) {
        double dx;
        double dy;
        mb_cg_transform_point(&ctx->ctm, cx[i], cy[i], &dx, &dy);
        if (!isfinite(dx) || !isfinite(dy)) return;
        if (i == 0) {
            bx0 = bx1 = dx;
            by0 = by1 = dy;
        } else {
            if (dx < bx0) bx0 = dx;
            if (dx > bx1) bx1 = dx;
            if (dy < by0) by0 = dy;
            if (dy > by1) by1 = dy;
        }
    }
    if (!(bx1 > bx0) || !(by1 > by0)) return;
    double height = (double)ctx->height;
    long ix0 = (long)floor(bx0 - 0.5);
    long ix1 = (long)ceil(bx1 - 0.5);
    if (ix0 < 0) ix0 = 0;
    if (ix1 > (long)ctx->width) ix1 = (long)ctx->width;
    for (long y = 0; y < (long)ctx->height; y++) {
        double yc = height - (double)y - 0.5;
        if (yc < by0 || yc > by1) continue;
        for (long x = ix0; x < ix1; x++) {
            double xc = (double)x + 0.5;
            if (xc < bx0 || xc > bx1) continue;
            double ux;
            double uy;
            mb_cg_transform_point(&inv, xc, yc, &ux, &uy);
            if (!(ux >= x0 && ux < x1 && uy >= y0 && uy < y1)) continue;
            double u = (ux - x0) / w;
            double t = (y1 - uy) / h;
            if (u < 0.0) u = 0.0;
            if (u > 1.0) u = 1.0;
            if (t < 0.0) t = 0.0;
            if (t > 1.0) t = 1.0;
            size_t sx = (size_t)(u * (double)image->width);
            size_t sy = (size_t)(t * (double)image->height);
            if (sx >= image->width) sx = image->width - 1;
            if (sy >= image->height) sy = image->height - 1;
            const uint8_t *sp = image->pixels + sy * image->bytes_per_row +
                                sx * 4;
            double sr = (sp[0] / 255.0) * global;
            double sg = (sp[1] / 255.0) * global;
            double sb = (sp[2] / 255.0) * global;
            double sa = (sp[3] / 255.0) * global;
            mb_cg_blend_premult(ctx, (int)x, (int)y, sr, sg, sb, sa);
        }
    }
}

void CGContextDrawImage(CGContextRef ctx, const CGRect *rect,
                        CGImageRef image) {
    if (!ctx || !image) return;
    int sg = mb_cg_shadow_begin(ctx);
    draw_image_body(ctx, rect, image);
    if (sg) mb_cg_shadow_end(ctx);
}
