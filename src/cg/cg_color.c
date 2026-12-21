/*
 * cg_color.c — RGBA/gray CGColor objects, device color spaces and
 * color-based context setters (agent F, Wave 2 + Wave 3).
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <stdlib.h>
#include <string.h>

CGColorSpaceRef CGColorSpaceCreateDeviceRGB(void) {
    struct mb_cg_color_space *space =
        (struct mb_cg_color_space *)calloc(1, sizeof(*space));
    if (!space) return NULL;
    space->kind = 0;
    return space;
}

CGColorSpaceRef CGColorSpaceCreateDeviceGray(void) {
    struct mb_cg_color_space *space =
        (struct mb_cg_color_space *)calloc(1, sizeof(*space));
    if (!space) return NULL;
    space->kind = 1;
    return space;
}

void CGColorSpaceRelease(CGColorSpaceRef space) {
    free(space);
}

static double clamp01(double v) {
    if (!(v > 0.0)) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
}

CGColorRef CGColorCreate(CGColorSpaceRef space, const CGFloat *components) {
    if (!components) return NULL;
    int kind = space ? space->kind : 0;
    if (kind != 0 && kind != 1) return NULL;
    int ncomp = (kind == 0) ? 4 : 2;
    struct mb_cg_color *color =
        (struct mb_cg_color *)calloc(1, sizeof(*color));
    if (!color) return NULL;
    color->space = kind;
    color->ncomp = ncomp;
    for (int i = 0; i < ncomp; i++)
        color->components[i] = clamp01(components[i]);
    if (kind == 0) {
        color->rgba.r = color->components[0];
        color->rgba.g = color->components[1];
        color->rgba.b = color->components[2];
        color->rgba.a = color->components[3];
    } else {
        color->rgba.r = color->components[0];
        color->rgba.g = color->components[0];
        color->rgba.b = color->components[0];
        color->rgba.a = color->components[1];
    }
    return color;
}

CGColorRef CGColorCreateRGBA(const CGColorComponents *rgba) {
    if (!rgba) return NULL;
    struct mb_cg_color *color =
        (struct mb_cg_color *)calloc(1, sizeof(*color));
    if (!color) return NULL;
    color->space = 0;
    color->ncomp = 4;
    color->rgba = *rgba;
    mb_cg_clamp_color(&color->rgba);
    color->components[0] = color->rgba.r;
    color->components[1] = color->rgba.g;
    color->components[2] = color->rgba.b;
    color->components[3] = color->rgba.a;
    return color;
}

CGColorRef CGColorCreateCopyWithAlpha(CGColorRef color,
                                      const CGFloat *alpha) {
    if (!color || !alpha) return NULL;
    struct mb_cg_color *copy =
        (struct mb_cg_color *)calloc(1, sizeof(*copy));
    if (!copy) return NULL;
    *copy = *color;
    double a = clamp01(*alpha);
    copy->rgba.a = a;
    if (copy->space == 1)
        copy->components[1] = a;
    else
        copy->components[3] = a;
    return copy;
}

void CGColorRelease(CGColorRef color) {
    free(color);
}

void CGColorGetComponents(CGColorRef color, CGFloat *out_components) {
    if (!out_components) return;
    if (!color) {
        for (int i = 0; i < 4; i++) out_components[i] = 0.0;
        return;
    }
    for (int i = 0; i < color->ncomp; i++)
        out_components[i] = color->components[i];
}

void CGColorGetAlpha(CGColorRef color, CGFloat *out_alpha) {
    if (!out_alpha) return;
    *out_alpha = color ? color->rgba.a : 0.0;
}

void CGContextSetFillColorWithColor(CGContextRef ctx, CGColorRef color) {
    if (!ctx || !color) return;
    ctx->fill = color->rgba;
    mb_cg_clamp_color(&ctx->fill);
}

void CGContextSetStrokeColorWithColor(CGContextRef ctx, CGColorRef color) {
    if (!ctx || !color) return;
    ctx->stroke = color->rgba;
    mb_cg_clamp_color(&ctx->stroke);
}
