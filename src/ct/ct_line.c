/*
 * ct_line.c — CTLine creation, UTF-8 decoding, bitmap and real-font
 * (antialiased outline) drawing, underline and typographic bounds
 * (agent F, Wave 2 + Wave 3).
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CT_QUAD_TOLERANCE 0.05
#define CT_QUAD_MAX_DEPTH 12

static double font_glyph_advance(CTFontRef font, uint32_t gid) {
    CGFloat adv = 0.0;
    CTFontGetAdvanceForGlyph(font, gid, &adv);
    return adv;
}

static double font_kern(CTFontRef font, uint32_t left, uint32_t right) {
    if (!font || !font->real) return 0.0;
    CGFloat k = 0.0;
    if (!CTFontGetKerningForGlyphs(font, left, right, &k)) return 0.0;
    return k;
}

static void line_include_metrics(CTLineRef line, CTFontRef font) {
    if (!line || !font) return;
    CGFloat a = 0.0, d = 0.0, l = 0.0;
    CTFontGetAscent(font, &a);
    CTFontGetDescent(font, &d);
    CTFontGetLeading(font, &l);
    if (a > line->ascent) line->ascent = a;
    if (d > line->descent) line->descent = d;
    if (l > line->leading) line->leading = l;
}

CTFontRef mb_ct_default_font(void) {
    static CTFontRef font;
    if (!font) {
        CGFloat size = 7.0;
        font = CTFontCreateWithName("Helvetica", &size);
    }
    return font;
}

static mb_ct_run_t *line_add_run(CTLineRef line, CTFontRef font,
                                 int has_color,
                                 const CGColorComponents *color,
                                 int underline) {
    if (line->run_count > 0) {
        mb_ct_run_t *last = &line->runs[line->run_count - 1];
        int same = (last->font == font) &&
                   (last->has_color == (has_color ? 1 : 0)) &&
                   (last->underline == (underline ? 1 : 0));
        if (same && has_color && color) {
            same = (last->color.r == color->r &&
                    last->color.g == color->g &&
                    last->color.b == color->b &&
                    last->color.a == color->a);
        }
        if (same) return last;
    }
    if (line->run_count == line->run_cap) {
        size_t ncap = line->run_cap ? line->run_cap * 2 : 4;
        if (ncap > SIZE_MAX / sizeof(mb_ct_run_t)) return NULL;
        mb_ct_run_t *nr = (mb_ct_run_t *)realloc(
            line->runs, ncap * sizeof(*nr));
        if (!nr) return NULL;
        line->runs = nr;
        line->run_cap = ncap;
    }
    mb_ct_run_t *run = &line->runs[line->run_count++];
    memset(run, 0, sizeof(*run));
    run->font = font;
    mb_ct_font_retain(font);
    run->has_color = has_color ? 1 : 0;
    if (has_color && color) {
        run->color = *color;
        mb_cg_clamp_color(&run->color);
    }
    run->underline = underline ? 1 : 0;
    return run;
}

static int run_reserve(mb_ct_run_t *run) {
    if (run->count < run->cap) return 1;
    size_t ncap = run->cap ? run->cap * 2 : 16;
    if (ncap > SIZE_MAX / sizeof(uint32_t)) return 0;
    uint32_t *ng = (uint32_t *)realloc(run->glyphs, ncap * sizeof(*ng));
    if (!ng) return 0;
    run->glyphs = ng;
    run->cap = ncap;
    return 1;
}

static int run_append_glyph(mb_ct_run_t *run, uint32_t gid) {
    if (!run || !run_reserve(run)) return 0;
    run->glyphs[run->count++] = gid;
    return 1;
}

CTLineRef CTLineCreateWithString(CTFontRef font, const char *utf8) {
    if (!font || !utf8) return NULL;
    struct mb_ct_line *line = (struct mb_ct_line *)calloc(1, sizeof(*line));
    if (!line) return NULL;
    line->font = font;
    mb_ct_font_retain(font);
    line_include_metrics(line, font);
    size_t max = strlen(utf8);
    if (max == 0) return line;
    if (max > SIZE_MAX / sizeof(uint32_t)) {
        CTLineRelease(line);
        return NULL;
    }
    line->glyphs = (uint32_t *)malloc(max * sizeof(uint32_t));
    if (!line->glyphs) {
        CTLineRelease(line);
        return NULL;
    }
    mb_ct_run_t *run = line_add_run(line, font, 0, NULL, 0);
    if (!run) {
        CTLineRelease(line);
        return NULL;
    }
    size_t i = 0;
    size_t count = 0;
    const unsigned char *bytes = (const unsigned char *)utf8;
    while (bytes[i]) {
        uint32_t cp = 0;
        size_t adv = mb_ct_utf8_next(bytes, i, &cp);
        uint32_t gid = CGFontGetGlyphForChar(font->font, cp);
        if (count > 0)
            line->width += font_kern(font, line->glyphs[count - 1], gid);
        line->glyphs[count++] = gid;
        if (!run_append_glyph(run, gid)) {
            CTLineRelease(line);
            return NULL;
        }
        line->width += font_glyph_advance(font, gid);
        i += adv;
    }
    line->count = count;
    return line;
}

CTLineRef mb_ct_line_create_attributed_slice(CFAttributedStringRef attr,
                                             size_t start, size_t count) {
    if (!attr) return NULL;
    if (start > attr->count) return NULL;
    if (count > attr->count - start) count = attr->count - start;
    struct mb_ct_line *line = (struct mb_ct_line *)calloc(1, sizeof(*line));
    if (!line) return NULL;
    if (count == 0) {
        CTFontRef f = mb_ct_default_font();
        if (f) {
            line->font = f;
            mb_ct_font_retain(f);
            line_include_metrics(line, f);
        }
        return line;
    }
    CTFontRef primary = NULL;
    for (size_t i = 0; i < count; i++) {
        size_t idx = start + i;
        const mb_ct_attr_cell_t *cell = &attr->cells[idx];
        CTFontRef font = cell->font ? cell->font : mb_ct_default_font();
        if (!font) {
            CTLineRelease(line);
            return NULL;
        }
        if (!primary) {
            primary = font;
            line->font = font;
            mb_ct_font_retain(font);
        }
        mb_ct_run_t *last = line->runs && line->run_count
                                ? &line->runs[line->run_count - 1] : NULL;
        int need_new = 1;
        if (last && last->font == font &&
            last->has_color == cell->has_color &&
            last->underline == cell->underline) {
            need_new = 0;
            if (cell->has_color &&
                memcmp(&last->color, &cell->color, sizeof(cell->color)) != 0)
                need_new = 1;
        }
        mb_ct_run_t *run = last;
        if (need_new) {
            run = line_add_run(line, font, cell->has_color,
                               cell->has_color ? &cell->color : NULL,
                               cell->underline);
            if (!run) {
                CTLineRelease(line);
                return NULL;
            }
        }
        uint32_t cp = attr->scalars ? attr->scalars[idx] : 0;
        uint32_t gid = CGFontGetGlyphForChar(font->font, cp);
        if (!need_new && last && last->count > 0)
            line->width +=
                font_kern(font, last->glyphs[last->count - 1], gid);
        if (!run_append_glyph(run, gid)) {
            CTLineRelease(line);
            return NULL;
        }
        line->width += font_glyph_advance(font, gid);
        line_include_metrics(line, font);
    }
    return line;
}

CTLineRef CTLineCreateWithAttributedString(CFAttributedStringRef attr) {
    if (!attr) return NULL;
    return mb_ct_line_create_attributed_slice(attr, 0, attr->count);
}

void CTLineRelease(CTLineRef line) {
    if (!line) return;
    for (size_t i = 0; i < line->run_count; i++) {
        if (line->runs[i].font) CTFontRelease(line->runs[i].font);
        free(line->runs[i].glyphs);
    }
    free(line->runs);
    if (line->font) CTFontRelease(line->font);
    free(line->glyphs);
    free(line);
}

/* ---------------------------------------------------------------- real glyph outlines */

static double quad_ctrl_distance(double px, double py, double ax, double ay,
                                 double bx, double by) {
    double dx = bx - ax;
    double dy = by - ay;
    double len2 = dx * dx + dy * dy;
    if (len2 < 1e-12) {
        double ex = px - ax;
        double ey = py - ay;
        return sqrt(ex * ex + ey * ey);
    }
    double cross = (px - ax) * dy - (py - ay) * dx;
    return fabs(cross) / sqrt(len2);
}

static void flatten_quad(mb_cg_path_t *path, double x0, double y0,
                         double cx, double cy, double x1, double y1,
                         double tol, int depth) {
    double d = quad_ctrl_distance(cx, cy, x0, y0, x1, y1);
    if (depth <= 0 || d <= tol) {
        (void)mb_cg_path_line_to(path, x1, y1);
        return;
    }
    double x01 = (x0 + cx) * 0.5;
    double y01 = (y0 + cy) * 0.5;
    double x12 = (cx + x1) * 0.5;
    double y12 = (cy + y1) * 0.5;
    double xm = (x01 + x12) * 0.5;
    double ym = (y01 + y12) * 0.5;
    flatten_quad(path, x0, y0, x01, y01, xm, ym, tol, depth - 1);
    flatten_quad(path, xm, ym, x12, y12, x1, y1, tol, depth - 1);
}

static double point_line_distance(double px, double py, double ax, double ay,
                                   double bx, double by) {
    double dx = bx - ax;
    double dy = by - ay;
    double len2 = dx * dx + dy * dy;
    if (len2 < 1e-12) {
        double ex = px - ax;
        double ey = py - ay;
        return sqrt(ex * ex + ey * ey);
    }
    double cross = (px - ax) * dy - (py - ay) * dx;
    return fabs(cross) / sqrt(len2);
}

static void flatten_cubic(mb_cg_path_t *path, double x0, double y0,
                           double x1, double y1, double x2, double y2,
                           double x3, double y3, double tol, int depth) {
    double d1 = point_line_distance(x1, y1, x0, y0, x3, y3);
    double d2 = point_line_distance(x2, y2, x0, y0, x3, y3);
    double d = d1 > d2 ? d1 : d2;
    if (depth <= 0 || d <= tol) {
        (void)mb_cg_path_line_to(path, x3, y3);
        return;
    }
    double x01 = (x0 + x1) * 0.5;
    double y01 = (y0 + y1) * 0.5;
    double x12 = (x1 + x2) * 0.5;
    double y12 = (y1 + y2) * 0.5;
    double x23 = (x2 + x3) * 0.5;
    double y23 = (y2 + y3) * 0.5;
    double x012 = (x01 + x12) * 0.5;
    double y012 = (y01 + y12) * 0.5;
    double x123 = (x12 + x23) * 0.5;
    double y123 = (y12 + y23) * 0.5;
    double xm = (x012 + x123) * 0.5;
    double ym = (y012 + y123) * 0.5;
    flatten_cubic(path, x0, y0, x01, y01, x012, y012, xm, ym, tol,
                  depth - 1);
    flatten_cubic(path, xm, ym, x123, y123, x23, y23, x3, y3, tol,
                  depth - 1);
}

static void draw_real_glyph(CGContextRef ctx, CTFontRef font, uint32_t gid,
                            double origin_x, double origin_y,
                            const CGColorComponents *color) {
    if (!ctx || !font || !font->font || !font->font->ttf) return;
    struct mb_ct_ttf *ttf = font->font->ttf;
    double upem = mb_ct_ttf_units_per_em(ttf);
    if (!(upem > 0.0)) return;
    double scale = font->size / upem;
    if (!(scale > 0.0)) return;
    mb_tt_outline_t outline;
    if (!mb_ct_ttf_glyph_outline(ttf, gid, &outline)) return;
    if (outline.count == 0) {
        mb_ct_ttf_outline_free(&outline);
        return;
    }
    mb_cg_path_t path;
    mb_cg_path_init(&path);
    int any = 0;
    for (size_t ci = 0; ci < outline.count; ci++) {
        const mb_tt_contour_t *c = &outline.contours[ci];
        double sx = origin_x + c->start_x * scale;
        double sy = origin_y + c->start_y * scale;
        if (!mb_cg_path_move_to(&path, sx, sy)) continue;
        any = 1;
        double cur_x = sx;
        double cur_y = sy;
        for (size_t si = 0; si < c->count; si++) {
            const mb_tt_seg_t *s = &c->segs[si];
            double ex = origin_x + s->x * scale;
            double ey = origin_y + s->y * scale;
            if (s->curve == 0) {
                (void)mb_cg_path_line_to(&path, ex, ey);
            } else if (s->curve == 2) {
                double c1x = origin_x + s->ctrl_x * scale;
                double c1y = origin_y + s->ctrl_y * scale;
                double c2x = origin_x + s->ctrl2_x * scale;
                double c2y = origin_y + s->ctrl2_y * scale;
                flatten_cubic(&path, cur_x, cur_y, c1x, c1y, c2x, c2y, ex,
                              ey, CT_QUAD_TOLERANCE, CT_QUAD_MAX_DEPTH);
            } else {
                double cx = origin_x + s->ctrl_x * scale;
                double cy = origin_y + s->ctrl_y * scale;
                flatten_quad(&path, cur_x, cur_y, cx, cy, ex, ey,
                             CT_QUAD_TOLERANCE, CT_QUAD_MAX_DEPTH);
            }
            cur_x = ex;
            cur_y = ey;
        }
        (void)mb_cg_path_close(&path);
    }
    if (any) (void)mb_cg_fill_path_color(ctx, &path, color, 1);
    mb_cg_path_free(&path);
    mb_ct_ttf_outline_free(&outline);
}

static void draw_underline(CGContextRef ctx, double x0, double x1,
                            double baseline, double thickness,
                            const CGColorComponents *color) {
    if (!(x1 > x0) || !(thickness > 0.0)) return;
    mb_cg_path_t path;
    mb_cg_path_init(&path);
    if (mb_cg_path_add_rect(&path, x0, baseline - thickness, x1, baseline))
        (void)mb_cg_fill_path_color(ctx, &path, color, 1);
    mb_cg_path_free(&path);
}

/* ---------------------------------------------------------------- draw */

void CTLineDraw(CGContextRef ctx, CTLineRef line, const CGPoint *origin) {
    if (!ctx || !line || !origin) return;
    int shadow = mb_cg_shadow_begin(ctx);
    double cursor = origin->x;
    for (size_t ri = 0; ri < line->run_count; ri++) {
        mb_ct_run_t *run = &line->runs[ri];
        CTFontRef font = run->font;
        if (!font || !font->font) continue;
        CGColorComponents color = run->has_color ? run->color : ctx->fill;
        mb_cg_clamp_color(&color);
        double run_start = cursor;
        if (font->real && font->font->ttf) {
            for (size_t gi = 0; gi < run->count; gi++) {
                uint32_t gid = run->glyphs[gi];
                if (gi > 0)
                    cursor += font_kern(font, run->glyphs[gi - 1], gid);
                draw_real_glyph(ctx, font, gid, cursor, origin->y, &color);
                cursor += font_glyph_advance(font, gid);
            }
            if (run->underline) {
                double t = font->size / 14.0;
                if (t < 1.0) t = 1.0;
                draw_underline(ctx, run_start, cursor, origin->y, t,
                               &color);
            }
        } else {
            double scale = (double)font->scale;
            double advance = 6.0 * scale;
            CGColorComponents saved_fill = ctx->fill;
            if (run->has_color) ctx->fill = color;
            for (size_t gi = 0; gi < run->count; gi++) {
                const uint8_t *glyph = mb_ct_glyph_bitmap(run->glyphs[gi]);
                for (int col = 0; col < 5; col++) {
                    uint8_t bits = glyph[col];
                    for (int row = 0; row < 7; row++) {
                        if (!(bits & (1u << row))) continue;
                        CGRect cell;
                        cell.origin.x = cursor + (double)col * scale;
                        cell.origin.y = origin->y +
                                        (double)(6 - row) * scale;
                        cell.size.width = scale;
                        cell.size.height = scale;
                        CGContextFillRect(ctx, &cell);
                    }
                }
                cursor += advance;
            }
            if (run->has_color) ctx->fill = saved_fill;
            if (run->underline) {
                double t = font->size / 14.0;
                if (t < 1.0) t = 1.0;
                draw_underline(ctx, run_start, cursor, origin->y, t,
                               &color);
            }
        }
    }
    if (shadow) mb_cg_shadow_end(ctx);
}

void CTLineGetTypographicBounds(CTLineRef line, CGFloat *ascent,
                                CGFloat *descent, CGFloat *leading,
                                CGFloat *width) {
    if (ascent) *ascent = 0.0;
    if (descent) *descent = 0.0;
    if (leading) *leading = 0.0;
    if (width) *width = 0.0;
    if (!line) return;
    if (ascent) *ascent = line->ascent;
    if (descent) *descent = line->descent;
    if (leading) *leading = line->leading;
    if (width) *width = line->width;
}
