/*
 * ns_timezone.c — NSTimeZone fixed offsets (agent H, Wave 3; DH3.2).
 * Supported names: UTC, GMT, GMT/UTC followed by a signed fixed offset
 * (+HHMM, +HH:MM, +HHMMSS, +HH:MM:SS); no zoneinfo database and no DST.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define TZ_MAX_OFFSET (18L * 3600L)

typedef struct {
    mb_class_t *isa;
    long seconds;
    char *name;
} tz_obj_t;

static mb_class_t *g_tz_cls;

static mb_class_t *tz_cls(void) {
    if (!g_tz_cls) mb_h_io_register_timezone();
    return g_tz_cls;
}

static int tz_parse_name(const char *s, long *out) {
    if (!s || !out) return 0;
    size_t n = strlen(s);
    if (n == 3 && (strncmp(s, "UTC", 3) == 0 || strncmp(s, "GMT", 3) == 0)) {
        *out = 0;
        return 1;
    }
    if (n < 8 || (strncmp(s, "UTC", 3) != 0 && strncmp(s, "GMT", 3) != 0))
        return 0;
    const char *p = s + 3;
    int sign = 1;
    if (*p == '+') sign = 1;
    else if (*p == '-') sign = -1;
    else return 0;
    p++;
    int hh = 0, mm = 0, ss = 0;
    int digits[3] = {0, 0, 0};
    int nd = 0;
    while (*p) {
        if (*p == ':') { p++; continue; }
        if (*p < '0' || *p > '9') return 0;
        if (nd >= 3) return 0;
        int v = 0, cnt = 0;
        while (*p >= '0' && *p <= '9' && cnt < 2) {
            v = v * 10 + (*p - '0');
            p++;
            cnt++;
        }
        if (cnt == 0) return 0;
        digits[nd++] = v;
    }
    if (nd < 2 || nd > 3) return 0;
    hh = digits[0];
    mm = digits[1];
    if (nd == 3) ss = digits[2];
    if (hh > 18 || mm > 59 || ss > 59) return 0;
    long off = (long)hh * 3600L + (long)mm * 60L + (long)ss;
    if (off > TZ_MAX_OFFSET) return 0;
    *out = sign < 0 ? -off : off;
    return 1;
}

static void tz_format_name(long seconds, char *buf, size_t cap) {
    if (seconds == 0) { snprintf(buf, cap, "GMT"); return; }
    long a = seconds < 0 ? -seconds : seconds;
    long hh = a / 3600, mm = (a % 3600) / 60, ss = a % 60;
    if (ss)
        snprintf(buf, cap, "GMT%c%02ld%02ld%02ld", seconds < 0 ? '-' : '+',
                 hh, mm, ss);
    else
        snprintf(buf, cap, "GMT%c%02ld%02ld", seconds < 0 ? '-' : '+', hh, mm);
}

static void *tz_make(long seconds) {
    if (seconds < -TZ_MAX_OFFSET || seconds > TZ_MAX_OFFSET) return NULL;
    mb_class_t *cls = tz_cls();
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    char nbuf[32];
    tz_format_name(seconds, nbuf, sizeof(nbuf));
    size_t n = strlen(nbuf);
    char *g = (char *)mb_objc_guest_alloc(n + 1);
    if (!g) { objc_release(obj); return NULL; }
    memcpy(g, nbuf, n + 1);
    tz_obj_t *t = (tz_obj_t *)obj;
    t->seconds = seconds;
    t->name = g;
    return objc_autorelease(obj);
}

int mb_h_io_timezone_offset(void *tz, long *offset_out) {
    if (offset_out) *offset_out = 0;
    if (!tz) return 1;
    if (object_getClass(tz) != (void *)tz_cls()) return 0;
    if (offset_out) *offset_out = ((tz_obj_t *)tz)->seconds;
    return 1;
}

static u64 tz_class_with_name(ARGS6) {
    (void)self; (void)sel; (void)a4; (void)a5;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s || len > 40) return 0;
    long off = 0;
    if (!tz_parse_name(s, &off)) return 0;
    void *o = tz_make(off);
    return o ? U(o) : 0;
}

static u64 tz_class_for_offset(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    long long v = (long long)(int64_t)a2;
    void *o = tz_make((long)v);
    return o ? U(o) : 0;
}

static u64 tz_class_system(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    const char *env = getenv("TZ");
    long off = 0;
    if (!env || !*env || !tz_parse_name(env, &off)) off = 0;
    void *o = tz_make(off);
    return o ? U(o) : 0;
}

static u64 tz_name(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)tz_cls()) return 0;
    tz_obj_t *t = (tz_obj_t *)P(self);
    return U(mb_h_io_string(t->name ? t->name : "GMT"));
}

static u64 tz_seconds(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)tz_cls()) return 0;
    return (u64)(int64_t)((tz_obj_t *)P(self))->seconds;
}

static u64 tz_is_dst(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)tz_cls()) return 0;
    return 0;
}

static u64 tz_is_equal(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other || object_getClass(other) != (void *)tz_cls()) return 0;
    return ((tz_obj_t *)P(self))->seconds == ((tz_obj_t *)other)->seconds ? 1 : 0;
}

static const mb_host_method_t *tz_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"name", "@16@0:8", (void *)tz_name},
        {"secondsFromGMT", "q16@0:8", (void *)tz_seconds},
        {"isDaylightSavingTime", "c16@0:8", (void *)tz_is_dst},
        {"isEqualToTimeZone:", "c24@0:8@16", (void *)tz_is_equal},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *tz_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"timeZoneWithName:", "@24@0:8@16", (void *)tz_class_with_name},
        {"timeZoneForSecondsFromGMT:", "@24@0:8q16", (void *)tz_class_for_offset},
        {"systemTimeZone", "@16@0:8", (void *)tz_class_system},
        {"localTimeZone", "@16@0:8", (void *)tz_class_system},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_timezone(void) {
    if (g_tz_cls) return g_tz_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_tz_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSTimeZone", (void *)super, 24, tz_instance_methods(),
        tz_class_methods());
    return g_tz_cls;
}

void *NSTimeZone_class(void) {
    return (void *)mb_h_io_register_timezone();
}
