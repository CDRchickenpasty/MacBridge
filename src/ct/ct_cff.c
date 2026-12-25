/*
 * ct_cff.c — own CFF ('CFF ') parser and Type 2 charstring interpreter
 * for agent F Wave 4 (DF4.1 option a).
 *
 * Reads CFF 1.x tables from OpenType ('OTTO') fonts: Header, Name/Top
 * DICT/String/Global Subr INDEX, CharStrings INDEX, Private DICT with
 * local Subrs, and FDArray/FDSelect for CID-keyed fonts.  Type 2
 * charstrings are interpreted to line + cubic Bezier contours in font
 * units (charstring space is mapped through FontMatrix * unitsPerEm).
 * seac (4-argument endchar) and unknown operators fail explicitly; no
 * external font library is used.
 */
#define MB_CT_IMPL 1
#include "../mb_ct.h"

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CFF_MAX_GLYPHS 65536u
#define CFF_MAX_STACK 96
#define CFF_MAX_CALLS 10
#define CFF_MAX_CONTOURS 1024
#define CFF_MAX_SEGS 16384
#define CFF_MAX_FDS 256
#define CFF_MAX_STEMS 96
#define CFF_MAX_INSTR 1000000
#define CFF_TRANS_SIZE 32

static void cff_err(char *err, size_t errlen, const char *msg) {
    if (!err || errlen == 0) return;
    size_t i = 0;
    while (msg && msg[i] && i + 1 < errlen) {
        err[i] = msg[i];
        i++;
    }
    err[i] = '\0';
}

/* ---------------------------------------------------------------- byte reads */

static int cff_rd_u8(const uint8_t *d, size_t len, size_t off, uint32_t *out) {
    if (!d || off >= len) return 0;
    *out = d[off];
    return 1;
}

static int cff_rd_u16(const uint8_t *d, size_t len, size_t off,
                      uint32_t *out) {
    if (!d || off > len || len - off < 2) return 0;
    *out = ((uint32_t)d[off] << 8) | (uint32_t)d[off + 1];
    return 1;
}

/* ---------------------------------------------------------------- CFF INDEX */

typedef struct {
    uint32_t count;
    uint32_t off_size;
    const uint8_t *offsets;   /* count + 1 entries, off_size bytes each */
    const uint8_t *items;
    size_t items_len;
} cff_index_t;

static uint32_t index_off(const cff_index_t *idx, uint32_t i) {
    const uint8_t *p = idx->offsets + (size_t)i * idx->off_size;
    uint32_t v = 0;
    for (uint32_t k = 0; k < idx->off_size; k++) v = (v << 8) | p[k];
    return v;
}

static int index_parse(const uint8_t *data, size_t len, size_t off,
                       cff_index_t *idx, size_t *next_off, const char *what,
                       char *err, size_t errlen) {
    char msg[96];
    memset(idx, 0, sizeof(*idx));
    uint32_t count = 0;
    if (!cff_rd_u16(data, len, off, &count)) {
        snprintf(msg, sizeof(msg), "truncated CFF %s INDEX", what);
        cff_err(err, errlen, msg);
        return 0;
    }
    size_t pos = off + 2;
    if (count == 0) {
        *next_off = pos;
        return 1;
    }
    if (count > CFF_MAX_GLYPHS) {
        snprintf(msg, sizeof(msg), "CFF %s INDEX count too large", what);
        cff_err(err, errlen, msg);
        return 0;
    }
    uint32_t off_size = 0;
    if (!cff_rd_u8(data, len, pos, &off_size) || off_size < 1 ||
        off_size > 4) {
        snprintf(msg, sizeof(msg), "bad CFF %s INDEX offSize", what);
        cff_err(err, errlen, msg);
        return 0;
    }
    pos++;
    size_t n_off = (size_t)count + 1;
    if (n_off > SIZE_MAX / (size_t)off_size) {
        snprintf(msg, sizeof(msg), "bad CFF %s INDEX offsets", what);
        cff_err(err, errlen, msg);
        return 0;
    }
    size_t off_bytes = n_off * (size_t)off_size;
    if (pos > len || len - pos < off_bytes) {
        snprintf(msg, sizeof(msg), "truncated CFF %s INDEX offsets", what);
        cff_err(err, errlen, msg);
        return 0;
    }
    idx->count = count;
    idx->off_size = off_size;
    idx->offsets = data + pos;
    pos += off_bytes;
    uint32_t prev = index_off(idx, 0);
    if (prev != 1) {
        snprintf(msg, sizeof(msg), "bad CFF %s INDEX first offset", what);
        cff_err(err, errlen, msg);
        return 0;
    }
    for (uint32_t i = 1; i <= count; i++) {
        uint32_t cur = index_off(idx, i);
        if (cur < prev) {
            snprintf(msg, sizeof(msg), "bad CFF %s INDEX offsets", what);
            cff_err(err, errlen, msg);
            return 0;
        }
        prev = cur;
    }
    size_t data_len = (size_t)prev - 1;
    if (pos > len || len - pos < data_len) {
        snprintf(msg, sizeof(msg), "truncated CFF %s INDEX data", what);
        cff_err(err, errlen, msg);
        return 0;
    }
    idx->items = data + pos;
    idx->items_len = data_len;
    *next_off = pos + data_len;
    return 1;
}

static int index_get(const cff_index_t *idx, uint32_t i, const uint8_t **ptr,
                     size_t *out_len) {
    if (!idx || !ptr || !out_len || i >= idx->count) return 0;
    uint32_t a = index_off(idx, i);
    uint32_t b = index_off(idx, i + 1);
    if (a < 1 || b < a) return 0;
    size_t start = (size_t)a - 1;
    size_t end = (size_t)b - 1;
    if (start > idx->items_len || end > idx->items_len) return 0;
    *ptr = idx->items + start;
    *out_len = end - start;
    return 1;
}

/* ---------------------------------------------------------------- DICT */

typedef struct {
    int has_charstrings;
    double charstrings_off;
    int has_private;
    double private_size;
    double private_off;
    int has_subrs;
    double subrs_rel;
    int has_fdarray;
    double fdarray_off;
    int has_fdselect;
    double fdselect_off;
    int has_ros;
    int has_fm;
    double fm[6];
} cff_dict_info_t;

/* Real number (DICT number 30) using nibble encoding. */
static int dict_real(const uint8_t *d, size_t len, size_t *pos, double *out) {
    double mant = 0.0;
    int in_frac = 0;
    int frac_digits = 0;
    int in_exp = 0;
    int exp_neg = 0;
    int exp_val = 0;
    int neg = 0;
    int seen = 0;
    int done = 0;
    size_t p = *pos;
    while (!done) {
        uint32_t byte = 0;
        if (!cff_rd_u8(d, len, p, &byte)) return 0;
        p++;
        for (int half = 0; half < 2 && !done; half++) {
            uint32_t nib = (half == 0) ? (byte >> 4) : (byte & 0x0Fu);
            if (nib == 0x0Fu) {
                done = 1;
            } else if (nib <= 9) {
                seen = 1;
                if (in_exp) {
                    if (exp_val < 1000) exp_val = exp_val * 10 + (int)nib;
                } else {
                    mant = mant * 10.0 + (double)nib;
                    if (in_frac) frac_digits++;
                }
            } else if (nib == 0x0Au) {
                if (in_exp || in_frac) return 0;
                in_frac = 1;
            } else if (nib == 0x0Bu) {
                if (in_exp) return 0;
                in_exp = 1;
            } else if (nib == 0x0Cu) {
                if (in_exp) return 0;
                in_exp = 1;
                exp_neg = 1;
            } else if (nib == 0x0Eu) {
                if (seen || in_exp || in_frac || neg) return 0;
                neg = 1;
            } else {
                return 0; /* 0xD is reserved */
            }
        }
    }
    if (!seen) return 0;
    *pos = p;
    if (neg) mant = -mant;
    while (frac_digits > 0) {
        mant /= 10.0;
        frac_digits--;
    }
    if (in_exp) {
        int e = exp_val;
        while (e > 0) {
            mant = exp_neg ? mant / 10.0 : mant * 10.0;
            e--;
        }
    }
    if (!isfinite(mant)) return 0;
    *out = mant;
    return 1;
}

static int dict_parse(const uint8_t *d, size_t len, cff_dict_info_t *info,
                      const char *which, char *err, size_t errlen) {
    double st[48];
    size_t n = 0;
    size_t pos = 0;
    char msg[128];
    memset(info, 0, sizeof(*info));
    while (pos < len) {
        uint32_t b = d[pos];
        if (b <= 21 || b == 12) {
            uint32_t op = b;
            pos++;
            if (b == 12) {
                uint32_t b2 = 0;
                if (!cff_rd_u8(d, len, pos, &b2)) {
                    snprintf(msg, sizeof(msg), "malformed CFF %s", which);
                    cff_err(err, errlen, msg);
                    return 0;
                }
                pos++;
                op = 0x0C00u | b2;
            }
            int ok = 1;
            switch (op) {
            case 17:
                if (n == 1) {
                    info->has_charstrings = 1;
                    info->charstrings_off = st[0];
                } else {
                    ok = 0;
                }
                break;
            case 18:
                if (n == 2) {
                    info->has_private = 1;
                    info->private_size = st[0];
                    info->private_off = st[1];
                } else {
                    ok = 0;
                }
                break;
            case 19:
                if (n == 1) {
                    info->has_subrs = 1;
                    info->subrs_rel = st[0];
                } else {
                    ok = 0;
                }
                break;
            case 0x0C07u: /* FontMatrix */
                if (n == 6) {
                    info->has_fm = 1;
                    for (int i = 0; i < 6; i++) info->fm[i] = st[i];
                } else {
                    ok = 0;
                }
                break;
            case 0x0C1Eu: /* ROS */
                if (n == 3) info->has_ros = 1;
                else ok = 0;
                break;
            case 0x0C24u: /* FDArray */
                if (n == 1) {
                    info->has_fdarray = 1;
                    info->fdarray_off = st[0];
                } else {
                    ok = 0;
                }
                break;
            case 0x0C25u: /* FDSelect */
                if (n == 1) {
                    info->has_fdselect = 1;
                    info->fdselect_off = st[0];
                } else {
                    ok = 0;
                }
                break;
            default:
                break;
            }
            if (!ok) {
                snprintf(msg, sizeof(msg),
                         "malformed CFF %s (bad operand count)", which);
                cff_err(err, errlen, msg);
                return 0;
            }
            n = 0;
        } else if (b == 28 || b == 29 || b == 30 || b >= 32) {
            double v = 0.0;
            if (b == 28) {
                uint32_t hi = 0, lo = 0;
                if (!cff_rd_u8(d, len, pos + 1, &hi) ||
                    !cff_rd_u8(d, len, pos + 2, &lo)) {
                    snprintf(msg, sizeof(msg), "malformed CFF %s", which);
                    cff_err(err, errlen, msg);
                    return 0;
                }
                int16_t sv = (int16_t)((hi << 8) | lo);
                v = (double)sv;
                pos += 3;
            } else if (b == 29) {
                uint32_t raw = 0;
                for (size_t k = 1; k <= 4; k++) {
                    uint32_t x = 0;
                    if (!cff_rd_u8(d, len, pos + k, &x)) {
                        snprintf(msg, sizeof(msg), "malformed CFF %s", which);
                        cff_err(err, errlen, msg);
                        return 0;
                    }
                    raw = (raw << 8) | x;
                }
                v = (double)(int32_t)raw;
                pos += 5;
            } else if (b == 30) {
                pos++;
                if (!dict_real(d, len, &pos, &v)) {
                    snprintf(msg, sizeof(msg),
                             "malformed CFF %s (bad real number)", which);
                    cff_err(err, errlen, msg);
                    return 0;
                }
            } else if (b == 255) {
                snprintf(msg, sizeof(msg), "malformed CFF %s", which);
                cff_err(err, errlen, msg);
                return 0;
            } else if (b <= 246) {
                v = (double)((int32_t)b - 139);
                pos++;
            } else if (b <= 250) {
                uint32_t b2 = 0;
                if (!cff_rd_u8(d, len, pos + 1, &b2)) {
                    snprintf(msg, sizeof(msg), "malformed CFF %s", which);
                    cff_err(err, errlen, msg);
                    return 0;
                }
                v = (double)((int32_t)(b - 247) * 256 + (int32_t)b2 + 108);
                pos += 2;
            } else {
                uint32_t b2 = 0;
                if (!cff_rd_u8(d, len, pos + 1, &b2)) {
                    snprintf(msg, sizeof(msg), "malformed CFF %s", which);
                    cff_err(err, errlen, msg);
                    return 0;
                }
                v = (double)(-((int32_t)(b - 251) * 256 + (int32_t)b2 + 108));
                pos += 2;
            }
            if (n >= sizeof(st) / sizeof(st[0])) {
                snprintf(msg, sizeof(msg),
                         "malformed CFF %s (too many operands)", which);
                cff_err(err, errlen, msg);
                return 0;
            }
            st[n++] = v;
        } else {
            snprintf(msg, sizeof(msg), "malformed CFF %s", which);
            cff_err(err, errlen, msg);
            return 0;
        }
    }
    if (n != 0) {
        snprintf(msg, sizeof(msg), "malformed CFF %s (trailing operands)",
                 which);
        cff_err(err, errlen, msg);
        return 0;
    }
    return 1;
}

static int dict_off(double v, size_t limit, size_t *out) {
    if (!isfinite(v) || v < 0.0) return 0;
    if (v > (double)limit) return 0;
    double t = floor(v);
    if (t != v) return 0;
    *out = (size_t)t;
    return 1;
}

/* ---------------------------------------------------------------- CFF object */

struct mb_ct_cff {
    uint8_t *data;
    size_t len;
    uint32_t num_glyphs;
    uint32_t upem;
    cff_index_t charstrings;
    cff_index_t gsubrs;
    cff_index_t lsubrs;
    int has_lsubrs;
    cff_index_t *fd_lsubrs;
    int *fd_has_lsubrs;
    uint8_t *fd_select;
    uint32_t fd_count;
    int cid;
    double top_fm[6];
    double *fd_fm;
    uint8_t *fd_has_fm;
};

static int fm_valid(const double *fm) {
    for (int i = 0; i < 6; i++) {
        if (!isfinite(fm[i])) return 0;
    }
    return 1;
}

static int parse_private(const uint8_t *d, size_t len, size_t poff,
                         size_t psize, cff_index_t *lsubrs, int *has_lsubrs,
                         const char *which, char *err, size_t errlen) {
    cff_dict_info_t pi;
    char msg[128];
    *has_lsubrs = 0;
    if (!dict_parse(d + poff, psize, &pi, which, err, errlen)) return 0;
    if (pi.has_subrs) {
        size_t rel = 0;
        if (!dict_off(pi.subrs_rel, len, &rel) || rel > len - poff) {
            snprintf(msg, sizeof(msg), "bad CFF %s Subrs offset", which);
            cff_err(err, errlen, msg);
            return 0;
        }
        size_t next = 0;
        if (!index_parse(d, len, poff + rel, lsubrs, &next, "Local Subr", err,
                         errlen))
            return 0;
        *has_lsubrs = 1;
    }
    return 1;
}

static uint32_t cff_fd_index(const struct mb_ct_cff *cff, uint32_t gid) {
    if (!cff || !cff->cid || !cff->fd_select || gid >= cff->num_glyphs)
        return 0;
    return cff->fd_select[gid];
}

void mb_ct_cff_release(struct mb_ct_cff *cff) {
    if (!cff) return;
    free(cff->fd_lsubrs);
    free(cff->fd_has_lsubrs);
    free(cff->fd_fm);
    free(cff->fd_has_fm);
    free(cff->fd_select);
    free(cff->data);
    free(cff);
}

struct mb_ct_cff *mb_ct_cff_parse(const uint8_t *data, size_t len,
                                  uint32_t num_glyphs, uint32_t upem,
                                  char *err, size_t errlen) {
    char msg[128];
    if (err && errlen) err[0] = '\0';
    if (!data || len < 4) {
        cff_err(err, errlen, "CFF data too short");
        return NULL;
    }
    if (data[0] != 1) {
        cff_err(err, errlen, "unsupported CFF major version (only CFF 1)");
        return NULL;
    }
    size_t hdr = data[2];
    if (hdr < 4 || hdr > len) {
        cff_err(err, errlen, "bad CFF header size");
        return NULL;
    }
    if (data[3] > 4) {
        cff_err(err, errlen, "bad CFF header offSize");
        return NULL;
    }
    struct mb_ct_cff *cff =
        (struct mb_ct_cff *)calloc(1, sizeof(*cff));
    if (!cff) {
        cff_err(err, errlen, "out of memory");
        return NULL;
    }
    cff->data = (uint8_t *)malloc(len);
    if (!cff->data) {
        cff_err(err, errlen, "out of memory");
        mb_ct_cff_release(cff);
        return NULL;
    }
    memcpy(cff->data, data, len);
    cff->len = len;
    const uint8_t *d = cff->data;

    size_t pos = hdr;
    cff_index_t name_idx;
    if (!index_parse(d, len, pos, &name_idx, &pos, "Name", err, errlen))
        goto fail;
    if (name_idx.count != 1) {
        cff_err(err, errlen, "CFF Name INDEX must contain one name");
        goto fail;
    }
    cff_index_t top_idx;
    if (!index_parse(d, len, pos, &top_idx, &pos, "Top DICT", err, errlen))
        goto fail;
    if (top_idx.count != 1) {
        cff_err(err, errlen, "CFF Top DICT INDEX must contain one entry");
        goto fail;
    }
    cff_index_t str_idx;
    if (!index_parse(d, len, pos, &str_idx, &pos, "String", err, errlen))
        goto fail;
    if (!index_parse(d, len, pos, &cff->gsubrs, &pos, "Global Subr", err,
                     errlen))
        goto fail;

    const uint8_t *top = NULL;
    size_t top_len = 0;
    if (!index_get(&top_idx, 0, &top, &top_len)) {
        cff_err(err, errlen, "bad CFF Top DICT entry");
        goto fail;
    }
    cff_dict_info_t ti;
    if (!dict_parse(top, top_len, &ti, "Top DICT", err, errlen)) goto fail;
    if (!ti.has_charstrings) {
        cff_err(err, errlen, "CFF Top DICT has no CharStrings");
        goto fail;
    }
    size_t cs_off = 0;
    if (!dict_off(ti.charstrings_off, len, &cs_off)) {
        cff_err(err, errlen, "bad CFF CharStrings offset");
        goto fail;
    }
    size_t cs_next = 0;
    if (!index_parse(d, len, cs_off, &cff->charstrings, &cs_next,
                     "CharStrings", err, errlen))
        goto fail;
    if (cff->charstrings.count == 0) {
        cff_err(err, errlen, "CFF CharStrings INDEX is empty");
        goto fail;
    }
    if (num_glyphs != 0 && cff->charstrings.count != num_glyphs) {
        snprintf(msg, sizeof(msg),
                 "CFF glyph count mismatch (CharStrings %u, maxp %u)",
                 (unsigned)cff->charstrings.count, (unsigned)num_glyphs);
        cff_err(err, errlen, msg);
        goto fail;
    }
    cff->num_glyphs = cff->charstrings.count;
    cff->upem = upem ? upem : 1000u;
    cff->top_fm[0] = 0.001;
    cff->top_fm[1] = 0.0;
    cff->top_fm[2] = 0.0;
    cff->top_fm[3] = 0.001;
    cff->top_fm[4] = 0.0;
    cff->top_fm[5] = 0.0;
    if (ti.has_fm) {
        if (!fm_valid(ti.fm)) {
            cff_err(err, errlen, "bad CFF FontMatrix");
            goto fail;
        }
        for (int i = 0; i < 6; i++) cff->top_fm[i] = ti.fm[i];
    }
    if (ti.has_private) {
        size_t psize = 0, poff = 0;
        if (!dict_off(ti.private_size, len, &psize) ||
            !dict_off(ti.private_off, len, &poff) || psize > len - poff) {
            cff_err(err, errlen, "bad CFF Private DICT range");
            goto fail;
        }
        if (!parse_private(d, len, poff, psize, &cff->lsubrs,
                           &cff->has_lsubrs, "Private DICT", err, errlen))
            goto fail;
    }

    if (ti.has_ros) {
        if (!ti.has_fdarray || !ti.has_fdselect) {
            cff_err(err, errlen, "CID-keyed CFF missing FDArray/FDSelect");
            goto fail;
        }
        size_t fa_off = 0;
        if (!dict_off(ti.fdarray_off, len, &fa_off)) {
            cff_err(err, errlen, "bad CFF FDArray offset");
            goto fail;
        }
        cff_index_t fa;
        size_t fa_next = 0;
        if (!index_parse(d, len, fa_off, &fa, &fa_next, "FDArray", err,
                         errlen))
            goto fail;
        if (fa.count == 0 || fa.count > CFF_MAX_FDS) {
            cff_err(err, errlen, "bad CFF FDArray count");
            goto fail;
        }
        cff->fd_count = fa.count;
        cff->fd_lsubrs =
            (cff_index_t *)calloc(fa.count, sizeof(cff_index_t));
        cff->fd_has_lsubrs = (int *)calloc(fa.count, sizeof(int));
        cff->fd_fm = (double *)calloc((size_t)fa.count * 6, sizeof(double));
        cff->fd_has_fm = (uint8_t *)calloc(fa.count, 1);
        if (!cff->fd_lsubrs || !cff->fd_has_lsubrs || !cff->fd_fm ||
            !cff->fd_has_fm) {
            cff_err(err, errlen, "out of memory");
            goto fail;
        }
        for (uint32_t i = 0; i < fa.count; i++) {
            const uint8_t *fdict = NULL;
            size_t fdlen = 0;
            if (!index_get(&fa, i, &fdict, &fdlen)) {
                cff_err(err, errlen, "bad CFF Font DICT entry");
                goto fail;
            }
            cff_dict_info_t fi;
            if (!dict_parse(fdict, fdlen, &fi, "Font DICT", err, errlen))
                goto fail;
            if (fi.has_fm) {
                if (!fm_valid(fi.fm)) {
                    cff_err(err, errlen, "bad CFF Font DICT FontMatrix");
                    goto fail;
                }
                for (int k = 0; k < 6; k++)
                    cff->fd_fm[(size_t)i * 6 + k] = fi.fm[k];
                cff->fd_has_fm[i] = 1;
            }
            if (fi.has_private) {
                size_t psize = 0, poff = 0;
                if (!dict_off(fi.private_size, len, &psize) ||
                    !dict_off(fi.private_off, len, &poff) ||
                    psize > len - poff) {
                    cff_err(err, errlen, "bad CFF Font DICT Private range");
                    goto fail;
                }
                if (!parse_private(d, len, poff, psize, &cff->fd_lsubrs[i],
                                   &cff->fd_has_lsubrs[i],
                                   "Font DICT Private", err, errlen))
                    goto fail;
            }
        }
        size_t fs_off = 0;
        if (!dict_off(ti.fdselect_off, len, &fs_off) || fs_off >= len) {
            cff_err(err, errlen, "bad CFF FDSelect offset");
            goto fail;
        }
        cff->fd_select = (uint8_t *)calloc(cff->num_glyphs, 1);
        if (!cff->fd_select) {
            cff_err(err, errlen, "out of memory");
            goto fail;
        }
        uint32_t fmt = d[fs_off];
        size_t fpos = fs_off + 1;
        if (fmt == 0) {
            if ((size_t)cff->num_glyphs > len - fpos) {
                cff_err(err, errlen, "truncated CFF FDSelect");
                goto fail;
            }
            for (uint32_t g = 0; g < cff->num_glyphs; g++) {
                uint32_t fd = d[fpos + g];
                if (fd >= cff->fd_count) {
                    cff_err(err, errlen, "bad CFF FDSelect index");
                    goto fail;
                }
                cff->fd_select[g] = (uint8_t)fd;
            }
        } else if (fmt == 3) {
            uint32_t nranges = 0;
            if (!cff_rd_u16(d, len, fpos, &nranges) || nranges == 0) {
                cff_err(err, errlen, "bad CFF FDSelect ranges");
                goto fail;
            }
            fpos += 2;
            size_t nbytes = (size_t)nranges * 3;
            if (nbytes / 3 != (size_t)nranges || fpos > len ||
                len - fpos < nbytes + 2) {
                cff_err(err, errlen, "truncated CFF FDSelect ranges");
                goto fail;
            }
            for (uint32_t i = 0; i < nranges; i++) {
                size_t rp = fpos + (size_t)i * 3;
                uint32_t first = 0;
                uint32_t next_first = 0;
                if (!cff_rd_u16(d, len, rp, &first)) {
                    cff_err(err, errlen, "bad CFF FDSelect range");
                    goto fail;
                }
                uint32_t fd = d[rp + 2];
                if (fd >= cff->fd_count) {
                    cff_err(err, errlen, "bad CFF FDSelect index");
                    goto fail;
                }
                if (i + 1 < nranges) {
                    if (!cff_rd_u16(d, len, rp + 3, &next_first)) {
                        cff_err(err, errlen, "bad CFF FDSelect range");
                        goto fail;
                    }
                } else if (!cff_rd_u16(d, len, rp + 3, &next_first)) {
                    cff_err(err, errlen, "bad CFF FDSelect sentinel");
                    goto fail;
                }
                if (next_first < first) {
                    cff_err(err, errlen, "bad CFF FDSelect range order");
                    goto fail;
                }
                for (uint32_t g = first;
                     g < next_first && g < cff->num_glyphs; g++)
                    cff->fd_select[g] = (uint8_t)fd;
            }
        } else {
            cff_err(err, errlen, "unsupported CFF FDSelect format");
            goto fail;
        }
        cff->cid = 1;
    }
    return cff;

fail:
    mb_ct_cff_release(cff);
    return NULL;
}

uint32_t mb_ct_cff_num_glyphs(struct mb_ct_cff *cff) {
    return cff ? cff->num_glyphs : 0;
}

/* ---------------------------------------------------------------- Type 2 interpreter */

typedef struct {
    const uint8_t *code;
    size_t len;
    size_t pos;
} cff_prog_t;

typedef struct {
    struct mb_ct_cff *cff;
    uint32_t gid;
    double stack[CFF_MAX_STACK];
    size_t sp;
    double trans[CFF_TRANS_SIZE];
    cff_prog_t calls[CFF_MAX_CALLS + 1];
    int depth;
    mb_tt_outline_t *out;
    mb_tt_contour_t cur;
    int open;
    double x;
    double y;
    int stems;
    int segs;
    int done;
    int error;
    uint32_t rng;
    const char *msg;
    char msgbuf[96];
} cff_interp_t;

static void interp_fail(cff_interp_t *it, const char *msg) {
    if (!it) return;
    it->error = 1;
    if (!it->msg) it->msg = msg;
}

static void interp_failf(cff_interp_t *it, const char *fmt, ...) {
    if (!it || it->error) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(it->msgbuf, sizeof(it->msgbuf), fmt, ap);
    va_end(ap);
    it->error = 1;
    it->msg = it->msgbuf;
}

static int double_to_int(double v, int32_t *out) {
    if (!isfinite(v) || v < -2147483648.0 || v > 2147483647.0) return 0;
    *out = (int32_t)trunc(v);
    return 1;
}

static int interp_flush(cff_interp_t *it) {
    if (!it->open) return 1;
    it->open = 0;
    mb_tt_contour_t *c = &it->cur;
    if (c->count == 0) {
        free(c->segs);
        memset(c, 0, sizeof(*c));
        return 1;
    }
    mb_tt_outline_t *out = it->out;
    if (out->count >= CFF_MAX_CONTOURS) {
        interp_fail(it, "CFF charstring has too many contours");
        return 0;
    }
    if (out->count == out->cap) {
        size_t ncap = out->cap ? out->cap * 2 : 8;
        if (ncap > SIZE_MAX / sizeof(mb_tt_contour_t)) {
            interp_fail(it, "CFF charstring is too large");
            return 0;
        }
        mb_tt_contour_t *nc = (mb_tt_contour_t *)realloc(
            out->contours, ncap * sizeof(*nc));
        if (!nc) {
            interp_fail(it, "out of memory");
            return 0;
        }
        out->contours = nc;
        out->cap = ncap;
    }
    out->contours[out->count++] = *c;
    memset(c, 0, sizeof(*c));
    return 1;
}

static int interp_move_to(cff_interp_t *it, double x, double y) {
    if (!isfinite(x) || !isfinite(y)) {
        interp_fail(it, "CFF charstring coordinate overflow");
        return 0;
    }
    if (!interp_flush(it)) return 0;
    it->cur.start_x = x;
    it->cur.start_y = y;
    it->open = 1;
    it->x = x;
    it->y = y;
    return 1;
}

static int interp_seg(cff_interp_t *it, int curve, double c1x, double c1y,
                      double c2x, double c2y, double ex, double ey) {
    if (!it->open) {
        it->cur.start_x = it->x;
        it->cur.start_y = it->y;
        it->open = 1;
    }
    if (it->segs >= CFF_MAX_SEGS) {
        interp_fail(it, "CFF charstring has too many segments");
        return 0;
    }
    mb_tt_contour_t *c = &it->cur;
    if (c->count == c->cap) {
        size_t ncap = c->cap ? c->cap * 2 : 16;
        if (ncap > SIZE_MAX / sizeof(mb_tt_seg_t)) {
            interp_fail(it, "CFF charstring is too large");
            return 0;
        }
        mb_tt_seg_t *ns = (mb_tt_seg_t *)realloc(c->segs,
                                                 ncap * sizeof(*ns));
        if (!ns) {
            interp_fail(it, "out of memory");
            return 0;
        }
        c->segs = ns;
        c->cap = ncap;
    }
    mb_tt_seg_t *s = &c->segs[c->count++];
    memset(s, 0, sizeof(*s));
    s->curve = curve;
    s->ctrl_x = c1x;
    s->ctrl_y = c1y;
    s->ctrl2_x = c2x;
    s->ctrl2_y = c2y;
    s->x = ex;
    s->y = ey;
    it->segs++;
    it->x = ex;
    it->y = ey;
    return 1;
}

static int interp_line_to(cff_interp_t *it, double x, double y) {
    if (!isfinite(x) || !isfinite(y)) {
        interp_fail(it, "CFF charstring coordinate overflow");
        return 0;
    }
    return interp_seg(it, 0, 0.0, 0.0, 0.0, 0.0, x, y);
}

static int interp_cubic_to(cff_interp_t *it, double c1x, double c1y,
                           double c2x, double c2y, double x, double y) {
    if (!isfinite(c1x) || !isfinite(c1y) || !isfinite(c2x) ||
        !isfinite(c2y) || !isfinite(x) || !isfinite(y)) {
        interp_fail(it, "CFF charstring coordinate overflow");
        return 0;
    }
    return interp_seg(it, 2, c1x, c1y, c2x, c2y, x, y);
}

static int st_push(cff_interp_t *it, double v) {
    if (!isfinite(v)) {
        interp_fail(it, "CFF charstring arithmetic overflow");
        return 0;
    }
    if (it->sp >= CFF_MAX_STACK) {
        interp_fail(it, "CFF charstring stack overflow");
        return 0;
    }
    it->stack[it->sp++] = v;
    return 1;
}

static int st_need(cff_interp_t *it, size_t n) {
    if (it->sp < n) {
        interp_fail(it, "CFF charstring stack underflow");
        return 0;
    }
    return 1;
}

static int interp_stems(cff_interp_t *it) {
    size_t n = it->sp;
    size_t first = (n & 1) ? 1 : 0;
    size_t add = (n - first) / 2;
    if (add > CFF_MAX_STEMS ||
        (size_t)it->stems + add > CFF_MAX_STEMS) {
        interp_fail(it, "CFF charstring has too many stem hints");
        return 0;
    }
    it->stems += (int)add;
    it->sp = 0;
    return 1;
}

static int32_t subr_bias(uint32_t count) {
    if (count < 1240) return 107;
    if (count < 33900) return 1131;
    return 32768;
}

static int interp_call(cff_interp_t *it, int global) {
    if (!st_need(it, 1)) return 0;
    double dv = it->stack[--it->sp];
    int32_t idx = 0;
    if (!double_to_int(dv, &idx)) {
        interp_fail(it, "CFF charstring bad subroutine index");
        return 0;
    }
    const cff_index_t *set = NULL;
    if (global) {
        set = &it->cff->gsubrs;
    } else if (it->cff->cid) {
        uint32_t fd = cff_fd_index(it->cff, it->gid);
        if (fd < it->cff->fd_count && it->cff->fd_has_lsubrs[fd])
            set = &it->cff->fd_lsubrs[fd];
    } else if (it->cff->has_lsubrs) {
        set = &it->cff->lsubrs;
    }
    if (!set || set->count == 0) {
        interp_fail(it, global ? "CFF callgsubr without global subrs"
                                : "CFF callsubr without local subrs");
        return 0;
    }
    int64_t real = (int64_t)idx + (int64_t)subr_bias(set->count);
    if (real < 0 || real >= (int64_t)set->count) {
        interp_fail(it, "CFF subroutine index out of range");
        return 0;
    }
    if (it->depth >= CFF_MAX_CALLS) {
        interp_fail(it, "CFF subroutine nesting too deep");
        return 0;
    }
    const uint8_t *code = NULL;
    size_t clen = 0;
    if (!index_get(set, (uint32_t)real, &code, &clen)) {
        interp_fail(it, "bad CFF subroutine entry");
        return 0;
    }
    it->depth++;
    it->calls[it->depth].code = code;
    it->calls[it->depth].len = clen;
    it->calls[it->depth].pos = 0;
    return 1;
}

static int interp_hflex(cff_interp_t *it) {
    if (it->sp != 7) {
        interp_fail(it, "bad CFF hflex operands");
        return 0;
    }
    double dx1 = it->stack[0], dx2 = it->stack[1], dy2 = it->stack[2];
    double dx3 = it->stack[3], dx4 = it->stack[4], dx5 = it->stack[5];
    double dx6 = it->stack[6];
    double sy = it->y;
    double x = it->x, y = it->y;
    double p1x = x + dx1, p1y = y;
    double p2x = p1x + dx2, p2y = y + dy2;
    double p3x = p2x + dx3, p3y = p2y;
    if (!interp_cubic_to(it, p1x, p1y, p2x, p2y, p3x, p3y)) return 0;
    x = it->x;
    {
        double p4x = x + dx4, p4y = y + dy2;
        double p5x = p4x + dx5, p5y = sy;
        double p6x = p5x + dx6, p6y = sy;
        if (!interp_cubic_to(it, p4x, p4y, p5x, p5y, p6x, p6y)) return 0;
    }
    it->sp = 0;
    return 1;
}

static int interp_hflex1(cff_interp_t *it) {
    if (it->sp != 9) {
        interp_fail(it, "bad CFF hflex1 operands");
        return 0;
    }
    double dx1 = it->stack[0], dy1 = it->stack[1], dx2 = it->stack[2];
    double dy2 = it->stack[3], dx3 = it->stack[4], dx4 = it->stack[5];
    double dx5 = it->stack[6], dy5 = it->stack[7], dx6 = it->stack[8];
    double x = it->x, y = it->y;
    double p1x = x + dx1, p1y = y + dy1;
    double p2x = p1x + dx2, p2y = p1y + dy2;
    double p3x = p2x + dx3, p3y = p2y;
    if (!interp_cubic_to(it, p1x, p1y, p2x, p2y, p3x, p3y)) return 0;
    {
        double p4x = p3x + dx4, p4y = p3y;
        double p5x = p4x + dx5, p5y = p4y + dy5;
        double p6x = p5x + dx6, p6y = p5y;
        if (!interp_cubic_to(it, p4x, p4y, p5x, p5y, p6x, p6y)) return 0;
    }
    it->sp = 0;
    return 1;
}

static int interp_flex(cff_interp_t *it) {
    if (it->sp != 13) {
        interp_fail(it, "bad CFF flex operands");
        return 0;
    }
    double x = it->x, y = it->y;
    double p1x = x + it->stack[0], p1y = y + it->stack[1];
    double p2x = p1x + it->stack[2], p2y = p1y + it->stack[3];
    double p3x = p2x + it->stack[4], p3y = p2y + it->stack[5];
    if (!interp_cubic_to(it, p1x, p1y, p2x, p2y, p3x, p3y)) return 0;
    {
        double p4x = p3x + it->stack[6], p4y = p3y + it->stack[7];
        double p5x = p4x + it->stack[8], p5y = p4y + it->stack[9];
        double p6x = p5x + it->stack[10], p6y = p5y + it->stack[11];
        if (!interp_cubic_to(it, p4x, p4y, p5x, p5y, p6x, p6y)) return 0;
    }
    it->sp = 0;
    return 1;
}

static int interp_flex1(cff_interp_t *it) {
    if (it->sp != 11) {
        interp_fail(it, "bad CFF flex1 operands");
        return 0;
    }
    double sx = it->x, sy = it->y;
    double p1x = sx + it->stack[0], p1y = sy + it->stack[1];
    double p2x = p1x + it->stack[2], p2y = p1y + it->stack[3];
    double p3x = p2x + it->stack[4], p3y = p2y + it->stack[5];
    if (!interp_cubic_to(it, p1x, p1y, p2x, p2y, p3x, p3y)) return 0;
    double p4x = p3x + it->stack[6], p4y = p3y + it->stack[7];
    double p5x = p4x + it->stack[8], p5y = p4y + it->stack[9];
    double last = it->stack[10];
    double p6x, p6y;
    if (fabs(p5x - sx) > fabs(p5y - sy)) {
        p6x = p5x + last;
        p6y = sy;
    } else {
        p6x = sx;
        p6y = p5y + last;
    }
    if (!interp_cubic_to(it, p4x, p4y, p5x, p5y, p6x, p6y)) return 0;
    it->sp = 0;
    return 1;
}

static int interp_escape(cff_interp_t *it, uint32_t op2) {
    double a, b;
    switch (op2) {
    case 0: /* dotsection */
        it->sp = 0;
        return 1;
    case 3: /* and */
        if (!st_need(it, 2)) return 0;
        b = it->stack[--it->sp];
        a = it->stack[--it->sp];
        return st_push(it, (a != 0.0 && b != 0.0) ? 1.0 : 0.0);
    case 4: /* or */
        if (!st_need(it, 2)) return 0;
        b = it->stack[--it->sp];
        a = it->stack[--it->sp];
        return st_push(it, (a != 0.0 || b != 0.0) ? 1.0 : 0.0);
    case 5: /* not */
        if (!st_need(it, 1)) return 0;
        a = it->stack[--it->sp];
        return st_push(it, (a == 0.0) ? 1.0 : 0.0);
    case 9: /* abs */
        if (!st_need(it, 1)) return 0;
        a = it->stack[it->sp - 1];
        it->stack[it->sp - 1] = fabs(a);
        return 1;
    case 10: /* add */
        if (!st_need(it, 2)) return 0;
        b = it->stack[--it->sp];
        a = it->stack[--it->sp];
        return st_push(it, a + b);
    case 11: /* sub */
        if (!st_need(it, 2)) return 0;
        b = it->stack[--it->sp];
        a = it->stack[--it->sp];
        return st_push(it, a - b);
    case 12: /* div */
        if (!st_need(it, 2)) return 0;
        b = it->stack[--it->sp];
        a = it->stack[--it->sp];
        if (b == 0.0) {
            interp_fail(it, "CFF charstring division by zero");
            return 0;
        }
        return st_push(it, a / b);
    case 14: /* neg */
        if (!st_need(it, 1)) return 0;
        a = it->stack[--it->sp];
        return st_push(it, -a);
    case 15: /* eq */
        if (!st_need(it, 2)) return 0;
        b = it->stack[--it->sp];
        a = it->stack[--it->sp];
        return st_push(it, (a == b) ? 1.0 : 0.0);
    case 18: /* drop */
        if (!st_need(it, 1)) return 0;
        it->sp--;
        return 1;
    case 20: { /* put */
        if (!st_need(it, 2)) return 0;
        double iv = it->stack[--it->sp];
        double val = it->stack[--it->sp];
        int32_t idx = 0;
        if (!double_to_int(iv, &idx)) {
            interp_fail(it, "bad CFF put index");
            return 0;
        }
        if (idx >= 0 && idx < CFF_TRANS_SIZE) it->trans[idx] = val;
        return 1;
    }
    case 21: { /* get */
        if (!st_need(it, 1)) return 0;
        double iv = it->stack[--it->sp];
        int32_t idx = 0;
        if (!double_to_int(iv, &idx)) {
            interp_fail(it, "bad CFF get index");
            return 0;
        }
        if (idx >= 0 && idx < CFF_TRANS_SIZE)
            return st_push(it, it->trans[idx]);
        return 1;
    }
    case 22: { /* ifelse */
        if (!st_need(it, 4)) return 0;
        double v2 = it->stack[--it->sp];
        double v1 = it->stack[--it->sp];
        double s2 = it->stack[--it->sp];
        double s1 = it->stack[--it->sp];
        return st_push(it, (v1 <= v2) ? s1 : s2);
    }
    case 23: { /* random */
        uint32_t x = it->rng;
        x = x * 1103515245u + 12345u;
        it->rng = x;
        return st_push(it, ((double)(x & 0xFFFFu) + 1.0) / 65536.0);
    }
    case 24: /* mul */
        if (!st_need(it, 2)) return 0;
        b = it->stack[--it->sp];
        a = it->stack[--it->sp];
        return st_push(it, a * b);
    case 26: /* sqrt */
        if (!st_need(it, 1)) return 0;
        a = it->stack[it->sp - 1];
        it->stack[it->sp - 1] = (a > 0.0) ? sqrt(a) : 0.0;
        return 1;
    case 27: { /* dup */
        if (!st_need(it, 1)) return 0;
        return st_push(it, it->stack[it->sp - 1]);
    }
    case 28: { /* exch */
        if (!st_need(it, 2)) return 0;
        b = it->stack[it->sp - 1];
        it->stack[it->sp - 1] = it->stack[it->sp - 2];
        it->stack[it->sp - 2] = b;
        return 1;
    }
    case 29: { /* index */
        if (!st_need(it, 1)) return 0;
        double dv = it->stack[--it->sp];
        int32_t idx = 0;
        if (!double_to_int(dv, &idx)) {
            interp_fail(it, "bad CFF index operand");
            return 0;
        }
        if (it->sp == 0) return 1;
        size_t size = it->sp;
        size_t gr = 0;
        if (idx < 0) gr = size - 1;
        else if ((size_t)idx >= size) gr = 0;
        else gr = size - 1 - (size_t)idx;
        return st_push(it, it->stack[gr]);
    }
    case 30: { /* roll */
        if (!st_need(it, 2)) return 0;
        double jv = it->stack[--it->sp];
        double nv = it->stack[--it->sp];
        int32_t j = 0, n = 0;
        if (!double_to_int(jv, &j) || !double_to_int(nv, &n) || n < 0 ||
            (size_t)n > it->sp) {
            interp_fail(it, "bad CFF roll operands");
            return 0;
        }
        if (n > 1) {
            int32_t shift = j % n;
            if (shift < 0) shift += n;
            if (shift != 0) {
                double tmp[CFF_MAX_STACK];
                size_t base = it->sp - (size_t)n;
                for (int32_t k = 0; k < n; k++)
                    tmp[k] = it->stack[base + (size_t)k];
                for (int32_t k = 0; k < n; k++) {
                    int32_t src = k - shift;
                    if (src < 0) src += n;
                    it->stack[base + (size_t)k] = tmp[src];
                }
            }
        }
        return 1;
    }
    case 34:
        return interp_hflex(it);
    case 35:
        return interp_flex(it);
    case 36:
        return interp_hflex1(it);
    case 37:
        return interp_flex1(it);
    default:
        interp_failf(it, "unsupported CFF charstring operator (12, %u)",
                     (unsigned)op2);
        return 0;
    }
}

static int interp_run(cff_interp_t *it) {
    int steps = 0;
    while (!it->done) {
        if (it->error) return 0;
        cff_prog_t *pr = &it->calls[it->depth];
        if (pr->pos >= pr->len) {
            if (it->depth > 0) {
                it->depth--;
                continue;
            }
            break; /* top-level charstring ends without endchar */
        }
        steps++;
        if (steps > CFF_MAX_INSTR) {
            interp_fail(it, "CFF charstring instruction limit");
            return 0;
        }
        uint8_t b = pr->code[pr->pos++];
        /* Numbers (Type 2 charstring encoding). */
        if (b == 28) {
            uint32_t hi = 0, lo = 0;
            if (!cff_rd_u8(pr->code, pr->len, pr->pos, &hi) ||
                !cff_rd_u8(pr->code, pr->len, pr->pos + 1, &lo)) {
                interp_fail(it, "truncated CFF shortint");
                return 0;
            }
            pr->pos += 2;
            int16_t sv = (int16_t)((hi << 8) | lo);
            if (!st_push(it, (double)sv)) return 0;
            continue;
        }
        if (b == 255) {
            uint32_t raw = 0;
            for (size_t k = 0; k < 4; k++) {
                uint32_t x = 0;
                if (!cff_rd_u8(pr->code, pr->len, pr->pos + k, &x)) {
                    interp_fail(it, "truncated CFF fixed number");
                    return 0;
                }
                raw = (raw << 8) | x;
            }
            pr->pos += 4;
            int32_t sv = (int32_t)raw;
            if (!st_push(it, (double)sv / 65536.0)) return 0;
            continue;
        }
        if (b >= 32 && b <= 246) {
            if (!st_push(it, (double)((int32_t)b - 139))) return 0;
            continue;
        }
        if (b >= 247 && b <= 250) {
            uint32_t b2 = 0;
            if (!cff_rd_u8(pr->code, pr->len, pr->pos, &b2)) {
                interp_fail(it, "truncated CFF charstring number");
                return 0;
            }
            pr->pos++;
            double v = (double)((int32_t)(b - 247) * 256 + (int32_t)b2 + 108);
            if (!st_push(it, v)) return 0;
            continue;
        }
        if (b >= 251 && b <= 254) {
            uint32_t b2 = 0;
            if (!cff_rd_u8(pr->code, pr->len, pr->pos, &b2)) {
                interp_fail(it, "truncated CFF charstring number");
                return 0;
            }
            pr->pos++;
            double v =
                (double)(-((int32_t)(b - 251) * 256 + (int32_t)b2 + 108));
            if (!st_push(it, v)) return 0;
            continue;
        }

        /* Operators. */
        switch (b) {
        case 1:  /* hstem */
        case 3:  /* vstem */
        case 18: /* hstemhm */
        case 23: /* vstemhm */
            if (!interp_stems(it)) return 0;
            break;
        case 4: { /* vmoveto */
            size_t n = it->sp;
            if (n < 1 || n > 2) {
                interp_fail(it, "bad CFF vmoveto operands");
                return 0;
            }
            double dy = it->stack[n - 1];
            it->sp = 0;
            if (!interp_move_to(it, it->x, it->y + dy)) return 0;
            break;
        }
        case 22: { /* hmoveto */
            size_t n = it->sp;
            if (n < 1 || n > 2) {
                interp_fail(it, "bad CFF hmoveto operands");
                return 0;
            }
            double dx = it->stack[n - 1];
            it->sp = 0;
            if (!interp_move_to(it, it->x + dx, it->y)) return 0;
            break;
        }
        case 21: { /* rmoveto */
            size_t n = it->sp;
            if (n < 2 || n > 3) {
                interp_fail(it, "bad CFF rmoveto operands");
                return 0;
            }
            double dx = it->stack[n - 2];
            double dy = it->stack[n - 1];
            it->sp = 0;
            if (!interp_move_to(it, it->x + dx, it->y + dy)) return 0;
            break;
        }
        case 5: { /* rlineto */
            size_t n = it->sp;
            if (n % 2 != 0) {
                interp_fail(it, "bad CFF rlineto operands");
                return 0;
            }
            for (size_t i = 0; i < n; i += 2) {
                if (!interp_line_to(it, it->x + it->stack[i],
                                    it->y + it->stack[i + 1]))
                    return 0;
            }
            it->sp = 0;
            break;
        }
        case 6: /* hlineto */
        case 7: { /* vlineto */
            int is_x = (b == 6);
            size_t n = it->sp;
            for (size_t i = 0; i < n; i++) {
                if (is_x) {
                    if (!interp_line_to(it, it->x + it->stack[i], it->y))
                        return 0;
                } else {
                    if (!interp_line_to(it, it->x, it->y + it->stack[i]))
                        return 0;
                }
                is_x = !is_x;
            }
            it->sp = 0;
            break;
        }
        case 8: { /* rrcurveto */
            size_t n = it->sp;
            if (n % 6 != 0) {
                interp_fail(it, "bad CFF rrcurveto operands");
                return 0;
            }
            for (size_t i = 0; i < n; i += 6) {
                double c1x = it->x + it->stack[i];
                double c1y = it->y + it->stack[i + 1];
                double c2x = c1x + it->stack[i + 2];
                double c2y = c1y + it->stack[i + 3];
                double ex = c2x + it->stack[i + 4];
                double ey = c2y + it->stack[i + 5];
                if (!interp_cubic_to(it, c1x, c1y, c2x, c2y, ex, ey))
                    return 0;
            }
            it->sp = 0;
            break;
        }
        case 24: { /* rcurveline */
            size_t n = it->sp;
            if (n < 8 || (n - 2) % 6 != 0) {
                interp_fail(it, "bad CFF rcurveline operands");
                return 0;
            }
            size_t i = 0;
            for (; i + 2 < n; i += 6) {
                double c1x = it->x + it->stack[i];
                double c1y = it->y + it->stack[i + 1];
                double c2x = c1x + it->stack[i + 2];
                double c2y = c1y + it->stack[i + 3];
                double ex = c2x + it->stack[i + 4];
                double ey = c2y + it->stack[i + 5];
                if (!interp_cubic_to(it, c1x, c1y, c2x, c2y, ex, ey))
                    return 0;
            }
            if (!interp_line_to(it, it->x + it->stack[n - 2],
                                it->y + it->stack[n - 1]))
                return 0;
            it->sp = 0;
            break;
        }
        case 25: { /* rlinecurve */
            size_t n = it->sp;
            if (n < 6 || (n - 6) % 2 != 0) {
                interp_fail(it, "bad CFF rlinecurve operands");
                return 0;
            }
            size_t i = 0;
            for (; i + 6 < n; i += 2) {
                if (!interp_line_to(it, it->x + it->stack[i],
                                    it->y + it->stack[i + 1]))
                    return 0;
            }
            double c1x = it->x + it->stack[i];
            double c1y = it->y + it->stack[i + 1];
            double c2x = c1x + it->stack[i + 2];
            double c2y = c1y + it->stack[i + 3];
            double ex = c2x + it->stack[i + 4];
            double ey = c2y + it->stack[i + 5];
            if (!interp_cubic_to(it, c1x, c1y, c2x, c2y, ex, ey)) return 0;
            it->sp = 0;
            break;
        }
        case 26: { /* vvcurveto */
            size_t n = it->sp;
            if (n % 4 != 0 && n % 4 != 1) {
                interp_fail(it, "bad CFF vvcurveto operands");
                return 0;
            }
            size_t idx = 0;
            double dx1 = 0.0;
            if (n % 4 == 1) dx1 = it->stack[idx++];
            while (idx + 4 <= n) {
                double dy1 = it->stack[idx];
                double dx2 = it->stack[idx + 1];
                double dy2 = it->stack[idx + 2];
                double dy3 = it->stack[idx + 3];
                double c1x = it->x + dx1;
                double c1y = it->y + dy1;
                double c2x = c1x + dx2;
                double c2y = c1y + dy2;
                double ex = c2x;
                double ey = c2y + dy3;
                if (!interp_cubic_to(it, c1x, c1y, c2x, c2y, ex, ey))
                    return 0;
                dx1 = 0.0;
                idx += 4;
            }
            it->sp = 0;
            break;
        }
        case 27: { /* hhcurveto */
            size_t n = it->sp;
            if (n % 4 != 0 && n % 4 != 1) {
                interp_fail(it, "bad CFF hhcurveto operands");
                return 0;
            }
            size_t idx = 0;
            double dy1 = 0.0;
            if (n % 4 == 1) dy1 = it->stack[idx++];
            while (idx + 4 <= n) {
                double dx1 = it->stack[idx];
                double dx2 = it->stack[idx + 1];
                double dy2 = it->stack[idx + 2];
                double dx3 = it->stack[idx + 3];
                double c1x = it->x + dx1;
                double c1y = it->y + dy1;
                double c2x = c1x + dx2;
                double c2y = c1y + dy2;
                double ex = c2x + dx3;
                double ey = c2y;
                if (!interp_cubic_to(it, c1x, c1y, c2x, c2y, ex, ey))
                    return 0;
                dy1 = 0.0;
                idx += 4;
            }
            it->sp = 0;
            break;
        }
        case 30: /* vhcurveto */
        case 31: { /* hvcurveto */
            size_t n = it->sp;
            if (n % 4 != 0 && n % 4 != 1) {
                interp_fail(it, "bad CFF hvcurveto operands");
                return 0;
            }
            int horizontal = (b == 31);
            size_t idx = 0;
            while (idx + 4 <= n) {
                int extra = (n - idx == 5) ? 1 : 0;
                double c1x, c1y, c2x, c2y, ex, ey;
                if (horizontal) {
                    double dx1 = it->stack[idx];
                    double dx2 = it->stack[idx + 1];
                    double dy2 = it->stack[idx + 2];
                    double dy3 = it->stack[idx + 3];
                    c1x = it->x + dx1;
                    c1y = it->y;
                    c2x = c1x + dx2;
                    c2y = c1y + dy2;
                    ex = c2x + (extra ? it->stack[idx + 4] : 0.0);
                    ey = c2y + dy3;
                } else {
                    double dy1 = it->stack[idx];
                    double dx2 = it->stack[idx + 1];
                    double dy2 = it->stack[idx + 2];
                    double dx3 = it->stack[idx + 3];
                    c1x = it->x;
                    c1y = it->y + dy1;
                    c2x = c1x + dx2;
                    c2y = c1y + dy2;
                    ex = c2x + dx3;
                    ey = c2y + (extra ? it->stack[idx + 4] : 0.0);
                }
                if (!interp_cubic_to(it, c1x, c1y, c2x, c2y, ex, ey))
                    return 0;
                idx += extra ? 5 : 4;
                horizontal = !horizontal;
            }
            it->sp = 0;
            break;
        }
        case 10: /* callsubr */
            if (!interp_call(it, 0)) return 0;
            break;
        case 29: /* callgsubr */
            if (!interp_call(it, 1)) return 0;
            break;
        case 11: /* return */
            if (it->depth == 0) {
                interp_fail(it, "CFF return outside subroutine");
                return 0;
            }
            it->depth--;
            break;
        case 14: { /* endchar */
            size_t n = it->sp;
            if (n == 4 || n == 5) {
                interp_fail(it, "CFF seac endchar is unsupported");
                return 0;
            }
            if (n > 1) {
                interp_fail(it, "bad CFF endchar operands");
                return 0;
            }
            it->sp = 0;
            it->done = 1;
            break;
        }
        case 19: /* hintmask */
        case 20: { /* cntrmask */
            if (!interp_stems(it)) return 0;
            size_t bytes = ((size_t)it->stems + 7) / 8;
            if (bytes > pr->len - pr->pos) {
                interp_fail(it, "truncated CFF hintmask");
                return 0;
            }
            pr->pos += bytes;
            break;
        }
        case 12: { /* escape */
            uint32_t op2 = 0;
            if (!cff_rd_u8(pr->code, pr->len, pr->pos, &op2)) {
                interp_fail(it, "truncated CFF escape operator");
                return 0;
            }
            pr->pos++;
            if (!interp_escape(it, op2)) return 0;
            break;
        }
        default:
            interp_failf(it, "unsupported CFF charstring operator %u",
                         (unsigned)b);
            return 0;
        }
    }
    return !it->error;
}

/* ---------------------------------------------------------------- outlines */

static void cff_outline_free(mb_tt_outline_t *out) {
    if (!out) return;
    for (size_t i = 0; i < out->count; i++) free(out->contours[i].segs);
    free(out->contours);
    memset(out, 0, sizeof(*out));
}

static int outline_transform(mb_tt_outline_t *out, const double *fm,
                             double upem) {
    double a = fm[0] * upem;
    double b = fm[1] * upem;
    double c = fm[2] * upem;
    double d = fm[3] * upem;
    double tx = fm[4] * upem;
    double ty = fm[5] * upem;
    for (size_t ci = 0; ci < out->count; ci++) {
        mb_tt_contour_t *ct = &out->contours[ci];
        double x = ct->start_x, y = ct->start_y;
        double nx = a * x + c * y + tx;
        double ny = b * x + d * y + ty;
        if (!isfinite(nx) || !isfinite(ny)) return 0;
        ct->start_x = nx;
        ct->start_y = ny;
        for (size_t si = 0; si < ct->count; si++) {
            mb_tt_seg_t *s = &ct->segs[si];
            if (s->curve >= 1) {
                x = s->ctrl_x;
                y = s->ctrl_y;
                nx = a * x + c * y + tx;
                ny = b * x + d * y + ty;
                if (!isfinite(nx) || !isfinite(ny)) return 0;
                s->ctrl_x = nx;
                s->ctrl_y = ny;
            }
            if (s->curve == 2) {
                x = s->ctrl2_x;
                y = s->ctrl2_y;
                nx = a * x + c * y + tx;
                ny = b * x + d * y + ty;
                if (!isfinite(nx) || !isfinite(ny)) return 0;
                s->ctrl2_x = nx;
                s->ctrl2_y = ny;
            }
            x = s->x;
            y = s->y;
            nx = a * x + c * y + tx;
            ny = b * x + d * y + ty;
            if (!isfinite(nx) || !isfinite(ny)) return 0;
            s->x = nx;
            s->y = ny;
        }
    }
    return 1;
}

int mb_ct_cff_glyph_outline(struct mb_ct_cff *cff, uint32_t gid,
                            mb_tt_outline_t *out) {
    if (!cff || !out) return 0;
    memset(out, 0, sizeof(*out));
    if (gid >= cff->num_glyphs) return 0;
    const uint8_t *code = NULL;
    size_t clen = 0;
    if (!index_get(&cff->charstrings, gid, &code, &clen)) return 0;
    if (clen == 0) return 1;
    cff_interp_t it;
    memset(&it, 0, sizeof(it));
    it.cff = cff;
    it.gid = gid;
    it.out = out;
    it.calls[0].code = code;
    it.calls[0].len = clen;
    it.calls[0].pos = 0;
    it.depth = 0;
    it.rng = gid * 2654435761u + 12345u;
    int ok = interp_run(&it);
    if (ok && !interp_flush(&it)) ok = 0;
    if (!ok) {
        free(it.cur.segs);
        cff_outline_free(out);
        return 0;
    }
    free(it.cur.segs);
    const double *fm = cff->top_fm;
    if (cff->cid) {
        uint32_t fd = cff_fd_index(cff, gid);
        if (fd < cff->fd_count && cff->fd_has_fm && cff->fd_has_fm[fd])
            fm = cff->fd_fm + (size_t)fd * 6;
    }
    if (!outline_transform(out, fm, (double)cff->upem)) {
        cff_outline_free(out);
        return 0;
    }
    return 1;
}
