/*
 * ct_attributed.c — minimal CFAttributedString-style attributed runs for
 * agent F Wave 3 (DF3.3 option a).  Strings are UTF-8 decoded into
 * Unicode scalar cells; each cell carries an optional font reference,
 * optional foreground color and a single-underline flag.  Locations and
 * lengths are scalar (code point) offsets, not UTF-16 units.
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

size_t mb_ct_utf8_next(const unsigned char *s, size_t i, uint32_t *out) {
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

CFAttributedStringRef mb_ct_attributed_create(const char *utf8) {
    if (!utf8) return NULL;
    size_t n = 0;
    size_t i = 0;
    const unsigned char *bytes = (const unsigned char *)utf8;
    while (bytes[i]) {
        uint32_t cp = 0;
        i += mb_ct_utf8_next(bytes, i, &cp);
        n++;
    }
    struct mb_ct_attributed *attr =
        (struct mb_ct_attributed *)calloc(1, sizeof(*attr));
    if (!attr) return NULL;
    attr->count = n;
    if (n > 0) {
        if (n > SIZE_MAX / sizeof(mb_ct_attr_cell_t)) {
            free(attr);
            return NULL;
        }
        attr->cells = (mb_ct_attr_cell_t *)calloc(n, sizeof(*attr->cells));
        attr->scalars = (uint32_t *)calloc(n, sizeof(*attr->scalars));
        if (!attr->cells || !attr->scalars) {
            free(attr->cells);
            free(attr->scalars);
            free(attr);
            return NULL;
        }
        size_t k = 0;
        i = 0;
        while (bytes[i] && k < n) {
            uint32_t cp = 0;
            i += mb_ct_utf8_next(bytes, i, &cp);
            attr->scalars[k++] = cp;
        }
    }
    return attr;
}

void mb_ct_attributed_release(CFAttributedStringRef attr) {
    if (!attr) return;
    if (attr->cells) {
        for (size_t i = 0; i < attr->count; i++)
            if (attr->cells[i].font) CTFontRelease(attr->cells[i].font);
        free(attr->cells);
    }
    free(attr->scalars);
    free(attr);
}

CFAttributedStringRef mb_ct_attributed_copy(CFAttributedStringRef attr) {
    if (!attr) return NULL;
    struct mb_ct_attributed *copy =
        (struct mb_ct_attributed *)calloc(1, sizeof(*copy));
    if (!copy) return NULL;
    copy->count = attr->count;
    if (attr->count > 0) {
        copy->cells = (mb_ct_attr_cell_t *)calloc(attr->count,
                                                   sizeof(*copy->cells));
        copy->scalars = (uint32_t *)calloc(attr->count,
                                            sizeof(*copy->scalars));
        if (!copy->cells || !copy->scalars) {
            free(copy->cells);
            free(copy->scalars);
            free(copy);
            return NULL;
        }
        for (size_t i = 0; i < attr->count; i++) {
            copy->cells[i] = attr->cells[i];
            if (copy->cells[i].font) mb_ct_font_retain(copy->cells[i].font);
            copy->scalars[i] = attr->scalars ? attr->scalars[i] : 0;
        }
    }
    return copy;
}

size_t mb_ct_attributed_length(CFAttributedStringRef attr) {
    return attr ? attr->count : 0;
}

static size_t clamp_range(CFAttributedStringRef attr, size_t location,
                          size_t length, size_t *end_out) {
    if (!attr || location >= attr->count) return 0;
    size_t end = location + length;
    if (end < location || end > attr->count) end = attr->count;
    if (end <= location) return 0;
    *end_out = end;
    return 1;
}

void mb_ct_attributed_set_font(CFAttributedStringRef attr, CTFontRef font,
                               size_t location, size_t length) {
    if (!attr || !font) return;
    size_t end = 0;
    if (!clamp_range(attr, location, length, &end)) return;
    for (size_t i = location; i < end; i++) {
        mb_ct_attr_cell_t *cell = &attr->cells[i];
        if (cell->font == font) continue;
        if (cell->font) CTFontRelease(cell->font);
        cell->font = font;
        mb_ct_font_retain(font);
    }
}

void mb_ct_attributed_set_color(CFAttributedStringRef attr, CGColorRef color,
                                size_t location, size_t length) {
    if (!attr || !color) return;
    size_t end = 0;
    if (!clamp_range(attr, location, length, &end)) return;
    for (size_t i = location; i < end; i++) {
        mb_ct_attr_cell_t *cell = &attr->cells[i];
        cell->has_color = 1;
        cell->color = color->rgba;
        mb_cg_clamp_color(&cell->color);
    }
}

void mb_ct_attributed_set_underline(CFAttributedStringRef attr,
                                    int underline, size_t location,
                                    size_t length) {
    if (!attr) return;
    size_t end = 0;
    if (!clamp_range(attr, location, length, &end)) return;
    int flag = underline ? 1 : 0;
    for (size_t i = location; i < end; i++)
        attr->cells[i].underline = flag;
}
