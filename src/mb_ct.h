/*
 * mb_ct.h — CoreText subset for MacBridge (agent F).
 *
 * Wave 2: CTFont/CTLine over the built-in 5x7 ASCII bitmap glyph table in
 * src/ct/ct_glyphs.c.  No FreeType, system fonts or shaping: printable
 * ASCII 0x20..0x7E maps to glyph IDs 1..95; any other Unicode scalar (or
 * invalid UTF-8 sequence) maps to glyph ID 0 and draws as '?', one cell
 * wide.
 *
 * Wave 3 (DF3.1..DF3.4 signoff in DESIGN-WAVE3.md) adds:
 *   - real TTF fonts: own `glyf` subset parser (head/maxp/hhea/hmtx/loca/
 *     glyf/cmap 0/4/6/12/name), registry, and antialiased outline
 *     drawing; CFF/OTTO outlines are deferred (explicit load failure);
 *   - attributed strings (`mb_ct_attributed_*`) with font, foreground
 *     color and single underline runs;
 *   - `CTLineCreateWithAttributedString`, `CTFramesetter*`, `CTFrame*`
 *     greedy wrapping and frame drawing;
 *   - font metric/advance queries.
 * The legacy `CTLineCreateWithString` / `CTFontCreateWithName` keep the
 * Wave 2 5x7 bitmap face exactly.
 *
 * Wave 4 (DF4.1/DF4.4 signoff in DESIGN-WAVE4.md) adds OpenType CFF
 * ('OTTO') outlines through an own CFF parser + Type 2 charstring
 * interpreter (cubic contours, local/global subrs, CID FDArray/FDSelect;
 * seac fails explicitly) and legacy `kern` format 0 pair kerning applied
 * in CTLine width and draw cursor advance within one real-font run.
 *
 * ABI: as in mb_cg.h, CGFloat arguments are pointers and double outputs
 * are out pointers; no struct is returned by value.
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
typedef struct mb_ct_attributed *CFAttributedStringRef;
typedef struct mb_ct_framesetter *CTFramesetterRef;
typedef struct mb_ct_frame *CTFrameRef;

/* ---------------------------------------------------------------- CGFont */

CGFontRef CGFontCreateWithName(const char *name);
void CGFontRelease(CGFontRef font);
/* With a real TTF, printable and non-ASCII scalars map through its cmap
 * (0 when missing); with the bitmap face, printable ASCII gives 1..95
 * and everything else gives 0. */
uint32_t CGFontGetGlyphForChar(CGFontRef font, uint32_t ch);

/* ---------------------------------------------------------------- CTFont */

/* Wave 2 bitmap face: size selects an integer pixel scale
 * max(1, floor(size/7)) clamped to 64; NULL/non-positive/NaN uses 7.0.
 * Every name selects the same built-in 5x7 face. */
CTFontRef CTFontCreateWithName(const char *name, const CGFloat *size);
void CTFontRelease(CTFontRef font);
/* Returns glyph ID 1..95 for printable ASCII on the bitmap face, 0 for
 * non-ASCII/missing; a real TTF font returns its cmap glyph (0 missing). */
uint32_t CTFontGetGlyphForChar(CTFontRef font, uint32_t ch);
/* Metric and advance queries (out pointers are required).  Bitmap face:
 * ascent 7*scale, descent scale, leading 2*scale, size 7*scale, advance
 * 6*scale.  Real font: hhea ascender / -descender / lineGap and the hmtx
 * advance scaled by size/unitsPerEm. */
void CTFontGetAscent(CTFontRef font, CGFloat *out);
void CTFontGetDescent(CTFontRef font, CGFloat *out);
void CTFontGetLeading(CTFontRef font, CGFloat *out);
void CTFontGetSize(CTFontRef font, CGFloat *out);
void CTFontGetAdvanceForGlyph(CTFontRef font, uint32_t glyph, CGFloat *out);
/* DF4.4(a): legacy kern table lookup.  Returns 1 and writes the kern
 * value in user-space units when a pair exists for the font's glyph IDs;
 * returns 0 with *out = 0 when no pair/font kern table exists. */
int CTFontGetKerningForGlyphs(CTFontRef font, uint32_t left,
                              uint32_t right, CGFloat *out);

/* Real font loading (DF3.1 / DF4.1): TrueType `glyf` outlines and CFF
 * ('OTTO') outlines are both supported.  CTFontManagerRegisterFontsForURL
 * reads a font file from the host filesystem and registers it for
 * matching by family/full/PostScript/filename; scope is ignored.
 * CTFontManagerRegisterFontData copies and parses an in-memory font (an
 * optional fallback family name is used when the font has no name table).
 * Both return 1 on success; on failure they return 0 and set
 * mb_cg_last_error().  Unsupported/malformed CFF and TrueType data fail
 * explicitly. */
int CTFontManagerRegisterFontsForURL(const char *path, int scope);
int CTFontManagerRegisterFontData(const char *name, const uint8_t *data,
                                  size_t length);
/* Real-font creation: matches a registered font (family, full name,
 * PostScript name or filename, case/space/hyphen-insensitive); when the
 * registry has no match it lazily tries MB_FONT_PATH and the standard
 * DejaVu system paths.  Returns NULL (and sets last error) when no real
 * font matches.  NULL/non-positive/NaN size selects 12.0; size > 1024
 * is clamped. */
CTFontRef CTFontCreateWithNameAndSize(const char *name,
                                      const CGFloat *size);
/* Load a TTF directly from a host path and create a real font with the
 * requested size; returns NULL (and sets last error on failure). */
CTFontRef CTFontCreateWithFilePathAndSize(const char *path,
                                          const CGFloat *size);

/* ---------------------------------------------------------------- CTLine */

/* Wave 2: utf8 is NUL-terminated; the string is decoded and copied into
 * glyph IDs.  Non-ASCII code points and invalid UTF-8 bytes become glyph
 * ID 0 ('?').  With a real TTF font this creates a single real-outline
 * run from the cmap instead of bitmap cells. */
CTLineRef CTLineCreateWithString(CTFontRef font, const char *utf8);
/* Attributed line: one run per contiguous equal-attribute span; the
 * line is not wrapped (a '\n' scalar is treated as a missing glyph). */
CTLineRef CTLineCreateWithAttributedString(CFAttributedStringRef attr);
void CTLineRelease(CTLineRef line);

/* Draw the line at baseline origin (user space, bottom-left, +y up) with
 * the context's current fill color/global alpha and current CTM/clip.
 * Bitmap runs fill their 5x7 pixels via CGContextFillRect (pixel-center
 * coverage, no anti-aliasing).  Real-font runs flatten glyph quadratic
 * contours and fill them with 8-bit antialiased coverage.  Per-run
 * foreground colors override the context fill color; underlined runs
 * draw a filled rect of thickness max(1, size/14) immediately below the
 * baseline. */
void CTLineDraw(CGContextRef ctx, CTLineRef line, const CGPoint *origin);

/* Writes any non-NULL out parameters: for bitmap text ascent = 7*scale,
 * descent = scale, leading = 2*scale, width = cell_count*6*scale
 * (includes trailing spacing).  For real/attributed lines the values are
 * the maximum run ascent/descent/leading from the font metrics and the
 * sum of glyph advances.  A NULL line writes zeros. */
void CTLineGetTypographicBounds(CTLineRef line, CGFloat *ascent,
                                CGFloat *descent, CGFloat *leading,
                                CGFloat *width);

/* ---------------------------------------------------------------- attributed strings */

/* Minimal CFAttributedString-style object.  Locations and lengths are
 * Unicode scalar (code point) offsets, not UTF-16 units.  Defaults when
 * no attribute is set for a scalar: CTFontCreateWithName("Helvetica",
 * &7.0) bitmap face, context fill color, no underline. */
CFAttributedStringRef mb_ct_attributed_create(const char *utf8);
void mb_ct_attributed_release(CFAttributedStringRef attr);
size_t mb_ct_attributed_length(CFAttributedStringRef attr);
void mb_ct_attributed_set_font(CFAttributedStringRef attr, CTFontRef font,
                               size_t location, size_t length);
/* color is copied (straight RGBA at the time of the call). */
void mb_ct_attributed_set_color(CFAttributedStringRef attr, CGColorRef color,
                                size_t location, size_t length);
/* underline != 0 enables the single underline style. */
void mb_ct_attributed_set_underline(CFAttributedStringRef attr,
                                    int underline, size_t location,
                                    size_t length);

/* ---------------------------------------------------------------- framesetter */

/* Framesetter holds a retained copy of the attributed string. */
CTFramesetterRef CTFramesetterCreateWithAttributedString(
    CFAttributedStringRef attr);
void CTFramesetterRelease(CTFramesetterRef framesetter);
/* Greedy word-wrap layout into the bounding rectangle of path (the path
 * is treated as its bounding box; non-rectangular paths are not clipped
 * beyond that box).  Whitespace is a break opportunity; an overlong word
 * breaks at a scalar boundary; '\n' forces a line break.  Lines flow
 * downward from rect.maxY: first baseline = rect.maxY - ascent, each
 * next baseline -= (previous descent + previous leading + next ascent).
 * A line is kept only while baseline - descent >= rect.minY.  Returns
 * NULL when the framesetter/path is invalid or the box is empty. */
CTFrameRef CTFramesetterCreateFrame(CTFramesetterRef framesetter,
                                    CGPathRef path);
void CTFrameRelease(CTFrameRef frame);
void CTFrameDraw(CTFrameRef frame, CGContextRef ctx);
size_t CTFrameGetLineCount(CTFrameRef frame);

/* ---------------------------------------------------------------- shim dispatch */

void *mb_ct_shim_lookup(const char *name);
int mb_ct_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

/* ---------------------------------------------------------------- implementation details */
#ifdef MB_CT_IMPL

struct mb_ct_ttf;
struct mb_ct_cff;

int mb_ct_ttf_kern_pair(struct mb_ct_ttf *ttf, uint32_t left,
                        uint32_t right, double *out_units);

struct mb_ct_font {
    int refcount;
    CGFontRef font;
    int scale;
    double size;
    int real;
};

typedef struct {
    CTFontRef font;
    int has_color;
    CGColorComponents color;
    int underline;
    uint32_t *glyphs;
    size_t count;
    size_t cap;
} mb_ct_run_t;

struct mb_ct_line {
    CTFontRef font;
    uint32_t *glyphs;
    size_t count;
    mb_ct_run_t *runs;
    size_t run_count;
    size_t run_cap;
    double ascent;
    double descent;
    double leading;
    double width;
};

typedef struct {
    CTFontRef font;           /* NULL means the default bitmap font */
    int has_color;
    CGColorComponents color;  /* straight RGBA */
    int underline;
} mb_ct_attr_cell_t;

struct mb_ct_attributed {
    mb_ct_attr_cell_t *cells;
    uint32_t *scalars;
    size_t count;
};

/* Decode one UTF-8 scalar; invalid/truncated input consumes one byte and
 * yields U+FFFD.  Shared by CTLine and the attributed-string code. */
size_t mb_ct_utf8_next(const unsigned char *s, size_t i, uint32_t *out);

/* Real TTF parser (ct_truetype.c). */
struct mb_ct_ttf *mb_ct_ttf_parse(const uint8_t *data, size_t len,
                                  const char *fallback_name, char *err,
                                  size_t errlen);
struct mb_ct_ttf *mb_ct_ttf_retain(struct mb_ct_ttf *ttf);
void mb_ct_ttf_release(struct mb_ct_ttf *ttf);
uint32_t mb_ct_ttf_lookup_glyph(struct mb_ct_ttf *ttf, uint32_t cp);
uint16_t mb_ct_ttf_glyph_advance(struct mb_ct_ttf *ttf, uint32_t gid);
int mb_ct_ttf_matches_name(struct mb_ct_ttf *ttf, const char *name);
double mb_ct_ttf_units_per_em(struct mb_ct_ttf *ttf);
double mb_ct_ttf_ascent_units(struct mb_ct_ttf *ttf);
double mb_ct_ttf_descent_units(struct mb_ct_ttf *ttf);
double mb_ct_ttf_leading_units(struct mb_ct_ttf *ttf);

typedef struct {
    double ctrl_x;
    double ctrl_y;
    double ctrl2_x;
    double ctrl2_y;
    double x;
    double y;
    int curve;                /* 0 line, 1 quadratic, 2 cubic */
} mb_tt_seg_t;

typedef struct {
    double start_x;
    double start_y;
    mb_tt_seg_t *segs;
    size_t count;
    size_t cap;
} mb_tt_contour_t;

typedef struct {
    mb_tt_contour_t *contours;
    size_t count;
    size_t cap;
} mb_tt_outline_t;

struct mb_ct_cff *mb_ct_cff_parse(const uint8_t *data, size_t len,
                                  uint32_t num_glyphs, uint32_t upem,
                                  char *err, size_t errlen);
void mb_ct_cff_release(struct mb_ct_cff *cff);
int mb_ct_cff_glyph_outline(struct mb_ct_cff *cff, uint32_t gid,
                            mb_tt_outline_t *out);
uint32_t mb_ct_cff_num_glyphs(struct mb_ct_cff *cff);

/* Returns 1 with font-unit contours (true = filled outline, nonzero rule)
 * or 1 with an empty outline for an empty glyph; 0 on malformed data or
 * an unsupported composite.  The caller frees with outline_free. */
int mb_ct_ttf_glyph_outline(struct mb_ct_ttf *ttf, uint32_t gid,
                            mb_tt_outline_t *out);
void mb_ct_ttf_outline_free(mb_tt_outline_t *out);

/* Returns the 5-column glyph bitmap for a glyph ID; 0/missing resolves to
 * the '?' glyph so callers never index out of range. */
const uint8_t *mb_ct_glyph_bitmap(uint32_t glyph_id);
void mb_ct_font_retain(CTFontRef font);
CGFontRef mb_ct_cgfont_create_with_ttf(const char *name,
                                      struct mb_ct_ttf *ttf);

/* Default bitmap face used when an attributed cell has no font. */
CTFontRef mb_ct_default_font(void);
/* Deep copy of an attributed string (fonts retained, scalars copied). */
CFAttributedStringRef mb_ct_attributed_copy(CFAttributedStringRef attr);

/* Internal line builder shared by ct_line.c / ct_framesetter.c. */
CTLineRef mb_ct_line_create_attributed_slice(CFAttributedStringRef attr,
                                             size_t start, size_t count);
void mb_ct_line_draw_prepared(CGContextRef ctx, CTLineRef line,
                              const CGPoint *origin);

#endif /* MB_CT_IMPL */

#ifdef __cplusplus
}
#endif

#endif /* MB_CT_H */
