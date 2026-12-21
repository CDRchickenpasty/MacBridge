/*
 * ct_line.c — CTLine creation, UTF-8 decoding and bitmap text drawing
 * (agent F).
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Decode one UTF-8 scalar from s[i..]; invalid/truncated sequences consume
 * one byte and yield U+FFFD.  The caller passes a NUL-terminated string. */
static size_t utf8_next(const unsigned char *s, size_t i, uint32_t *out) {
    unsigned char c = s[i];
    if (c < 0x80) {
        *out = c;
        return 1;
    }
    size_t need;
    uint32_t cp;
    if ((c & 0xE0) == 0xC0) {
        need = 2;
        cp = (uint32_t)(c & 0x1F);
    } else if ((c & 0xF0) == 0xE0) {
        need = 3;
        cp = (uint32_t)(c & 0x0F);
    } else if ((c & 0xF8) == 0xF0) {
        need = 4;
        cp = (uint32_t)(c & 0x07);
    } else {
        *out = 0xFFFDu;
        return 1;
    }
    for (size_t k = 1; k < need; k++) {
        unsigned char cc = s[i + k];
        if (cc == 0 || (cc & 0xC0) != 0x80) {
            *out = 0xFFFDu;
            return 1;
        }
        cp = (cp << 6) | (uint32_t)(cc & 0x3F);
    }
    *out = cp;
    return need;
}

CTLineRef CTLineCreateWithString(CTFontRef font, const char *utf8) {
    if (!font || !utf8) return NULL;
    struct mb_ct_line *line = (struct mb_ct_line *)calloc(1, sizeof(*line));
    if (!line) return NULL;
    line->font = font;
    mb_ct_font_retain(font);
    size_t max = strlen(utf8);
    if (max == 0) return line;
    line->glyphs = (uint32_t *)malloc(max * sizeof(uint32_t));
    if (!line->glyphs) {
        CTFontRelease(font);
        free(line);
        return NULL;
    }
    size_t i = 0;
    size_t count = 0;
    const unsigned char *bytes = (const unsigned char *)utf8;
    while (bytes[i]) {
        uint32_t cp = 0;
        size_t adv = utf8_next(bytes, i, &cp);
        uint32_t gid = (cp >= 0x20 && cp <= 0x7E) ? cp - 0x20 + 1 : 0;
        line->glyphs[count++] = gid;
        i += adv;
    }
    line->count = count;
    return line;
}

void CTLineRelease(CTLineRef line) {
    if (!line) return;
    CTFontRelease(line->font);
    free(line->glyphs);
    free(line);
}

void CTLineDraw(CGContextRef ctx, CTLineRef line, const CGPoint *origin) {
    if (!ctx || !line || !line->font || !origin) return;
    double scale = (double)line->font->scale;
    double advance = 6.0 * scale;
    for (size_t i = 0; i < line->count; i++) {
        const uint8_t *glyph = mb_ct_glyph_bitmap(line->glyphs[i]);
        for (int col = 0; col < 5; col++) {
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; row++) {
                if (!(bits & (1u << row))) continue;
                CGRect cell;
                cell.origin.x = origin->x + (double)i * advance +
                                (double)col * scale;
                cell.origin.y = origin->y +
                                (double)(6 - row) * scale;
                cell.size.width = scale;
                cell.size.height = scale;
                CGContextFillRect(ctx, &cell);
            }
        }
    }
}

void CTLineGetTypographicBounds(CTLineRef line, CGFloat *ascent,
                                CGFloat *descent, CGFloat *leading,
                                CGFloat *width) {
    if (ascent) *ascent = 0.0;
    if (descent) *descent = 0.0;
    if (leading) *leading = 0.0;
    if (width) *width = 0.0;
    if (!line || !line->font) return;
    double scale = (double)line->font->scale;
    if (ascent) *ascent = 7.0 * scale;
    if (descent) *descent = 1.0 * scale;
    if (leading) *leading = 2.0 * scale;
    if (width) *width = (double)line->count * 6.0 * scale;
}
