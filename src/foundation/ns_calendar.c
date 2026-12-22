/*
 * ns_calendar.c — Gregorian NSCalendar and NSDateComponents (agent H,
 * Wave 3; DH3.2).  Civil-date math is integer-only in the calendar's
 * fixed-offset time zone; invalid components return nil (no silent
 * normalization).  Only the "gregorian" identifier is supported.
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

typedef struct {
    mb_class_t *isa;
    void *tz;
} cal_obj_t;

typedef struct {
    mb_class_t *isa;
    int64_t year, month, day, hour, minute, second, weekday;
} comp_obj_t;

static mb_class_t *g_cal_cls;
static mb_class_t *g_comp_cls;

int64_t mb_h_io_days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    int mp = (int)m + (m > 2 ? -3 : 9);
    const unsigned doy = (unsigned)((153 * mp + 2) / 5) + d - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

void mb_h_io_civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int yy = (int)yoe + (int)era * 400;
    const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const unsigned mp = (5u * doy + 2u) / 153u;
    const unsigned dd = doy - (153u * mp + 2u) / 5u + 1u;
    const unsigned mm = mp < 10u ? mp + 3u : mp - 9u;
    yy += (mm <= 2u);
    if (y) *y = yy;
    if (m) *m = mm;
    if (d) *d = dd;
}

int mb_h_io_days_in_month(int y, unsigned m) {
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

int mb_h_io_weekday_from_days(int64_t days) {
    int64_t wd = (days + 4) % 7;
    if (wd < 0) wd += 7;
    return (int)wd + 1;
}

static mb_class_t *cal_cls(void) {
    if (!g_cal_cls) mb_h_io_register_calendar();
    return g_cal_cls;
}

static mb_class_t *comp_cls(void) {
    if (!g_comp_cls) mb_h_io_register_date_components();
    return g_comp_cls;
}

static void *cal_timezone_value(void *cal) {
    if (cal && object_getClass(cal) == (void *)cal_cls())
        return ((cal_obj_t *)cal)->tz;
    return NULL;
}

static long cal_offset(void *cal) {
    void *tz = cal_timezone_value(cal);
    long off = 0;
    if (tz && mb_h_io_timezone_offset(tz, &off)) return off;
    return 0;
}

static void *comp_new(void) {
    mb_class_t *cls = comp_cls();
    if (!cls) return NULL;
    void *o = mb_objc_alloc_raw(cls, 0);
    return o ? objc_autorelease(o) : NULL;
}

/* --------------------------------------------------------- NSDateComponents */

static u64 cmp_get_year(ARGS6) { UNUSED6; return (u64)((comp_obj_t *)P(self))->year; }
static u64 cmp_get_month(ARGS6) { UNUSED6; return (u64)((comp_obj_t *)P(self))->month; }
static u64 cmp_get_day(ARGS6) { UNUSED6; return (u64)((comp_obj_t *)P(self))->day; }
static u64 cmp_get_hour(ARGS6) { UNUSED6; return (u64)((comp_obj_t *)P(self))->hour; }
static u64 cmp_get_minute(ARGS6) { UNUSED6; return (u64)((comp_obj_t *)P(self))->minute; }
static u64 cmp_get_second(ARGS6) { UNUSED6; return (u64)((comp_obj_t *)P(self))->second; }
static u64 cmp_get_weekday(ARGS6) { UNUSED6; return (u64)((comp_obj_t *)P(self))->weekday; }

static u64 cmp_set_year(ARGS6) { (void)sel; (void)a3; (void)a4; (void)a5; ((comp_obj_t *)P(self))->year = (int64_t)a2; return 0; }
static u64 cmp_set_month(ARGS6) { (void)sel; (void)a3; (void)a4; (void)a5; ((comp_obj_t *)P(self))->month = (int64_t)a2; return 0; }
static u64 cmp_set_day(ARGS6) { (void)sel; (void)a3; (void)a4; (void)a5; ((comp_obj_t *)P(self))->day = (int64_t)a2; return 0; }
static u64 cmp_set_hour(ARGS6) { (void)sel; (void)a3; (void)a4; (void)a5; ((comp_obj_t *)P(self))->hour = (int64_t)a2; return 0; }
static u64 cmp_set_minute(ARGS6) { (void)sel; (void)a3; (void)a4; (void)a5; ((comp_obj_t *)P(self))->minute = (int64_t)a2; return 0; }
static u64 cmp_set_second(ARGS6) { (void)sel; (void)a3; (void)a4; (void)a5; ((comp_obj_t *)P(self))->second = (int64_t)a2; return 0; }

static const mb_host_method_t *comp_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"year", "q16@0:8", (void *)cmp_get_year},
        {"month", "q16@0:8", (void *)cmp_get_month},
        {"day", "q16@0:8", (void *)cmp_get_day},
        {"hour", "q16@0:8", (void *)cmp_get_hour},
        {"minute", "q16@0:8", (void *)cmp_get_minute},
        {"second", "q16@0:8", (void *)cmp_get_second},
        {"weekday", "q16@0:8", (void *)cmp_get_weekday},
        {"setYear:", "v24@0:8q16", (void *)cmp_set_year},
        {"setMonth:", "v24@0:8q16", (void *)cmp_set_month},
        {"setDay:", "v24@0:8q16", (void *)cmp_set_day},
        {"setHour:", "v24@0:8q16", (void *)cmp_set_hour},
        {"setMinute:", "v24@0:8q16", (void *)cmp_set_minute},
        {"setSecond:", "v24@0:8q16", (void *)cmp_set_second},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_date_components(void) {
    if (g_comp_cls) return g_comp_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_comp_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSDateComponents", (void *)super, 72, comp_instance_methods(),
        NULL);
    return g_comp_cls;
}

void *NSDateComponents_class(void) {
    return (void *)mb_h_io_register_date_components();
}

/* ------------------------------------------------------------- NSCalendar */

static u64 cal_class_current(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_class_t *cls = cal_cls();
    if (!cls) return 0;
    void *cal = mb_objc_alloc_raw(cls, 0);
    if (!cal) return 0;
    void *tz = (void *)(uintptr_t)mb_h_io_call_class(
        NSTimeZone_class(), "systemTimeZone", 0, 0, 0, 0);
    if (tz) objc_retain(tz);
    ((cal_obj_t *)cal)->tz = tz;
    return U(objc_autorelease(cal));
}

static u64 cal_class_with_id(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s || len != 9 || memcmp(s, "gregorian", 9) != 0) return 0;
    return cal_class_current(self, sel, a2, a3, a4, a5);
}

static u64 cal_timezone(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)cal_cls()) return 0;
    void *tz = ((cal_obj_t *)P(self))->tz;
    if (!tz) {
        tz = (void *)(uintptr_t)mb_h_io_call_class(
            NSTimeZone_class(), "systemTimeZone", 0, 0, 0, 0);
        if (tz) {
            objc_retain(tz);
            ((cal_obj_t *)P(self))->tz = tz;
        }
    }
    return U(tz);
}

static u64 cal_set_timezone(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (object_getClass(P(self)) != (void *)cal_cls()) return 0;
    void *tz = P(a2);
    if (!tz || object_getClass(tz) != NSTimeZone_class()) return 0;
    objc_retain(tz);
    void *old = ((cal_obj_t *)P(self))->tz;
    ((cal_obj_t *)P(self))->tz = tz;
    if (old) objc_release(old);
    return 0;
}

static u64 cal_components(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (object_getClass(P(self)) != (void *)cal_cls()) return 0;
    double at = 0.0;
    if (!mb_h_io_nsdate_get(P(a3), &at) || !isfinite(at)) return 0;
    long off = cal_offset(P(self));
    double local = at + (double)off;
    double fdays = floor(local / 86400.0);
    if (fdays < -1000000000.0 || fdays > 1000000000.0) return 0;
    int64_t days = (int64_t)fdays;
    double rem = local - fdays * 86400.0;
    int64_t isec = (int64_t)floor(rem);
    if (isec < 0) { isec += 86400; days--; }
    if (isec >= 86400) { isec -= 86400; days++; }
    int y = 0;
    unsigned m = 0, d = 0;
    mb_h_io_civil_from_days(days, &y, &m, &d);
    void *c = comp_new();
    if (!c) return 0;
    comp_obj_t *co = (comp_obj_t *)c;
    co->year = y;
    co->month = (int64_t)m;
    co->day = (int64_t)d;
    co->hour = isec / 3600;
    co->minute = (isec % 3600) / 60;
    co->second = isec % 60;
    co->weekday = mb_h_io_weekday_from_days(days);
    (void)a2; /* requested units: all fields are filled (documented). */
    return U(c);
}

static u64 cal_date_from_components(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (object_getClass(P(self)) != (void *)cal_cls()) return 0;
    void *c = P(a2);
    if (!c || object_getClass(c) != (void *)comp_cls()) return 0;
    comp_obj_t *co = (comp_obj_t *)c;
    int y = (int)co->year;
    unsigned m = (unsigned)co->month;
    unsigned d = (unsigned)co->day;
    if (co->year < 1 || co->year > 9999) return 0;
    if (m < 1 || m > 12) return 0;
    if (d < 1 || d > (unsigned)mb_h_io_days_in_month(y, m)) return 0;
    if (co->hour < 0 || co->hour > 23 || co->minute < 0 || co->minute > 59 ||
        co->second < 0 || co->second > 59)
        return 0;
    int64_t days = mb_h_io_days_from_civil(y, m, d);
    int64_t local = days * 86400 + co->hour * 3600 + co->minute * 60 +
                    co->second;
    long off = cal_offset(P(self));
    void *date = mb_h_io_nsdate_new((double)(local - off));
    return date ? U(date) : 0;
}

static const mb_host_method_t *cal_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"timeZone", "@16@0:8", (void *)cal_timezone},
        {"setTimeZone:", "v24@0:8@16", (void *)cal_set_timezone},
        {"components:fromDate:", "@32@0:8Q16@24", (void *)cal_components},
        {"dateFromComponents:", "@24@0:8@16", (void *)cal_date_from_components},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *cal_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"currentCalendar", "@16@0:8", (void *)cal_class_current},
        {"calendarWithIdentifier:", "@24@0:8@16", (void *)cal_class_with_id},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_calendar(void) {
    if (g_cal_cls) return g_cal_cls;
    mb_objc_runtime_init();
    mb_h_io_register_date_components();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_cal_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSCalendar", (void *)super, 16, cal_instance_methods(),
        cal_class_methods());
    return g_cal_cls;
}

void *NSCalendar_class(void) {
    return (void *)mb_h_io_register_calendar();
}
