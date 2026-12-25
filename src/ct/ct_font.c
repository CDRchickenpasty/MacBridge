/*
 * ct_font.c — CGFont/CTFont, real TTF registry and font loading, metrics
 * and the CT shim dispatch table (agent F, Wave 2 + Wave 3).
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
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
    font->ttf = NULL;
    return font;
}

CGFontRef mb_ct_cgfont_create_with_ttf(const char *name,
                                       struct mb_ct_ttf *ttf) {
    if (!ttf) return NULL;
    const char *use = (name && name[0]) ? name : "real";
    size_t n = strlen(use);
    struct mb_cg_font *font = (struct mb_cg_font *)calloc(1, sizeof(*font));
    if (!font) {
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    font->name = (char *)malloc(n + 1);
    if (!font->name) {
        free(font);
        mb_ct_ttf_release(ttf);
        return NULL;
    }
    memcpy(font->name, use, n + 1);
    font->ttf = ttf;   /* takes ownership of the caller's reference */
    return font;
}

void CGFontRelease(CGFontRef font) {
    if (!font) return;
    if (font->ttf) mb_ct_ttf_release(font->ttf);
    free(font->name);
    free(font);
}

uint32_t CGFontGetGlyphForChar(CGFontRef font, uint32_t ch) {
    if (!font) return 0;
    if (font->ttf) return mb_ct_ttf_lookup_glyph(font->ttf, ch);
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
    font->real = 0;
    font->size = 7.0 * (double)scale;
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

static double font_pts(CTFontRef font) {
    if (!font) return 0.0;
    if (font->size > 0.0) return font->size;
    return 7.0 * (double)font->scale;
}

static double real_scale(CTFontRef font) {
    if (!font || !font->font || !font->font->ttf) return 0.0;
    double upem = mb_ct_ttf_units_per_em(font->font->ttf);
    if (!(upem > 0.0)) return 0.0;
    return font_pts(font) / upem;
}

void CTFontGetAscent(CTFontRef font, CGFloat *out) {
    if (!out) return;
    *out = 0.0;
    if (!font) return;
    if (font->real && font->font && font->font->ttf) {
        *out = mb_ct_ttf_ascent_units(font->font->ttf) * real_scale(font);
    } else {
        *out = 7.0 * (double)font->scale;
    }
}

void CTFontGetDescent(CTFontRef font, CGFloat *out) {
    if (!out) return;
    *out = 0.0;
    if (!font) return;
    if (font->real && font->font && font->font->ttf) {
        *out = mb_ct_ttf_descent_units(font->font->ttf) * real_scale(font);
    } else {
        *out = 1.0 * (double)font->scale;
    }
}

void CTFontGetLeading(CTFontRef font, CGFloat *out) {
    if (!out) return;
    *out = 0.0;
    if (!font) return;
    if (font->real && font->font && font->font->ttf) {
        *out = mb_ct_ttf_leading_units(font->font->ttf) * real_scale(font);
    } else {
        *out = 2.0 * (double)font->scale;
    }
}

void CTFontGetSize(CTFontRef font, CGFloat *out) {
    if (!out) return;
    *out = font_pts(font);
}

void CTFontGetAdvanceForGlyph(CTFontRef font, uint32_t glyph, CGFloat *out) {
    if (!out) return;
    *out = 0.0;
    if (!font) return;
    if (font->real && font->font && font->font->ttf) {
        uint16_t adv = mb_ct_ttf_glyph_advance(font->font->ttf, glyph);
        *out = (double)adv * real_scale(font);
    } else {
        *out = 6.0 * (double)font->scale;
    }
}

int CTFontGetKerningForGlyphs(CTFontRef font, uint32_t left, uint32_t right,
                              CGFloat *out) {
    if (out) *out = 0.0;
    if (!font || !out || !font->real || !font->font || !font->font->ttf)
        return 0;
    double units = 0.0;
    if (!mb_ct_ttf_kern_pair(font->font->ttf, left, right, &units)) return 0;
    *out = units * real_scale(font);
    return 1;
}

/* ---------------------------------------------------------------- real font registry */

static struct mb_ct_ttf **g_registry;
static size_t g_registry_count;
static size_t g_registry_cap;

static int registry_add(struct mb_ct_ttf *ttf) {
    if (!ttf) return 0;
    if (g_registry_count == g_registry_cap) {
        size_t ncap = g_registry_cap ? g_registry_cap * 2 : 4;
        if (ncap > SIZE_MAX / sizeof(*g_registry)) return 0;
        struct mb_ct_ttf **nr = (struct mb_ct_ttf **)realloc(
            g_registry, ncap * sizeof(*nr));
        if (!nr) return 0;
        g_registry = nr;
        g_registry_cap = ncap;
    }
    g_registry[g_registry_count++] = ttf;
    return 1;
}

static struct mb_ct_ttf *registry_find(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < g_registry_count; i++)
        if (mb_ct_ttf_matches_name(g_registry[i], name))
            return g_registry[i];
    return NULL;
}

static uint8_t *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz <= 0 || (unsigned long)sz > 16u * 1024u * 1024u) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) {
        free(buf);
        return NULL;
    }
    *out_len = got;
    return buf;
}

static struct mb_ct_ttf *parse_file(const char *path, char *err,
                                    size_t errlen) {
    size_t len = 0;
    uint8_t *data = read_file(path, &len);
    if (!data) {
        if (err && errlen) {
            snprintf(err, errlen, "cannot read font file: %s", path);
        }
        return NULL;
    }
    struct mb_ct_ttf *ttf = mb_ct_ttf_parse(data, len, path, err, errlen);
    free(data);
    return ttf;
}

int CTFontManagerRegisterFontsForURL(const char *path, int scope) {
    (void)scope;
    mb_cg_clear_last_error();
    if (!path || !path[0]) {
        mb_cg_set_error("CTFontManagerRegisterFontsForURL: NULL path");
        return 0;
    }
    char err[160];
    struct mb_ct_ttf *ttf = parse_file(path, err, sizeof(err));
    if (!ttf) {
        mb_cg_set_error(err[0] ? err : "font registration failed");
        return 0;
    }
    if (!registry_add(ttf)) {
        mb_ct_ttf_release(ttf);
        mb_cg_set_error("CTFontManagerRegisterFontsForURL: out of memory");
        return 0;
    }
    return 1;
}

int CTFontManagerRegisterFontData(const char *name, const uint8_t *data,
                                  size_t length) {
    mb_cg_clear_last_error();
    if (!data || length == 0) {
        mb_cg_set_error("CTFontManagerRegisterFontData: empty data");
        return 0;
    }
    char err[160];
    struct mb_ct_ttf *ttf = mb_ct_ttf_parse(data, length, name, err,
                                             sizeof(err));
    if (!ttf) {
        mb_cg_set_error(err[0] ? err : "font data parse failed");
        return 0;
    }
    if (!registry_add(ttf)) {
        mb_ct_ttf_release(ttf);
        mb_cg_set_error("CTFontManagerRegisterFontData: out of memory");
        return 0;
    }
    return 1;
}

static void lazy_register_path(const char *path) {
    if (!path || !path[0]) return;
    char err[160];
    struct mb_ct_ttf *ttf = parse_file(path, err, sizeof(err));
    if (ttf) (void)registry_add(ttf);
}

static void lazy_register_defaults(void) {
    static int loaded;
    if (loaded) return;
    loaded = 1;
    const char *env = getenv("MB_FONT_PATH");
    if (env && env[0]) lazy_register_path(env);
    static const char *const paths[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/opentype/urw-base35/NimbusSans-Regular.otf",
        "/usr/share/fonts/opentype/urw-base35/NimbusRoman-Regular.otf",
        "/usr/share/fonts/opentype/urw-base35/NimbusMonoPS-Regular.otf",
        "/usr/share/fonts/opentype/urw-base35/C059-Roman.otf",
        "/usr/share/fonts/opentype/urw-base35/P052-Roman.otf",
        "/System/Library/Fonts/Helvetica.ttc",
        "/System/Library/Fonts/HelveticaNeue.ttc",
        NULL
    };
    for (int i = 0; paths[i]; i++) lazy_register_path(paths[i]);
}

static double real_size(const CGFloat *size) {
    double pts = 12.0;
    if (size && *size > 0.0 && !isnan(*size)) pts = *size;
    if (pts > 1024.0) pts = 1024.0;
    if (pts < 0.5) pts = 0.5;
    return pts;
}

static CTFontRef make_real_font(struct mb_ct_ttf *ttf, double pts) {
    if (!ttf) return NULL;
    CGFontRef base = mb_ct_cgfont_create_with_ttf("real",
                                                  mb_ct_ttf_retain(ttf));
    if (!base) return NULL;
    struct mb_ct_font *font = (struct mb_ct_font *)calloc(1, sizeof(*font));
    if (!font) {
        CGFontRelease(base);
        return NULL;
    }
    font->refcount = 1;
    font->font = base;
    font->scale = 1;
    font->real = 1;
    font->size = pts;
    return font;
}

CTFontRef CTFontCreateWithNameAndSize(const char *name,
                                      const CGFloat *size) {
    mb_cg_clear_last_error();
    if (!name || !name[0]) {
        mb_cg_set_error("CTFontCreateWithNameAndSize: NULL name");
        return NULL;
    }
    struct mb_ct_ttf *ttf = registry_find(name);
    if (!ttf) {
        lazy_register_defaults();
        ttf = registry_find(name);
    }
    if (!ttf) {
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "no registered real font matches '%s'", name);
        mb_cg_set_error(msg);
        return NULL;
    }
    CTFontRef font = make_real_font(ttf, real_size(size));
    if (!font) mb_cg_set_error("CTFontCreateWithNameAndSize: out of memory");
    return font;
}

CTFontRef CTFontCreateWithFilePathAndSize(const char *path,
                                          const CGFloat *size) {
    mb_cg_clear_last_error();
    if (!path || !path[0]) {
        mb_cg_set_error("CTFontCreateWithFilePathAndSize: NULL path");
        return NULL;
    }
    char err[160];
    struct mb_ct_ttf *ttf = parse_file(path, err, sizeof(err));
    if (!ttf) {
        mb_cg_set_error(err[0] ? err : "font load failed");
        return NULL;
    }
    CTFontRef font = make_real_font(ttf, real_size(size));
    mb_ct_ttf_release(ttf);   /* the CGFont took its own reference */
    if (!font) mb_cg_set_error("CTFontCreateWithFilePathAndSize: out of memory");
    return font;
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
    CT_F(CTFontCreateWithNameAndSize),
    CT_F(CTFontCreateWithFilePathAndSize),
    CT_F(CTFontManagerRegisterFontsForURL),
    CT_F(CTFontManagerRegisterFontData),
    CT_F(CTFontRelease),
    CT_F(CTFontGetGlyphForChar),
    CT_F(CTFontGetAscent),
    CT_F(CTFontGetDescent),
    CT_F(CTFontGetLeading),
    CT_F(CTFontGetSize),
    CT_F(CTFontGetAdvanceForGlyph),
    CT_F(CTFontGetKerningForGlyphs),
    CT_F(CTLineCreateWithString),
    CT_F(CTLineCreateWithAttributedString),
    CT_F(CTLineRelease),
    CT_F(CTLineDraw),
    CT_F(CTLineGetTypographicBounds),
    CT_F(mb_ct_attributed_create),
    CT_F(mb_ct_attributed_release),
    CT_F(mb_ct_attributed_length),
    CT_F(mb_ct_attributed_set_font),
    CT_F(mb_ct_attributed_set_color),
    CT_F(mb_ct_attributed_set_underline),
    CT_F(CTFramesetterCreateWithAttributedString),
    CT_F(CTFramesetterRelease),
    CT_F(CTFramesetterCreateFrame),
    CT_F(CTFrameRelease),
    CT_F(CTFrameDraw),
    CT_F(CTFrameGetLineCount)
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
