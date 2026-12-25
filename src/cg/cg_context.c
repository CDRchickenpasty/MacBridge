/*
 * cg_context.c — bitmap context state, colors, immediate rect fill/clear,
 * alpha blending, blend modes, CTM, save/restore, clip mask storage,
 * offscreen contexts and the present hook (agent F, Wave 2 + Wave 3).
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- error state */

static char g_last_error[160];

void mb_cg_set_error(const char *msg) {
    if (!msg) {
        g_last_error[0] = '\0';
        return;
    }
    size_t i = 0;
    while (msg[i] && i + 1 < sizeof(g_last_error)) {
        g_last_error[i] = msg[i];
        i++;
    }
    g_last_error[i] = '\0';
}

const char *mb_cg_last_error(void) {
    return g_last_error;
}

void mb_cg_clear_last_error(void) {
    g_last_error[0] = '\0';
}

int mb_cg_has_error(void) {
    return g_last_error[0] != '\0';
}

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
 * Returns 1 with an inclusive y range [*iy0, *iy1] and an exclusive x
 * range [*ix0, *ix1] clipped to the context. */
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

/* ---------------------------------------------------------------- geometry helpers */

void mb_cg_transform_point(const CGAffineTransform *t, double x, double y,
                           double *ox, double *oy) {
    *ox = t->a * x + t->c * y + t->tx;
    *oy = t->b * x + t->d * y + t->ty;
}

int mb_cg_ctm_is_identity(const CGAffineTransform *t) {
    if (!t) return 1;
    return t->a == 1.0 && t->b == 0.0 && t->c == 0.0 && t->d == 1.0 &&
           t->tx == 0.0 && t->ty == 0.0;
}

double mb_cg_ctm_max_scale(const CGAffineTransform *t) {
    if (!t) return 1.0;
    double sx = sqrt(t->a * t->a + t->b * t->b);
    double sy = sqrt(t->c * t->c + t->d * t->d);
    double s = sx > sy ? sx : sy;
    if (!(s > 0.0)) return 0.0;
    return s;
}

int mb_cg_affine_invert(const CGAffineTransform *t, CGAffineTransform *inv) {
    if (!t || !inv) return 0;
    double det = t->a * t->d - t->b * t->c;
    if (!(fabs(det) > 1e-12)) return 0;
    inv->a = t->d / det;
    inv->b = -t->b / det;
    inv->c = -t->c / det;
    inv->d = t->a / det;
    inv->tx = -(inv->a * t->tx + inv->c * t->ty);
    inv->ty = -(inv->b * t->tx + inv->d * t->ty);
    return 1;
}

/* ---------------------------------------------------------------- blending */

static double blend_separable(int mode, double cs, double cb) {
    double r;
    if (mode == kCGBlendModeMultiply) {
        r = cs * cb;
    } else if (mode == kCGBlendModeScreen) {
        r = cs + cb - cs * cb;
    } else if (mode == kCGBlendModeOverlay) {
        r = (cb <= 0.5) ? 2.0 * cs * cb
                        : 1.0 - 2.0 * (1.0 - cs) * (1.0 - cb);
    } else {
        r = cs;
    }
    return clamp_unit(r);
}

/* Source-over blend of a premultiplied source into the RGBA8888 destination,
 * quantizing with round-half-up to 8 bits.  Coordinates are clipped.  The
 * current clip mask scales the source (all four channels) and the blend
 * mode selects the compositing formula; the default normal/no-clip path is
 * the exact Wave 2 arithmetic. */
void mb_cg_blend_premult(CGContextRef ctx, int x, int y, double r, double g,
                         double b, double a) {
    if (!ctx || !ctx->pixels) return;
    if (x < 0 || y < 0 || (size_t)x >= ctx->width || (size_t)y >= ctx->height)
        return;
    r = clamp_unit(r);
    g = clamp_unit(g);
    b = clamp_unit(b);
    a = clamp_unit(a);
    if (ctx->clip_mask) {
        double cov = (double)ctx->clip_mask[(size_t)y * ctx->width +
                                           (size_t)x] / 255.0;
        if (!(cov > 0.0)) return;
        if (cov < 1.0) {
            r *= cov;
            g *= cov;
            b *= cov;
            a *= cov;
        }
    }
    if (!(a > 0.0)) return;
    uint8_t *px = pixel_at(ctx, x, y);
    int mode = ctx->blend_mode;
    if (mode == kCGBlendModeCopy) {
        px[0] = quantize_unit(r);
        px[1] = quantize_unit(g);
        px[2] = quantize_unit(b);
        px[3] = quantize_unit(a);
        return;
    }
    double dr = px[0] / 255.0;
    double dg = px[1] / 255.0;
    double db = px[2] / 255.0;
    double da = px[3] / 255.0;
    if (mode == kCGBlendModePlusLighter) {
        px[0] = quantize_unit(r + dr);
        px[1] = quantize_unit(g + dg);
        px[2] = quantize_unit(b + db);
        px[3] = quantize_unit(a + da);
        return;
    }
    if (mode == kCGBlendModeNormal || mode < 0 || mode > 255) {
        double inv = 1.0 - a;
        px[0] = quantize_unit(r + dr * inv);
        px[1] = quantize_unit(g + dg * inv);
        px[2] = quantize_unit(b + db * inv);
        px[3] = quantize_unit(a + da * inv);
        return;
    }
    /* Separable blend modes (multiply/screen/overlay) in straight color
     * space, with the W3C premultiplied result:
     *   co = as*(1-ab)*Cs + as*ab*B(Cs,Cb) + (1-as)*ab*Cb. */
    double csr = r / a;
    double csg = g / a;
    double csb = b / a;
    double cbr = (da > 0.0) ? dr / da : 0.0;
    double cbg = (da > 0.0) ? dg / da : 0.0;
    double cbb = (da > 0.0) ? db / da : 0.0;
    double out_r = a * (1.0 - da) * csr + a * da * blend_separable(mode, csr, cbr) +
                   (1.0 - a) * da * cbr;
    double out_g = a * (1.0 - da) * csg + a * da * blend_separable(mode, csg, cbg) +
                   (1.0 - a) * da * cbg;
    double out_b = a * (1.0 - da) * csb + a * da * blend_separable(mode, csb, cbb) +
                   (1.0 - a) * da * cbb;
    double out_a = a + da * (1.0 - a);
    px[0] = quantize_unit(out_r);
    px[1] = quantize_unit(out_g);
    px[2] = quantize_unit(out_b);
    px[3] = quantize_unit(out_a);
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

static CGContextRef create_common(size_t width, size_t height,
                                  size_t bytes_per_row, uint8_t *rgba,
                                  int owns) {
    struct mb_cg_context *ctx =
        (struct mb_cg_context *)calloc(1, sizeof(*ctx));
    if (!ctx) return NULL;
    ctx->pixels = rgba;
    ctx->width = width;
    ctx->height = height;
    ctx->bytes_per_row = bytes_per_row;
    ctx->owns_pixels = owns;
    ctx->fill.r = 0.0;
    ctx->fill.g = 0.0;
    ctx->fill.b = 0.0;
    ctx->fill.a = 1.0;
    ctx->stroke = ctx->fill;
    ctx->global_alpha = 1.0;
    ctx->line_width = 1.0;
    ctx->line_cap = kCGLineCapRound;
    ctx->line_join = kCGLineJoinRound;
    ctx->miter_limit = 10.0;
    ctx->ctm = CGAffineTransformIdentityValue();
    ctx->blend_mode = kCGBlendModeNormal;
    ctx->shadow_enabled = 0;
    ctx->shadow_dx = 0.0;
    ctx->shadow_dy = 0.0;
    ctx->shadow_blur = 0.0;
    ctx->shadow_color.r = 0.0;
    ctx->shadow_color.g = 0.0;
    ctx->shadow_color.b = 0.0;
    ctx->shadow_color.a = 1.0 / 3.0;
    mb_cg_path_init(&ctx->path);
    return ctx;
}

CGContextRef CGContextCreateWithBitmap(size_t width, size_t height,
                                       size_t bytes_per_row, uint8_t *rgba) {
    if (width == 0 || height == 0 || !rgba) return NULL;
    if (width > SIZE_MAX / 4) return NULL;
    if (bytes_per_row == 0) bytes_per_row = width * 4;
    if (bytes_per_row < width * 4) return NULL;
    if (height > SIZE_MAX / bytes_per_row) return NULL;
    return create_common(width, height, bytes_per_row, rgba, 0);
}

CGContextRef CGBitmapContextCreate(void *data, size_t width, size_t height,
                                   size_t bits_per_component,
                                   size_t bytes_per_row,
                                   uint32_t bitmap_info) {
    mb_cg_clear_last_error();
    if (bits_per_component != 8) {
        mb_cg_set_error("CGBitmapContextCreate: bitsPerComponent must be 8");
        return NULL;
    }
    if (bitmap_info != 0 && bitmap_info != 1) {
        mb_cg_set_error("CGBitmapContextCreate: bitmapInfo must be RGBA8888");
        return NULL;
    }
    if (width == 0 || height == 0) {
        mb_cg_set_error("CGBitmapContextCreate: zero dimension");
        return NULL;
    }
    if (width > SIZE_MAX / 4) {
        mb_cg_set_error("CGBitmapContextCreate: width too large");
        return NULL;
    }
    if (bytes_per_row == 0) bytes_per_row = width * 4;
    if (bytes_per_row < width * 4) {
        mb_cg_set_error("CGBitmapContextCreate: bytesPerRow too small");
        return NULL;
    }
    if (height > SIZE_MAX / bytes_per_row) {
        mb_cg_set_error("CGBitmapContextCreate: size overflow");
        return NULL;
    }
    uint8_t *buf = (uint8_t *)data;
    int owns = 0;
    if (!buf) {
        buf = (uint8_t *)calloc(height, bytes_per_row);
        if (!buf) {
            mb_cg_set_error("CGBitmapContextCreate: out of memory");
            return NULL;
        }
        owns = 1;
    }
    CGContextRef ctx = create_common(width, height, bytes_per_row, buf, owns);
    if (!ctx) {
        if (owns) free(buf);
        mb_cg_set_error("CGBitmapContextCreate: out of memory");
        return NULL;
    }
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
    for (size_t i = 0; i < ctx->stack_count; i++) {
        free(ctx->stack[i].dash);
        free(ctx->stack[i].clip_mask);
    }
    free(ctx->stack);
    free(ctx->dash);
    free(ctx->clip_mask);
    mb_cg_shadow_free(ctx);
    mb_cg_path_free(&ctx->path);
    if (ctx->owns_pixels) free(ctx->pixels);
    free(ctx);
}

/* ---------------------------------------------------------------- state */

static void set_gray_color(CGColorComponents *dst, const CGFloat *gray_alpha) {
    if (!gray_alpha) return;
    double g = clamp_unit(gray_alpha[0]);
    double a = clamp_unit(gray_alpha[1]);
    dst->r = g;
    dst->g = g;
    dst->b = g;
    dst->a = a;
}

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

void CGContextSetGrayFillColor(CGContextRef ctx, const CGFloat *gray_alpha) {
    if (!ctx) return;
    set_gray_color(&ctx->fill, gray_alpha);
}

void CGContextSetGrayStrokeColor(CGContextRef ctx,
                                 const CGFloat *gray_alpha) {
    if (!ctx) return;
    set_gray_color(&ctx->stroke, gray_alpha);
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

void CGContextSetLineCap(CGContextRef ctx, int cap) {
    if (!ctx) return;
    if (cap != kCGLineCapButt && cap != kCGLineCapRound &&
        cap != kCGLineCapSquare)
        return;
    ctx->line_cap = cap;
}

void CGContextSetLineJoin(CGContextRef ctx, int join) {
    if (!ctx) return;
    if (join != kCGLineJoinMiter && join != kCGLineJoinRound &&
        join != kCGLineJoinBevel)
        return;
    ctx->line_join = join;
}

void CGContextSetMiterLimit(CGContextRef ctx, const CGFloat *limit) {
    if (!ctx || !limit) return;
    double v = *limit;
    if (!isfinite(v) || !(v >= 1.0)) return;
    ctx->miter_limit = v;
}

void CGContextSetLineDash(CGContextRef ctx, const CGFloat *phase,
                          const CGFloat *lengths, size_t count) {
    if (!ctx) return;
    if (count == 0 || !lengths) {
        free(ctx->dash);
        ctx->dash = NULL;
        ctx->dash_count = 0;
        ctx->dash_phase = 0.0;
        return;
    }
    size_t n = (count % 2 == 0) ? count : count * 2;
    if (n > SIZE_MAX / sizeof(double)) return;
    double *copy = (double *)malloc(n * sizeof(double));
    if (!copy) return;
    for (size_t i = 0; i < n; i++) {
        double v = lengths[i % count];
        if (!(v > 0.0)) v = 0.0;
        copy[i] = v;
    }
    free(ctx->dash);
    ctx->dash = copy;
    ctx->dash_count = n;
    double ph = phase ? *phase : 0.0;
    if (!isfinite(ph)) ph = 0.0;
    ctx->dash_phase = ph;
}

void CGContextSetBlendMode(CGContextRef ctx, int mode) {
    if (!ctx) return;
    if (mode != kCGBlendModeNormal && mode != kCGBlendModeMultiply &&
        mode != kCGBlendModeScreen && mode != kCGBlendModeOverlay &&
        mode != kCGBlendModeCopy && mode != kCGBlendModePlusLighter)
        return;
    ctx->blend_mode = mode;
}

/* ---------------------------------------------------------------- save/restore */

void CGContextSaveGState(CGContextRef ctx) {
    if (!ctx) return;
    if (ctx->stack_count == ctx->stack_cap) {
        size_t ncap = ctx->stack_cap ? ctx->stack_cap * 2 : 8;
        if (ncap > SIZE_MAX / sizeof(*ctx->stack)) return;
        mb_cg_gstate_t *ns = (mb_cg_gstate_t *)realloc(
            ctx->stack, ncap * sizeof(*ns));
        if (!ns) return;
        ctx->stack = ns;
        ctx->stack_cap = ncap;
    }
    mb_cg_gstate_t *g = &ctx->stack[ctx->stack_count];
    memset(g, 0, sizeof(*g));
    g->fill = ctx->fill;
    g->stroke = ctx->stroke;
    g->global_alpha = ctx->global_alpha;
    g->line_width = ctx->line_width;
    g->line_cap = ctx->line_cap;
    g->line_join = ctx->line_join;
    g->miter_limit = ctx->miter_limit;
    g->dash_phase = ctx->dash_phase;
    g->ctm = ctx->ctm;
    g->blend_mode = ctx->blend_mode;
    g->shadow_enabled = ctx->shadow_enabled;
    g->shadow_dx = ctx->shadow_dx;
    g->shadow_dy = ctx->shadow_dy;
    g->shadow_blur = ctx->shadow_blur;
    g->shadow_color = ctx->shadow_color;
    if (ctx->dash_count && ctx->dash) {
        g->dash = (double *)malloc(ctx->dash_count * sizeof(double));
        if (!g->dash) return;
        memcpy(g->dash, ctx->dash, ctx->dash_count * sizeof(double));
        g->dash_count = ctx->dash_count;
    }
    if (ctx->clip_mask) {
        size_t bytes = ctx->width * ctx->height;
        g->clip_mask = (uint8_t *)malloc(bytes);
        if (!g->clip_mask) {
            free(g->dash);
            g->dash = NULL;
            return;
        }
        memcpy(g->clip_mask, ctx->clip_mask, bytes);
    }
    ctx->stack_count++;
}

void CGContextRestoreGState(CGContextRef ctx) {
    if (!ctx || ctx->stack_count == 0) return;
    mb_cg_gstate_t *g = &ctx->stack[ctx->stack_count - 1];
    free(ctx->dash);
    free(ctx->clip_mask);
    ctx->fill = g->fill;
    ctx->stroke = g->stroke;
    ctx->global_alpha = g->global_alpha;
    ctx->line_width = g->line_width;
    ctx->line_cap = g->line_cap;
    ctx->line_join = g->line_join;
    ctx->miter_limit = g->miter_limit;
    ctx->dash = g->dash;
    ctx->dash_count = g->dash_count;
    ctx->dash_phase = g->dash_phase;
    ctx->ctm = g->ctm;
    ctx->blend_mode = g->blend_mode;
    ctx->shadow_enabled = g->shadow_enabled;
    ctx->shadow_dx = g->shadow_dx;
    ctx->shadow_dy = g->shadow_dy;
    ctx->shadow_blur = g->shadow_blur;
    ctx->shadow_color = g->shadow_color;
    ctx->clip_mask = g->clip_mask;
    ctx->stack_count--;
    g->dash = NULL;
    g->clip_mask = NULL;
}

/* ---------------------------------------------------------------- CTM */

void CGContextTranslateCTM(CGContextRef ctx, const CGFloat *tx,
                           const CGFloat *ty) {
    if (!ctx || !tx || !ty) return;
    CGAffineTransform t = CGAffineTransformMakeTranslation(*tx, *ty);
    ctx->ctm = CGAffineTransformConcatValue(&ctx->ctm, &t);
}

void CGContextScaleCTM(CGContextRef ctx, const CGFloat *sx,
                       const CGFloat *sy) {
    if (!ctx || !sx || !sy) return;
    CGAffineTransform t = CGAffineTransformMakeScale(*sx, *sy);
    ctx->ctm = CGAffineTransformConcatValue(&ctx->ctm, &t);
}

void CGContextRotateCTM(CGContextRef ctx, const CGFloat *angle) {
    if (!ctx || !angle) return;
    double a = *angle;
    double c = cos(a);
    double s = sin(a);
    CGAffineTransform t = CGAffineTransformMake(c, s, -s, c, 0.0, 0.0);
    ctx->ctm = CGAffineTransformConcatValue(&ctx->ctm, &t);
}

void CGContextConcatCTM(CGContextRef ctx, const CGAffineTransform *transform) {
    if (!ctx || !transform) return;
    ctx->ctm = CGAffineTransformConcatValue(&ctx->ctm, transform);
}

void CGContextGetCTM(CGContextRef ctx, CGAffineTransform *out) {
    if (!out) return;
    if (!ctx) {
        *out = CGAffineTransformIdentityValue();
        return;
    }
    *out = ctx->ctm;
}

void CGAffineTransformMakeRotation(const CGFloat *angle,
                                   CGAffineTransform *out) {
    if (!out) return;
    double a = angle ? *angle : 0.0;
    double c = cos(a);
    double s = sin(a);
    out->a = c;
    out->b = s;
    out->c = -s;
    out->d = c;
    out->tx = 0.0;
    out->ty = 0.0;
}

/* ---------------------------------------------------------------- immediate rects */

static int standardize_rect(const CGRect *rect, double *x0, double *y0,
                            double *x1, double *y1) {
    if (!rect) return 0;
    double ox = rect->origin.x;
    double oy = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (isnan(w) || isnan(h) || isnan(ox) || isnan(oy)) return 0;
    if (w < 0.0) { ox += w; w = -w; }
    if (h < 0.0) { oy += h; h = -h; }
    if (!(w > 0.0) || !(h > 0.0)) return 0;
    *x0 = ox;
    *y0 = oy;
    *x1 = ox + w;
    *y1 = oy + h;
    if (!isfinite(*x0) || !isfinite(*y0) || !isfinite(*x1) || !isfinite(*y1))
        return 0;
    return 1;
}

static void fill_rect_body(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !rect) return;
    if (!mb_cg_ctm_is_identity(&ctx->ctm)) {
        double x0, y0, x1, y1;
        if (!standardize_rect(rect, &x0, &y0, &x1, &y1)) return;
        mb_cg_path_t tmp;
        mb_cg_path_init(&tmp);
        if (mb_cg_path_add_rect(&tmp, x0, y0, x1, y1))
            (void)mb_cg_fill_path_color(ctx, &tmp, &ctx->fill, 0);
        mb_cg_path_free(&tmp);
        return;
    }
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

void CGContextFillRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !rect) return;
    int sg = mb_cg_shadow_begin(ctx);
    fill_rect_body(ctx, rect);
    if (sg) mb_cg_shadow_end(ctx);
}

void CGContextClearRect(CGContextRef ctx, const CGRect *rect) {
    if (!ctx || !ctx->pixels || !rect) return;
    double x0, y0, x1, y1;
    if (!standardize_rect(rect, &x0, &y0, &x1, &y1)) return;
    if (mb_cg_ctm_is_identity(&ctx->ctm) && !ctx->clip_mask) {
        int ix0, ix1, iy0, iy1;
        if (!rect_pixel_range(ctx, x0, y0, x1, y1,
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
        return;
    }
    size_t count = ctx->width * ctx->height;
    uint8_t *cov = (uint8_t *)calloc(count, 1);
    if (!cov) return;
    mb_cg_path_t tmp;
    mb_cg_path_init(&tmp);
    if (mb_cg_path_add_rect(&tmp, x0, y0, x1, y1) &&
        mb_cg_rasterize_coverage(&tmp, &ctx->ctm, ctx->width, ctx->height,
                                 cov)) {
        for (size_t i = 0; i < count; i++) {
            double c = (double)cov[i] / 255.0;
            if (c <= 0.0) continue;
            if (ctx->clip_mask) {
                double m = (double)ctx->clip_mask[i] / 255.0;
                c *= m;
                if (c <= 0.0) continue;
            }
            uint8_t *row = ctx->pixels + (i / ctx->width) * ctx->bytes_per_row;
            uint8_t *px = row + (i % ctx->width) * 4;
            double keep = 1.0 - c;
            px[0] = quantize_unit((px[0] / 255.0) * keep);
            px[1] = quantize_unit((px[1] / 255.0) * keep);
            px[2] = quantize_unit((px[2] / 255.0) * keep);
            px[3] = quantize_unit((px[3] / 255.0) * keep);
        }
    }
    mb_cg_path_free(&tmp);
    free(cov);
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
    CG_F(CGBitmapContextCreate),
    CG_F(CGBitmapContextCreateImage),
    CG_F(CGContextGetPixels),
    CG_F(CGContextGetBytesPerRow),
    CG_F(CGContextGetWidth),
    CG_F(CGContextGetHeight),
    CG_F(CGContextRelease),
    CG_F(CGContextSetRGBFillColor),
    CG_F(CGContextSetRGBStrokeColor),
    CG_F(CGContextSetGrayFillColor),
    CG_F(CGContextSetGrayStrokeColor),
    CG_F(CGContextSetFillColorWithColor),
    CG_F(CGContextSetStrokeColorWithColor),
    CG_F(CGContextSetAlpha),
    CG_F(CGContextSetLineWidth),
    CG_F(CGContextSaveGState),
    CG_F(CGContextRestoreGState),
    CG_F(CGContextTranslateCTM),
    CG_F(CGContextScaleCTM),
    CG_F(CGContextRotateCTM),
    CG_F(CGContextConcatCTM),
    CG_F(CGContextGetCTM),
    CG_F(CGAffineTransformMakeRotation),
    CG_F(CGContextClipToRect),
    CG_F(CGContextClip),
    CG_F(CGContextBeginPath),
    CG_F(CGContextAddRect),
    CG_F(CGContextMoveToPoint),
    CG_F(CGContextAddLineToPoint),
    CG_F(CGContextAddCurveToPoint),
    CG_F(CGContextClosePath),
    CG_F(CGContextAddPath),
    CG_F(CGContextFillPath),
    CG_F(CGContextStrokePath),
    CG_F(CGContextFillRect),
    CG_F(CGContextStrokeRect),
    CG_F(CGContextClearRect),
    CG_F(CGContextSetLineCap),
    CG_F(CGContextSetLineJoin),
    CG_F(CGContextSetMiterLimit),
    CG_F(CGContextSetLineDash),
    CG_F(CGContextSetBlendMode),
    CG_F(CGPathCreateMutable),
    CG_F(CGPathRetain),
    CG_F(CGPathRelease),
    CG_F(CGPathMoveToPoint),
    CG_F(CGPathAddLineToPoint),
    CG_F(CGPathAddCurveToPoint),
    CG_F(CGPathAddRect),
    CG_F(CGPathCloseSubpath),
    CG_F(CGPathIsEmpty),
    CG_F(CGPathGetBoundingBox),
    CG_F(CGColorSpaceCreateDeviceRGB),
    CG_F(CGColorSpaceCreateDeviceGray),
    CG_F(CGColorSpaceRelease),
    CG_F(CGColorCreate),
    CG_F(CGColorCreateRGBA),
    CG_F(CGColorCreateCopyWithAlpha),
    CG_F(CGColorRelease),
    CG_F(CGColorGetComponents),
    CG_F(CGColorGetAlpha),
    CG_F(CGImageCreateWithRGBA),
    CG_F(CGImageCreateWithPNGData),
    CG_F(CGImageRelease),
    CG_F(CGContextDrawImage),
    CG_F(CGGradientCreateWithColors),
    CG_F(CGGradientRelease),
    CG_F(CGContextDrawLinearGradient),
    CG_F(CGContextDrawRadialGradient),
    CG_F(CGImageSourceCreateWithData),
    CG_F(CGImageSourceCreateImageAtIndex),
    CG_F(CGImageSourceGetCount),
    CG_F(CGImageSourceRelease),
    CG_F(CGContextSetShadow),
    CG_F(CGContextSetShadowWithColor),
    CG_F(mb_cg_last_error),
    CG_F(mb_cg_clear_last_error),
    CG_F(mb_cg_has_error),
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
