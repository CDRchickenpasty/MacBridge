/*
 * mb_cg.h — software CoreGraphics subset for MacBridge (agent F).
 *
 * Wave 2: a small, from-scratch RGBA8888 rasterizer: bitmap contexts,
 * solid-color rects, paths (move/line/cubic bezier/close, non-zero fill,
 * round stroke), alpha blending, RGBA images, and a present hook.
 *
 * Wave 3 (DF3.1..DF3.5 signoff in tests/programs/agent-f/DESIGN-WAVE3.md)
 * adds affine CTMs, save/restore state, clipping paths/rects, retained
 * CGPath objects, line cap/join/miter/dash state, linear + radial
 * gradients, offscreen bitmap contexts, CGImage snapshots, blend modes,
 * RGBA/gray CGColor spaces, and an explicit PNG-deferred entry point.
 * Shadows are deferred (DF3.4 option a).
 *
 * Wave 4 (DF4.2/DF4.3 signoff in DESIGN-WAVE4.md) adds an own zlib
 * inflate + PNG decoder (8-bit gray/RGB/gray+alpha/RGBA, filters 0..4,
 * no interlace), a minimal CGImageSource over one PNG buffer, and
 * shadow state (`CGContextSetShadow`/`SetShadowWithColor`) composited
 * through an internal layer with a separable box-blur approximation.
 *
 * ABI contract (guest ARM64 -> host shim):
 *   mb_shim_call forwards only x0..x5 and returns RAX; floating-point
 *   registers are not forwarded.  Every CGFloat-valued argument is
 *   therefore passed by pointer (a pointer to CGPoint/CGRect/CGFloat/
 *   CGColorComponents/CGAffineTransform in guest memory), every
 *   double-valued output uses an out pointer, and no function returns a
 *   struct by value (struct returns need x0/x1 or x8, which the shim does
 *   not return).  Inline helpers in this header do the pure-math
 *   affine/struct operations in the caller.  Geometry is CG user space:
 *   origin bottom-left, +x right, +y up, one unit per pixel.  Bitmap
 *   storage is RGBA8888, premultiplied alpha, row 0 at the top, bytes in
 *   R,G,B,A order; the buffer is caller-owned unless created by
 *   CGBitmapContextCreate with data == NULL.
 *
 * Byte-exact Wave 2 compatibility: with the initial state (identity CTM,
 * no clip, blend mode normal, line cap/join round, solid stroke, global
 * alpha 1) the Wave 2 primitives keep their pixel-center binary coverage
 * and exact blending; anti-aliased coverage is used for real-font glyph
 * outlines, clip masks (from CGContextClip) and the AA fill helper.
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

/* Row-vector affine transform (Apple CGAffineTransform layout):
 * x' = a*x + c*y + tx, y' = b*x + d*y + ty. */
typedef struct {
    CGFloat a;
    CGFloat b;
    CGFloat c;
    CGFloat d;
    CGFloat tx;
    CGFloat ty;
} CGAffineTransform;

static inline CGAffineTransform CGAffineTransformMake(CGFloat a, CGFloat b,
                                                       CGFloat c, CGFloat d,
                                                       CGFloat tx, CGFloat ty) {
    CGAffineTransform t = { a, b, c, d, tx, ty };
    return t;
}

static inline CGAffineTransform CGAffineTransformIdentityValue(void) {
    return CGAffineTransformMake(1.0, 0.0, 0.0, 1.0, 0.0, 0.0);
}

static inline CGAffineTransform CGAffineTransformMakeTranslation(CGFloat tx,
                                                                   CGFloat ty) {
    return CGAffineTransformMake(1.0, 0.0, 0.0, 1.0, tx, ty);
}

static inline CGAffineTransform CGAffineTransformMakeScale(CGFloat sx,
                                                             CGFloat sy) {
    return CGAffineTransformMake(sx, 0.0, 0.0, sy, 0.0, 0.0);
}

/* Concatenation: point is transformed by t1 first, then t2. */
static inline CGAffineTransform CGAffineTransformConcatValue(
    const CGAffineTransform *t1, const CGAffineTransform *t2) {
    CGAffineTransform r;
    r.a = t1->a * t2->a + t1->b * t2->c;
    r.b = t1->a * t2->b + t1->b * t2->d;
    r.c = t1->c * t2->a + t1->d * t2->c;
    r.d = t1->c * t2->b + t1->d * t2->d;
    r.tx = t1->tx * t2->a + t1->ty * t2->c + t2->tx;
    r.ty = t1->tx * t2->b + t1->ty * t2->d + t2->ty;
    return r;
}

static inline CGPoint CGPointApplyAffineTransformValue(
    const CGPoint *p, const CGAffineTransform *t) {
    CGPoint r;
    r.x = t->a * p->x + t->c * p->y + t->tx;
    r.y = t->b * p->x + t->d * p->y + t->ty;
    return r;
}

/* Axis-aligned bounding box of the transformed rectangle's four corners. */
static inline CGRect CGRectApplyAffineTransformValue(
    const CGRect *rect, const CGAffineTransform *t) {
    CGRect out = { { 0.0, 0.0 }, { 0.0, 0.0 } };
    double x0 = rect->origin.x;
    double y0 = rect->origin.y;
    double w = rect->size.width;
    double h = rect->size.height;
    if (w < 0.0) { x0 += w; w = -w; }
    if (h < 0.0) { y0 += h; h = -h; }
    const double cx[4] = { x0, x0 + w, x0 + w, x0 };
    const double cy[4] = { y0, y0, y0 + h, y0 + h };
    double minx = 0.0, maxx = 0.0, miny = 0.0, maxy = 0.0;
    for (int i = 0; i < 4; i++) {
        double tx = t->a * cx[i] + t->c * cy[i] + t->tx;
        double ty = t->b * cx[i] + t->d * cy[i] + t->ty;
        if (i == 0 || tx < minx) minx = tx;
        if (i == 0 || tx > maxx) maxx = tx;
        if (i == 0 || ty < miny) miny = ty;
        if (i == 0 || ty > maxy) maxy = ty;
    }
    out.origin.x = minx;
    out.origin.y = miny;
    out.size.width = maxx - minx;
    out.size.height = maxy - miny;
    return out;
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
typedef struct mb_cg_color_space *CGColorSpaceRef;
typedef struct mb_cg_gradient *CGGradientRef;
typedef struct mb_cg_path_obj *CGPathRef;
typedef struct mb_cg_image_source *CGImageSourceRef;

/* ---------------------------------------------------------------- errors */

/* Process-global last-error text for deferred/error entry points (PNG
 * decode, real-font loading, invalid offscreen arguments).  Returns ""
 * when no error is recorded; the pointer is valid until the next
 * mb_cg_set_error / mb_cg_clear_last_error. */
const char *mb_cg_last_error(void);
void mb_cg_clear_last_error(void);
/* Returns 1 when a non-empty last error is recorded (guest-friendly: no
 * host pointer is dereferenced in guest code). */
int mb_cg_has_error(void);

/* ---------------------------------------------------------------- context */

/* Create a bitmap context over a caller-owned RGBA8888 buffer.  width and
 * height must be non-zero, bytes_per_row >= width*4 (0 selects width*4),
 * and rgba must be non-NULL.  The buffer is not initialized by this call
 * and stays owned by the caller. */
CGContextRef CGContextCreateWithBitmap(size_t width, size_t height,
                                       size_t bytes_per_row, uint8_t *rgba);
/* Offscreen bitmap context (six-word pointer-form shim: device RGB is
 * implicit).  bits_per_component must be 8, bytes_per_row 0 selects
 * width*4, and bitmap_info must be 0 or 1 (kCGImageAlphaPremultipliedLast).
 * With data == NULL the context allocates and owns a zeroed buffer;
 * otherwise data is borrowed.  Returns NULL and sets last error on bad
 * arguments.  (The 7-argument Apple spelling with a color-space argument
 * would exceed the x0..x5 shim; use CGColorSpaceCreateDeviceRGB with
 * CGColorCreate for RGB colors.) */
CGContextRef CGBitmapContextCreate(void *data, size_t width, size_t height,
                                   size_t bits_per_component,
                                   size_t bytes_per_row,
                                   uint32_t bitmap_info);
/* Snapshot of the context's pixels as an owned RGBA8888 CGImage (+1), or
 * NULL for a NULL context. */
CGImageRef CGBitmapContextCreateImage(CGContextRef ctx);
uint8_t *CGContextGetPixels(CGContextRef ctx);   /* borrowed, may be NULL */
size_t CGContextGetBytesPerRow(CGContextRef ctx);
size_t CGContextGetWidth(CGContextRef ctx);
size_t CGContextGetHeight(CGContextRef ctx);
/* Releases the context, its path storage, state stack, dash and clip
 * storage, and an owned pixel buffer (data == NULL offscreen contexts);
 * a borrowed pixel buffer stays owned by the caller.  NULL is a no-op. */
void CGContextRelease(CGContextRef ctx);

/* Defaults: fill/stroke black opaque, global alpha 1, line width 1,
 * line cap round, line join round, miter limit 10, blend mode normal,
 * identity CTM, no clip, no dash.  The round/round line defaults are
 * kept from Wave 2 for byte-exact compatibility. */
void CGContextSetRGBFillColor(CGContextRef ctx,
                              const CGColorComponents *rgba);
void CGContextSetRGBStrokeColor(CGContextRef ctx,
                                const CGColorComponents *rgba);
void CGContextSetFillColorWithColor(CGContextRef ctx, CGColorRef color);
void CGContextSetStrokeColorWithColor(CGContextRef ctx, CGColorRef color);
/* gray_alpha points to two values: { gray, alpha }. */
void CGContextSetGrayFillColor(CGContextRef ctx, const CGFloat *gray_alpha);
void CGContextSetGrayStrokeColor(CGContextRef ctx,
                                 const CGFloat *gray_alpha);
void CGContextSetAlpha(CGContextRef ctx, const CGFloat *alpha);
void CGContextSetLineWidth(CGContextRef ctx, const CGFloat *line_width);

/* Graphics state save/restore: fill, stroke, global alpha, line width,
 * cap, join, miter limit, dash, CTM, blend mode, shadow state and the
 * clip mask.  The current path and the present hook are not saved.
 * Restore with an empty stack is a no-op. */
void CGContextSaveGState(CGContextRef ctx);
void CGContextRestoreGState(CGContextRef ctx);

/* ---------------------------------------------------------------- CTM */

/* New CTM = current CTM concatenated with the given transform (the
 * transform is applied in current user space). */
void CGContextTranslateCTM(CGContextRef ctx, const CGFloat *tx,
                           const CGFloat *ty);
void CGContextScaleCTM(CGContextRef ctx, const CGFloat *sx, const CGFloat *sy);
void CGContextRotateCTM(CGContextRef ctx, const CGFloat *angle);
void CGContextConcatCTM(CGContextRef ctx, const CGAffineTransform *transform);
void CGContextGetCTM(CGContextRef ctx, CGAffineTransform *out);
/* Rotation matrix for angle in radians (counter-clockwise); exported
 * because the guest has no libm in the shim table. */
void CGAffineTransformMakeRotation(const CGFloat *angle,
                                   CGAffineTransform *out);

/* ---------------------------------------------------------------- clipping */

/* Intersect the current clip with the standardized rectangle in user
 * space (current CTM applies; a rotated rect clips to its transformed
 * parallelogram with antialiased edges).  Does not modify the path. */
void CGContextClipToRect(CGContextRef ctx, const CGRect *rect);
/* Intersect the current clip with the current path (non-zero winding,
 * antialiased coverage, current CTM) and consume the path. */
void CGContextClip(CGContextRef ctx);

/* ---------------------------------------------------------------- paths */

void CGContextBeginPath(CGContextRef ctx);
void CGContextAddRect(CGContextRef ctx, const CGRect *rect);
void CGContextMoveToPoint(CGContextRef ctx, const CGPoint *point);
void CGContextAddLineToPoint(CGContextRef ctx, const CGPoint *point);
void CGContextAddCurveToPoint(CGContextRef ctx, const CGPoint *cp1,
                              const CGPoint *cp2, const CGPoint *end);
void CGContextClosePath(CGContextRef ctx);
/* Copies the path's subpaths into the context's current path (the CGPath
 * is not retained and may be released afterwards). */
void CGContextAddPath(CGContextRef ctx, CGPathRef path);

/* FillPath uses the non-zero winding rule, implicitly closes subpaths, and
 * consumes the path.  StrokePath paints the current line style and
 * consumes the path.  Wave 2 fill/stroke geometry stays pixel-center
 * binary; clipping and the blend mode apply to both.  Zero or negative
 * line widths paint nothing (the path is still consumed). */
void CGContextFillPath(CGContextRef ctx);
void CGContextStrokePath(CGContextRef ctx);

/* ---------------------------------------------------------------- line style */

enum {
    kCGLineCapButt = 0,
    kCGLineCapRound = 1,
    kCGLineCapSquare = 2
};
enum {
    kCGLineJoinMiter = 0,
    kCGLineJoinRound = 1,
    kCGLineJoinBevel = 2
};
void CGContextSetLineCap(CGContextRef ctx, int cap);
void CGContextSetLineJoin(CGContextRef ctx, int join);
/* Values <= 0, NaN or infinite are ignored; valid limits are >= 1. */
void CGContextSetMiterLimit(CGContextRef ctx, const CGFloat *limit);
/* lengths points to count non-negative dash lengths; count == 0 (or
 * lengths == NULL) selects a solid line.  An odd count is repeated to
 * make an even pattern.  The phase is in user units.  Negative/NaN
 * lengths are treated as 0; a pattern with zero total length paints
 * nothing. */
void CGContextSetLineDash(CGContextRef ctx, const CGFloat *phase,
                          const CGFloat *lengths, size_t count);

/* ---------------------------------------------------------------- blend mode */

/* Apple numeric values for the supported subset.  Unsupported values are
 * ignored (the current mode is kept). */
enum {
    kCGBlendModeNormal = 0,
    kCGBlendModeMultiply = 1,
    kCGBlendModeScreen = 2,
    kCGBlendModeOverlay = 3,
    kCGBlendModeCopy = 17,
    kCGBlendModePlusLighter = 21
};
void CGContextSetBlendMode(CGContextRef ctx, int mode);

/* ---------------------------------------------------------------- retained CGPath */

/* Retained path object (+1 on create/retain).  Path points are stored in
 * user space and already flattened (cubic tolerance 0.25 user units, max
 * depth 16).  The optional transform in Move/Line/Curve/Rect is applied
 * to the supplied points before they are stored; NULL means identity. */
CGPathRef CGPathCreateMutable(void);
CGPathRef CGPathRetain(CGPathRef path);
void CGPathRelease(CGPathRef path);
void CGPathMoveToPoint(CGPathRef path, const CGAffineTransform *transform,
                       const CGPoint *point);
void CGPathAddLineToPoint(CGPathRef path, const CGAffineTransform *transform,
                          const CGPoint *point);
void CGPathAddCurveToPoint(CGPathRef path, const CGAffineTransform *transform,
                           const CGPoint *cp1, const CGPoint *cp2,
                           const CGPoint *end);
void CGPathAddRect(CGPathRef path, const CGAffineTransform *transform,
                   const CGRect *rect);
void CGPathCloseSubpath(CGPathRef path);
int CGPathIsEmpty(CGPathRef path);
/* Bounding box of all stored points.  An empty/NULL path writes a zero
 * rect. */
void CGPathGetBoundingBox(CGPathRef path, CGRect *out);

/* ---------------------------------------------------------------- colors and spaces */

CGColorSpaceRef CGColorSpaceCreateDeviceRGB(void);
CGColorSpaceRef CGColorSpaceCreateDeviceGray(void);
void CGColorSpaceRelease(CGColorSpaceRef space);

/* Create a color (+1).  For an RGB space components points to four
 * values {r,g,b,a}; for a gray space to two {gray,alpha}.  NULL space
 * means RGB.  Components are clamped to [0,1]. */
CGColorRef CGColorCreate(CGColorSpaceRef space, const CGFloat *components);
CGColorRef CGColorCreateRGBA(const CGColorComponents *rgba);
CGColorRef CGColorCreateCopyWithAlpha(CGColorRef color,
                                      const CGFloat *alpha);
void CGColorRelease(CGColorRef color);
/* Copies the color's components in its own space into out: 4 values for
 * RGB, 2 values for gray.  Out pointers are required. */
void CGColorGetComponents(CGColorRef color, CGFloat *out_components);
void CGColorGetAlpha(CGColorRef color, CGFloat *out_alpha);

/* ---------------------------------------------------------------- immediate rects */

/* Rectangles are standardized (negative width/height allowed) and sampled
 * at pixel centers: x_c >= min_x && x_c < max_x, y_c >= min_y && y_c < max_y.
 * FillRect/StrokeRect do not modify the current path.  ClearRect writes
 * transparent black without blending inside the clip (partial clip
 * coverage fades the old pixel by 1-coverage). */
void CGContextFillRect(CGContextRef ctx, const CGRect *rect);
void CGContextStrokeRect(CGContextRef ctx, const CGRect *rect);
void CGContextClearRect(CGContextRef ctx, const CGRect *rect);

/* ---------------------------------------------------------------- images */

/* Create an image by copying width*height RGBA8888 premultiplied pixels
 * from rgba (row 0 top, bytes_per_row == 0 selects width*4). */
CGImageRef CGImageCreateWithRGBA(size_t width, size_t height,
                                 size_t bytes_per_row, const uint8_t *rgba);
/* DF4.2 PNG: own inflate + PNG decoder.  Supports 8-bit gray (0),
 * RGB (2), gray+alpha (4) and RGBA (6), PNG filters 0..4 and no
 * interlace; returns a premultiplied RGBA8888 CGImage or NULL with
 * mb_cg_last_error() set (invalid/unsupported data never returns a
 * partial image).  Palette, 16-bit, tRNS and interlaced PNGs fail
 * explicitly. */
CGImageRef CGImageCreateWithPNGData(const uint8_t *data, size_t length);
/* Minimal CGImageSource over one PNG buffer (copied).  Count is 1 for a
 * non-NULL source; index 0 decodes through the PNG decoder, other
 * indices return NULL with an error. */
CGImageSourceRef CGImageSourceCreateWithData(const uint8_t *data,
                                             size_t length);
CGImageRef CGImageSourceCreateImageAtIndex(CGImageSourceRef source,
                                           size_t index);
size_t CGImageSourceGetCount(CGImageSourceRef source);
void CGImageSourceRelease(CGImageSourceRef source);
void CGImageRelease(CGImageRef image);
/* Draw image into rect in user space with nearest-neighbor sampling.  A
 * NULL rect draws at (0,0) at the image's pixel size.  The image's top
 * row maps to the top of the rect; global alpha scales the image alpha;
 * the current CTM, clip, and blend mode apply.  The image is
 * premultiplied and blended into the destination. */
void CGContextDrawImage(CGContextRef ctx, const CGRect *rect,
                        CGImageRef image);

/* ---------------------------------------------------------------- gradients */

/* Create a gradient (+1).  space must be NULL or a device RGB space;
 * count >= 2; colors points to count CGColorRef pointers; locations is
 * either NULL (evenly spaced) or count values; locations are clamped to
 * [0,1] and made non-decreasing.  Stops are copied; the colors may be
 * released afterwards. */
CGGradientRef CGGradientCreateWithColors(CGColorSpaceRef space,
                                         const CGColorRef *colors,
                                         const CGFloat *locations,
                                         size_t count);
void CGGradientRelease(CGGradientRef gradient);

enum {
    kCGGradientDrawsBeforeStartLocation = 1,
    kCGGradientDrawsAfterEndLocation = 2
};
/* Linear gradient from start to end in user space; stops interpolate
 * straight RGBA.  Outside the segment nothing is painted unless the
 * matching option flag is set (then the first/last color fills the
 * clipped region).  Current clip, CTM, global alpha and blend mode
 * apply. */
void CGContextDrawLinearGradient(CGContextRef ctx, CGGradientRef gradient,
                                 const CGPoint *start, const CGPoint *end,
                                 uint32_t options);
/* Radial gradient parameter block (pointer-form; keeps the call within
 * the six-word shim). */
typedef struct {
    const CGPoint *start_center;
    const CGFloat *start_radius;
    const CGPoint *end_center;
    const CGFloat *end_radius;
} mb_cg_radial_gradient_t;
/* Two-circle radial gradient in user space: t is the parameter of the
 * interpolated circle centered at start_center + t*(end_center-start_center)
 * with radius start_radius + t*(end_radius-start_radius), t in [0,1].
 * Coaxial circles are exact; non-coaxial circles solve the quadratic
 * circle family for the first valid t.  The same clip/CTM/alpha/blend
 * rules and option flags as the linear gradient apply. */
void CGContextDrawRadialGradient(CGContextRef ctx, CGGradientRef gradient,
                                 const mb_cg_radial_gradient_t *params,
                                 uint32_t options);

/* ---------------------------------------------------------------- shadows */

/* DF4.3(a): shadows are approximated with a single separable box blur of
 * radius ceil(blur) pixels (blur <= 0 is a hard offset shadow).  The
 * offset is in device/base user space pixels (+x right, +y up).  The
 * shadow color defaults to black with alpha 1/3 for SetShadow; blur and
 * offset NaN values are treated as 0.  Drawing operations render into an
 * internal layer, blur its alpha into the shadow mask (clipped to the
 * shadow bounding box + current clip), then composite shadow and content
 * with the context blend mode/global alpha. */
void CGContextSetShadow(CGContextRef ctx, const CGSize *offset,
                        const CGFloat *blur);
void CGContextSetShadowWithColor(CGContextRef ctx, const CGSize *offset,
                                 const CGFloat *blur, CGColorRef color);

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

typedef struct {
    CGColorComponents fill;
    CGColorComponents stroke;
    double global_alpha;
    double line_width;
    int line_cap;
    int line_join;
    double miter_limit;
    double *dash;
    size_t dash_count;
    double dash_phase;
    CGAffineTransform ctm;
    int blend_mode;
    uint8_t *clip_mask;       /* width*height coverage, owned; NULL = full */
    int shadow_enabled;
    double shadow_dx;
    double shadow_dy;
    double shadow_blur;
    CGColorComponents shadow_color;
} mb_cg_gstate_t;

struct mb_cg_context {
    uint8_t *pixels;
    size_t width;
    size_t height;
    size_t bytes_per_row;
    int owns_pixels;
    CGColorComponents fill;
    CGColorComponents stroke;
    double global_alpha;
    double line_width;
    int line_cap;
    int line_join;
    double miter_limit;
    double *dash;
    size_t dash_count;
    double dash_phase;
    CGAffineTransform ctm;
    int blend_mode;
    uint8_t *clip_mask;
    int shadow_enabled;
    double shadow_dx;
    double shadow_dy;
    double shadow_blur;
    CGColorComponents shadow_color;
    int shadow_active;        /* internal shadow layer recording */
    uint8_t *shadow_saved_pixels;
    uint8_t *shadow_saved_clip;
    uint8_t *shadow_pixels;   /* width*height RGBA scratch, owned */
    double *shadow_alpha;     /* width*height alpha, owned */
    double *shadow_tmp;       /* width*height blur scratch, owned */
    size_t shadow_pixels_cap;
    mb_cg_path_t path;
    mb_cg_gstate_t *stack;
    size_t stack_count;
    size_t stack_cap;
};

struct mb_cg_color {
    int space;                /* 0 = RGB, 1 = gray */
    int ncomp;                /* 4 or 2 */
    CGFloat components[4];
    CGColorComponents rgba;   /* converted straight RGBA */
};

struct mb_cg_color_space {
    int kind;                 /* 0 = RGB, 1 = gray */
};

struct mb_cg_gradient {
    CGColorComponents *stops; /* straight RGBA */
    double *locations;
    size_t count;
};

struct mb_cg_image {
    size_t width;
    size_t height;
    size_t bytes_per_row;
    uint8_t *pixels;
};

struct mb_cg_image_source {
    uint8_t *data;
    size_t length;
};

struct mb_cg_path_obj {
    int refcount;
    mb_cg_path_t path;
};

struct mb_cg_font {
    char *name;
    struct mb_ct_ttf *ttf;    /* NULL for the built-in 5x7 bitmap face */
};

void mb_cg_path_init(mb_cg_path_t *path);
void mb_cg_path_clear(mb_cg_path_t *path);
void mb_cg_path_free(mb_cg_path_t *path);
void mb_cg_clamp_color(CGColorComponents *color);
void mb_cg_blend_rgba(CGContextRef ctx, int x, int y, double r, double g,
                      double b, double a);
void mb_cg_blend_premult(CGContextRef ctx, int x, int y, double r, double g,
                         double b, double a);
void mb_cg_set_error(const char *msg);
int mb_cg_shadow_begin(CGContextRef ctx);
void mb_cg_shadow_end(CGContextRef ctx);
void mb_cg_shadow_free(CGContextRef ctx);

/* Internal geometry helpers (cg_path.c). */
int mb_cg_path_move_to(mb_cg_path_t *path, double x, double y);
int mb_cg_path_line_to(mb_cg_path_t *path, double x, double y);
int mb_cg_path_curve_to(mb_cg_path_t *path, double c1x, double c1y,
                        double c2x, double c2y, double ex, double ey);
int mb_cg_path_close(mb_cg_path_t *path);
int mb_cg_path_add_rect(mb_cg_path_t *path, double x0, double y0,
                        double x1, double y1);
int mb_cg_path_append(mb_cg_path_t *dst, const mb_cg_path_t *src);
void mb_cg_transform_point(const CGAffineTransform *t, double x, double y,
                           double *ox, double *oy);
int mb_cg_ctm_is_identity(const CGAffineTransform *t);
double mb_cg_ctm_max_scale(const CGAffineTransform *t);
int mb_cg_affine_invert(const CGAffineTransform *t, CGAffineTransform *inv);

/* Painting helpers (cg_path.c).  Colors are straight RGBA. */
int mb_cg_fill_path_color(CGContextRef ctx, const mb_cg_path_t *path,
                          const CGColorComponents *color, int antialias);
int mb_cg_stroke_path_color(CGContextRef ctx, const mb_cg_path_t *path,
                            const CGColorComponents *color);
int mb_cg_clip_intersect_path(CGContextRef ctx, const mb_cg_path_t *path);
/* Antialiased nonzero coverage of path under ctm into a caller-provided
 * width*height buffer (0..255).  Returns 1 on success. */
int mb_cg_rasterize_coverage(const mb_cg_path_t *path,
                             const CGAffineTransform *ctm,
                             size_t width, size_t height, uint8_t *coverage);

#endif /* MB_CG_IMPL */

#ifdef __cplusplus
}
#endif

#endif /* MB_CG_H */
