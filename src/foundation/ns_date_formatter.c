/*
 * ns_date_formatter.c — NSDateFormatter with the ICU-lite pattern
 * subset (DH3.2).  Supported letters: yyyy/yy, MMMM/MMM/MM/dd/d, HH/H,
 * hh/h, a, mm/m, ss/s, SSS/S, EEE/EEEE, z/zzz, Z/ZZZ, quoted literals
 * and ''.  Unquoted ASCII letters outside this set yield nil (explicit
 * error, not a literal).  English month/weekday names; en_US_POSIX
 * default locale, system (fixed-offset) time zone and Gregorian
 * calendar.  No dateStyle/timeStyle or relative dates.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <ctype.h>
#include <limits.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define DF_OUT_MAX 4096

typedef struct {
    mb_class_t *isa;
    char *pattern;
    void *locale;
    void *tz;
    void *calendar;
} df_obj_t;

static mb_class_t *g_df_cls;

static const char *const g_months_full[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};
static const char *const g_months_abbr[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};
static const char *const g_days_full[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
    "Saturday"
};
static const char *const g_days_abbr[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};

typedef struct {
    char buf[DF_OUT_MAX];
    size_t len;
    int failed;
} df_buf_t;

static void dfb_putc(df_buf_t *b, char c) {
    if (b->failed) return;
    if (b->len + 1 >= sizeof(b->buf)) { b->failed = 1; return; }
    b->buf[b->len++] = c;
}

static void dfb_puts(df_buf_t *b, const char *s) {
    while (*s) dfb_putc(b, *s++);
}

static void dfb_put_uint(df_buf_t *b, uint64_t v, int width, int pad) {
    char tmp[32];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10));
        v /= 10;
    } while (v && n < (int)sizeof(tmp));
    while (n < width && n < (int)sizeof(tmp)) tmp[n++] = '0';
    for (int i = n - 1; i >= 0; i--) {
        if (i == n - 1 && pad == 0 && tmp[i] == '0' && n > 1) continue;
        dfb_putc(b, tmp[i]);
    }
}

static mb_class_t *df_cls(void) {
    if (!g_df_cls) mb_h_io_register_date_formatter();
    return g_df_cls;
}

static df_obj_t *df_get(void *self) {
    if (!self || object_getClass(self) != (void *)df_cls()) return NULL;
    return (df_obj_t *)self;
}

static df_obj_t *df_state(void *self) {
    df_obj_t *d = df_get(self);
    if (!d) return NULL;
    if (d->locale && d->tz && d->calendar) return d;
    if (!d->locale) {
        d->locale = mb_h_io_locale_with_identifier("en_US_POSIX");
        if (d->locale) objc_retain(d->locale);
    }
    if (!d->tz) {
        d->tz = (void *)(uintptr_t)mb_h_io_call_class(
            NSTimeZone_class(), "systemTimeZone", 0, 0, 0, 0);
        if (d->tz) objc_retain(d->tz);
    }
    if (!d->calendar) {
        d->calendar = (void *)(uintptr_t)mb_h_io_call_class(
            NSCalendar_class(), "currentCalendar", 0, 0, 0, 0);
        if (d->calendar) objc_retain(d->calendar);
    }
    return d;
}

static u64 df_init(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    df_state(P(self));
    return self;
}

static u64 df_set_pattern(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    df_obj_t *d = df_get(P(self));
    if (!d) return 0;
    if (!a2) { d->pattern = NULL; return 0; }
    if (!mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s || len > 1024) return 0;
    char *g = (char *)mb_objc_guest_alloc(len + 1);
    if (!g) return 0;
    memcpy(g, s, len);
    g[len] = 0;
    d->pattern = g;
    return 0;
}

static u64 df_get_pattern(ARGS6) {
    UNUSED6;
    df_obj_t *d = df_get(P(self));
    if (!d || !d->pattern) return 0;
    return U(mb_h_io_string(d->pattern));
}

static u64 df_set_locale(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    df_obj_t *d = df_get(P(self));
    if (!d) return 0;
    void *o = P(a2);
    if (o) {
        if (object_getClass(o) != NSLocale_class()) return 0;
        objc_retain(o);
    }
    if (d->locale) objc_release(d->locale);
    d->locale = o;
    return 0;
}

static u64 df_get_locale(ARGS6) {
    UNUSED6;
    df_obj_t *d = df_state(P(self));
    return d ? U(d->locale) : 0;
}

static u64 df_set_tz(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    df_obj_t *d = df_state(P(self));
    if (!d) return 0;
    void *o = P(a2);
    if (o) {
        if (object_getClass(o) != NSTimeZone_class()) return 0;
        objc_retain(o);
    }
    if (d->tz) objc_release(d->tz);
    d->tz = o;
    if (d->calendar && o)
        (void)mb_h_io_call_instance(d->calendar, "setTimeZone:", U(o), 0, 0, 0);
    return 0;
}

static u64 df_get_tz(ARGS6) {
    UNUSED6;
    df_obj_t *d = df_state(P(self));
    return d ? U(d->tz) : 0;
}

static u64 df_set_calendar(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    df_obj_t *d = df_state(P(self));
    if (!d) return 0;
    void *o = P(a2);
    if (!o || object_getClass(o) != NSCalendar_class()) return 0;
    objc_retain(o);
    if (d->calendar) objc_release(d->calendar);
    d->calendar = o;
    void *tz = (void *)(uintptr_t)mb_h_io_call_instance(o, "timeZone", 0, 0, 0, 0);
    if (tz) {
        objc_retain(tz);
        if (d->tz) objc_release(d->tz);
        d->tz = tz;
    }
    return 0;
}

static u64 df_get_calendar(ARGS6) {
    UNUSED6;
    df_obj_t *d = df_state(P(self));
    return d ? U(d->calendar) : 0;
}

static int df_tz_offset(df_obj_t *d, long *off) {
    *off = 0;
    if (!d || !d->tz) return 1;
    return mb_h_io_timezone_offset(d->tz, off);
}

static void df_ampm(int h24, const char **out) {
    *out = h24 < 12 ? "AM" : "PM";
}

static int df_format_into(df_obj_t *d, double epoch, df_buf_t *b) {
    if (!d || !d->pattern || !*d->pattern) return 0;
    if (!isfinite(epoch)) return 0;
    long off = 0;
    if (!df_tz_offset(d, &off)) return 0;
    double local = epoch + (double)off;
    double fdays = floor(local / 86400.0);
    if (fdays < -1000000000.0 || fdays > 1000000000.0) return 0;
    int64_t days = (int64_t)fdays;
    double rem = local - fdays * 86400.0;
    int64_t secs = (int64_t)floor(rem);
    if (secs < 0) { secs += 86400; days--; }
    if (secs >= 86400) { secs -= 86400; days++; }
    int y = 0;
    unsigned mo = 0, da = 0;
    mb_h_io_civil_from_days(days, &y, &mo, &da);
    int h24 = (int)(secs / 3600);
    int mi = (int)((secs % 3600) / 60);
    int se = (int)(secs % 60);
    int wd = mb_h_io_weekday_from_days(days);
    int h12 = h24 % 12;
    if (h12 == 0) h12 = 12;
    const char *ampm = NULL;
    df_ampm(h24, &ampm);
    double frac = epoch - floor(epoch);
    if (frac < 0.0) frac = 0.0;
    if (frac >= 1.0) frac = 0.0;

    const char *p = d->pattern;
    while (*p && !b->failed) {
        if (*p == '\'') {
            p++;
            if (*p == '\'') { dfb_putc(b, '\''); p++; continue; }
            int closed = 0;
            while (*p) {
                if (*p == '\'') {
                    if (p[1] == '\'') { dfb_putc(b, '\''); p += 2; continue; }
                    p++;
                    closed = 1;
                    break;
                }
                dfb_putc(b, *p++);
            }
            if (!closed) return 0;
            continue;
        }
        if (!isalpha((unsigned char)*p)) { dfb_putc(b, *p++); continue; }
        char c = *p;
        int n = 0;
        while (*p == c) { n++; p++; }
        switch (c) {
            case 'y':
                if (n == 2) dfb_put_uint(b, (uint64_t)((y % 100 + 100) % 100), 2, 1);
                else if (n == 1) dfb_put_uint(b, (uint64_t)(y < 0 ? 0 : y), 1, 0);
                else dfb_put_uint(b, (uint64_t)(y < 0 ? 0 : y), n < 4 ? 4 : n, 1);
                break;
            case 'M':
                if (n >= 4) dfb_puts(b, g_months_full[mo - 1]);
                else if (n == 3) dfb_puts(b, g_months_abbr[mo - 1]);
                else dfb_put_uint(b, mo, n >= 2 ? 2 : 0, n >= 2);
                break;
            case 'd':
                dfb_put_uint(b, da, n >= 2 ? 2 : 0, n >= 2);
                break;
            case 'H':
                dfb_put_uint(b, (uint64_t)h24, n >= 2 ? 2 : 0, n >= 2);
                break;
            case 'h':
                dfb_put_uint(b, (uint64_t)h12, n >= 2 ? 2 : 0, n >= 2);
                break;
            case 'a':
                dfb_puts(b, ampm);
                break;
            case 'm':
                dfb_put_uint(b, (uint64_t)mi, n >= 2 ? 2 : 0, n >= 2);
                break;
            case 's':
                dfb_put_uint(b, (uint64_t)se, n >= 2 ? 2 : 0, n >= 2);
                break;
            case 'S': {
                int digits = n > 9 ? 9 : n;
                uint64_t scale = 1;
                for (int i = 0; i < digits; i++) scale *= 10;
                uint64_t v = (uint64_t)floor(frac * (double)scale + 0.5);
                if (v >= scale) v = scale - 1;
                dfb_put_uint(b, v, digits, 1);
                break;
            }
            case 'E':
                dfb_puts(b, n >= 4 ? g_days_full[wd - 1] : g_days_abbr[wd - 1]);
                break;
            case 'z': {
                void *nm = (void *)(uintptr_t)mb_h_io_call_instance(
                    d->tz, "name", 0, 0, 0, 0);
                size_t nl = 0;
                const char *ns = mb_h_io_cstr_obj(nm, &nl);
                if (!ns) return 0;
                dfb_puts(b, ns);
                break;
            }
            case 'Z': {
                long a = off < 0 ? -off : off;
                long hh = a / 3600, mm = (a % 3600) / 60;
                if (n >= 4) {
                    dfb_puts(b, off < 0 ? "GMT-" : "GMT+");
                    dfb_put_uint(b, (uint64_t)hh, 2, 1);
                    dfb_putc(b, ':');
                    dfb_put_uint(b, (uint64_t)mm, 2, 1);
                } else {
                    dfb_putc(b, off < 0 ? '-' : '+');
                    dfb_put_uint(b, (uint64_t)hh, 2, 1);
                    dfb_put_uint(b, (uint64_t)mm, 2, 1);
                }
                break;
            }
            default:
                return 0;
        }
    }
    if (b->failed) return 0;
    return 1;
}

static u64 df_string_from_date(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    df_obj_t *d = df_state(P(self));
    if (!d) return 0;
    double at = 0.0;
    if (!mb_h_io_nsdate_get(P(a2), &at)) return 0;
    df_buf_t b;
    b.len = 0;
    b.failed = 0;
    if (!df_format_into(d, at, &b)) return 0;
    return U(mb_h_io_string_len(b.buf, b.len));
}

/* ------------------------------------------------------------ parser */

static int df_read_digits(const char *s, size_t len, size_t *pos, int min,
                          int max, uint64_t *out) {
    uint64_t v = 0;
    int n = 0;
    while (*pos < len && n < max && s[*pos] >= '0' && s[*pos] <= '9') {
        v = v * 10 + (uint64_t)(s[*pos] - '0');
        (*pos)++;
        n++;
        if (v > 100000000ULL) return 0;
    }
    if (n < min) return 0;
    if (out) *out = v;
    return 1;
}

static int df_match_name(const char *s, size_t len, size_t *pos,
                         const char *const *names, int count, int full,
                         int *index_out) {
    size_t best = 0;
    int best_idx = -1;
    for (int i = 0; i < count; i++) {
        const char *n = full ? names[i] : names[i];
        size_t nl = strlen(n);
        if (*pos + nl <= len && memcmp(s + *pos, n, nl) == 0 && nl > best) {
            best = nl;
            best_idx = i;
        }
    }
    if (best_idx < 0) return 0;
    *pos += best;
    if (index_out) *index_out = best_idx;
    return 1;
}

static int df_match_ampm(const char *s, size_t len, size_t *pos, int *pm) {
    if (*pos + 2 > len) return 0;
    if ((s[*pos] == 'A' || s[*pos] == 'a') &&
        (s[*pos + 1] == 'M' || s[*pos + 1] == 'm')) {
        *pos += 2;
        *pm = 0;
        return 1;
    }
    if ((s[*pos] == 'P' || s[*pos] == 'p') &&
        (s[*pos + 1] == 'M' || s[*pos + 1] == 'm')) {
        *pos += 2;
        *pm = 1;
        return 1;
    }
    return 0;
}

static int df_parse_offset(const char *s, size_t len, size_t *pos,
                           long *off_out) {
    size_t p = *pos;
    if (p < len && (s[p] == 'Z' || s[p] == 'z')) {
        *pos = p + 1;
        *off_out = 0;
        return 1;
    }
    if (p >= len || (s[p] != '+' && s[p] != '-')) return 0;
    int sign = s[p] == '-' ? -1 : 1;
    p++;
    if (p + 4 > len) return 0;
    for (int i = 0; i < 4; i++)
        if (s[p + i] < '0' || s[p + i] > '9') return 0;
    int hh = (s[p] - '0') * 10 + (s[p + 1] - '0');
    int mm = (s[p + 2] - '0') * 10 + (s[p + 3] - '0');
    p += 4;
    if (p < len && s[p] == ':') {
        p++;
        if (p + 2 > len || s[p] < '0' || s[p] > '9' ||
            s[p + 1] < '0' || s[p + 1] > '9')
            return 0;
        p += 2;
    }
    if (hh > 18 || mm > 59) return 0;
    long off = (long)hh * 3600 + (long)mm * 60;
    *pos = p;
    *off_out = sign < 0 ? -off : off;
    return 1;
}

static int df_parse_tz_name(const char *s, size_t len, size_t *pos,
                            long *off_out) {
    if (*pos + 3 <= len &&
        (memcmp(s + *pos, "UTC", 3) == 0 || memcmp(s + *pos, "GMT", 3) == 0)) {
        *pos += 3;
        long off = 0;
        if (*pos < len && (s[*pos] == '+' || s[*pos] == '-')) {
            size_t q = *pos;
            if (!df_parse_offset(s, len, &q, &off)) return 0;
            *pos = q;
        }
        *off_out = off;
        return 1;
    }
    return 0;
}

static int df_parse_into(df_obj_t *d, const char *s, size_t len,
                         double *epoch_out) {
    if (!d || !d->pattern || !*d->pattern) return 0;
    if (!s && len) return 0;
    size_t pos = 0;
    int have_year = 0, have_month = 0, have_day = 0;
    int have_h24 = 0, have_h12 = 0, have_ampm = 0;
    int64_t year = 0, month = 0, day = 0, h24 = 0, h12 = 0, mi = 0, se = 0;
    int pm = 0;
    double frac = 0.0;
    long parsed_off = LONG_MIN;
    const char *p = d->pattern;
    while (*p) {
        if (*p == '\'') {
            p++;
            if (*p == '\'') {
                if (pos >= len || s[pos] != '\'') return 0;
                pos++;
                p++;
                continue;
            }
            int closed = 0;
            while (*p) {
                if (*p == '\'') {
                    if (p[1] == '\'') {
                        if (pos >= len || s[pos] != '\'') return 0;
                        pos++;
                        p += 2;
                        continue;
                    }
                    p++;
                    closed = 1;
                    break;
                }
                if (pos >= len || s[pos] != *p) return 0;
                pos++;
                p++;
            }
            if (!closed) return 0;
            continue;
        }
        if (!isalpha((unsigned char)*p)) {
            if (pos >= len || s[pos] != *p) return 0;
            pos++;
            p++;
            continue;
        }
        char c = *p;
        int n = 0;
        while (*p == c) { n++; p++; }
        uint64_t v = 0;
        switch (c) {
            case 'y':
                if (n == 1) {
                    if (!df_read_digits(s, len, &pos, 1, 4, &v)) return 0;
                    year = (int64_t)v;
                } else {
                    if (!df_read_digits(s, len, &pos, n >= 4 ? 4 : 2,
                                        n >= 4 ? 4 : 2, &v))
                        return 0;
                    if (n == 2) year = (int64_t)(2000 + v);
                    else year = (int64_t)v;
                }
                if (year < 1 || year > 9999) return 0;
                have_year = 1;
                break;
            case 'M':
                if (n >= 4 || n == 3) {
                    int idx = -1;
                    if (!df_match_name(s, len, &pos,
                                       n >= 4 ? g_months_full : g_months_abbr,
                                       12, 1, &idx))
                        return 0;
                    month = idx + 1;
                } else {
                    if (n == 1) {
                        if (!df_read_digits(s, len, &pos, 1, 2, &v)) return 0;
                    } else {
                        if (!df_read_digits(s, len, &pos, 2, 2, &v)) return 0;
                    }
                    month = (int64_t)v;
                }
                if (month < 1 || month > 12) return 0;
                have_month = 1;
                break;
            case 'd':
                if (n == 1) {
                    if (!df_read_digits(s, len, &pos, 1, 2, &v)) return 0;
                } else {
                    int w = n > 2 ? n : 2;
                    if (!df_read_digits(s, len, &pos, w, w, &v)) return 0;
                }
                day = (int64_t)v;
                if (day < 1 || day > 31) return 0;
                have_day = 1;
                break;
            case 'H':
                if (n == 1) {
                    if (!df_read_digits(s, len, &pos, 1, 2, &v)) return 0;
                } else {
                    if (!df_read_digits(s, len, &pos, 2, 2, &v)) return 0;
                }
                h24 = (int64_t)v;
                if (h24 > 23) return 0;
                have_h24 = 1;
                break;
            case 'h':
                if (n == 1) {
                    if (!df_read_digits(s, len, &pos, 1, 2, &v)) return 0;
                } else {
                    if (!df_read_digits(s, len, &pos, 2, 2, &v)) return 0;
                }
                h12 = (int64_t)v;
                if (h12 < 1 || h12 > 12) return 0;
                have_h12 = 1;
                break;
            case 'a':
                if (!df_match_ampm(s, len, &pos, &pm)) return 0;
                have_ampm = 1;
                break;
            case 'm':
                if (n == 1) {
                    if (!df_read_digits(s, len, &pos, 1, 2, &v)) return 0;
                } else {
                    if (!df_read_digits(s, len, &pos, 2, 2, &v)) return 0;
                }
                mi = (int64_t)v;
                if (mi > 59) return 0;
                break;
            case 's':
                if (n == 1) {
                    if (!df_read_digits(s, len, &pos, 1, 2, &v)) return 0;
                } else {
                    if (!df_read_digits(s, len, &pos, 2, 2, &v)) return 0;
                }
                se = (int64_t)v;
                if (se > 59) return 0;
                break;
            case 'S': {
                int digits = n > 9 ? 9 : n;
                if (!df_read_digits(s, len, &pos, digits, digits, &v))
                    return 0;
                double scale = 1.0;
                for (int i = 0; i < digits; i++) scale *= 10.0;
                frac = (double)v / scale;
                break;
            }
            case 'E': {
                int idx = -1;
                if (!df_match_name(s, len, &pos,
                                   n >= 4 ? g_days_full : g_days_abbr, 7, 1,
                                   &idx))
                    return 0;
                (void)idx;
                break;
            }
            case 'z':
                if (!df_parse_tz_name(s, len, &pos, &parsed_off)) return 0;
                break;
            case 'Z':
                if (!df_parse_offset(s, len, &pos, &parsed_off)) return 0;
                break;
            default:
                return 0;
        }
    }
    if (pos != len) return 0;
    if (!have_year || !have_month || !have_day) return 0;
    if (year < 1 || year > 9999) return 0;
    if (month < 1 || month > 12) return 0;
    int dim = mb_h_io_days_in_month((int)year, (unsigned)month);
    if (day < 1 || day > dim) return 0;
    int hour = 0;
    if (have_h12) {
        hour = (int)(h12 % 12) + (have_ampm && pm ? 12 : 0);
    } else if (have_h24) {
        hour = (int)h24;
    }
    long off = 0;
    if (parsed_off != LONG_MIN) off = parsed_off;
    else if (!df_tz_offset(d, &off)) return 0;
    int64_t days = mb_h_io_days_from_civil((int)year, (unsigned)month,
                                           (unsigned)day);
    int64_t local = days * 86400 + (int64_t)hour * 3600 + mi * 60 + se;
    *epoch_out = (double)(local - off) + frac;
    return 1;
}

static u64 df_date_from_string(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    df_obj_t *d = df_state(P(self));
    if (!d) return 0;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s && len) return 0;
    double at = 0.0;
    if (!df_parse_into(d, s ? s : "", len, &at)) return 0;
    void *date = mb_h_io_nsdate_new(at);
    return date ? U(date) : 0;
}

static const mb_host_method_t *df_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"init", "@16@0:8", (void *)df_init},
        {"setDateFormat:", "v24@0:8@16", (void *)df_set_pattern},
        {"dateFormat", "@16@0:8", (void *)df_get_pattern},
        {"setLocale:", "v24@0:8@16", (void *)df_set_locale},
        {"locale", "@16@0:8", (void *)df_get_locale},
        {"setTimeZone:", "v24@0:8@16", (void *)df_set_tz},
        {"timeZone", "@16@0:8", (void *)df_get_tz},
        {"setCalendar:", "v24@0:8@16", (void *)df_set_calendar},
        {"calendar", "@16@0:8", (void *)df_get_calendar},
        {"stringFromDate:", "@24@0:8@16", (void *)df_string_from_date},
        {"dateFromString:", "@24@0:8@16", (void *)df_date_from_string},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_date_formatter(void) {
    if (g_df_cls) return g_df_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_df_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSDateFormatter", (void *)super, 40, df_instance_methods(), NULL);
    return g_df_cls;
}

void *NSDateFormatter_class(void) {
    return (void *)mb_h_io_register_date_formatter();
}
