/*
 * cg_context.c — bitmap context state, colors, immediate rect fill/clear,
 * alpha blending and the present hook (agent F).
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- numeric helpers */

static double clamp_unit(double v) {
    if (!(v > 0.0)) return 0.0;   /* also maps NaN to 0 */
    if (v > 1.0) return 1.0;
    return v;
}

void mb_cg_clamp_color(CGColorComponents *color) {
    if (!color) return;
    color->r = clamp_unit(color->r);
    color->g = clamp_unit(color->g);
    color->b = clamp_unit(color->b);
    color->a = clamp_unit(color->a);
}

static unsigned char quantize_unit(double v) {
    if (!(v > 0.0)) return 0;
    if (v >= 1.0) return 255;
    return (unsigned char)(v * 255.0 + 0.5);
}

static uint8_t *pixel_at(CGContextRef ctx, int x, int y) {
    return ctx->pixels + (size_t)y * ctx->bytes_per_row + (size_t)x * 4;
}

/* Render a pixel center range for a standardized user-space rectangle.
 * Returns 1 with an inclusive y range [*iy0, *iy1] and an exclusive x range
 * [*ix0, *ix1] clipped to the context. */
static int rect_pixel_range(CGContextRef ctx, double x0, double y0,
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

/* ---------------------------------------------------------------- blending */

/* Source-over blend of a premultiplied source into the RGBA8888 destination,
 * quantizing with round-half-up to 8 bits.  Coordinates are clipped. */
void mb_cg_blend_premult(CGContextRef ctx, int x, int y, double r, double g,
                         double b, double a) {
    if (!ctx || !ctx->pixels) return;
    if (x < 0 || y < 0 || (size_t)x >= ctx->width || (size_t)y >= ctx->height)
        return;
    r = clamp_unit(r);
    g = clamp_unit(g);
    b = clamp_unit(b);
    a = clamp_unit(a);
    if (!(a > 0.0)) return;
    uint8_t *px = pixel_at(ctx, x, y);
    double dr = px[0] / 255.0;
    double dg = px[1] / 255.0;
    double db = px[2] / 255.0;
    double da = px[3] / 255.0;
    double inv = 1.0 - a;
    px[0] = quantize_unit(r + dr * inv);
    px[1] = quantize_unit(g + dg * inv);
    px[2] = quantize_unit(b + db * inv);
    px[3] = quantize_unit(a + da * inv);
}

/* Blend straight RGBA (color alpha multiplied by the context global alpha). */
void mb_cg_blend_rgba(CGContextRef ctx, int x, int y, double r, double g,
                      double b, double a) {
    if (!ctx) return;
    double alpha = clamp_unit(a) * clamp_unit(ctx->global_alpha);
    if (!(alpha > 0.0)) return;
    double cr = clamp_unit(r) * alpha;
    double cg = clamp_unit(g) * alpha;
    double cb = clamp_unit(b) * alpha;
    mb_cg_blend_premult(ctx, x, y, cr, cg, cb, alpha);
}

/* ---------------------------------------------------------------- context */

CGContextRef CGContextCreateWithBitmap(size_t width, size_t height,
                                       size_t bytes_per_row, uint8_t *rgba) {
    if (width == 0 || height == 0 || !rgba) return NULL;
    if (width > SIZE_MAX / 4) return NULL;
    if (bytes_per_row == 0) bytes_per_row = width * 4;
    if (bytes_per_row < width * 4) return NULL;
    if (height > SIZE_MAX / bytes_per_row) return NULL;
    struct mb_cg_context *ctx =
        (struct mb_cg_context *)calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    ctx->pixels = rgba;
    ctx->width = width;
    ctx->height = height;
    ctx->bytes_per_row = bytes_per_row;
    ctx->fill.r = 0.0;
    ctx->fill.g = 0.0;
    ctx->fill.b = 0.0;
    ctx->fill.a = 1.0;
    ctx->stroke = ctx->fill;
    ctx->global_alpha = 1.0;
    ctx->line_width = 1.0;
    mb_cg_path_init(&ctx->path);
    return ctx;
}

uint8_t *CGContextGetPixels(CGContextRef ctx) {
    return ctx ? ctx->pixels : NULL;
}

size_t CGContextGetBytesPerRow(CGContextRef ctx) {
    return ctx ? ctx->bytes_per_row : 0;
}

size_t CGContextGetWidth(CGContextRef ctx) {
    return ctx ? ctx->width : 0;
}

size_t CGContextGetHeight(CGContextRef ctx) {
    return ctx ? ctx->height : 0;
}

void CGContextRelease(CGContextRef ctx) {
    if (!ctx) return;
    mb_cg_path_free(&ctx->path);
    free(ctx);
}

/* ---------------------------------------------------------------- state */

void CGContextSetRGBFillColor(CGContextRef ctx,
                              const CGColorComponents *rgba) {
    if (!ctx || !rgba) return;
    ctx->fill = *rgba;
    mb_cg_clamp_color(&ctx->fill);
}

void CGContextSetRGBStrokeColor(CGContextRef ctx,
                                const CGColorComponents *rgba) {
    if (!ctx || !rgba) return;
    ctx->stroke = *rgba;
    mb_cg_clamp_color(&ctx->stroke);
}

void CGContextSetAlpha(CGContextRef ctx, const CGFloat *alpha) {
    if (!ctx || !alpha) return;
    ctx->global_alpha = clamp_unit(*alpha);
}

void CGContextSetLineWidth(CGContextRef ctx, const CGFloat *line_width) {
    if (!ctx || !line_width) return;
    double w = *line_width;
    if (!(w > 0.0)) w = 0.0;
    ctx->line_width = w;
}

/* ---------------------------------------------------------------- immediate rects */

void CGContextFillRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !rect) return;
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (isnan(w) || isnan(h)) return;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) return;
    if (clamp_unit(ctx->fill.a) * clamp_unit(ctx->global_alpha) <= 0.0) return;
    int ix0, ix1, iy0, iy1;
    if (!rect_pixel_range(ctx, x0, y0, x0 + w, y0 + h,
                          &ix0, &ix1, &iy0, &iy1)) return;
    for (int y = iy0; y <= iy1; y++)
        for (int x = ix0; x < ix1; x++)
            mb_cg_blend_rgba(ctx, x, y, ctx->fill.r, ctx->fill.g,
                             ctx->fill.b, ctx->fill.a);
}

void CGContextClearRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !ctx->pixels || !rect) return;
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (isnan(w) || isnan(h)) return;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) return;
    int ix0, ix1, iy0, iy1;
    if (!rect_pixel_range(ctx, x0, y0, x0 + w, y0 + h,
                          &ix0, &ix1, &iy0, &iy1)) return;
    for (int y = iy0; y <= iy1; y++) {
        uint8_t *row = ctx->pixels + (size_t)y * ctx->bytes_per_row;
        for (int x = ix0; x < ix1; x++) {
            uint8_t *px = row + (size_t)x * 4;
            px[0] = 0;
            px[1] = 0;
            px[2] = 0;
            px[3] = 0;
        }
    }
}

/* ---------------------------------------------------------------- present hook */

static const mb_cg_present_hook_t *g_present_hook;
static void *g_present_user;

void mb_cg_set_present_hook(const mb_cg_present_hook_t *hook, void *user) {
    g_present_hook = hook;
    g_present_user = user;
}

const mb_cg_present_hook_t *mb_cg_get_present_hook(void **user_out) {
    if (user_out) *user_out = g_present_user;
    return g_present_hook;
}

int mb_cg_present(CGContextRef ctx) {
    if (!ctx || !g_present_hook ||
        g_present_hook->abi_version != MB_CG_PRESENT_HOOK_ABI ||
        !g_present_hook->present)
        return 0;
    g_present_hook->present(g_present_user, ctx);
    return 1;
}

/* ---------------------------------------------------------------- shim dispatch */

typedef struct {
    const char *name;
    void *ptr;
} cg_shim_entry_t;

#define CG_F(n) { "_" #n, (void *)(uintptr_t)&n }

static const cg_shim_entry_t g_cg_shims[] = {
    CG_F(CGContextCreateWithBitmap),
    CG_F(CGContextGetPixels),
    CG_F(CGContextGetBytesPerRow),
    CG_F(CGContextGetWidth),
    CG_F(CGContextGetHeight),
    CG_F(CGContextRelease),
    CG_F(CGContextSetRGBFillColor),
    CG_F(CGContextSetRGBStrokeColor),
    CG_F(CGContextSetFillColorWithColor),
    CG_F(CGContextSetStrokeColorWithColor),
    CG_F(CGContextSetAlpha),
    CG_F(CGContextSetLineWidth),
    CG_F(CGContextFillRect),
    CG_F(CGContextStrokeRect),
    CG_F(CGContextClearRect),
    CG_F(CGContextMoveToPoint),
    CG_F(CGContextAddLineToPoint),
    CG_F(CGContextAddCurveToPoint),
    CG_F(CGContextClosePath),
    CG_F(CGContextFillPath),
    CG_F(CGContextStrokePath),
    CG_F(CGColorCreateRGBA),
    CG_F(CGColorRelease),
    CG_F(CGImageCreateWithRGBA),
    CG_F(CGImageRelease),
    CG_F(CGContextDrawImage),
    CG_F(mb_cg_set_present_hook),
    CG_F(mb_cg_get_present_hook),
    CG_F(mb_cg_present)
};

void *mb_cg_shim_lookup(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(g_cg_shims) / sizeof(g_cg_shims[0]); i++)
        if (strcmp(g_cg_shims[i].name, name) == 0) return g_cg_shims[i].ptr;
    return NULL;
}

int mb_cg_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (!fn || !args || !ret) return 0;
    for (size_t i = 0; i < sizeof(g_cg_shims) / sizeof(g_cg_shims[0]); i++) {
        if (g_cg_shims[i].ptr != fn) continue;
        typedef uint64_t (*generic_fn)(uint64_t, uint64_t, uint64_t,
                                       uint64_t, uint64_t, uint64_t);
        generic_fn f;
        memcpy(&f, &fn, sizeof(f));
        *ret = f(args[0], args[1], args[2], args[3], args[4], args[5]);
        return 1;
    }
    return 0;
}
