/*
 * ns_plist.c — NSPropertyListSerialization: XML plist parser/emitter and
 * binary plist (bplist00) parse via agent D's CFBinaryPListCreate plus an
 * agent H bplist00 emitter.
 *
 * DH-E1(a) approved.  The only agent D non-public use is the isolated
 * __CFDictionary keys/values/count access in plist_convert_cf(); the
 * MB_CF_IMPL section of mb_cf.h defines that layout.  No agent D source
 * file is edited.  mb_cf.h has no public CFDictionary enumeration yet;
 * the registration request asks coordinator/D to add it later.
 */
#define _GNU_SOURCE
#define MB_CF_IMPL
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <math.h>
#include <errno.h>

#include "../mb_cf.h"
#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define PLIST_MAX_DEPTH 128
#define PLIST_MAX_COUNT (1u << 20)
#define PLIST_MAX_OUTPUT (64u * 1024u * 1024u)

/* ------------------------------------------------------------------ buffers */

typedef struct {
    uint8_t *data;
    size_t len, cap;
    int failed;
} io_buf_t;

static void buf_free(io_buf_t *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
    b->failed = 0;
}

static int buf_reserve(io_buf_t *b, size_t extra) {
    if (b->failed) return 0;
    if (extra > PLIST_MAX_OUTPUT || b->len > PLIST_MAX_OUTPUT - extra) {
        b->failed = 1;
        return 0;
    }
    size_t need = b->len + extra;
    if (need <= b->cap) return 1;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < need) cap *= 2;
    uint8_t *n = (uint8_t *)realloc(b->data, cap);
    if (!n) { b->failed = 1; return 0; }
    b->data = n;
    b->cap = cap;
    return 1;
}

static void buf_put(io_buf_t *b, const void *p, size_t n) {
    if (!n) return;
    if (!buf_reserve(b, n)) return;
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void buf_putc(io_buf_t *b, int c) {
    uint8_t v = (uint8_t)c;
    buf_put(b, &v, 1);
}

static void buf_put_cstr(io_buf_t *b, const char *s) {
    if (s) buf_put(b, s, strlen(s));
}

static void buf_put_be(io_buf_t *b, uint64_t v, int nbytes) {
    for (int i = nbytes - 1; i >= 0; i--)
        buf_putc(b, (int)((v >> (i * 8)) & 0xff));
}

static void buf_put_utf8_cp(io_buf_t *b, uint32_t cp) {
    if (cp < 0x80) {
        buf_putc(b, (int)cp);
    } else if (cp < 0x800) {
        buf_putc(b, (int)(0xC0 | (cp >> 6)));
        buf_putc(b, (int)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        buf_putc(b, (int)(0xE0 | (cp >> 12)));
        buf_putc(b, (int)(0x80 | ((cp >> 6) & 0x3F)));
        buf_putc(b, (int)(0x80 | (cp & 0x3F)));
    } else {
        buf_putc(b, (int)(0xF0 | (cp >> 18)));
        buf_putc(b, (int)(0x80 | ((cp >> 12) & 0x3F)));
        buf_putc(b, (int)(0x80 | ((cp >> 6) & 0x3F)));
        buf_putc(b, (int)(0x80 | (cp & 0x3F)));
    }
}

static void plist_err(char *err, size_t errlen, const char *fmt, ...) {
    if (!err || !errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------ XML helpers */

static int xml_hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static char *xml_decode_entities(const char *s, size_t n, size_t *out_len,
                                 char *err, size_t errlen) {
    io_buf_t b;
    memset(&b, 0, sizeof(b));
    size_t i = 0;
    while (i < n) {
        if (s[i] != '&') {
            buf_putc(&b, s[i++]);
            if (b.failed) {
                buf_free(&b);
                plist_err(err, errlen, "out of memory");
                return NULL;
            }
            continue;
        }
        size_t semi = i + 1;
        while (semi < n && s[semi] != ';' && semi - i < 16) semi++;
        if (semi >= n || s[semi] != ';') {
            buf_free(&b);
            plist_err(err, errlen, "unterminated XML entity");
            return NULL;
        }
        size_t elen = semi - (i + 1);
        const char *e = s + i + 1;
        uint32_t cp = 0;
        int ok = 1;
        if (elen == 3 && memcmp(e, "amp", 3) == 0) cp = '&';
        else if (elen == 2 && memcmp(e, "lt", 2) == 0) cp = '<';
        else if (elen == 2 && memcmp(e, "gt", 2) == 0) cp = '>';
        else if (elen == 4 && memcmp(e, "quot", 4) == 0) cp = '"';
        else if (elen == 4 && memcmp(e, "apos", 4) == 0) cp = '\'';
        else if (elen >= 2 && e[0] == '#') {
            unsigned long v = 0;
            if (e[1] == 'x' || e[1] == 'X') {
                if (elen < 3) ok = 0;
                for (size_t k = 2; ok && k < elen; k++) {
                    int h = xml_hexval((unsigned char)e[k]);
                    if (h < 0) { ok = 0; break; }
                    v = (v << 4) | (unsigned)h;
                    if (v > 0x10FFFF) ok = 0;
                }
            } else {
                for (size_t k = 1; ok && k < elen; k++) {
                    if (e[k] < '0' || e[k] > '9') { ok = 0; break; }
                    v = v * 10u + (unsigned)(e[k] - '0');
                    if (v > 0x10FFFF) ok = 0;
                }
            }
            if (ok && (v == 0 || (v >= 0xD800 && v <= 0xDFFF))) ok = 0;
            cp = (uint32_t)v;
        } else {
            ok = 0;
        }
        if (!ok) {
            buf_free(&b);
            plist_err(err, errlen, "unsupported XML entity");
            return NULL;
        }
        buf_put_utf8_cp(&b, cp);
        if (b.failed) {
            buf_free(&b);
            plist_err(err, errlen, "out of memory");
            return NULL;
        }
        i = semi + 1;
    }
    buf_putc(&b, 0);
    if (b.failed) {
        buf_free(&b);
        plist_err(err, errlen, "out of memory");
        return NULL;
    }
    if (out_len) *out_len = b.len ? b.len - 1 : 0;
    return (char *)b.data;
}

/* ------------------------------------------------------------ XML parser */

typedef struct {
    const char *s;
    size_t len, pos;
    char *err;
    size_t errlen;
    int failed;
} xml_t;

static void xml_fail(xml_t *x, const char *fmt, ...) {
    if (x->failed) return;
    x->failed = 1;
    if (!x->err || !x->errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(x->err, x->errlen, fmt, ap);
    va_end(ap);
}

static int xml_starts(xml_t *x, const char *lit) {
    size_t n = strlen(lit);
    if (x->len - x->pos < n) return 0;
    return memcmp(x->s + x->pos, lit, n) == 0 ? 1 : 0;
}

static void xml_skip_ws(xml_t *x) {
    while (x->pos < x->len) {
        char c = x->s[x->pos];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
        x->pos++;
    }
}

static void xml_advance_to(xml_t *x, const char *needle, const char *what) {
    size_t nlen = strlen(needle);
    while (x->pos + nlen <= x->len) {
        if (memcmp(x->s + x->pos, needle, nlen) == 0) {
            x->pos += nlen;
            return;
        }
        x->pos++;
    }
    xml_fail(x, "unterminated %s", what);
}

static void xml_skip_doctype(xml_t *x) {
    /* Skip <!DOCTYPE ...> including a simple internal subset if present.
     * Quoted strings are skipped; an unterminated construct is an error. */
    int quote = 0;
    int bracket = 0;
    size_t p = x->pos + 9; /* after <!DOCTYPE */
    while (p < x->len) {
        char c = x->s[p];
        if (quote) {
            if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '[') {
            bracket++;
        } else if (c == ']') {
            if (bracket > 0) bracket--;
        } else if (c == '>' && bracket == 0) {
            x->pos = p + 1;
            return;
        }
        p++;
    }
    xml_fail(x, "unterminated DOCTYPE");
}

static void xml_skip_misc(xml_t *x) {
    for (;;) {
        xml_skip_ws(x);
        if (x->failed) return;
        if (xml_starts(x, "<!--")) {
            x->pos += 4;
            xml_advance_to(x, "-->", "XML comment");
            continue;
        }
        if (xml_starts(x, "<?")) {
            x->pos += 2;
            xml_advance_to(x, "?>", "XML processing instruction");
            continue;
        }
        if (xml_starts(x, "<!DOCTYPE")) {
            xml_skip_doctype(x);
            continue;
        }
        break;
    }
}

static int xml_is_name_char(int c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' ||
           c == ':';
}

static int xml_read_open(xml_t *x, char *name, size_t namecap,
                         int *selfclose) {
    if (namecap) name[0] = '\0';
    if (selfclose) *selfclose = 0;
    xml_skip_ws(x);
    if (x->failed || x->pos >= x->len || x->s[x->pos] != '<') {
        xml_fail(x, "expected '<'");
        return -1;
    }
    x->pos++;
    if (x->pos < x->len && x->s[x->pos] == '/') {
        xml_fail(x, "expected opening tag");
        return -1;
    }
    size_t n = 0;
    while (x->pos < x->len && xml_is_name_char((unsigned char)x->s[x->pos])) {
        if (n + 1 < namecap) name[n++] = x->s[x->pos];
        x->pos++;
    }
    name[n] = '\0';
    if (n == 0) { xml_fail(x, "empty element name"); return -1; }
    int quote = 0;
    int last_nonws = 0;
    while (x->pos < x->len) {
        char c = x->s[x->pos];
        if (quote) {
            if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '>') {
            int sc = (last_nonws == '/');
            x->pos++;
            if (selfclose) *selfclose = sc;
            return 0;
        }
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') last_nonws = c;
        x->pos++;
    }
    xml_fail(x, "unterminated opening tag <%s>", name);
    return -1;
}

static int xml_expect_close(xml_t *x, const char *tag) {
    xml_skip_ws(x);
    if (x->failed) return -1;
    if (!xml_starts(x, "</")) {
        xml_fail(x, "expected </%s>", tag);
        return -1;
    }
    x->pos += 2;
    size_t n = strlen(tag);
    if (x->len - x->pos < n || memcmp(x->s + x->pos, tag, n) != 0) {
        xml_fail(x, "mismatched closing tag, expected </%s>", tag);
        return -1;
    }
    x->pos += n;
    xml_skip_ws(x);
    if (x->pos >= x->len || x->s[x->pos] != '>') {
        xml_fail(x, "malformed closing tag </%s>", tag);
        return -1;
    }
    x->pos++;
    return 0;
}

static char *xml_read_text(xml_t *x, const char *tag, int decode,
                           size_t *out_len, int *selfclose_io) {
    if (out_len) *out_len = 0;
    char close_tag[80];
    if (strlen(tag) + 4 >= sizeof(close_tag)) {
        xml_fail(x, "element name too long");
        return NULL;
    }
    snprintf(close_tag, sizeof(close_tag), "</%s>", tag);
    size_t start = x->pos;
    size_t clen = strlen(close_tag);
    size_t p = start;
    while (p + clen <= x->len) {
        if (memcmp(x->s + p, close_tag, clen) == 0) break;
        p++;
    }
    if (p + clen > x->len) {
        xml_fail(x, "unterminated <%s>", tag);
        return NULL;
    }
    for (size_t i = start; i < p; i++) {
        if (x->s[i] == '<') {
            xml_fail(x, "unexpected '<' inside <%s>", tag);
            return NULL;
        }
    }
    size_t rawlen = p - start;
    char *result = NULL;
    if (decode) {
        size_t dlen = 0;
        result = xml_decode_entities(x->s + start, rawlen, &dlen,
                                     x->err, x->errlen);
        if (!result) { x->failed = 1; return NULL; }
        if (out_len) *out_len = dlen;
    } else {
        result = (char *)malloc(rawlen + 1);
        if (!result) {
            xml_fail(x, "out of memory");
            return NULL;
        }
        if (rawlen) memcpy(result, x->s + start, rawlen);
        result[rawlen] = '\0';
        if (out_len) *out_len = rawlen;
    }
    x->pos = p + clen;
    if (selfclose_io) *selfclose_io = 0;
    return result;
}

static int xml_trim_range(const char *s, size_t n, size_t *a, size_t *b) {
    size_t i = 0, j = n;
    while (i < j && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' ||
                     s[i] == '\n')) i++;
    while (j > i && (s[j - 1] == ' ' || s[j - 1] == '\t' ||
                     s[j - 1] == '\r' || s[j - 1] == '\n')) j--;
    *a = i; *b = j;
    return j > i;
}

/* ------------------------------------------------------------ base64 */

static int b64_value(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static uint8_t *base64_decode(const char *s, size_t n, size_t *out_len,
                              char *err, size_t errlen) {
    if (out_len) *out_len = 0;
    io_buf_t out;
    memset(&out, 0, sizeof(out));
    int quartet[4];
    int qn = 0;
    int pads = 0;
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') {
            if (qn < 2) {
                buf_free(&out);
                plist_err(err, errlen, "invalid base64 padding");
                return NULL;
            }
            quartet[qn++] = -2;
            pads++;
            if (pads > 2) {
                buf_free(&out);
                plist_err(err, errlen, "invalid base64 padding");
                return NULL;
            }
            continue;
        }
        if (pads) {
            buf_free(&out);
            plist_err(err, errlen, "base64 data after padding");
            return NULL;
        }
        int v = b64_value(c);
        if (v < 0) {
            buf_free(&out);
            plist_err(err, errlen, "invalid base64 character");
            return NULL;
        }
        quartet[qn++] = v;
        if (qn == 4) {
            uint32_t v32 = ((uint32_t)quartet[0] << 18) |
                           ((uint32_t)quartet[1] << 12) |
                           ((uint32_t)(quartet[2] < 0 ? 0 : quartet[2]) << 6) |
                           (uint32_t)(quartet[3] < 0 ? 0 : quartet[3]);
            buf_putc(&out, (int)((v32 >> 16) & 0xff));
            if (quartet[2] >= 0) buf_putc(&out, (int)((v32 >> 8) & 0xff));
            if (quartet[3] >= 0) buf_putc(&out, (int)(v32 & 0xff));
            if (out.failed) {
                buf_free(&out);
                plist_err(err, errlen, "out of memory");
                return NULL;
            }
            qn = 0;
            pads = 0;
        }
    }
    if (qn != 0) {
        buf_free(&out);
        plist_err(err, errlen, "truncated base64 data");
        return NULL;
    }
    if (!out.data) {
        out.data = (uint8_t *)malloc(1);
        if (!out.data) {
            plist_err(err, errlen, "out of memory");
            return NULL;
        }
    }
    if (out_len) *out_len = out.len;
    return out.data;
}

static const char g_b64_table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void base64_encode_buf(io_buf_t *b, const uint8_t *bytes, size_t len) {
    size_t i = 0;
    while (i + 2 < len) {
        uint32_t v = ((uint32_t)bytes[i] << 16) |
                     ((uint32_t)bytes[i + 1] << 8) | bytes[i + 2];
        buf_putc(b, g_b64_table[(v >> 18) & 63]);
        buf_putc(b, g_b64_table[(v >> 12) & 63]);
        buf_putc(b, g_b64_table[(v >> 6) & 63]);
        buf_putc(b, g_b64_table[v & 63]);
        i += 3;
    }
    if (i < len) {
        uint32_t v = (uint32_t)bytes[i] << 16;
        if (i + 1 < len) v |= (uint32_t)bytes[i + 1] << 8;
        buf_putc(b, g_b64_table[(v >> 18) & 63]);
        buf_putc(b, g_b64_table[(v >> 12) & 63]);
        buf_putc(b, i + 1 < len ? g_b64_table[(v >> 6) & 63] : '=');
        buf_putc(b, '=');
    }
}

/* ------------------------------------------------------------ XML value parse */

static int xml_parse_value(xml_t *x, void **out, int depth);

static int xml_parse_number_bool(xml_t *x, void **out, int is_true,
                                 int selfclose) {
    if (!selfclose) {
        size_t n = 0;
        char *txt = xml_read_text(x, is_true ? "true" : "false", 0, &n, NULL);
        if (!txt) return -1;
        size_t a = 0, b = 0;
        int ok = !xml_trim_range(txt, n, &a, &b);
        free(txt);
        if (!ok) {
            xml_fail(x, "<%s> must be empty", is_true ? "true" : "false");
            return -1;
        }
    }
    *out = mb_h_io_number_bool(is_true);
    if (!*out) { xml_fail(x, "out of memory"); return -1; }
    return 0;
}

static int xml_parse_value(xml_t *x, void **out, int depth) {
    *out = NULL;
    if (depth > PLIST_MAX_DEPTH) {
        xml_fail(x, "property list nesting exceeds %d", PLIST_MAX_DEPTH);
        return -1;
    }
    xml_skip_misc(x);
    if (x->failed) return -1;
    char tag[64];
    int selfclose = 0;
    if (xml_read_open(x, tag, sizeof(tag), &selfclose) != 0) return -1;

    if (strcmp(tag, "dict") == 0) {
        if (selfclose) {
            *out = mb_h_io_dictionary(NULL, NULL, 0);
            if (!*out) { xml_fail(x, "out of memory"); return -1; }
            return 0;
        }
        const void **keys = NULL, **vals = NULL;
        size_t count = 0, cap = 0;
        for (;;) {
            xml_skip_misc(x);
            if (x->failed) goto dict_fail;
            if (xml_starts(x, "</dict>")) {
                x->pos += 7;
                break;
            }
            if (x->pos >= x->len) {
                xml_fail(x, "unterminated <dict>");
                goto dict_fail;
            }
            char ktag[64];
            int ksc = 0;
            if (xml_read_open(x, ktag, sizeof(ktag), &ksc) != 0) goto dict_fail;
            if (strcmp(ktag, "key") != 0) {
                xml_fail(x, "expected <key> in <dict>, got <%s>", ktag);
                goto dict_fail;
            }
            size_t klen = 0;
            char *ktext = NULL;
            if (ksc) {
                ktext = (char *)malloc(1);
                if (ktext) ktext[0] = '\0'; else klen = 0;
            } else {
                ktext = xml_read_text(x, "key", 1, &klen, NULL);
            }
            if (!ktext) goto dict_fail;
            if (!mb_h_io_utf8_validate((const uint8_t *)ktext, klen)) {
                free(ktext);
                xml_fail(x, "invalid UTF-8 in <key>");
                goto dict_fail;
            }
            void *key_obj = mb_h_io_string_len(ktext, klen);
            free(ktext);
            if (!key_obj) {
                xml_fail(x, "out of memory");
                goto dict_fail;
            }
            void *val_obj = NULL;
            if (xml_parse_value(x, &val_obj, depth + 1) != 0) goto dict_fail;
            if (count == cap) {
                size_t ncap = cap ? cap * 2 : 8;
                if (ncap > PLIST_MAX_COUNT) {
                    xml_fail(x, "dictionary too large");
                    goto dict_fail;
                }
                const void **nk = (const void **)realloc(
                    (void *)keys, ncap * sizeof(void *));
                if (!nk) {
                    xml_fail(x, "out of memory");
                    goto dict_fail;
                }
                keys = nk;
                const void **nv = (const void **)realloc(
                    (void *)vals, ncap * sizeof(void *));
                if (!nv) {
                    xml_fail(x, "out of memory");
                    goto dict_fail;
                }
                vals = nv;
                cap = ncap;
            }
            size_t found = count;
            for (size_t i = 0; i < count; i++) {
                if (mb_nsstring_object_equal((void *)keys[i], key_obj)) {
                    found = i;
                    break;
                }
            }
            if (found < count) {
                vals[found] = val_obj;
            } else {
                keys[count] = key_obj;
                vals[count] = val_obj;
                count++;
            }
        }
        *out = mb_h_io_dictionary(keys, vals, count);
        free((void *)keys);
        free((void *)vals);
        if (!*out) { xml_fail(x, "out of memory"); return -1; }
        return 0;
dict_fail:
        free((void *)keys);
        free((void *)vals);
        return -1;
    }
    if (strcmp(tag, "array") == 0) {
        if (selfclose) {
            *out = mb_h_io_array(NULL, 0);
            if (!*out) { xml_fail(x, "out of memory"); return -1; }
            return 0;
        }
        const void **items = NULL;
        size_t count = 0, cap = 0;
        for (;;) {
            xml_skip_misc(x);
            if (x->failed) goto array_fail;
            if (xml_starts(x, "</array>")) {
                x->pos += 8;
                break;
            }
            if (x->pos >= x->len) {
                xml_fail(x, "unterminated <array>");
                goto array_fail;
            }
            void *item = NULL;
            if (xml_parse_value(x, &item, depth + 1) != 0) goto array_fail;
            if (count == cap) {
                size_t ncap = cap ? cap * 2 : 8;
                if (ncap > PLIST_MAX_COUNT) {
                    xml_fail(x, "array too large");
                    goto array_fail;
                }
                const void **ni = (const void **)realloc(
                    (void *)items, ncap * sizeof(void *));
                if (!ni) {
                    xml_fail(x, "out of memory");
                    goto array_fail;
                }
                items = ni;
                cap = ncap;
            }
            items[count++] = item;
        }
        *out = mb_h_io_array(items, count);
        free((void *)items);
        if (!*out) { xml_fail(x, "out of memory"); return -1; }
        return 0;
array_fail:
        free((void *)items);
        return -1;
    }
    if (strcmp(tag, "string") == 0 || strcmp(tag, "key") == 0) {
        size_t slen = 0;
        char *text = NULL;
        if (selfclose) {
            text = (char *)malloc(1);
            if (text) text[0] = '\0';
        } else {
            text = xml_read_text(x, tag, 1, &slen, NULL);
        }
        if (!text) return -1;
        if (!mb_h_io_utf8_validate((const uint8_t *)text, slen)) {
            free(text);
            xml_fail(x, "invalid UTF-8 in <%s>", tag);
            return -1;
        }
        *out = mb_h_io_string_len(text, slen);
        free(text);
        if (!*out) { xml_fail(x, "out of memory"); return -1; }
        return 0;
    }
    if (strcmp(tag, "integer") == 0 || strcmp(tag, "real") == 0 ||
        strcmp(tag, "date") == 0 || strcmp(tag, "data") == 0) {
        size_t n = 0;
        char *raw = NULL;
        if (selfclose) {
            raw = (char *)malloc(1);
            if (raw) raw[0] = '\0';
        } else {
            raw = xml_read_text(x, tag, 0, &n, NULL);
        }
        if (!raw) return -1;
        if (strcmp(tag, "integer") == 0) {
            size_t a = 0, b = 0;
            if (!xml_trim_range(raw, n, &a, &b)) {
                free(raw);
                xml_fail(x, "empty <integer>");
                return -1;
            }
            char tmp[128];
            if (b - a >= sizeof(tmp)) {
                free(raw);
                xml_fail(x, "<integer> too long");
                return -1;
            }
            memcpy(tmp, raw + a, b - a);
            tmp[b - a] = '\0';
            char *end = NULL;
            errno = 0;
            long long v = strtoll(tmp, &end, 10);
            if (errno != 0 || !end || *end != '\0') {
                free(raw);
                xml_fail(x, "invalid <integer>");
                return -1;
            }
            free(raw);
            *out = mb_h_io_number_ll(v);
            if (!*out) { xml_fail(x, "out of memory"); return -1; }
            return 0;
        }
        if (strcmp(tag, "real") == 0) {
            size_t a = 0, b = 0;
            if (!xml_trim_range(raw, n, &a, &b)) {
                free(raw);
                xml_fail(x, "empty <real>");
                return -1;
            }
            char tmp[256];
            if (b - a >= sizeof(tmp)) {
                free(raw);
                xml_fail(x, "<real> too long");
                return -1;
            }
            memcpy(tmp, raw + a, b - a);
            tmp[b - a] = '\0';
            char *end = NULL;
            errno = 0;
            double d = strtod(tmp, &end);
            if (errno != 0 || !end || *end != '\0' || !isfinite(d)) {
                free(raw);
                xml_fail(x, "invalid <real>");
                return -1;
            }
            free(raw);
            *out = mb_h_io_number_double(d);
            if (!*out) { xml_fail(x, "out of memory"); return -1; }
            return 0;
        }
        if (strcmp(tag, "date") == 0) {
            size_t a = 0, b = 0;
            if (!xml_trim_range(raw, n, &a, &b)) {
                free(raw);
                xml_fail(x, "empty <date>");
                return -1;
            }
            char tmp[64];
            if (b - a >= sizeof(tmp)) {
                free(raw);
                xml_fail(x, "<date> too long");
                return -1;
            }
            memcpy(tmp, raw + a, b - a);
            tmp[b - a] = '\0';
            double epoch = 0.0;
            int ok = mb_fio_parse_date_iso8601(tmp, &epoch);
            free(raw);
            if (!ok) { xml_fail(x, "invalid <date>"); return -1; }
            *out = mb_h_io_nsdate_new(epoch);
            if (!*out) { xml_fail(x, "out of memory"); return -1; }
            return 0;
        }
        /* data */
        size_t dlen = 0;
        char derr[256] = {0};
        uint8_t *decoded = base64_decode(raw, n, &dlen, derr, sizeof(derr));
        free(raw);
        if (!decoded) {
            xml_fail(x, "%s", derr[0] ? derr : "invalid <data>");
            return -1;
        }
        *out = mb_h_io_data(decoded, dlen);
        free(decoded);
        if (!*out) { xml_fail(x, "out of memory"); return -1; }
        return 0;
    }
    if (strcmp(tag, "true") == 0 || strcmp(tag, "false") == 0) {
        return xml_parse_number_bool(x, out, strcmp(tag, "true") == 0,
                                     selfclose);
    }
    xml_fail(x, "unsupported property list element <%s>", tag);
    return -1;
}

static int xml_parse_document(const char *bytes, size_t len, void **out,
                              char *err, size_t errlen) {
    xml_t x;
    memset(&x, 0, sizeof(x));
    x.s = bytes;
    x.len = len;
    x.err = err;
    x.errlen = errlen;
    if (err && errlen) err[0] = '\0';
    if (!bytes || len == 0) {
        plist_err(err, errlen, "empty property list data");
        return -1;
    }
    if (len >= 3 && (uint8_t)bytes[0] == 0xEF &&
        (uint8_t)bytes[1] == 0xBB && (uint8_t)bytes[2] == 0xBF)
        x.pos = 3;
    xml_skip_misc(&x);
    if (x.failed) return -1;
    char tag[64];
    int selfclose = 0;
    if (xml_read_open(&x, tag, sizeof(tag), &selfclose) != 0) return -1;
    if (strcmp(tag, "plist") != 0) {
        xml_fail(&x, "expected <plist>, got <%s>", tag);
        return -1;
    }
    if (selfclose) {
        xml_fail(&x, "empty <plist/>");
        return -1;
    }
    xml_skip_misc(&x);
    if (x.failed) return -1;
    void *root = NULL;
    if (xml_parse_value(&x, &root, 0) != 0) return -1;
    xml_skip_misc(&x);
    if (x.failed) return -1;
    if (xml_expect_close(&x, "plist") != 0) return -1;
    xml_skip_misc(&x);
    if (x.failed) return -1;
    while (x.pos < x.len) {
        if (x.s[x.pos] != ' ' && x.s[x.pos] != '\t' && x.s[x.pos] != '\r' &&
            x.s[x.pos] != '\n') {
            xml_fail(&x, "trailing data after </plist>");
            return -1;
        }
        x.pos++;
    }
    *out = root;
    return 0;
}

/* ------------------------------------------------------------ CF -> NS conversion */

static void *plist_convert_cf(CFTypeRef cf, int depth, char *err,
                              size_t errlen) {
    if (!cf) {
        plist_err(err, errlen, "empty CF property list object");
        return NULL;
    }
    if (depth > PLIST_MAX_DEPTH) {
        plist_err(err, errlen, "property list nesting exceeds %d",
                  PLIST_MAX_DEPTH);
        return NULL;
    }
    CFTypeID tid = CFGetTypeID(cf);
    if (tid == CFStringGetTypeID()) {
        CFIndex units = CFStringGetLength((CFStringRef)cf);
        if (units < 0 || (unsigned long)units > PLIST_MAX_COUNT) {
            plist_err(err, errlen, "CFString too long");
            return NULL;
        }
        size_t cap = (size_t)units * 4 + 2;
        char *buf = (char *)malloc(cap);
        if (!buf) { plist_err(err, errlen, "out of memory"); return NULL; }
        if (!CFStringGetCString((CFStringRef)cf, buf, (CFIndex)cap,
                                kCFStringEncodingUTF8)) {
            free(buf);
            plist_err(err, errlen, "CFString is not valid UTF-8");
            return NULL;
        }
        size_t n = strlen(buf);
        void *s = mb_h_io_string_len(buf, n);
        free(buf);
        if (!s) plist_err(err, errlen, "out of memory");
        return s;
    }
    if (tid == CFBooleanGetTypeID()) {
        return mb_h_io_number_bool(CFBooleanGetValue((CFBooleanRef)cf));
    }
    if (tid == CFNumberGetTypeID()) {
        CFNumberType nt = CFNumberGetType((CFNumberRef)cf);
        if (nt == kCFNumberFloat32Type || nt == kCFNumberFloat64Type ||
            nt == kCFNumberFloatType || nt == kCFNumberDoubleType ||
            nt == kCFNumberCGFloatType) {
            double d = 0.0;
            if (!CFNumberGetValue((CFNumberRef)cf, kCFNumberFloat64Type, &d)) {
                plist_err(err, errlen, "cannot read CFNumber real");
                return NULL;
            }
            return mb_h_io_number_double(d);
        }
        int64_t v = 0;
        if (!CFNumberGetValue((CFNumberRef)cf, kCFNumberSInt64Type, &v)) {
            plist_err(err, errlen, "cannot read CFNumber integer");
            return NULL;
        }
        return mb_h_io_number_ll((long long)v);
    }
    if (tid == CFDataGetTypeID()) {
        CFIndex len = CFDataGetLength((CFDataRef)cf);
        if (len < 0) { plist_err(err, errlen, "negative CFData length"); return NULL; }
        const UInt8 *bytes = CFDataGetBytePtr((CFDataRef)cf);
        return mb_h_io_data(bytes, (size_t)len);
    }
    if (tid == CFDateGetTypeID()) {
        CFAbsoluteTime at = CFDateGetAbsoluteTime((CFDateRef)cf);
        return mb_h_io_nsdate_new(at + 978307200.0);
    }
    if (tid == CFArrayGetTypeID()) {
        CFIndex count = CFArrayGetCount((CFArrayRef)cf);
        if (count < 0 || (unsigned long)count > PLIST_MAX_COUNT) {
            plist_err(err, errlen, "CFArray too large");
            return NULL;
        }
        const void **items = count ? (const void **)calloc(
            (size_t)count, sizeof(void *)) : NULL;
        if (count && !items) {
            plist_err(err, errlen, "out of memory");
            return NULL;
        }
        for (CFIndex i = 0; i < count; i++) {
            const void *v = CFArrayGetValueAtIndex((CFArrayRef)cf, i);
            void *n = plist_convert_cf((CFTypeRef)v, depth + 1, err, errlen);
            if (!n) { free((void *)items); return NULL; }
            items[i] = n;
        }
        void *arr = mb_h_io_array(items, (size_t)count);
        free((void *)items);
        if (!arr) plist_err(err, errlen, "out of memory");
        return arr;
    }
    if (tid == CFDictionaryGetTypeID()) {
        /* CONTRACT-PRIVATE: agent-d CFDictionary enumeration */
        /* Isolated MB_CF_IMPL access: mb_cf.h has no public
         * CFDictionaryGetKeysAndValues on main 045fc0d. */
        struct __CFDictionary *cd = (struct __CFDictionary *)(uintptr_t)cf;
        if (cd->count < 0 || (unsigned long)cd->count > PLIST_MAX_COUNT) {
            plist_err(err, errlen, "CFDictionary too large");
            return NULL;
        }
        size_t count = (size_t)cd->count;
        const void **keys = count ? (const void **)calloc(count, sizeof(void *)) : NULL;
        const void **vals = count ? (const void **)calloc(count, sizeof(void *)) : NULL;
        if (count && (!keys || !vals)) {
            free((void *)keys); free((void *)vals);
            plist_err(err, errlen, "out of memory");
            return NULL;
        }
        for (size_t i = 0; i < count; i++) {
            const void *ck = cd->keys ? cd->keys[i] : NULL;
            const void *cv = cd->values ? cd->values[i] : NULL;
            if (!ck || CFGetTypeID((CFTypeRef)ck) != CFStringGetTypeID()) {
                free((void *)keys); free((void *)vals);
                plist_err(err, errlen, "plist dictionary key is not a string");
                return NULL;
            }
            void *nk = plist_convert_cf((CFTypeRef)ck, depth + 1, err, errlen);
            if (!nk) { free((void *)keys); free((void *)vals); return NULL; }
            void *nv = plist_convert_cf((CFTypeRef)cv, depth + 1, err, errlen);
            if (!nv) { free((void *)keys); free((void *)vals); return NULL; }
            keys[i] = nk;
            vals[i] = nv;
        }
        void *d = mb_h_io_dictionary(keys, vals, count);
        free((void *)keys);
        free((void *)vals);
        if (!d) plist_err(err, errlen, "out of memory");
        return d;
    }
    plist_err(err, errlen, "unsupported CoreFoundation property list type");
    return NULL;
}

/* ------------------------------------------------------------ XML emitter */

typedef struct {
    io_buf_t *b;
    char *err;
    size_t errlen;
    int failed;
    void *anc[PLIST_MAX_DEPTH];
    int depth;
} plist_emit_t;

static void pe_fail(plist_emit_t *e, const char *fmt, ...) {
    if (e->failed) return;
    e->failed = 1;
    if (!e->err || !e->errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->err, e->errlen, fmt, ap);
    va_end(ap);
}

static void pe_indent(plist_emit_t *e, int depth) {
    for (int i = 0; i < depth; i++) buf_putc(e->b, '\t');
}

static void pe_escape_xml(io_buf_t *b, const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '&': buf_put_cstr(b, "&amp;"); break;
            case '<': buf_put_cstr(b, "&lt;"); break;
            case '>': buf_put_cstr(b, "&gt;"); break;
            case '"': buf_put_cstr(b, "&quot;"); break;
            case '\'': buf_put_cstr(b, "&apos;"); break;
            default: buf_putc(b, c); break;
        }
    }
}

static int plist_number_info(plist_emit_t *e, void *num, int *is_bool,
                             long long *iv, double *dv, int *is_real) {
    *is_bool = 0;
    *is_real = 0;
    const char *enc = (const char *)(uintptr_t)mb_h_io_call_instance(
        num, "objCType", 0, 0, 0, 0);
    char t = enc ? enc[0] : 'q';
    if (t == 'B') {
        *is_bool = 1;
        *iv = mb_h_io_call_instance(num, "boolValue", 0, 0, 0, 0) ? 1 : 0;
        return 0;
    }
    if (t == 'd' || t == 'f') {
        *is_real = 1;
        *dv = mb_nsnumber_double_value(num);
        if (!isfinite(*dv)) {
            pe_fail(e, "non-finite real number");
            return -1;
        }
        return 0;
    }
    if (t == 'Q' || t == 'L' || t == 'I' || t == 'S' || t == 'C') {
        *iv = (long long)mb_h_io_call_instance(num, "unsignedIntegerValue",
                                                0, 0, 0, 0);
    } else {
        *iv = (long long)mb_h_io_call_instance(num, "longLongValue",
                                                0, 0, 0, 0);
    }
    return 0;
}

static int xml_emit_value(plist_emit_t *e, void *obj, int depth) {
    if (e->failed) return -1;
    if (depth > PLIST_MAX_DEPTH) {
        pe_fail(e, "property list nesting exceeds %d", PLIST_MAX_DEPTH);
        return -1;
    }
    if (!obj) { pe_fail(e, "nil property list object"); return -1; }
    for (int i = 0; i < depth; i++) {
        if (e->anc[i] == obj) { pe_fail(e, "cyclic property list"); return -1; }
    }
    e->anc[depth] = obj;

    if (mb_h_io_is_nsdate(obj)) {
        double at = 0.0;
        if (!mb_h_io_nsdate_get(obj, &at)) {
            pe_fail(e, "invalid NSDate object");
            return -1;
        }
        char buf[64];
        if (mb_fio_format_date_utc(at, buf, sizeof(buf)) < 0) {
            pe_fail(e, "NSDate out of range");
            return -1;
        }
        pe_indent(e, depth);
        buf_put_cstr(e->b, "<date>");
        buf_put_cstr(e->b, buf);
        buf_put_cstr(e->b, "</date>\n");
        return e->b->failed ? -1 : 0;
    }
    if (mb_h_io_is_nsnull(obj)) {
        pe_fail(e, "NSNull is not a property list value");
        return -1;
    }
    if (mb_nsstring_is_obj(obj)) {
        size_t len = 0;
        const char *s = mb_h_io_nsstring_cstr(obj, &len);
        if (!s) { pe_fail(e, "invalid NSString"); return -1; }
        if (!mb_h_io_utf8_validate((const uint8_t *)s, len)) {
            pe_fail(e, "NSString is not valid UTF-8");
            return -1;
        }
        pe_indent(e, depth);
        buf_put_cstr(e->b, "<string>");
        pe_escape_xml(e->b, s, len);
        buf_put_cstr(e->b, "</string>\n");
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsdata_is_obj(obj)) {
        const uint8_t *bytes = NULL;
        size_t len = 0;
        if (!mb_h_io_data_get(obj, &bytes, &len)) {
            pe_fail(e, "invalid NSData");
            return -1;
        }
        pe_indent(e, depth);
        buf_put_cstr(e->b, "<data>");
        base64_encode_buf(e->b, bytes, len);
        buf_put_cstr(e->b, "</data>\n");
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsnumber_is_obj(obj)) {
        int is_bool = 0, is_real = 0;
        long long iv = 0;
        double dv = 0.0;
        if (plist_number_info(e, obj, &is_bool, &iv, &dv, &is_real) != 0)
            return -1;
        pe_indent(e, depth);
        if (is_bool) {
            buf_put_cstr(e->b, iv ? "<true/>\n" : "<false/>\n");
        } else if (is_real) {
            char tmp[64];
            snprintf(tmp, sizeof(tmp), "<real>%.17g</real>\n", dv);
            buf_put_cstr(e->b, tmp);
        } else {
            char tmp[64];
            snprintf(tmp, sizeof(tmp), "<integer>%lld</integer>\n", iv);
            buf_put_cstr(e->b, tmp);
        }
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsarray_is_obj(obj)) {
        void **items = NULL;
        size_t count = 0;
        if (!mb_h_io_array_get(obj, &items, &count)) {
            pe_fail(e, "invalid NSArray");
            return -1;
        }
        if (count > PLIST_MAX_COUNT) {
            pe_fail(e, "array too large");
            return -1;
        }
        pe_indent(e, depth);
        buf_put_cstr(e->b, "<array>\n");
        for (size_t i = 0; i < count; i++) {
            if (xml_emit_value(e, items[i], depth + 1) != 0) return -1;
        }
        pe_indent(e, depth);
        buf_put_cstr(e->b, "</array>\n");
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsdictionary_is_obj(obj)) {
        void **keys = NULL, **vals = NULL;
        size_t count = 0;
        if (!mb_h_io_dict_get(obj, &keys, &vals, &count)) {
            pe_fail(e, "invalid NSDictionary");
            return -1;
        }
        if (count > PLIST_MAX_COUNT) {
            pe_fail(e, "dictionary too large");
            return -1;
        }
        pe_indent(e, depth);
        buf_put_cstr(e->b, "<dict>\n");
        for (size_t i = 0; i < count; i++) {
            void *k = keys ? keys[i] : NULL;
            void *v = vals ? vals[i] : NULL;
            if (!k || !mb_nsstring_is_obj(k)) {
                pe_fail(e, "property list dictionary key is not a string");
                return -1;
            }
            size_t klen = 0;
            const char *ks = mb_h_io_nsstring_cstr(k, &klen);
            if (!ks || !mb_h_io_utf8_validate((const uint8_t *)ks, klen)) {
                pe_fail(e, "invalid dictionary key string");
                return -1;
            }
            pe_indent(e, depth + 1);
            buf_put_cstr(e->b, "<key>");
            pe_escape_xml(e->b, ks, klen);
            buf_put_cstr(e->b, "</key>\n");
            if (xml_emit_value(e, v, depth + 1) != 0) return -1;
        }
        pe_indent(e, depth);
        buf_put_cstr(e->b, "</dict>\n");
        return e->b->failed ? -1 : 0;
    }
    pe_fail(e, "unsupported property list object type");
    return -1;
}

static int plist_emit_xml(void *plist, io_buf_t *out, char *err,
                          size_t errlen) {
    plist_emit_t e;
    memset(&e, 0, sizeof(e));
    e.b = out;
    e.err = err;
    e.errlen = errlen;
    buf_put_cstr(out,
                 "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                 "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                 "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                 "<plist version=\"1.0\">\n");
    if (out->failed) { pe_fail(&e, "out of memory"); return -1; }
    if (xml_emit_value(&e, plist, 0) != 0) return -1;
    buf_put_cstr(out, "</plist>\n");
    if (out->failed) { pe_fail(&e, "out of memory"); return -1; }
    if (e.failed) return -1;
    return 0;
}

/* ------------------------------------------------------------ binary emitter */

typedef enum {
    BP_BOOL, BP_INT, BP_REAL, BP_DATE, BP_DATA, BP_STR, BP_ARRAY, BP_DICT,
    BP_NULL
} bp_kind_t;

typedef struct {
    bp_kind_t kind;
    int bval;
    int64_t ival;
    double dval;
    const uint8_t *bytes;
    size_t len;
    const char *str;
    int *kids;
    int *keys;
    int *vals;
    size_t n;
} bp_node_t;

typedef struct {
    bp_node_t *nodes;
    size_t count, cap;
    void *anc[PLIST_MAX_DEPTH];
    int depth;
    char *err;
    size_t errlen;
    int failed;
} bp_writer_t;

static void bp_fail(bp_writer_t *w, const char *fmt, ...) {
    if (w->failed) return;
    w->failed = 1;
    if (!w->err || !w->errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(w->err, w->errlen, fmt, ap);
    va_end(ap);
}

static int bp_new_node(bp_writer_t *w, bp_kind_t kind) {
    if (w->count == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 64;
        if (cap > PLIST_MAX_COUNT) {
            bp_fail(w, "too many property list objects");
            return -1;
        }
        bp_node_t *n = (bp_node_t *)realloc(w->nodes, cap * sizeof(*n));
        if (!n) { bp_fail(w, "out of memory"); return -1; }
        w->nodes = n;
        w->cap = cap;
    }
    int idx = (int)w->count;
    bp_node_t *n = &w->nodes[w->count++];
    memset(n, 0, sizeof(*n));
    n->kind = kind;
    return idx;
}

static int bp_add_value(bp_writer_t *w, void *obj, int depth) {
    if (w->failed) return -1;
    if (depth > PLIST_MAX_DEPTH) {
        bp_fail(w, "property list nesting exceeds %d", PLIST_MAX_DEPTH);
        return -1;
    }
    if (!obj) { bp_fail(w, "nil property list object"); return -1; }
    for (int i = 0; i < depth; i++)
        if (w->anc[i] == obj) { bp_fail(w, "cyclic property list"); return -1; }
    w->anc[depth] = obj;

    if (mb_h_io_is_nsdate(obj)) {
        double at = 0.0;
        if (!mb_h_io_nsdate_get(obj, &at) || !isfinite(at)) {
            bp_fail(w, "invalid NSDate");
            return -1;
        }
        int idx = bp_new_node(w, BP_DATE);
        if (idx < 0) return -1;
        w->nodes[idx].dval = at;
        return idx;
    }
    if (mb_h_io_is_nsnull(obj)) {
        int idx = bp_new_node(w, BP_NULL);
        if (idx < 0) return -1;
        return idx;
    }
    if (mb_nsstring_is_obj(obj)) {
        size_t len = 0;
        const char *s = mb_h_io_nsstring_cstr(obj, &len);
        if (!s) { bp_fail(w, "invalid NSString"); return -1; }
        if (!mb_h_io_utf8_validate((const uint8_t *)s, len)) {
            bp_fail(w, "NSString is not valid UTF-8");
            return -1;
        }
        int idx = bp_new_node(w, BP_STR);
        if (idx < 0) return -1;
        w->nodes[idx].str = s;
        w->nodes[idx].len = len;
        return idx;
    }
    if (mb_nsdata_is_obj(obj)) {
        const uint8_t *bytes = NULL;
        size_t len = 0;
        if (!mb_h_io_data_get(obj, &bytes, &len)) {
            bp_fail(w, "invalid NSData");
            return -1;
        }
        int idx = bp_new_node(w, BP_DATA);
        if (idx < 0) return -1;
        w->nodes[idx].bytes = bytes;
        w->nodes[idx].len = len;
        return idx;
    }
    if (mb_nsnumber_is_obj(obj)) {
        int is_bool = 0, is_real = 0;
        long long iv = 0;
        double dv = 0.0;
        plist_emit_t dummy;
        memset(&dummy, 0, sizeof(dummy));
        char errbuf[128] = {0};
        dummy.err = errbuf;
        dummy.errlen = sizeof(errbuf);
        if (plist_number_info(&dummy, obj, &is_bool, &iv, &dv, &is_real) != 0) {
            bp_fail(w, "%s", dummy.failed && errbuf[0] ? errbuf :
                    "invalid NSNumber");
            return -1;
        }
        if (is_bool) {
            int idx = bp_new_node(w, BP_BOOL);
            if (idx < 0) return -1;
            w->nodes[idx].bval = iv != 0;
            return idx;
        }
        if (is_real) {
            int idx = bp_new_node(w, BP_REAL);
            if (idx < 0) return -1;
            w->nodes[idx].dval = dv;
            return idx;
        }
        int idx = bp_new_node(w, BP_INT);
        if (idx < 0) return -1;
        w->nodes[idx].ival = (int64_t)iv;
        return idx;
    }
    if (mb_nsarray_is_obj(obj)) {
        void **items = NULL;
        size_t count = 0;
        if (!mb_h_io_array_get(obj, &items, &count)) {
            bp_fail(w, "invalid NSArray");
            return -1;
        }
        if (count > PLIST_MAX_COUNT) {
            bp_fail(w, "array too large");
            return -1;
        }
        int idx = bp_new_node(w, BP_ARRAY);
        if (idx < 0) return -1;
        int *kids = count ? (int *)calloc(count, sizeof(int)) : NULL;
        if (count && !kids) { bp_fail(w, "out of memory"); return -1; }
        for (size_t i = 0; i < count; i++) {
            int k = bp_add_value(w, items ? items[i] : NULL, depth + 1);
            if (k < 0) { free(kids); return -1; }
            kids[i] = k;
        }
        w->nodes[idx].kids = kids;
        w->nodes[idx].n = count;
        return idx;
    }
    if (mb_nsdictionary_is_obj(obj)) {
        void **keys = NULL, **vals = NULL;
        size_t count = 0;
        if (!mb_h_io_dict_get(obj, &keys, &vals, &count)) {
            bp_fail(w, "invalid NSDictionary");
            return -1;
        }
        if (count > PLIST_MAX_COUNT) {
            bp_fail(w, "dictionary too large");
            return -1;
        }
        int idx = bp_new_node(w, BP_DICT);
        if (idx < 0) return -1;
        int *kid = count ? (int *)calloc(count, sizeof(int)) : NULL;
        int *vid = count ? (int *)calloc(count, sizeof(int)) : NULL;
        if (count && (!kid || !vid)) {
            free(kid); free(vid);
            bp_fail(w, "out of memory");
            return -1;
        }
        for (size_t i = 0; i < count; i++) {
            void *k = keys ? keys[i] : NULL;
            if (!k || !mb_nsstring_is_obj(k)) {
                free(kid); free(vid);
                bp_fail(w, "property list dictionary key is not a string");
                return -1;
            }
            int ki = bp_add_value(w, k, depth + 1);
            if (ki < 0) { free(kid); free(vid); return -1; }
            int vi = bp_add_value(w, vals ? vals[i] : NULL, depth + 1);
            if (vi < 0) { free(kid); free(vid); return -1; }
            kid[i] = ki;
            vid[i] = vi;
        }
        w->nodes[idx].keys = kid;
        w->nodes[idx].vals = vid;
        w->nodes[idx].n = count;
        return idx;
    }
    bp_fail(w, "unsupported property list object type");
    return -1;
}

static void bp_free_nodes(bp_writer_t *w) {
    for (size_t i = 0; i < w->count; i++) {
        free(w->nodes[i].kids);
        free(w->nodes[i].keys);
        free(w->nodes[i].vals);
    }
    free(w->nodes);
    w->nodes = NULL;
    w->count = w->cap = 0;
}

static void bp_put_count(io_buf_t *b, uint8_t base, uint64_t count) {
    if (count < 15) {
        buf_putc(b, (int)(base | (uint8_t)count));
        return;
    }
    buf_putc(b, (int)(base | 0x0F));
    if (count <= 0xFF) {
        buf_putc(b, 0x10);
        buf_put_be(b, count, 1);
    } else if (count <= 0xFFFF) {
        buf_putc(b, 0x11);
        buf_put_be(b, count, 2);
    } else if (count <= 0xFFFFFFFFu) {
        buf_putc(b, 0x12);
        buf_put_be(b, count, 4);
    } else {
        buf_putc(b, 0x13);
        buf_put_be(b, count, 8);
    }
}

static int plist_emit_binary(void *plist, io_buf_t *out, char *err,
                             size_t errlen) {
    bp_writer_t w;
    memset(&w, 0, sizeof(w));
    w.err = err;
    w.errlen = errlen;
    if (err && errlen) err[0] = '\0';
    int root = bp_add_value(&w, plist, 0);
    if (root < 0) { bp_free_nodes(&w); return -1; }
    (void)root; /* first added node is object 0 */

    size_t nobj = w.count;
    int ref_size = 1;
    if (nobj > 0xFF) ref_size = 2;
    if (nobj > 0xFFFF) ref_size = 4;
    if (nobj > 0xFFFFFFFFu) ref_size = 8;

    buf_put(out, "bplist00", 8);
    size_t *offsets = (size_t *)calloc(nobj ? nobj : 1, sizeof(size_t));
    if (!offsets) { bp_fail(&w, "out of memory"); bp_free_nodes(&w); return -1; }
    int failed = 0;
    for (size_t i = 0; i < nobj && !failed; i++) {
        bp_node_t *n = &w.nodes[i];
        offsets[i] = out->len;
        switch (n->kind) {
            case BP_NULL:
                buf_putc(out, 0x00);
                break;
            case BP_BOOL:
                buf_putc(out, n->bval ? 0x09 : 0x08);
                break;
            case BP_INT:
                buf_putc(out, 0x13);
                buf_put_be(out, (uint64_t)n->ival, 8);
                break;
            case BP_REAL: {
                uint64_t bits = 0;
                memcpy(&bits, &n->dval, sizeof(bits));
                buf_putc(out, 0x23);
                buf_put_be(out, bits, 8);
                break;
            }
            case BP_DATE: {
                double abs = n->dval - 978307200.0;
                uint64_t bits = 0;
                memcpy(&bits, &abs, sizeof(bits));
                buf_putc(out, 0x33);
                buf_put_be(out, bits, 8);
                break;
            }
            case BP_DATA:
                bp_put_count(out, 0x40, n->len);
                buf_put(out, n->bytes, n->len);
                break;
            case BP_STR: {
                int ascii = 1;
                for (size_t k = 0; k < n->len; k++)
                    if ((unsigned char)n->str[k] >= 0x80) { ascii = 0; break; }
                if (ascii) {
                    bp_put_count(out, 0x50, n->len);
                    buf_put(out, n->str, n->len);
                } else {
                    uint16_t *units = NULL;
                    size_t nunits = 0;
                    if (mb_h_io_utf8_to_utf16((const uint8_t *)n->str,
                                              n->len, &units,
                                              &nunits) != 0) {
                        bp_fail(&w, "NSString is not valid UTF-8");
                        failed = 1;
                        break;
                    }
                    bp_put_count(out, 0x60, nunits);
                    for (size_t k = 0; k < nunits; k++)
                        buf_put_be(out, units[k], 2);
                    free(units);
                }
                break;
            }
            case BP_ARRAY:
                bp_put_count(out, 0xA0, n->n);
                for (size_t k = 0; k < n->n; k++)
                    buf_put_be(out, (uint64_t)n->kids[k], ref_size);
                break;
            case BP_DICT:
                bp_put_count(out, 0xD0, n->n);
                for (size_t k = 0; k < n->n; k++)
                    buf_put_be(out, (uint64_t)n->keys[k], ref_size);
                for (size_t k = 0; k < n->n; k++)
                    buf_put_be(out, (uint64_t)n->vals[k], ref_size);
                break;
        }
        if (out->failed) { bp_fail(&w, "out of memory"); failed = 1; }
    }
    if (failed) {
        free(offsets);
        bp_free_nodes(&w);
        return -1;
    }
    size_t offset_table = out->len;
    int off_size = 1;
    if (offset_table > 0xFF) off_size = 2;
    if (offset_table > 0xFFFF) off_size = 4;
    if (offset_table > 0xFFFFFFFFu) off_size = 8;
    for (size_t i = 0; i < nobj; i++)
        buf_put_be(out, offsets[i], off_size);
    for (int i = 0; i < 6; i++) buf_putc(out, 0);
    buf_putc(out, off_size);
    buf_putc(out, ref_size);
    buf_put_be(out, nobj, 8);
    buf_put_be(out, 0, 8);
    buf_put_be(out, offset_table, 8);
    free(offsets);
    bp_free_nodes(&w);
    if (out->failed) {
        plist_err(err, errlen, "out of memory");
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------ public internals */

void *mb_h_io_plist_parse_bytes(const uint8_t *bytes, size_t len,
                                uint64_t *format_out, void **errp) {
    if (errp) *errp = NULL;
    if (format_out) *format_out = 0;
    if (!bytes || len == 0) {
        mb_h_io_set_error((void *)errp, 3840, "empty property list data");
        return NULL;
    }
    if (len >= 8 && memcmp(bytes, "bplist00", 8) == 0) {
        void *herr = NULL;
        void *hobj = mb_h_io_bplist_parse_foundation(bytes, len, &herr);
        if (hobj) {
            if (format_out) *format_out = NSPropertyListBinaryFormat_v1_0;
            return hobj;
        }
        CFTypeRef root = CFBinaryPListCreate(NULL, bytes, len);
        if (!root) {
            const char *cf = mb_cf_last_error();
            mb_h_io_set_error((void *)errp, 3840, "%s",
                              cf && *cf ? cf : "invalid bplist00");
            return NULL;
        }
        char err[512] = {0};
        void *obj = plist_convert_cf(root, 0, err, sizeof(err));
        CFRelease(root);
        if (!obj) {
            mb_h_io_set_error((void *)errp, 3840, "%s",
                              err[0] ? err : "unsupported bplist content");
            return NULL;
        }
        if (format_out) *format_out = NSPropertyListBinaryFormat_v1_0;
        return obj;
    }
    char err[512] = {0};
    void *root = NULL;
    if (xml_parse_document((const char *)bytes, len, &root, err,
                           sizeof(err)) != 0) {
        mb_h_io_set_error((void *)errp, 3840, "%s",
                          err[0] ? err : "invalid XML property list");
        return NULL;
    }
    if (format_out) *format_out = NSPropertyListXMLFormat_v1_0;
    return root;
}

int mb_h_io_plist_emit_bytes(void *plist, uint64_t format, uint64_t options,
                             uint8_t **out, size_t *len, void **errp) {
    if (out) *out = NULL;
    if (len) *len = 0;
    if (errp) *errp = NULL;
    if (!out || !len || !plist) {
        mb_h_io_set_error((void *)errp, 3850, "invalid property list emit arguments");
        return 0;
    }
    if (options != 0 && options != NSPropertyListMutableContainers &&
        options != NSPropertyListMutableContainersAndLeaves) {
        mb_h_io_set_error((void *)errp, 3850,
                          "unsupported property list options 0x%llx",
                          (unsigned long long)options);
        return 0;
    }
    if (format != NSPropertyListXMLFormat_v1_0 &&
        format != NSPropertyListBinaryFormat_v1_0) {
        mb_h_io_set_error((void *)errp, 3850,
                          "unsupported property list format %llu",
                          (unsigned long long)format);
        return 0;
    }
    io_buf_t b;
    memset(&b, 0, sizeof(b));
    char err[512] = {0};
    int rc;
    if (format == NSPropertyListXMLFormat_v1_0)
        rc = plist_emit_xml(plist, &b, err, sizeof(err));
    else
        rc = plist_emit_binary(plist, &b, err, sizeof(err));
    if (rc != 0 || b.failed) {
        buf_free(&b);
        mb_h_io_set_error((void *)errp, 3850, "%s",
                          err[0] ? err : "cannot emit property list");
        return 0;
    }
    *out = b.data;
    *len = b.len;
    return 1;
}

/* ------------------------------------------------------------ class methods */

static void *plist_make_mutable(void *obj, int leaves, int depth) {
    if (!obj || depth > PLIST_MAX_DEPTH) return obj;
    if (mb_h_io_is_nsnull(obj) || mb_nsnumber_is_obj(obj) ||
        mb_nsdata_is_obj(obj) || mb_h_io_is_nsdate(obj))
        return obj;
    if (mb_nsarray_is_obj(obj)) {
        void **items = NULL;
        size_t n = 0;
        if (!mb_h_io_array_get(obj, &items, &n)) return obj;
        void *ma = mb_h_io_mutable_array_new();
        if (!ma) return obj;
        objc_autorelease(ma);
        for (size_t i = 0; i < n; i++) {
            void *it = plist_make_mutable(items ? items[i] : NULL, leaves,
                                          depth + 1);
            if (it) mb_h_io_call_instance(ma, "addObject:", U(it), 0, 0, 0);
        }
        return ma;
    }
    if (mb_nsdictionary_is_obj(obj)) {
        void **keys = NULL, **vals = NULL;
        size_t n = 0;
        if (!mb_h_io_dict_get(obj, &keys, &vals, &n)) return obj;
        void *md = mb_h_io_mutable_dict_new();
        if (!md) return obj;
        objc_autorelease(md);
        for (size_t i = 0; i < n; i++) {
            void *k = plist_make_mutable(keys ? keys[i] : NULL, leaves,
                                         depth + 1);
            void *v = plist_make_mutable(vals ? vals[i] : NULL, leaves,
                                         depth + 1);
            if (k && v) mb_h_io_dict_set(md, k, v);
        }
        return md;
    }
    if (leaves && mb_nsstring_is_obj(obj)) {
        void *mc = (void *)mb_foundation_nsmutablestring_class();
        if (!mc) return obj;
        void *ms = (void *)(uintptr_t)mb_h_io_call_class(
            mc, "stringWithString:", U(obj), 0, 0, 0);
        return ms ? ms : obj;
    }
    return obj;
}

static u64 pl_class_withData(ARGS6) {
    (void)sel;
    mb_h_io_clear_error((void *)(uintptr_t)a5);
    if (a3 != 0 && a3 != NSPropertyListMutableContainers &&
        a3 != NSPropertyListMutableContainersAndLeaves) {
        mb_h_io_set_error((void *)(uintptr_t)a5, 3840,
                          "unsupported property list options 0x%llx",
                          (unsigned long long)a3);
        return 0;
    }
    const uint8_t *bytes = NULL;
    size_t len = 0;
    if (!mb_h_io_data_get(P(a2), &bytes, &len)) {
        mb_h_io_set_error((void *)(uintptr_t)a5, 3840,
                          "propertyListWithData: argument is not NSData");
        return 0;
    }
    uint64_t fmt = 0;
    void *err = NULL;
    void *obj = mb_h_io_plist_parse_bytes(bytes, len, &fmt, &err);
    if (!obj) {
        if (err) {
            void **dst = (void **)(uintptr_t)a5;
            if (dst) *dst = err;
        }
        return 0;
    }
    if (a3 == NSPropertyListMutableContainers ||
        a3 == NSPropertyListMutableContainersAndLeaves)
        obj = plist_make_mutable(obj,
                                 a3 == NSPropertyListMutableContainersAndLeaves,
                                 0);
    if (a4) {
        uint64_t *fmtp = (uint64_t *)(uintptr_t)a4;
        *fmtp = fmt;
    }
    return U(obj);
}

static u64 pl_class_dataWithPlist(ARGS6) {
    (void)sel;
    mb_h_io_clear_error((void *)(uintptr_t)a5);
    if (a4 != 0 && a4 != NSPropertyListMutableContainers &&
        a4 != NSPropertyListMutableContainersAndLeaves) {
        mb_h_io_set_error((void *)(uintptr_t)a5, 3850,
                          "unsupported property list options 0x%llx",
                          (unsigned long long)a4);
        return 0;
    }
    uint8_t *bytes = NULL;
    size_t len = 0;
    void *err = NULL;
    if (!mb_h_io_plist_emit_bytes(P(a2), a3, a4, &bytes, &len, &err)) {
        if (err) {
            void **dst = (void **)(uintptr_t)a5;
            if (dst) *dst = err;
        }
        return 0;
    }
    void *data = mb_h_io_data(bytes, len);
    free(bytes);
    return U(data);
}

static u64 pl_class_isValid(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (!a2) return 0;
    if (a3 != NSPropertyListXMLFormat_v1_0 &&
        a3 != NSPropertyListBinaryFormat_v1_0)
        return 0;
    uint8_t *bytes = NULL;
    size_t len = 0;
    void *err = NULL;
    if (!mb_h_io_plist_emit_bytes(P(a2), a3, 0, &bytes, &len, &err))
        return 0;
    free(bytes);
    return 1;
}

static const mb_host_method_t *plist_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"propertyListWithData:options:format:error:",
         "@48@0:8@16Q24^Q32^@40", (void *)pl_class_withData},
        {"dataWithPropertyList:format:options:error:",
         "@48@0:8@16Q24Q32^@40", (void *)pl_class_dataWithPlist},
        {"propertyList:isValidForFormat:", "c32@0:8@16Q24",
         (void *)pl_class_isValid},
        {NULL, NULL, NULL}
    };
    return m;
}

static mb_class_t *g_plist_cls;

void *mb_h_io_register_plist(void) {
    if (g_plist_cls) return g_plist_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_plist_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSPropertyListSerialization", (void *)super, 8, NULL,
        plist_class_methods());
    return g_plist_cls;
}

void *NSPropertyListSerialization_class(void) {
    return (void *)mb_h_io_register_plist();
}
