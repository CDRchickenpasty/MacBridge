/*
 * ns_json.c — NSJSONSerialization: strict minimal JSON parser/emitter
 * (strings, numbers, true/false, null, arrays, dictionaries) plus the
 * supporting NSNull singleton class.  No options or streaming in this
 * ticket; nonzero options are an explicit error when an NSError ** exists.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <math.h>
#include <errno.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define JSON_MAX_DEPTH 256
#define JSON_MAX_COUNT (1u << 20)
#define JSON_MAX_OUTPUT (64u * 1024u * 1024u)

typedef struct {
    uint8_t *data;
    size_t len, cap;
    int failed;
} jbuf_t;

static void jbuf_free(jbuf_t *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
    b->failed = 0;
}

static int jbuf_reserve(jbuf_t *b, size_t extra) {
    if (b->failed) return 0;
    if (extra > JSON_MAX_OUTPUT || b->len > JSON_MAX_OUTPUT - extra) {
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

static void jbuf_put(jbuf_t *b, const void *p, size_t n) {
    if (!n) return;
    if (!jbuf_reserve(b, n)) return;
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void jbuf_putc(jbuf_t *b, int c) {
    uint8_t v = (uint8_t)c;
    jbuf_put(b, &v, 1);
}

static void jbuf_put_cstr(jbuf_t *b, const char *s) {
    if (s) jbuf_put(b, s, strlen(s));
}

static void jbuf_put_cp(jbuf_t *b, uint32_t cp) {
    if (cp < 0x80) {
        jbuf_putc(b, (int)cp);
    } else if (cp < 0x800) {
        jbuf_putc(b, (int)(0xC0 | (cp >> 6)));
        jbuf_putc(b, (int)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        jbuf_putc(b, (int)(0xE0 | (cp >> 12)));
        jbuf_putc(b, (int)(0x80 | ((cp >> 6) & 0x3F)));
        jbuf_putc(b, (int)(0x80 | (cp & 0x3F)));
    } else {
        jbuf_putc(b, (int)(0xF0 | (cp >> 18)));
        jbuf_putc(b, (int)(0x80 | ((cp >> 12) & 0x3F)));
        jbuf_putc(b, (int)(0x80 | ((cp >> 6) & 0x3F)));
        jbuf_putc(b, (int)(0x80 | (cp & 0x3F)));
    }
}

/* ------------------------------------------------------------ JSON parser */

typedef struct {
    const uint8_t *s;
    size_t len, pos;
    char *err;
    size_t errlen;
    int failed;
    int depth;
} json_t;

static void json_fail(json_t *j, const char *fmt, ...) {
    if (j->failed) return;
    j->failed = 1;
    if (!j->err || !j->errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(j->err, j->errlen, fmt, ap);
    va_end(ap);
}

static void json_ws(json_t *j) {
    while (j->pos < j->len) {
        uint8_t c = j->s[j->pos];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
        j->pos++;
    }
}

static int json_hex4(json_t *j, uint32_t *out) {
    if (j->pos + 4 > j->len) { json_fail(j, "truncated \\u escape"); return -1; }
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int c = j->s[j->pos++];
        int h;
        if (c >= '0' && c <= '9') h = c - '0';
        else if (c >= 'a' && c <= 'f') h = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') h = c - 'A' + 10;
        else { json_fail(j, "invalid \\u escape"); return -1; }
        v = (v << 4) | (uint32_t)h;
    }
    *out = v;
    return 0;
}

static int json_parse_string(json_t *j, char **out, size_t *out_len) {
    if (j->pos >= j->len || j->s[j->pos] != '"') {
        json_fail(j, "expected string");
        return -1;
    }
    j->pos++;
    jbuf_t b;
    memset(&b, 0, sizeof(b));
    int closed = 0;
    while (j->pos < j->len) {
        uint8_t c = j->s[j->pos++];
        if (c == '"') { closed = 1; break; }
        if (c == '\\') {
            if (j->pos >= j->len) {
                json_fail(j, "truncated escape");
                jbuf_free(&b);
                return -1;
            }
            uint8_t e = j->s[j->pos++];
            switch (e) {
                case '"': jbuf_putc(&b, '"'); break;
                case '\\': jbuf_putc(&b, '\\'); break;
                case '/': jbuf_putc(&b, '/'); break;
                case 'b': jbuf_putc(&b, '\b'); break;
                case 'f': jbuf_putc(&b, '\f'); break;
                case 'n': jbuf_putc(&b, '\n'); break;
                case 'r': jbuf_putc(&b, '\r'); break;
                case 't': jbuf_putc(&b, '\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (json_hex4(j, &cp) != 0) {
                        jbuf_free(&b);
                        return -1;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (j->pos + 2 > j->len || j->s[j->pos] != '\\' ||
                            j->s[j->pos + 1] != 'u') {
                            json_fail(j, "missing low surrogate");
                            jbuf_free(&b);
                            return -1;
                        }
                        j->pos += 2;
                        uint32_t lo = 0;
                        if (json_hex4(j, &lo) != 0) {
                            jbuf_free(&b);
                            return -1;
                        }
                        if (lo < 0xDC00 || lo > 0xDFFF) {
                            json_fail(j, "invalid low surrogate");
                            jbuf_free(&b);
                            return -1;
                        }
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        json_fail(j, "unexpected low surrogate");
                        jbuf_free(&b);
                        return -1;
                    }
                    jbuf_put_cp(&b, cp);
                    break;
                }
                default:
                    json_fail(j, "invalid escape");
                    jbuf_free(&b);
                    return -1;
            }
        } else {
            if (c < 0x20) {
                json_fail(j, "unescaped control character");
                jbuf_free(&b);
                return -1;
            }
            jbuf_putc(&b, c);
        }
        if (b.failed) {
            json_fail(j, "out of memory");
            jbuf_free(&b);
            return -1;
        }
    }
    if (!closed) {
        json_fail(j, "unterminated string");
        jbuf_free(&b);
        return -1;
    }
    if (!mb_h_io_utf8_validate(b.data, b.len)) {
        json_fail(j, "invalid UTF-8 in string");
        jbuf_free(&b);
        return -1;
    }
    if (out_len) *out_len = b.len;
    if (!b.data) {
        b.data = (uint8_t *)malloc(1);
        if (!b.data) {
            json_fail(j, "out of memory");
            return -1;
        }
    }
    *out = (char *)b.data;
    return 0;
}

static int json_parse_value(json_t *j, void **out, int depth);

static int json_parse_number(json_t *j, void **out) {
    size_t start = j->pos;
    if (j->pos < j->len && j->s[j->pos] == '-') j->pos++;
    if (j->pos >= j->len) { json_fail(j, "truncated number"); return -1; }
    if (j->s[j->pos] == '0') {
        j->pos++;
        if (j->pos < j->len && j->s[j->pos] >= '0' && j->s[j->pos] <= '9') {
            json_fail(j, "leading zero in number");
            return -1;
        }
    } else if (j->s[j->pos] >= '1' && j->s[j->pos] <= '9') {
        while (j->pos < j->len && j->s[j->pos] >= '0' &&
               j->s[j->pos] <= '9') j->pos++;
    } else {
        json_fail(j, "invalid number");
        return -1;
    }
    int is_float = 0;
    if (j->pos < j->len && j->s[j->pos] == '.') {
        is_float = 1;
        j->pos++;
        if (j->pos >= j->len || j->s[j->pos] < '0' || j->s[j->pos] > '9') {
            json_fail(j, "missing fraction digits");
            return -1;
        }
        while (j->pos < j->len && j->s[j->pos] >= '0' &&
               j->s[j->pos] <= '9') j->pos++;
    }
    if (j->pos < j->len && (j->s[j->pos] == 'e' || j->s[j->pos] == 'E')) {
        is_float = 1;
        j->pos++;
        if (j->pos < j->len && (j->s[j->pos] == '+' || j->s[j->pos] == '-'))
            j->pos++;
        if (j->pos >= j->len || j->s[j->pos] < '0' || j->s[j->pos] > '9') {
            json_fail(j, "missing exponent digits");
            return -1;
        }
        while (j->pos < j->len && j->s[j->pos] >= '0' &&
               j->s[j->pos] <= '9') j->pos++;
    }
    size_t tlen = j->pos - start;
    if (tlen >= 256) { json_fail(j, "number too long"); return -1; }
    char tmp[256];
    memcpy(tmp, j->s + start, tlen);
    tmp[tlen] = '\0';
    char *end = NULL;
    errno = 0;
    if (is_float) {
        double d = strtod(tmp, &end);
        if (errno != 0 || !end || *end != '\0' || !isfinite(d)) {
            json_fail(j, "invalid number");
            return -1;
        }
        *out = mb_h_io_number_double(d);
    } else {
        long long v = strtoll(tmp, &end, 10);
        if (errno != 0 || !end || *end != '\0') {
            json_fail(j, "integer out of range");
            return -1;
        }
        *out = mb_h_io_number_ll(v);
    }
    if (!*out) { json_fail(j, "out of memory"); return -1; }
    return 0;
}

static int json_parse_array(json_t *j, void **out, int depth) {
    if (depth > JSON_MAX_DEPTH) {
        json_fail(j, "JSON nesting exceeds %d", JSON_MAX_DEPTH);
        return -1;
    }
    j->pos++; /* '[' */
    const void **items = NULL;
    size_t count = 0, cap = 0;
    json_ws(j);
    if (j->pos < j->len && j->s[j->pos] == ']') {
        j->pos++;
        *out = mb_h_io_array(NULL, 0);
        free((void *)items);
        if (!*out) json_fail(j, "out of memory");
        return *out ? 0 : -1;
    }
    for (;;) {
        json_ws(j);
        void *item = NULL;
        if (json_parse_value(j, &item, depth + 1) != 0) goto fail;
        if (count == cap) {
            size_t ncap = cap ? cap * 2 : 8;
            if (ncap > JSON_MAX_COUNT) {
                json_fail(j, "JSON array too large");
                goto fail;
            }
            const void **ni = (const void **)realloc((void *)items,
                                                      ncap * sizeof(void *));
            if (!ni) { json_fail(j, "out of memory"); goto fail; }
            items = ni;
            cap = ncap;
        }
        items[count++] = item;
        json_ws(j);
        if (j->pos >= j->len) { json_fail(j, "unterminated array"); goto fail; }
        if (j->s[j->pos] == ',') { j->pos++; continue; }
        if (j->s[j->pos] == ']') { j->pos++; break; }
        json_fail(j, "expected ',' or ']'");
        goto fail;
    }
    *out = mb_h_io_array(items, count);
    free((void *)items);
    if (!*out) json_fail(j, "out of memory");
    return *out ? 0 : -1;
fail:
    free((void *)items);
    return -1;
}

static int json_parse_object(json_t *j, void **out, int depth) {
    if (depth > JSON_MAX_DEPTH) {
        json_fail(j, "JSON nesting exceeds %d", JSON_MAX_DEPTH);
        return -1;
    }
    j->pos++; /* '{' */
    const void **keys = NULL, **vals = NULL;
    size_t count = 0, cap = 0;
    json_ws(j);
    if (j->pos < j->len && j->s[j->pos] == '}') {
        j->pos++;
        *out = mb_h_io_dictionary(NULL, NULL, 0);
        free((void *)keys); free((void *)vals);
        if (!*out) json_fail(j, "out of memory");
        return *out ? 0 : -1;
    }
    for (;;) {
        json_ws(j);
        char *ktext = NULL;
        size_t klen = 0;
        if (json_parse_string(j, &ktext, &klen) != 0) goto fail;
        void *key = mb_h_io_string_len(ktext, klen);
        free(ktext);
        if (!key) { json_fail(j, "out of memory"); goto fail; }
        json_ws(j);
        if (j->pos >= j->len || j->s[j->pos] != ':') {
            json_fail(j, "expected ':'");
            goto fail;
        }
        j->pos++;
        json_ws(j);
        void *val = NULL;
        if (json_parse_value(j, &val, depth + 1) != 0) goto fail;
        if (count == cap) {
            size_t ncap = cap ? cap * 2 : 8;
            if (ncap > JSON_MAX_COUNT) {
                json_fail(j, "JSON object too large");
                goto fail;
            }
            const void **nk = (const void **)realloc((void *)keys,
                                                      ncap * sizeof(void *));
            if (!nk) { json_fail(j, "out of memory"); goto fail; }
            keys = nk;
            const void **nv = (const void **)realloc((void *)vals,
                                                      ncap * sizeof(void *));
            if (!nv) { json_fail(j, "out of memory"); goto fail; }
            vals = nv;
            cap = ncap;
        }
        size_t found = count;
        for (size_t i = 0; i < count; i++) {
            if (mb_nsstring_object_equal((void *)keys[i], key)) {
                found = i;
                break;
            }
        }
        if (found < count) {
            vals[found] = val;
        } else {
            keys[count] = key;
            vals[count] = val;
            count++;
        }
        json_ws(j);
        if (j->pos >= j->len) { json_fail(j, "unterminated object"); goto fail; }
        if (j->s[j->pos] == ',') { j->pos++; continue; }
        if (j->s[j->pos] == '}') { j->pos++; break; }
        json_fail(j, "expected ',' or '}'");
        goto fail;
    }
    *out = mb_h_io_dictionary(keys, vals, count);
    free((void *)keys); free((void *)vals);
    if (!*out) json_fail(j, "out of memory");
    return *out ? 0 : -1;
fail:
    free((void *)keys); free((void *)vals);
    return -1;
}

static int json_parse_value(json_t *j, void **out, int depth) {
    *out = NULL;
    if (depth > JSON_MAX_DEPTH) {
        json_fail(j, "JSON nesting exceeds %d", JSON_MAX_DEPTH);
        return -1;
    }
    json_ws(j);
    if (j->pos >= j->len) { json_fail(j, "unexpected end of JSON"); return -1; }
    uint8_t c = j->s[j->pos];
    if (c == '"') {
        char *s = NULL;
        size_t n = 0;
        if (json_parse_string(j, &s, &n) != 0) return -1;
        *out = mb_h_io_string_len(s, n);
        free(s);
        if (!*out) { json_fail(j, "out of memory"); return -1; }
        return 0;
    }
    if (c == '{') return json_parse_object(j, out, depth);
    if (c == '[') return json_parse_array(j, out, depth);
    if (c == 't') {
        if (j->len - j->pos < 4 || memcmp(j->s + j->pos, "true", 4) != 0) {
            json_fail(j, "invalid literal");
            return -1;
        }
        j->pos += 4;
        *out = mb_h_io_number_bool(1);
        if (!*out) { json_fail(j, "out of memory"); return -1; }
        return 0;
    }
    if (c == 'f') {
        if (j->len - j->pos < 5 || memcmp(j->s + j->pos, "false", 5) != 0) {
            json_fail(j, "invalid literal");
            return -1;
        }
        j->pos += 5;
        *out = mb_h_io_number_bool(0);
        if (!*out) { json_fail(j, "out of memory"); return -1; }
        return 0;
    }
    if (c == 'n') {
        if (j->len - j->pos < 4 || memcmp(j->s + j->pos, "null", 4) != 0) {
            json_fail(j, "invalid literal");
            return -1;
        }
        j->pos += 4;
        *out = mb_h_io_nsnull();
        if (!*out) { json_fail(j, "out of memory"); return -1; }
        return 0;
    }
    if (c == '-' || (c >= '0' && c <= '9')) return json_parse_number(j, out);
    json_fail(j, "unexpected JSON character");
    return -1;
}

/* ------------------------------------------------------------ JSON emitter */

typedef struct {
    jbuf_t *b;
    char *err;
    size_t errlen;
    int failed;
    int pretty;
    int sorted;
    void *anc[JSON_MAX_DEPTH];
} jemit_t;

static void je_fail(jemit_t *e, const char *fmt, ...) {
    if (e->failed) return;
    e->failed = 1;
    if (!e->err || !e->errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->err, e->errlen, fmt, ap);
    va_end(ap);
}

static void je_string(jemit_t *e, const char *s, size_t len) {
    jbuf_putc(e->b, '"');
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"': jbuf_put_cstr(e->b, "\\\""); break;
            case '\\': jbuf_put_cstr(e->b, "\\\\"); break;
            case '\b': jbuf_put_cstr(e->b, "\\b"); break;
            case '\f': jbuf_put_cstr(e->b, "\\f"); break;
            case '\n': jbuf_put_cstr(e->b, "\\n"); break;
            case '\r': jbuf_put_cstr(e->b, "\\r"); break;
            case '\t': jbuf_put_cstr(e->b, "\\t"); break;
            default:
                if (c < 0x20) {
                    char tmp[8];
                    snprintf(tmp, sizeof(tmp), "\\u%04x", c);
                    jbuf_put_cstr(e->b, tmp);
                } else {
                    jbuf_putc(e->b, c);
                }
                break;
        }
    }
    jbuf_putc(e->b, '"');
}

static void je_indent(jemit_t *e, int depth) {
    if (!e->pretty) return;
    jbuf_putc(e->b, '\n');
    for (int i = 0; i < depth * 2; i++) jbuf_putc(e->b, ' ');
}

typedef struct {
    const char *s;
    size_t len;
    size_t idx;
} jkey_t;

static int jkey_cmp(const void *a, const void *b) {
    const jkey_t *x = (const jkey_t *)a, *y = (const jkey_t *)b;
    size_t n = x->len < y->len ? x->len : y->len;
    int c = n ? memcmp(x->s, y->s, n) : 0;
    if (c != 0) return c;
    if (x->len < y->len) return -1;
    if (x->len > y->len) return 1;
    return 0;
}

static int json_emit_value(jemit_t *e, void *obj, int depth) {
    if (e->failed) return -1;
    if (depth > JSON_MAX_DEPTH) {
        je_fail(e, "JSON nesting exceeds %d", JSON_MAX_DEPTH);
        return -1;
    }
    if (!obj) { je_fail(e, "nil JSON object"); return -1; }
    for (int i = 0; i < depth; i++)
        if (e->anc[i] == obj) { je_fail(e, "cyclic JSON object"); return -1; }
    e->anc[depth] = obj;
    if (mb_h_io_is_nsnull(obj)) {
        jbuf_put_cstr(e->b, "null");
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsstring_is_obj(obj)) {
        size_t len = 0;
        const char *s = mb_h_io_nsstring_cstr(obj, &len);
        if (!s) { je_fail(e, "invalid NSString"); return -1; }
        if (!mb_h_io_utf8_validate((const uint8_t *)s, len)) {
            je_fail(e, "NSString is not valid UTF-8");
            return -1;
        }
        je_string(e, s, len);
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsnumber_is_obj(obj)) {
        const char *enc = (const char *)(uintptr_t)mb_h_io_call_instance(
            obj, "objCType", 0, 0, 0, 0);
        char t = enc ? enc[0] : 'q';
        if (t == 'B') {
            int v = mb_h_io_call_instance(obj, "boolValue", 0, 0, 0, 0) ? 1 : 0;
            jbuf_put_cstr(e->b, v ? "true" : "false");
        } else if (t == 'd' || t == 'f') {
            double d = mb_nsnumber_double_value(obj);
            if (!isfinite(d)) { je_fail(e, "non-finite JSON number"); return -1; }
            char tmp[64];
            snprintf(tmp, sizeof(tmp), "%.17g", d);
            jbuf_put_cstr(e->b, tmp);
        } else {
            char tmp[64];
            if (t == 'Q' || t == 'L' || t == 'I' || t == 'S' || t == 'C') {
                unsigned long long v =
                    (unsigned long long)mb_h_io_call_instance(
                        obj, "unsignedIntegerValue", 0, 0, 0, 0);
                snprintf(tmp, sizeof(tmp), "%llu", v);
            } else {
                long long v = (long long)mb_h_io_call_instance(
                    obj, "longLongValue", 0, 0, 0, 0);
                snprintf(tmp, sizeof(tmp), "%lld", v);
            }
            jbuf_put_cstr(e->b, tmp);
        }
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsarray_is_obj(obj)) {
        void **items = NULL;
        size_t count = 0;
        if (!mb_h_io_array_get(obj, &items, &count)) {
            je_fail(e, "invalid NSArray");
            return -1;
        }
        jbuf_putc(e->b, '[');
        for (size_t i = 0; i < count; i++) {
            if (e->pretty) je_indent(e, depth + 1);
            else if (i) jbuf_putc(e->b, ',');
            if (json_emit_value(e, items ? items[i] : NULL, depth + 1) != 0)
                return -1;
            if (e->pretty && i + 1 < count) jbuf_putc(e->b, ',');
        }
        if (e->pretty && count) je_indent(e, depth);
        jbuf_putc(e->b, ']');
        return e->b->failed ? -1 : 0;
    }
    if (mb_nsdictionary_is_obj(obj)) {
        void **keys = NULL, **vals = NULL;
        size_t count = 0;
        if (!mb_h_io_dict_get(obj, &keys, &vals, &count)) {
            je_fail(e, "invalid NSDictionary");
            return -1;
        }
        jkey_t *ord = NULL;
        if (e->sorted && count) {
            ord = (jkey_t *)calloc(count, sizeof(*ord));
            if (!ord) { je_fail(e, "out of memory"); return -1; }
            for (size_t i = 0; i < count; i++) {
                void *k = keys ? keys[i] : NULL;
                if (!k || !mb_nsstring_is_obj(k)) {
                    free(ord);
                    je_fail(e, "JSON dictionary key is not a string");
                    return -1;
                }
                size_t kl = 0;
                const char *ks = mb_h_io_nsstring_cstr(k, &kl);
                if (!ks || !mb_h_io_utf8_validate((const uint8_t *)ks, kl)) {
                    free(ord);
                    je_fail(e, "invalid JSON dictionary key");
                    return -1;
                }
                ord[i].s = ks;
                ord[i].len = kl;
                ord[i].idx = i;
            }
            qsort(ord, count, sizeof(*ord), jkey_cmp);
        }
        jbuf_putc(e->b, '{');
        for (size_t j = 0; j < count; j++) {
            size_t i = ord ? ord[j].idx : j;
            void *k = keys ? keys[i] : NULL;
            if (!k || !mb_nsstring_is_obj(k)) {
                free(ord);
                je_fail(e, "JSON dictionary key is not a string");
                return -1;
            }
            size_t klen = 0;
            const char *ks = mb_h_io_nsstring_cstr(k, &klen);
            if (!ks || !mb_h_io_utf8_validate((const uint8_t *)ks, klen)) {
                free(ord);
                je_fail(e, "invalid JSON dictionary key");
                return -1;
            }
            if (e->pretty) je_indent(e, depth + 1);
            else if (j) jbuf_putc(e->b, ',');
            je_string(e, ks, klen);
            if (e->pretty) jbuf_put_cstr(e->b, " : ");
            else jbuf_putc(e->b, ':');
            if (json_emit_value(e, vals ? vals[i] : NULL, depth + 1) != 0) {
                free(ord);
                return -1;
            }
            if (e->pretty && j + 1 < count) jbuf_putc(e->b, ',');
        }
        if (e->pretty && count) je_indent(e, depth);
        jbuf_putc(e->b, '}');
        free(ord);
        return e->b->failed ? -1 : 0;
    }
    je_fail(e, "unsupported JSON object type");
    return -1;
}

/* ------------------------------------------------------------ internals */

static void *json_make_mutable(void *obj, int containers, int leaves,
                              int depth) {
    if (!obj || depth > JSON_MAX_DEPTH) return obj;
    if (mb_nsstring_is_obj(obj)) {
        if (!leaves) return obj;
        void *mc = (void *)mb_foundation_nsmutablestring_class();
        if (!mc) return obj;
        void *ms = (void *)(uintptr_t)mb_h_io_call_class(
            mc, "stringWithString:", U(obj), 0, 0, 0);
        return ms ? ms : obj;
    }
    if (mb_nsarray_is_obj(obj)) {
        void **items = NULL;
        size_t n = 0;
        if (!mb_h_io_array_get(obj, &items, &n)) return obj;
        if (!containers) {
            const void **out = n ? (const void **)calloc(n, sizeof(void *)) : NULL;
            if (n && !out) return obj;
            for (size_t i = 0; i < n; i++)
                out[i] = json_make_mutable(items ? items[i] : NULL, 0, leaves,
                                           depth + 1);
            void *arr = mb_h_io_array(out, n);
            free((void *)out);
            return arr ? arr : obj;
        }
        void *ma = mb_h_io_mutable_array_new();
        if (!ma) return obj;
        objc_autorelease(ma);
        for (size_t i = 0; i < n; i++) {
            void *it = json_make_mutable(items ? items[i] : NULL, containers,
                                         leaves, depth + 1);
            if (it) mb_h_io_call_instance(ma, "addObject:", U(it), 0, 0, 0);
        }
        return ma;
    }
    if (mb_nsdictionary_is_obj(obj)) {
        void **keys = NULL, **vals = NULL;
        size_t n = 0;
        if (!mb_h_io_dict_get(obj, &keys, &vals, &n)) return obj;
        if (!containers) {
            const void **ok = n ? (const void **)calloc(n, sizeof(void *)) : NULL;
            const void **ov = n ? (const void **)calloc(n, sizeof(void *)) : NULL;
            if (n && (!ok || !ov)) { free((void *)ok); free((void *)ov); return obj; }
            for (size_t i = 0; i < n; i++) {
                ok[i] = keys ? keys[i] : NULL;
                ov[i] = json_make_mutable(vals ? vals[i] : NULL, 0, leaves,
                                          depth + 1);
            }
            void *d = mb_h_io_dictionary(ok, ov, n);
            free((void *)ok);
            free((void *)ov);
            return d ? d : obj;
        }
        void *md = mb_h_io_mutable_dict_new();
        if (!md) return obj;
        objc_autorelease(md);
        for (size_t i = 0; i < n; i++) {
            void *k = keys ? keys[i] : NULL;
            void *v = json_make_mutable(vals ? vals[i] : NULL, containers,
                                        leaves, depth + 1);
            if (k && v) mb_h_io_dict_set(md, k, v);
        }
        return md;
    }
    return obj;
}

static void *json_parse_opts(const uint8_t *bytes, size_t len, uint64_t options,
                             void **errp) {
    if (errp) *errp = NULL;
    if ((options & ~7ULL) != 0) {
        mb_h_io_set_error((void *)errp, 3840,
                          "unsupported JSON reading options 0x%llx",
                          (unsigned long long)options);
        return NULL;
    }
    if (!bytes || len == 0) {
        mb_h_io_set_error((void *)errp, 3840, "empty JSON data");
        return NULL;
    }
    json_t j;
    memset(&j, 0, sizeof(j));
    j.s = bytes;
    j.len = len;
    char err[512] = {0};
    j.err = err;
    j.errlen = sizeof(err);
    void *root = NULL;
    if (json_parse_value(&j, &root, 0) != 0) {
        mb_h_io_set_error((void *)errp, 3840, "%s",
                          err[0] ? err : "invalid JSON");
        return NULL;
    }
    json_ws(&j);
    if (j.pos != j.len) {
        mb_h_io_set_error((void *)errp, 3840,
                          "trailing data after JSON value");
        return NULL;
    }
    if (!(options & NSJSONReadingAllowFragments) &&
        !(mb_nsarray_is_obj(root) || mb_nsdictionary_is_obj(root))) {
        mb_h_io_set_error((void *)errp, 3840,
                          "top-level JSON value is not an array or dictionary");
        return NULL;
    }
    int containers = (options & NSJSONReadingMutableContainers) != 0;
    int leaves = (options & NSJSONReadingMutableLeaves) != 0;
    if (containers || leaves)
        root = json_make_mutable(root, containers, leaves, 0);
    return root;
}

void *mb_h_io_json_parse_bytes(const uint8_t *bytes, size_t len, void **errp) {
    return json_parse_opts(bytes, len, 0, errp);
}

int mb_h_io_json_emit_bytes(void *obj, uint64_t options, uint8_t **out,
                            size_t *len, void **errp) {
    if (out) *out = NULL;
    if (len) *len = 0;
    if (errp) *errp = NULL;
    if ((options & ~3ULL) != 0) {
        mb_h_io_set_error((void *)errp, 3850,
                          "unsupported JSON writing options 0x%llx",
                          (unsigned long long)options);
        return 0;
    }
    jbuf_t b;
    memset(&b, 0, sizeof(b));
    jemit_t e;
    memset(&e, 0, sizeof(e));
    e.b = &b;
    e.pretty = (options & NSJSONWritingPrettyPrinted) != 0;
    e.sorted = (options & NSJSONWritingSortedKeys) != 0;
    char err[512] = {0};
    e.err = err;
    e.errlen = sizeof(err);
    if (json_emit_value(&e, obj, 0) != 0 || b.failed) {
        jbuf_free(&b);
        mb_h_io_set_error((void *)errp, 3850, "%s",
                          err[0] ? err : "cannot emit JSON");
        return 0;
    }
    if (!out || !len) {
        jbuf_free(&b);
        mb_h_io_set_error((void *)errp, 3850, "NULL JSON output pointer");
        return 0;
    }
    *out = b.data;
    *len = b.len;
    return 1;
}

/* ------------------------------------------------------------ NSNull + class */

static mb_class_t *g_null_cls;
static void *g_null;
static mb_class_t *g_json_cls;

int mb_h_io_is_nsnull(void *obj) {
    if (!obj || !g_null_cls) return 0;
    return object_getClass(obj) == (void *)g_null_cls ? 1 : 0;
}

void *mb_h_io_nsnull(void) {
    if (!mb_h_io_register_nsnull()) return NULL;
    if (!g_null) {
        g_null = mb_objc_alloc_raw(g_null_cls, 0);
    }
    return g_null;
}

static u64 nnull_null(ARGS6) {
    UNUSED6;
    if (!g_null_cls) mb_h_io_register_nsnull();
    if (!g_null) g_null = mb_objc_alloc_raw(g_null_cls, 0);
    return U(g_null);
}

static u64 nnull_description(ARGS6) {
    UNUSED6;
    return U(mb_h_io_string("<null>"));
}

static u64 nnull_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    return mb_h_io_is_nsnull(P(a2)) ? 1 : 0;
}

static const mb_host_method_t *nnull_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"description", "@16@0:8", (void *)nnull_description},
        {"isEqual:", "c24@0:8@16", (void *)nnull_isEqual},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *nnull_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"null", "@16@0:8", (void *)nnull_null},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_nsnull(void) {
    if (g_null_cls) return g_null_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_null_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSNull", (void *)super, 8, nnull_instance_methods(),
        nnull_class_methods());
    return g_null_cls;
}

void *NSNull_class(void) {
    return (void *)mb_h_io_register_nsnull();
}

static u64 json_class_withData(ARGS6) {
    (void)sel; (void)a5;
    mb_h_io_clear_error((void *)(uintptr_t)a4);
    const uint8_t *bytes = NULL;
    size_t len = 0;
    if (!mb_h_io_data_get(P(a2), &bytes, &len)) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 3840,
                          "JSONObjectWithData: argument is not NSData");
        return 0;
    }
    void *obj = json_parse_opts(bytes, len, a3, (void **)(uintptr_t)a4);
    return U(obj);
}

static u64 json_class_dataWithObject(ARGS6) {
    (void)sel; (void)a5;
    mb_h_io_clear_error((void *)(uintptr_t)a4);
    uint8_t *bytes = NULL;
    size_t len = 0;
    void *err = NULL;
    if (!mb_h_io_json_emit_bytes(P(a2), a3, &bytes, &len, &err)) {
        void **dst = (void **)(uintptr_t)a4;
        if (dst) *dst = err;
        return 0;
    }
    void *data = mb_h_io_data(bytes, len);
    free(bytes);
    return U(data);
}

static u64 json_class_isValid(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (!a2) return 0;
    uint8_t *bytes = NULL;
    size_t len = 0;
    void *err = NULL;
    if (!mb_h_io_json_emit_bytes(P(a2), 0, &bytes, &len, &err)) return 0;
    free(bytes);
    return 1;
}

static const mb_host_method_t *json_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"JSONObjectWithData:options:error:", "@40@0:8@16Q24^@32",
         (void *)json_class_withData},
        {"dataWithJSONObject:options:error:", "@40@0:8@16Q24^@32",
         (void *)json_class_dataWithObject},
        {"isValidJSONObject:", "c24@0:8@16", (void *)json_class_isValid},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_json(void) {
    if (g_json_cls) return g_json_cls;
    mb_objc_runtime_init();
    mb_h_io_register_nsnull();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_json_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSJSONSerialization", (void *)super, 8, NULL,
        json_class_methods());
    return g_json_cls;
}

void *NSJSONSerialization_class(void) {
    return (void *)mb_h_io_register_json();
}
