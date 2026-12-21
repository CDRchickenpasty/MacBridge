/*
 * cg_image.c — RGBA8888 CGImage objects and nearest-neighbor drawing (agent F).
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

void CGImageRelease(CGImageRef image) {
    if (!image) return;
    free(image->pixels);
    free(image);
}

static int image_pixel_range(CGContextRef ctx, double x0, double y0,
                              double x1, double y1, int *ix0, int *ix1,
                              int *iy0, int *iy1) {
    if (x0 != x0 || y0 != y0 || x1 != x1 || y1 != y1) return 0;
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

void CGContextDrawImage(CGContextRef ctx, const CGRect *rect,
                         CGImageRef image) {
    if (!ctx || !ctx->pixels || !image || image->width == 0 ||
        image->height == 0)
        return;
    double x0 = 0.0;
    double y0 = 0.0;
    double w = (double)image->width;
    double h = (double)image->height;
    if (rect) {
        x0 = rect->origin.x;
        y0 = rect->origin.y;
        w = rect->size.width;
        h = rect->size.height;
        if (w != w || h != h) return;
        if (w < 0.0) { x0 += w; w = -w; }
        if (h < 0.0) { y0 += h; h = -h; }
    }
    if (!(w > 0.0) || !(h > 0.0)) return;
    double global = ctx->global_alpha;
    if (!(global > 0.0)) return;
    if (global > 1.0) global = 1.0;
    int ix0, ix1, iy0, iy1;
    if (!image_pixel_range(ctx, x0, y0, x0 + w, y0 + h,
                           &ix0, &ix1, &iy0, &iy1)) return;
    double x1 = x0 + w;
    double y1 = y0 + h;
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
}
