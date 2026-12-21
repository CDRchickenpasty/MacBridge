/*
 * ct_font.c — CGFont/CTFont over the built-in bitmap face and the CT shim
 * dispatch table (agent F).
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- CGFont */

CGFontRef CGFontCreateWithName(const char *name) {
    const char *use = (name && name[0]) ? name : "Helvetica";
    size_t n = strlen(use);
    struct mb_cg_font *font = (struct mb_cg_font *)calloc(1, sizeof(*font));
    if (!font) return NULL;
    font->name = (char *)malloc(n + 1);
    if (!font->name) {
        free(font);
        return NULL;
    }
    memcpy(font->name, use, n + 1);
    return font;
}

void CGFontRelease(CGFontRef font) {
    if (!font) return;
    free(font->name);
    free(font);
}

uint32_t CGFontGetGlyphForChar(CGFontRef font, uint32_t ch) {
    if (!font) return 0;
    if (ch >= 0x20 && ch <= 0x7E) return ch - 0x20 + 1;
    return 0;
}

/* ---------------------------------------------------------------- CTFont */

CTFontRef CTFontCreateWithName(const char *name, const CGFloat *size) {
    CGFontRef base = CGFontCreateWithName(name);
    if (!base) return NULL;
    struct mb_ct_font *font = (struct mb_ct_font *)calloc(1, sizeof(*font));
    if (!font) {
        CGFontRelease(base);
        return NULL;
    }
    double pts = 7.0;
    if (size && *size > 0.0 && !isnan(*size)) pts = *size;
    if (pts > 448.0) pts = 448.0;          /* 64 * 7: max scale */
    int scale = (int)(pts / 7.0);
    if (scale < 1) scale = 1;
    if (scale > 64) scale = 64;
    font->refcount = 1;
    font->font = base;
    font->scale = scale;
    return font;
}

void mb_ct_font_retain(CTFontRef font) {
    if (font) font->refcount++;
}

void CTFontRelease(CTFontRef font) {
    if (!font) return;
    if (--font->refcount > 0) return;
    CGFontRelease(font->font);
    free(font);
}

uint32_t CTFontGetGlyphForChar(CTFontRef font, uint32_t ch) {
    if (!font) return 0;
    return CGFontGetGlyphForChar(font->font, ch);
}

/* ---------------------------------------------------------------- shim dispatch */

typedef struct {
    const char *name;
    void *ptr;
} ct_shim_entry_t;

#define CT_F(n) { "_" #n, (void *)(uintptr_t)&n }

static const ct_shim_entry_t g_ct_shims[] = {
    CT_F(CGFontCreateWithName),
    CT_F(CGFontRelease),
    CT_F(CGFontGetGlyphForChar),
    CT_F(CTFontCreateWithName),
    CT_F(CTFontRelease),
    CT_F(CTFontGetGlyphForChar),
    CT_F(CTLineCreateWithString),
    CT_F(CTLineRelease),
    CT_F(CTLineDraw),
    CT_F(CTLineGetTypographicBounds)
};

void *mb_ct_shim_lookup(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(g_ct_shims) / sizeof(g_ct_shims[0]); i++)
        if (strcmp(g_ct_shims[i].name, name) == 0) return g_ct_shims[i].ptr;
    return NULL;
}

int mb_ct_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (!fn || !args || !ret) return 0;
    for (size_t i = 0; i < sizeof(g_ct_shims) / sizeof(g_ct_shims[0]); i++) {
        if (g_ct_shims[i].ptr != fn) continue;
        typedef uint64_t (*generic_fn)(uint64_t, uint64_t, uint64_t,
                                       uint64_t, uint64_t, uint64_t);
        generic_fn f;
        memcpy(&f, &fn, sizeof(f));
        *ret = f(args[0], args[1], args[2], args[3], args[4], args[5]);
        return 1;
    }
    return 0;
}
