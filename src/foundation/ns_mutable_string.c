/*
 * ns_mutable_string.c — NSMutableString (agent C, DC4 scope).
 *
 * Object layout (32 bytes): the leading 24 bytes match NSString
 * { Class isa; char *utf8; uint32_t length; } so all NSString methods
 * (length, UTF8String, isEqualToString:, stringByAppendingString:,
 * description) work unchanged; a capacity field follows at +24.  Buffers
 * live in the guest stack arena (bump allocated; the arena lives for the
 * process, so replacing a buffer leaves the old one in place).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

typedef struct {
    mb_class_t *isa;
    char *utf8;
    uint32_t length;
    uint32_t pad;
    uint32_t cap;
    uint32_t pad2;
} mb_mutable_string_t;

static void *mb_mstr_new_cap(size_t cap) {
    mb_class_t *cls = mb_foundation_nsmutablestring_class();
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    if (cap < 16) cap = 16;
    if (cap > (1u << 20)) cap = 1u << 20;
    char *buf = (char *)mb_objc_guest_alloc(cap);
    if (!buf) { objc_release(obj); return NULL; }
    buf[0] = '\0';
    mb_mutable_string_t *s = (mb_mutable_string_t *)obj;
    s->utf8 = buf;
    s->length = 0;
    s->cap = (uint32_t)cap;
    return obj;
}

static int mb_mstr_reserve(mb_mutable_string_t *s, size_t extra) {
    if (!s) return -1;
    size_t need = (size_t)s->length + extra + 1;
    if (s->utf8 && need <= (size_t)s->cap) return 0;
    size_t cap = s->cap ? (size_t)s->cap : 16;
    while (cap < need) {
        if (cap > (1u << 20)) return -1;
        cap *= 2;
    }
    char *nb = (char *)mb_objc_guest_alloc(cap);
    if (!nb) return -1;
    if (s->utf8 && s->length) memcpy(nb, s->utf8, s->length);
    nb[s->length] = '\0';
    s->utf8 = nb;
    s->cap = (uint32_t)cap;
    return 0;
}

/* ----------------------------------------------------------- class methods */

static u64 ms_class_string(ARGS6) {
    UNUSED6;
    void *o = mb_mstr_new_cap(16);
    return U(o ? objc_autorelease(o) : NULL);
}

static u64 ms_class_withString(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = mb_mstr_new_cap(16);
    if (!o) return 0;
    void *other = P(a2);
    if (other && mb_nsstring_is_obj(other)) {
        size_t len = 0;
        const char *cs = mb_nsstring_cstr(other, &len);
        mb_mutable_string_t *s = (mb_mutable_string_t *)o;
        if (mb_mstr_reserve(s, len) == 0) {
            if (len) memcpy(s->utf8, cs, len);
            s->length = (uint32_t)len;
            s->utf8[s->length] = '\0';
        }
    }
    return U(objc_autorelease(o));
}

static u64 ms_class_withCapacity(ARGS6) {
    UNUSED6;
    size_t cap = (size_t)a2;
    if (cap > (1u << 20)) cap = 1u << 20;
    void *o = mb_mstr_new_cap(cap);
    return U(o ? objc_autorelease(o) : NULL);
}

/* -------------------------------------------------------- instance methods */

static u64 ms_appendString(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_mutable_string_t *s = (mb_mutable_string_t *)P(self);
    void *other = P(a2);
    if (!s || !other || !mb_nsstring_is_obj(other)) return 0;
    size_t len = 0;
    const char *cs = mb_nsstring_cstr(other, &len);
    if (!len) return 0;
    if (mb_mstr_reserve(s, len) != 0) return 0;
    memmove(s->utf8 + s->length, cs, len);
    s->length += (uint32_t)len;
    s->utf8[s->length] = '\0';
    return 0;
}

static u64 ms_appendFormat(ARGS6) {
    (void)sel;
    mb_mutable_string_t *s = (mb_mutable_string_t *)P(self);
    if (!s) return 0;
    void *fmt_obj = P(a2);
    const char *fmt = NULL;
    if (fmt_obj && mb_nsstring_is_obj(fmt_obj))
        fmt = mb_nsstring_cstr(fmt_obj, NULL);
    else
        fmt = (const char *)P(a2);
    if (!fmt) return 0;
    uint64_t vsp = mb_objc_vararg_stack();
    size_t len = 0;
    char *buf = NULL;
    if (vsp) {
        buf = mb_format_build_slots(fmt, vsp, &len);
    } else {
        uint64_t iregs[4] = { a3, a4, a5, 0 };
        buf = mb_format_build(fmt, iregs, 4, mb_objc_fp_snapshot(), &len);
    }
    if (!buf) return 0;
    if (len && mb_mstr_reserve(s, len) == 0) {
        memmove(s->utf8 + s->length, buf, len);
        s->length += (uint32_t)len;
        s->utf8[s->length] = '\0';
    }
    free(buf);
    return 0;
}

static u64 ms_setString(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_mutable_string_t *s = (mb_mutable_string_t *)P(self);
    void *other = P(a2);
    if (!s || !other || !mb_nsstring_is_obj(other)) return 0;
    size_t len = 0;
    const char *cs = mb_nsstring_cstr(other, &len);
    if (mb_mstr_reserve(s, len) != 0) return 0;
    if (len) memmove(s->utf8, cs, len);
    s->length = (uint32_t)len;
    s->utf8[s->length] = '\0';
    return 0;
}

/* -copy returns an immutable snapshot (+1 for the copy family). */
static u64 ms_copy(ARGS6) {
    UNUSED6;
    size_t len = 0;
    const char *cs = mb_nsstring_cstr(P(self), &len);
    char *buf = (char *)malloc(len + 1);
    if (!buf) return 0;
    if (len) memcpy(buf, cs, len);
    buf[len] = '\0';
    return U(mb_nsstring_new_owned(buf, len, len + 1));
}

const mb_host_method_t *mb_nsmutablestring_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"appendString:", "v24@0:8@16", (void *)ms_appendString},
        {"appendFormat:", "v24@0:8@16", (void *)ms_appendFormat},
        {"setString:", "v24@0:8@16", (void *)ms_setString},
        {"copy", "@16@0:8", (void *)ms_copy},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsmutablestring_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"string", "@16@0:8", (void *)ms_class_string},
        {"stringWithString:", "@24@0:8@16", (void *)ms_class_withString},
        {"stringWithCapacity:", "@24@0:8Q16", (void *)ms_class_withCapacity},
        {NULL, NULL, NULL}
    };
    return m;
}
