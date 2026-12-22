/*
 * ns_number_formatter.c — NSNumberFormatter decimal style (agent H,
 * Wave 3; DH3.2).  DecimalStyle formats/parses with the locale's
 * separators, grouping of three digits and rounded fraction bounds;
 * NoStyle returns the number's stringValue; other styles return nil
 * (documented).  Output uses integer digit arithmetic (no host
 * snprintf locale dependence).  Non-finite values and magnitudes
 * >= 2^53 return nil.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define NF_OUT_MAX 256
#define NF_MAX_FRACTION 9
#define NF_MAX_INTEGER 18
#define NF_ABS_LIMIT 9007199254740992.0

typedef struct {
    mb_class_t *isa;
    int64_t style;
    void *locale;
    int64_t uses_grouping;
    int64_t min_frac, max_frac;
    int64_t min_int, max_int;
} nf_obj_t;

static mb_class_t *g_nf_cls;

static mb_class_t *nf_cls(void) {
    if (!g_nf_cls) mb_h_io_register_number_formatter();
    return g_nf_cls;
}

static nf_obj_t *nf_get(void *self) {
    if (!self || object_getClass(self) != (void *)nf_cls()) return NULL;
    return (nf_obj_t *)self;
}

static nf_obj_t *nf_state(void *self) {
    nf_obj_t *f = nf_get(self);
    if (!f) return NULL;
    if (!f->locale) {
        f->locale = mb_h_io_locale_with_identifier("en_US_POSIX");
        if (f->locale) objc_retain(f->locale);
    }
    if (f->max_frac == 0 && f->min_frac == 0 && f->min_int == 0 &&
        f->max_int == 0) {
        f->style = NSNumberFormatterDecimalStyle;
        f->uses_grouping = 0;
        f->min_frac = 0;
        f->max_frac = 3;
        f->min_int = 1;
        f->max_int = NF_MAX_INTEGER;
    }
    return f;
}

static u64 nf_init(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    nf_state(P(self));
    return self;
}

static u64 nf_set_style(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (f) f->style = (int64_t)a2;
    return 0;
}

static u64 nf_get_style(ARGS6) {
    UNUSED6;
    nf_obj_t *f = nf_state(P(self));
    return f ? (u64)f->style : 0;
}

static u64 nf_set_locale(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (!f) return 0;
    void *o = P(a2);
    if (o) {
        if (object_getClass(o) != NSLocale_class()) return 0;
        objc_retain(o);
    }
    if (f->locale) objc_release(f->locale);
    f->locale = o;
    return 0;
}

static u64 nf_get_locale(ARGS6) {
    UNUSED6;
    nf_obj_t *f = nf_state(P(self));
    return f ? U(f->locale) : 0;
}

static u64 nf_set_grouping(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (f) f->uses_grouping = (a2 & 0xFF) ? 1 : 0;
    return 0;
}

static u64 nf_get_grouping(ARGS6) {
    UNUSED6;
    nf_obj_t *f = nf_state(P(self));
    return f && f->uses_grouping ? 1 : 0;
}

static u64 nf_set_min_frac(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (!f) return 0;
    int64_t v = (int64_t)a2;
    if (v < 0) v = 0;
    if (v > NF_MAX_FRACTION) v = NF_MAX_FRACTION;
    f->min_frac = v;
    if (f->max_frac < v) f->max_frac = v;
    return 0;
}

static u64 nf_get_min_frac(ARGS6) {
    UNUSED6;
    nf_obj_t *f = nf_state(P(self));
    return f ? (u64)f->min_frac : 0;
}

static u64 nf_set_max_frac(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (!f) return 0;
    int64_t v = (int64_t)a2;
    if (v < 0) v = 0;
    if (v > NF_MAX_FRACTION) v = NF_MAX_FRACTION;
    f->max_frac = v;
    if (f->min_frac > v) f->min_frac = v;
    return 0;
}

static u64 nf_get_max_frac(ARGS6) {
    UNUSED6;
    nf_obj_t *f = nf_state(P(self));
    return f ? (u64)f->max_frac : 0;
}

static u64 nf_set_min_int(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (!f) return 0;
    int64_t v = (int64_t)a2;
    if (v < 0) v = 0;
    if (v > NF_MAX_INTEGER) v = NF_MAX_INTEGER;
    f->min_int = v;
    if (f->max_int < v) f->max_int = v;
    return 0;
}

static u64 nf_get_min_int(ARGS6) {
    UNUSED6;
    nf_obj_t *f = nf_state(P(self));
    return f ? (u64)f->min_int : 0;
}

static u64 nf_set_max_int(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (!f) return 0;
    int64_t v = (int64_t)a2;
    if (v < 1) v = 1;
    if (v > NF_MAX_INTEGER) v = NF_MAX_INTEGER;
    f->max_int = v;
    if (f->min_int > v) f->min_int = v;
    return 0;
}

static u64 nf_get_max_int(ARGS6) {
    UNUSED6;
    nf_obj_t *f = nf_state(P(self));
    return f ? (u64)f->max_int : 0;
}

static int nf_format(nf_obj_t *f, void *num, char *out, size_t cap,
                     size_t *olen) {
    *olen = 0;
    if (!f || !num || !out) return 0;
    if (f->style == NSNumberFormatterNoStyle) {
        void *s = (void *)(uintptr_t)mb_h_io_call_instance(
            num, "stringValue", 0, 0, 0, 0);
        size_t slen = 0;
        const char *sc = mb_h_io_cstr_obj(s, &slen);
        if (!sc) return 0;
        if (slen >= cap) return 0;
        if (slen) memcpy(out, sc, slen);
        out[slen] = 0;
        *olen = slen;
        return 1;
    }
    if (f->style != NSNumberFormatterDecimalStyle) return 0;
    double d = mb_nsnumber_double_value(num);
    if (!isfinite(d)) return 0;
    if (fabs(d) >= NF_ABS_LIMIT) return 0;
    int neg = d < 0.0;
    double a = fabs(d);
    int max_frac = (int)f->max_frac;
    if (max_frac < 0) max_frac = 0;
    if (max_frac > NF_MAX_FRACTION) max_frac = NF_MAX_FRACTION;
    int min_frac = (int)f->min_frac;
    if (min_frac > max_frac) min_frac = max_frac;
    int min_int = (int)f->min_int;
    int max_int = (int)f->max_int;
    if (max_int < 1) max_int = 1;
    if (min_int > max_int) min_int = max_int;
    uint64_t pow10 = 1;
    for (int i = 0; i < max_frac; i++) pow10 *= 10;
    double ip = floor(a);
    uint64_t ipart = (uint64_t)ip;
    double fracd = a - ip;
    double fscaled = floor(fracd * (double)pow10 + 0.5);
    if (fscaled >= (double)pow10) { ipart++; fscaled = 0.0; }
    uint64_t frac = (uint64_t)fscaled;
    char digits[32];
    int nd = 0;
    uint64_t tmp = ipart;
    do { digits[nd++] = (char)('0' + (int)(tmp % 10)); tmp /= 10; } while (tmp && nd < 30);
    if (nd > max_int) return 0;
    int total_int = nd + (min_int > nd ? min_int - nd : 0);
    if (total_int > max_int) return 0;
    size_t o = 0;
    if (neg && (ipart != 0 || frac != 0)) {
        if (o + 1 >= cap) return 0;
        out[o++] = '-';
    }
    const char *grp = mb_h_io_locale_grouping_separator(f->locale);
    const char *dec = mb_h_io_locale_decimal_separator(f->locale);
    size_t glen = grp ? strlen(grp) : 0;
    size_t dlen = dec ? strlen(dec) : 0;
    for (int i = 0; i < total_int; i++) {
        int src = i - (total_int - nd);
        char c = src >= 0 ? digits[nd - 1 - src] : '0';
        if (o + 1 >= cap) return 0;
        out[o++] = c;
        int remaining = total_int - 1 - i;
        if (f->uses_grouping && glen && remaining > 0 && remaining % 3 == 0) {
            if (o + glen >= cap) return 0;
            memcpy(out + o, grp, glen);
            o += glen;
        }
    }
    int frac_digits = max_frac;
    while (frac_digits > min_frac && frac % 10 == 0) {
        frac /= 10;
        frac_digits--;
    }
    if (frac_digits > 0) {
        if (o + dlen >= cap) return 0;
        memcpy(out + o, dec, dlen);
        o += dlen;
        char fbuf[16];
        for (int i = 0; i < frac_digits; i++) fbuf[i] = '0';
        for (int i = frac_digits - 1; i >= 0; i--) {
            fbuf[i] = (char)('0' + (int)(frac % 10));
            frac /= 10;
        }
        if (o + (size_t)frac_digits >= cap) return 0;
        memcpy(out + o, fbuf, (size_t)frac_digits);
        o += (size_t)frac_digits;
    }
    out[o] = 0;
    *olen = o;
    return 1;
}

static u64 nf_string_from_number(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (!f) return 0;
    if (!a2 || !mb_nsnumber_is_obj(P(a2))) return 0;
    char out[NF_OUT_MAX];
    size_t len = 0;
    if (!nf_format(f, P(a2), out, sizeof(out), &len)) return 0;
    return U(mb_h_io_string_len(out, len));
}

static int nf_parse(nf_obj_t *f, const char *s, size_t len, double *out) {
    if (!f || !s) return 0;
    if (f->style != NSNumberFormatterDecimalStyle &&
        f->style != NSNumberFormatterNoStyle)
        return 0;
    const char *dec = mb_h_io_locale_decimal_separator(f->locale);
    const char *grp = mb_h_io_locale_grouping_separator(f->locale);
    size_t dlen = dec ? strlen(dec) : 0;
    size_t glen = grp ? strlen(grp) : 0;
    if (dlen == 0) return 0;
    size_t pos = 0;
    int neg = 0;
    if (pos < len && (s[pos] == '+' || s[pos] == '-')) {
        neg = s[pos] == '-';
        pos++;
    }
    char norm[NF_OUT_MAX];
    size_t no = 0;
    int int_digits = 0, group_digits = 0, groups = 0;
    int saw_group = 0;
    while (pos < len) {
        char c = s[pos];
        if (c >= '0' && c <= '9') {
            if (no + 1 >= sizeof(norm)) return 0;
            norm[no++] = c;
            int_digits++;
            group_digits++;
            pos++;
            continue;
        }
        if (glen && pos + glen <= len && memcmp(s + pos, grp, glen) == 0) {
            if (!f->uses_grouping) return 0;
            if (int_digits == 0) return 0;
            if (groups == 0) {
                if (group_digits < 1 || group_digits > 3) return 0;
            } else if (group_digits != 3) {
                return 0;
            }
            groups++;
            group_digits = 0;
            saw_group = 1;
            pos += glen;
            continue;
        }
        break;
    }
    if (int_digits == 0) return 0;
    if (saw_group && group_digits != 3) return 0;
    if (pos + dlen <= len && memcmp(s + pos, dec, dlen) == 0) {
        if (no + 1 >= sizeof(norm)) return 0;
        norm[no++] = '.';
        pos += dlen;
        int frac_digits = 0;
        while (pos < len && s[pos] >= '0' && s[pos] <= '9') {
            if (no + 1 >= sizeof(norm)) return 0;
            norm[no++] = s[pos++];
            frac_digits++;
        }
        (void)frac_digits;
    }
    if (pos != len) return 0;
    norm[no] = 0;
    char *end = NULL;
    double v = strtod(norm, &end);
    if (!end || *end != 0 || !isfinite(v)) return 0;
    *out = neg ? -v : v;
    return 1;
}

static u64 nf_number_from_string(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    nf_obj_t *f = nf_state(P(self));
    if (!f) return 0;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s && len) return 0;
    double v = 0.0;
    if (!nf_parse(f, s ? s : "", len, &v)) return 0;
    return U(mb_h_io_number_double(v));
}

static const mb_host_method_t *nf_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"init", "@16@0:8", (void *)nf_init},
        {"setNumberStyle:", "v24@0:8q16", (void *)nf_set_style},
        {"numberStyle", "q16@0:8", (void *)nf_get_style},
        {"setLocale:", "v24@0:8@16", (void *)nf_set_locale},
        {"locale", "@16@0:8", (void *)nf_get_locale},
        {"setUsesGroupingSeparator:", "v20@0:8c16", (void *)nf_set_grouping},
        {"usesGroupingSeparator", "c16@0:8", (void *)nf_get_grouping},
        {"setMinimumFractionDigits:", "v24@0:8q16", (void *)nf_set_min_frac},
        {"minimumFractionDigits", "q16@0:8", (void *)nf_get_min_frac},
        {"setMaximumFractionDigits:", "v24@0:8q16", (void *)nf_set_max_frac},
        {"maximumFractionDigits", "q16@0:8", (void *)nf_get_max_frac},
        {"setMinimumIntegerDigits:", "v24@0:8q16", (void *)nf_set_min_int},
        {"minimumIntegerDigits", "q16@0:8", (void *)nf_get_min_int},
        {"setMaximumIntegerDigits:", "v24@0:8q16", (void *)nf_set_max_int},
        {"maximumIntegerDigits", "q16@0:8", (void *)nf_get_max_int},
        {"stringFromNumber:", "@24@0:8@16", (void *)nf_string_from_number},
        {"numberFromString:", "@24@0:8@16", (void *)nf_number_from_string},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_number_formatter(void) {
    if (g_nf_cls) return g_nf_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_nf_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSNumberFormatter", (void *)super, 64, nf_instance_methods(), NULL);
    return g_nf_cls;
}

void *NSNumberFormatter_class(void) {
    return (void *)mb_h_io_register_number_formatter();
}
