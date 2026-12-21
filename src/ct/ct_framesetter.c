/*
 * ct_framesetter.c — CTFramesetter / CTFrame greedy word wrapping and
 * frame drawing for agent F Wave 3 (DF3.3 option a).  Frame paths are
 * treated as their bounding rectangle.  Whitespace is a break
 * opportunity; overlong words break at scalar boundaries; '\n' forces a
 * line break; wrapped-line leading spaces are dropped.
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct mb_ct_framesetter {
    CFAttributedStringRef attr;   /* owned deep copy */
};

struct mb_ct_frame {
    CTLineRef *lines;
    CGPoint *origins;
    size_t count;
    size_t cap;
};

static double scalar_advance(const mb_ct_attr_cell_t *cell, uint32_t cp) {
    CTFontRef font = cell->font ? cell->font : mb_ct_default_font();
    if (!font || !font->font) return 0.0;
    uint32_t gid = CGFontGetGlyphForChar(font->font, cp);
    CGFloat adv = 0.0;
    CTFontGetAdvanceForGlyph(font, gid, &adv);
    return adv;
}

CTFramesetterRef CTFramesetterCreateWithAttributedString(
    CFAttributedStringRef attr) {
    if (!attr) return NULL;
    CFAttributedStringRef copy = mb_ct_attributed_copy(attr);
    if (!copy) return NULL;
    struct mb_ct_framesetter *fs =
        (struct mb_ct_framesetter *)calloc(1, sizeof(*fs));
    if (!fs) {
        mb_ct_attributed_release(copy);
        return NULL;
    }
    fs->attr = copy;
    return fs;
}

void CTFramesetterRelease(CTFramesetterRef framesetter) {
    if (!framesetter) return;
    if (framesetter->attr) mb_ct_attributed_release(framesetter->attr);
    free(framesetter);
}

static int frame_append(struct mb_ct_frame *frame, CTLineRef line,
                        CGPoint origin) {
    if (frame->count == frame->cap) {
        size_t ncap = frame->cap ? frame->cap * 2 : 8;
        if (ncap > SIZE_MAX / sizeof(CTLineRef)) return 0;
        CTLineRef *nl = (CTLineRef *)realloc(
            frame->lines, ncap * sizeof(*nl));
        if (!nl) return 0;
        frame->lines = nl;
        CGPoint *no = (CGPoint *)realloc(frame->origins,
                                          ncap * sizeof(*no));
        if (!no) return 0;
        frame->origins = no;
        frame->cap = ncap;
    }
    frame->lines[frame->count] = line;
    frame->origins[frame->count] = origin;
    frame->count++;
    return 1;
}

CTFrameRef CTFramesetterCreateFrame(CTFramesetterRef framesetter,
                                    CGPathRef path) {
    if (!framesetter || !framesetter->attr || !path) return NULL;
    CGRect box;
    CGPathGetBoundingBox(path, &box);
    double min_x = box.origin.x;
    double min_y = box.origin.y;
    double max_x = box.origin.x + box.size.width;
    double max_y = box.origin.y + box.size.height;
    double max_w = max_x - min_x;
    if (!(max_w > 0.0) || !(box.size.height > 0.0) ||
        !isfinite(min_x) || !isfinite(min_y) || !isfinite(max_x) ||
        !isfinite(max_y))
        return NULL;
    struct mb_ct_frame *frame =
        (struct mb_ct_frame *)calloc(1, sizeof(*frame));
    if (!frame) return NULL;
    CFAttributedStringRef attr = framesetter->attr;
    size_t n = attr->count;
    size_t pos = 0;
    double baseline = max_y;
    double prev_desc = 0.0;
    double prev_lead = 0.0;
    int first_line = 1;
    while (pos < n) {
        size_t line_start = pos;
        size_t line_len = 0;
        double width = 0.0;
        size_t last_space = SIZE_MAX;
        int ended_newline = 0;
        while (pos < n) {
            uint32_t cp = attr->scalars[pos];
            if (cp == '\n') {
                pos++;
                ended_newline = 1;
                break;
            }
            if (line_len == 0 && cp == ' ') {
                pos++;
                continue;
            }
            double adv = scalar_advance(&attr->cells[pos], cp);
            if (line_len > 0 && width + adv > max_w + 1e-9) {
                if (cp == ' ') {
                    pos++;
                    break;
                }
                if (last_space != SIZE_MAX) {
                    line_len = last_space;
                    pos = line_start + last_space + 1;
                    break;
                }
                break;
            }
            if (cp == ' ') last_space = line_len;
            line_len++;
            width += adv;
            pos++;
        }
        if (line_len == 0 && !ended_newline && pos >= n) break;
        CTLineRef line = mb_ct_line_create_attributed_slice(attr, line_start,
                                                             line_len);
        if (!line) break;
        CGFloat asc = 0.0, desc = 0.0, lead = 0.0, lw = 0.0;
        CTLineGetTypographicBounds(line, &asc, &desc, &lead, &lw);
        if (!first_line) {
            baseline -= prev_desc + prev_lead + asc;
        } else {
            baseline = max_y - asc;
        }
        if (baseline - desc < min_y - 1e-9) {
            CTLineRelease(line);
            break;
        }
        CGPoint origin;
        origin.x = min_x;
        origin.y = baseline;
        if (!frame_append(frame, line, origin)) {
            CTLineRelease(line);
            break;
        }
        prev_desc = desc;
        prev_lead = lead;
        first_line = 0;
        if (ended_newline && pos >= n) break;
    }
    return frame;
}

void CTFrameRelease(CTFrameRef frame) {
    if (!frame) return;
    for (size_t i = 0; i < frame->count; i++)
        if (frame->lines[i]) CTLineRelease(frame->lines[i]);
    free(frame->lines);
    free(frame->origins);
    free(frame);
}

void CTFrameDraw(CTFrameRef frame, CGContextRef ctx) {
    if (!frame || !ctx) return;
    for (size_t i = 0; i < frame->count; i++)
        CTLineDraw(ctx, frame->lines[i], &frame->origins[i]);
}

size_t CTFrameGetLineCount(CTFrameRef frame) {
    return frame ? frame->count : 0;
}
