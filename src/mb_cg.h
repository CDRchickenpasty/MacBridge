/*
 * mb_cg.h — software CoreGraphics subset for MacBridge (agent F).
 *
 * A small, from-scratch RGBA8888 rasterizer: bitmap contexts, solid-color
 * rects, paths (move/line/cubic bezier/close, non-zero fill, round stroke),
 * alpha blending, RGBA images, and a present hook for the AppKit/X11 backend.
 * No font, image codec or external library is required.
 *
 * ABI contract (guest ARM64 -> host shim):
 *   mb_shim_call forwards only x0..x5 and returns RAX; floating-point
 *   registers are not forwarded.  Every CGFloat-valued argument is therefore
 *   passed by pointer (a pointer to CGPoint/CGRect/CGColorComponents/CGFloat
 *   in guest memory), and every double-valued output uses an out pointer.
 *   Geometry is CG user space: origin bottom-left, +x right, +y up, one unit
 *   per pixel.  Bitmap storage is RGBA8888, premultiplied alpha, row 0 at the
 *   top, bytes in R,G,B,A order; the buffer is caller-owned and only borrowed
 *   by the context.
 *
 * Scope (DF-E1..DF-E5): rectangles, lines and cubic beziers; solid fill and
 * round stroke; non-zero winding fill; pixel-center coverage (no anti-
 * aliasing); RGBA8888 only (no ICC/CMYK); images are own RGBA buffers drawn
 * nearest-neighbor; text is a built-in 5x7 ASCII bitmap font in mb_ct.h.
 * No CoreAnimation, Metal, Quartz or compressed image formats are claimed.
 */
#ifndef MB_CG_H
#define MB_CG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed-point geometry.  mb_appkit.h also typedefs CGFloat to double; C11
 * allows the same typedef twice, and the MB_APPKIT_H guard avoids it when
 * that header came first. */
#if !defined(MB_APPKIT_H) && !defined(MB_CG_CGFLOAT_DEFINED)
#  define MB_CG_CGFLOAT_DEFINED 1
typedef double CGFloat;
#endif

typedef struct {
    CGFloat x;
    CGFloat y;
} CGPoint;

typedef struct {
    CGFloat width;
    CGFloat height;
} CGSize;

typedef struct {
    CGPoint origin;
    CGSize size;
} CGRect;

static inline CGPoint CGPointMake(CGFloat x, CGFloat y) {
    CGPoint p = { x, y };
    return p;
}

static inline CGSize CGSizeMake(CGFloat w, CGFloat h) {
    CGSize s = { w, h };
    return s;
}

static inline CGRect CGRectMake(CGFloat x, CGFloat y, CGFloat w, CGFloat h) {
    CGRect r = { { x, y }, { w, h } };
    return r;
}

/* Straight (non-premultiplied) color components in [0,1]; alpha is opacity. */
typedef struct {
    CGFloat r;
    CGFloat g;
    CGFloat b;
    CGFloat a;
} CGColorComponents;

static inline CGColorComponents CGColorComponentsMake(CGFloat r, CGFloat g,
                                                       CGFloat b, CGFloat a) {
    CGColorComponents c = { r, g, b, a };
    return c;
}

typedef struct mb_cg_context *CGContextRef;
typedef struct mb_cg_color *CGColorRef;
typedef struct mb_cg_image *CGImageRef;

/* ---------------------------------------------------------------- context */

/* Create a bitmap context over a caller-owned RGBA8888 buffer.  width and
 * height must be non-zero, bytes_per_row >= width*4 (0 selects width*4), and
 * rgba must be non-NULL.  The buffer is not initialized by this call. */
CGContextRef CGContextCreateWithBitmap(size_t width, size_t height,
                                       size_t bytes_per_row, uint8_t *rgba);
uint8_t *CGContextGetPixels(CGContextRef ctx);   /* borrowed, may be NULL */
size_t CGContextGetBytesPerRow(CGContextRef ctx);
size_t CGContextGetWidth(CGContextRef ctx);
size_t CGContextGetHeight(CGContextRef ctx);
/* Releases the context and its path storage; the pixel buffer stays owned
 * by the caller.  NULL is a no-op. */
void CGContextRelease(CGContextRef ctx);

/* Defaults: fill/stroke black opaque, global alpha 1, line width 1. */
void CGContextSetRGBFillColor(CGContextRef ctx,
                              const CGColorComponents *rgba);
void CGContextSetRGBStrokeColor(CGContextRef ctx,
                                const CGColorComponents *rgba);
void CGContextSetFillColorWithColor(CGContextRef ctx, CGColorRef color);
void CGContextSetStrokeColorWithColor(CGContextRef ctx, CGColorRef color);
void CGContextSetAlpha(CGContextRef ctx, const CGFloat *alpha);
void CGContextSetLineWidth(CGContextRef ctx, const CGFloat *line_width);

/* ---------------------------------------------------------------- colors */

/* Create an RGBA color (+1 reference).  Components are clamped to [0,1]. */
CGColorRef CGColorCreateRGBA(const CGColorComponents *rgba);
void CGColorRelease(CGColorRef color);

/* ---------------------------------------------------------------- immediate rects */

/* Rectangles are standardized (negative width/height allowed) and sampled
 * at pixel centers: x_c >= min_x && x_c < max_x, y_c >= min_y && y_c < max_y.
 * FillRect/StrokeRect do not modify the current path.  ClearRect writes
 * transparent black (0,0,0,0) without blending. */
void CGContextFillRect(CGContextRef ctx, const CGRect *rect);
void CGContextStrokeRect(CGContextRef ctx, const CGRect *rect);
void CGContextClearRect(CGContextRef ctx, const CGRect *rect);

/* ---------------------------------------------------------------- paths */

/* Paths are built in user space.  Cubic beziers are flattened with a 0.25
 * pixel flatness tolerance (max subdivision depth 16).  A missing current
 * point makes AddLineToPoint act as MoveToPoint, and AddCurveToPoint start
 * at the first control point.  ClosePath closes the current subpath and
 * leaves the current point at its start. */
void CGContextMoveToPoint(CGContextRef ctx, const CGPoint *point);
void CGContextAddLineToPoint(CGContextRef ctx, const CGPoint *point);
void CGContextAddCurveToPoint(CGContextRef ctx, const CGPoint *cp1,
                              const CGPoint *cp2, const CGPoint *end);
void CGContextClosePath(CGContextRef ctx);

/* FillPath uses the non-zero winding rule, implicitly closes subpaths, and
 * consumes the path.  StrokePath paints round joins and round caps with the
 * current stroke color/global alpha and consumes the path.  Zero or negative
 * line widths paint nothing (the path is still consumed). */
void CGContextFillPath(CGContextRef ctx);
void CGContextStrokePath(CGContextRef ctx);

/* ---------------------------------------------------------------- images */

/* Create an image by copying width*height RGBA8888 premultiplied pixels
 * from rgba (row 0 top, bytes_per_row == 0 selects width*4). */
CGImageRef CGImageCreateWithRGBA(size_t width, size_t height,
                                 size_t bytes_per_row, const uint8_t *rgba);
void CGImageRelease(CGImageRef image);
/* Draw image into rect in user space with nearest-neighbor sampling.  A NULL
 * rect draws at (0,0) at the image's pixel size.  The image's top row maps
 * to the top of the rect; global alpha scales the image alpha.  The image
 * is premultiplied and source-over blended into the destination. */
void CGContextDrawImage(CGContextRef ctx, const CGRect *rect,
                        CGImageRef image);

/* ---------------------------------------------------------------- present hook */

/* MacBridge integration hook: agent D's X11/AppKit backend may install a
 * host callback and call mb_cg_present() after a CG-backed view has been
 * drawn.  The callback runs on the calling thread and blits the context's
 * borrowed RGBA8888 buffer (row 0 top, premultiplied) into its window.
 * The hook and user pointer must be host addresses; the struct must stay
 * valid while installed.  This module never calls the hook implicitly. */
#define MB_CG_PRESENT_HOOK_ABI 1U
typedef struct mb_cg_present_hook {
    uint32_t abi_version;      /* MB_CG_PRESENT_HOOK_ABI */
    uint32_t reserved;
    void (*present)(void *user, CGContextRef ctx);
} mb_cg_present_hook_t;

void mb_cg_set_present_hook(const mb_cg_present_hook_t *hook, void *user);
const mb_cg_present_hook_t *mb_cg_get_present_hook(void **user_out);
/* Calls the installed hook; returns 1 when a hook ran, 0 otherwise. */
int mb_cg_present(CGContextRef ctx);

/* ---------------------------------------------------------------- shim dispatch */

/* Mach-O import names include the leading underscore, e.g.
 * "_CGContextFillRect".  The coordinator wires these into src/shims.c. */
void *mb_cg_shim_lookup(const char *name);
int mb_cg_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

/* ---------------------------------------------------------------- implementation details */
/* Implementation files define MB_CG_IMPL before including this header.  These
 * declarations are not part of the guest contract. */
#ifdef MB_CG_IMPL

typedef struct {
    double x;
    double y;
} mb_cg_point_t;

typedef struct {
    mb_cg_point_t *pts;
    size_t count;
    size_t cap;
    int closed;
} mb_cg_subpath_t;

typedef struct {
    mb_cg_subpath_t *subs;
    size_t count;
    size_t cap;
    int has_current;
    mb_cg_point_t current;
} mb_cg_path_t;

struct mb_cg_context {
    uint8_t *pixels;
    size_t width;
    size_t height;
    size_t bytes_per_row;
    CGColorComponents fill;
    CGColorComponents stroke;
    double global_alpha;
    double line_width;
    mb_cg_path_t path;
};

struct mb_cg_color {
    CGColorComponents rgba;
};

struct mb_cg_image {
    size_t width;
    size_t height;
    size_t bytes_per_row;
    uint8_t *pixels;
};

struct mb_cg_font {
    char *name;
};

void mb_cg_path_init(mb_cg_path_t *path);
void mb_cg_path_clear(mb_cg_path_t *path);
void mb_cg_path_free(mb_cg_path_t *path);
void mb_cg_clamp_color(CGColorComponents *color);
void mb_cg_blend_rgba(CGContextRef ctx, int x, int y, double r, double g,
                       double b, double a);
void mb_cg_blend_premult(CGContextRef ctx, int x, int y, double r, double g,
                         double b, double a);

#endif /* MB_CG_IMPL */

#ifdef __cplusplus
}
#endif

#endif /* MB_CG_H */
