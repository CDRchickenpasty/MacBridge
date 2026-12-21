/*
 * mb_ct.h — minimal CoreText subset for MacBridge (agent F).
 *
 * CTFont/CTLine over the built-in 5x7 ASCII bitmap glyph table in
 * src/ct/ct_glyphs.c.  No FreeType, system fonts or shaping: printable ASCII
 * 0x20..0x7E maps to glyph IDs 1..95; any other Unicode scalar (or invalid
 * UTF-8 sequence) maps to glyph ID 0 and draws as '?', one cell wide.
 *
 * ABI: like mb_cg.h, CGFloat arguments are pointers because the guest shim
 * dispatch forwards only x0..x5/RAX.  Glyph IDs are 0 (missing) or 1..95.
 * Font size selects an integer pixel scale: scale = max(1, floor(size/7)),
 * clamped to 64; a NULL/non-positive/NaN size uses the default 7.0 (scale 1).
 * Each glyph cell is 6*scale pixels wide (5*scale ink + 1*scale spacing),
 * ascent 7*scale, descent 1*scale and leading 2*scale; text draws in the
 * context's current fill color/global alpha with the baseline at origin.y.
 */
#ifndef MB_CT_H
#define MB_CT_H

/* CT implementation files need CGFont's private struct from mb_cg.h. */
#ifdef MB_CT_IMPL
#  ifndef MB_CG_IMPL
#    define MB_CG_IMPL 1
#  endif
#endif
#include "mb_cg.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mb_cg_font *CGFontRef;
typedef struct mb_ct_font *CTFontRef;
typedef struct mb_ct_line *CTLineRef;

/* ---------------------------------------------------------------- CGFont */

CGFontRef CGFontCreateWithName(const char *name);
void CGFontRelease(CGFontRef font);
uint32_t CGFontGetGlyphForChar(CGFontRef font, uint32_t ch);

/* ---------------------------------------------------------------- CTFont */

/* size may be NULL (default 7.0).  The name is copied; all names use the
 * same built-in bitmap face (documented limitation, never a silent style
 * claim). */
CTFontRef CTFontCreateWithName(const char *name, const CGFloat *size);
void CTFontRelease(CTFontRef font);
/* Returns glyph ID 1..95 for printable ASCII, 0 otherwise. */
uint32_t CTFontGetGlyphForChar(CTFontRef font, uint32_t ch);

/* ---------------------------------------------------------------- CTLine */

/* utf8 is NUL-terminated; the string is decoded and copied into glyph IDs.
 * Non-ASCII code points and invalid UTF-8 bytes become glyph ID 0 ('?'). */
CTLineRef CTLineCreateWithString(CTFontRef font, const char *utf8);
void CTLineRelease(CTLineRef line);

/* Draw the line at baseline origin (user space, bottom-left, +y up) in the
 * context's current fill color and global alpha.  Glyphs are bitmaps scaled
 * by the font scale; coverage is pixel-center only (no anti-aliasing). */
void CTLineDraw(CGContextRef ctx, CTLineRef line, const CGPoint *origin);

/* Writes any non-NULL out parameters: ascent = 7*scale, descent = scale,
 * leading = 2*scale, width = cell_count * 6*scale (includes trailing
 * spacing).  A NULL line writes zeros. */
void CTLineGetTypographicBounds(CTLineRef line, CGFloat *ascent,
                                CGFloat *descent, CGFloat *leading,
                                CGFloat *width);

/* ---------------------------------------------------------------- shim dispatch */

void *mb_ct_shim_lookup(const char *name);
int mb_ct_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

/* ---------------------------------------------------------------- implementation details */
#ifdef MB_CT_IMPL

struct mb_ct_font {
    int refcount;
    CGFontRef font;
    int scale;
};

struct mb_ct_line {
    CTFontRef font;
    uint32_t *glyphs;
    size_t count;
};

/* Returns the 5-column glyph bitmap for a glyph ID; 0/missing resolves to
 * the '?' glyph so callers never index out of range. */
const uint8_t *mb_ct_glyph_bitmap(uint32_t glyph_id);
void mb_ct_font_retain(CTFontRef font);

#endif /* MB_CT_IMPL */

#ifdef __cplusplus
}
#endif

#endif /* MB_CT_H */
