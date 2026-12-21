/*
 * ns_date.c — minimal NSDate (date, dateWithTimeIntervalSince1970:,
 * timeIntervalSince1970, description, isEqual:) plus the public UTC
 * formatting/parsing helpers.  Timestamps are Unix epoch seconds; no
 * time zones, calendars, locales or mutable dates are claimed.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <math.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_date_cls;

double mb_fio_date_now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0)
        return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
    return (double)time(NULL);
}

static int io_civil_days(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    int mp = (int)m + (m > 2 ? -3 : 9);
    const unsigned doy = (unsigned)((153 * mp + 2) / 5) + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int)doe - 719468;
}

static int io_days_in_month(int y, unsigned m) {
    static const unsigned days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (m < 1 || m > 12) return 0;
    if (m == 2) {
        int leap = (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
        return leap ? 29 : 28;
    }
    return (int)days[m - 1];
}

static int io_format_date(double epoch, char *buf, size_t cap, int iso) {
    if (!buf || cap == 0) return -1;
    if (!isfinite(epoch)) return -1;
    double floored = floor(epoch);
    if (floored < -62135596800.0 || floored > 253402300799.0) return -1;
    time_t t = (time_t)floored;
    struct tm tm;
    if (!gmtime_r(&t, &tm)) return -1;
    int n;
    if (iso) {
        n = snprintf(buf, cap, "%04d-%02d-%02dT%02d:%02d:%02dZ",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     tm.tm_hour, tm.tm_min, tm.tm_sec);
    } else {
        n = snprintf(buf, cap, "%04d-%02d-%02d %02d:%02d:%02d +0000",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     tm.tm_hour, tm.tm_min, tm.tm_sec);
    }
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

int mb_fio_format_date_utc(double epoch, char *buf, size_t cap) {
    return io_format_date(epoch, buf, cap, 1);
}

int mb_fio_parse_date_iso8601(const char *text, double *epoch_out) {
    if (!text || !epoch_out) return 0;
    size_t n = strlen(text);
    while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r' ||
                     text[n - 1] == ' ' || text[n - 1] == '\t'))
        n--;
    size_t start = 0;
    while (start < n && (text[start] == ' ' || text[start] == '\t')) start++;
    if (n - start != 20) return 0;
    const char *s = text + start;
    for (int i = 0; i < 20; i++) {
        if (i == 4 || i == 7) { if (s[i] != '-') return 0; }
        else if (i == 10) { if (s[i] != 'T' && s[i] != 't') return 0; }
        else if (i == 13 || i == 16) { if (s[i] != ':') return 0; }
        else if (i == 19) { if (s[i] != 'Z' && s[i] != 'z') return 0; }
        else if (s[i] < '0' || s[i] > '9') return 0;
    }
    int y = (s[0]-'0')*1000 + (s[1]-'0')*100 + (s[2]-'0')*10 + (s[3]-'0');
    unsigned mo = (unsigned)((s[5]-'0')*10 + (s[6]-'0'));
    unsigned d = (unsigned)((s[8]-'0')*10 + (s[9]-'0'));
    int h = (s[11]-'0')*10 + (s[12]-'0');
    int mi = (s[14]-'0')*10 + (s[15]-'0');
    int se = (s[17]-'0')*10 + (s[18]-'0');
    if (y < 1 || y > 9999 || mo < 1 || mo > 12 || d < 1 ||
        d > (unsigned)io_days_in_month(y, mo) || h > 23 || mi > 59 ||
        se > 59)
        return 0;
    int days = io_civil_days(y, mo, d);
    *epoch_out = (double)days * 86400.0 + (double)h * 3600.0 +
                 (double)mi * 60.0 + (double)se;
    return 1;
}

int mb_h_io_is_nsdate(void *obj) {
    if (!obj) return 0;
    if (!g_date_cls) mb_h_io_register_date();
    if (!g_date_cls) return 0;
    return object_getClass(obj) == (void *)g_date_cls ? 1 : 0;
}

int mb_h_io_nsdate_get(void *obj, double *out) {
    if (!mb_h_io_is_nsdate(obj)) return 0;
    mb_h_io_date_t *d = (mb_h_io_date_t *)obj;
    if (out) *out = d->at;
    return 1;
}

void *mb_h_io_nsdate_new(double at) {
    mb_class_t *cls = mb_h_io_register_date();
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    ((mb_h_io_date_t *)obj)->at = at;
    return objc_autorelease(obj);
}

static u64 ndate_date(ARGS6) {
    UNUSED6;
    void *cls = P(self);
    if (!cls) cls = g_date_cls;
    void *obj = mb_objc_alloc_raw((mb_class_t *)cls, 0);
    if (!obj) return 0;
    ((mb_h_io_date_t *)obj)->at = mb_fio_date_now();
    return U(objc_autorelease(obj));
}

static u64 ndate_dateWithInterval(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    double at = 0.0;
    mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    if (fp) at = fp->d[0];
    void *cls = P(self);
    if (!cls) cls = g_date_cls;
    void *obj = mb_objc_alloc_raw((mb_class_t *)cls, 0);
    if (!obj) return 0;
    ((mb_h_io_date_t *)obj)->at = at;
    return U(objc_autorelease(obj));
}

static u64 ndate_timeInterval(ARGS6) {
    UNUSED6;
    double at = 0.0;
    if (mb_h_io_is_nsdate(P(self))) at = ((mb_h_io_date_t *)P(self))->at;
    uint64_t bits = 0;
    memcpy(&bits, &at, sizeof(bits));
    return bits;
}

static u64 ndate_description(ARGS6) {
    UNUSED6;
    double at = 0.0;
    if (mb_h_io_is_nsdate(P(self))) at = ((mb_h_io_date_t *)P(self))->at;
    char buf[64];
    if (io_format_date(at, buf, sizeof(buf), 0) < 0)
        return U(mb_h_io_string("<NSDate>"));
    return U(mb_h_io_string(buf));
}

static u64 ndate_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *other = P(a2);
    if (!mb_h_io_is_nsdate(P(self)) || !mb_h_io_is_nsdate(other)) return 0;
    double a = ((mb_h_io_date_t *)P(self))->at;
    double b = ((mb_h_io_date_t *)other)->at;
    return a == b ? 1 : 0;
}

static const mb_host_method_t *date_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"timeIntervalSince1970", "d16@0:8", (void *)ndate_timeInterval},
        {"description", "@16@0:8", (void *)ndate_description},
        {"isEqual:", "c24@0:8@16", (void *)ndate_isEqual},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *date_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"date", "@16@0:8", (void *)ndate_date},
        {"dateWithTimeIntervalSince1970:", "@24@0:8d16",
         (void *)ndate_dateWithInterval},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_date(void) {
    if (g_date_cls) return g_date_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_date_cls = mb_objc_host_class_create("NSDate", super, 16,
                                           date_instance_methods());
    if (g_date_cls)
        mb_objc_host_add_methods(g_date_cls, 1, date_class_methods());
    return g_date_cls;
}

void *NSDate_class(void) {
    return (void *)mb_h_io_register_date();
}
