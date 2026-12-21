/*
 * cg_color.c — RGBA CGColor objects and color-based context setters (agent F).
 */
#define MB_CG_IMPL 1
#include "../mb_cg.h"

#include <stdlib.h>

CGColorRef CGColorCreateRGBA(const CGColorComponents *rgba) {
    if (!rgba) return NULL;
    struct mb_cg_color *color =
        (struct mb_cg_color *)calloc(1, sizeof(*color));
    if (!color) return NULL;
    color->rgba = *rgba;
    mb_cg_clamp_color(&color->rgba);
    return color;
}

void CGColorRelease(CGColorRef color) {
    free(color);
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
