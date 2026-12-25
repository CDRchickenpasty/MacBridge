/*
 * nsnumber.c — NSNumber (int/double/bool/float) and clang's constant number
 * classes.  Dynamic numbers use the same layout as
 * NSConstantIntegerNumber: { isa; const char *encoding; uint64_t value; }.
 * NSConstantDoubleNumber/NSConstantFloatNumber store the value at offset 8.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "../objc_internal.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

typedef struct {
    mb_class_t *isa;
    const char *encoding;
    uint64_t value;
} mb_number_t;

enum { NK_INT, NK_BOOL, NK_UNSIGNED, NK_FLOAT, NK_DOUBLE };

static int mb_number_get(void *obj, double *dv, long long *iv, int *kind) {
    if (!obj) return -1;
    mb_class_t *cls = *(mb_class_t **)obj;
    mb_class_t *cd = mb_foundation_class_named("NSConstantDoubleNumber");
    mb_class_t *cf = mb_foundation_class_named("NSConstantFloatNumber");
    mb_class_t *ci = mb_foundation_class_named("NSConstantIntegerNumber");
    if (cls == cd) {
        memcpy(dv, (char *)obj + 8, sizeof(double));
        if (iv) *iv = (long long)*dv;
        if (kind) *kind = NK_DOUBLE;
        return 0;
    }
    if (cls == cf) {
        float f = 0;
        memcpy(&f, (char *)obj + 8, sizeof(float));
        *dv = (double)f;
        if (iv) *iv = (long long)f;
        if (kind) *kind = NK_FLOAT;
        return 0;
    }
    const char *enc = NULL;
    if (cls == ci || mb_nsnumber_is_obj(obj))
        memcpy(&enc, (char *)obj + 8, sizeof(enc));
    char t = enc ? enc[0] : 'q';
    if (t == 'd') {
        uint64_t bits = 0;
        memcpy(&bits, (char *)obj + 16, sizeof(bits));
        memcpy(dv, &bits, sizeof(double));
        if (iv) *iv = (long long)*dv;
        if (kind) *kind = NK_DOUBLE;
    } else if (t == 'f') {
        uint32_t bits = 0;
        memcpy(&bits, (char *)obj + 16, sizeof(bits));
        float f = 0;
        memcpy(&f, &bits, sizeof(f));
        *dv = (double)f;
        if (iv) *iv = (long long)f;
        if (kind) *kind = NK_FLOAT;
    } else if (t == 'B' || t == 'c') {
        uint64_t v = 0;
        memcpy(&v, (char *)obj + 16, sizeof(v));
        if (iv) *iv = (long long)(v & 0xff);
        *dv = (double)(long long)(v & 0xff);
        if (kind) *kind = (t == 'B') ? NK_BOOL : NK_INT;
    } else if (t == 'Q' || t == 'I' || t == 'L' || t == 'S' || t == 'C') {
        uint64_t v = 0;
        memcpy(&v, (char *)obj + 16, sizeof(v));
        if (kind) *kind = NK_UNSIGNED;
        if (iv) *iv = (long long)v;
        *dv = (double)v;
    } else {
        long long v = 0;
        memcpy(&v, (char *)obj + 16, sizeof(v));
        if (iv) *iv = v;
        *dv = (double)v;
        if (kind) *kind = NK_INT;
    }
    return 0;
}

double mb_nsnumber_double_value(void *obj) {
    double d = 0.0;
    if (obj) mb_number_get(obj, &d, NULL, NULL);
    return d;
}

int mb_nsnumber_object_equal(void *a, void *b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    double da = 0, db = 0;
    long long ia = 0, ib = 0;
    int ka = 0, kb = 0;
    mb_number_get(a, &da, &ia, &ka);
    mb_number_get(b, &db, &ib, &kb);
    if ((ka == NK_INT || ka == NK_BOOL || ka == NK_UNSIGNED) &&
        (kb == NK_INT || kb == NK_BOOL || kb == NK_UNSIGNED))
        return ia == ib;
    return da == db;
}

static void *number_new(const char *enc, uint64_t value) {
    mb_class_t *cls = mb_foundation_nscfnumber_class();
    if (!cls) cls = mb_foundation_nsnumber_class();
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_number_t *n = (mb_number_t *)obj;
    n->encoding = enc;
    n->value = value;
    return obj;
}

/* ---------------------------------------------------------------- methods */

static u64 nn_intValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    return U((int)i);
}
static u64 nn_longValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    return U((long)i);
}
static u64 nn_longLongValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    return U(i);
}
static u64 nn_unsignedIntegerValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    return U((unsigned long)i);
}
static u64 nn_unsignedLongLongValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    return U((unsigned long long)i);
}
static u64 nn_boolValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    return (u64)(i != 0 ? 1 : 0);
}
static u64 nn_floatValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    float f = (float)d;
    uint32_t bits = 0;
    memcpy(&bits, &f, sizeof(bits));
    return (u64)bits;
}
static u64 nn_doubleValue(ARGS6) {
    UNUSED6;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    uint64_t bits = 0;
    memcpy(&bits, &d, sizeof(bits));
    return bits;
}
static u64 nn_getValue(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *out = P(a2);
    if (!out) return 0;
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    const char *enc = ((mb_number_t *)P(self))->encoding;
    char t = enc ? enc[0] : 'q';
    if (t == 'd') memcpy(out, &d, sizeof(double));
    else if (t == 'f') { float f = (float)d; memcpy(out, &f, sizeof(f)); }
    else if (t == 'B' || t == 'c') { signed char c = (signed char)i; memcpy(out, &c, 1); }
    else if (t == 'i' || t == 'I') { int v = (int)i; memcpy(out, &v, sizeof(v)); }
    else { long long v = i; memcpy(out, &v, sizeof(v)); }
    return 0;
}
static u64 nn_objCType(ARGS6) {
    UNUSED6;
    mb_class_t *cls = *(mb_class_t **)P(self);
    if (cls == mb_foundation_class_named("NSConstantDoubleNumber"))
        return U("d");
    if (cls == mb_foundation_class_named("NSConstantFloatNumber"))
        return U("f");
    mb_number_t *n = (mb_number_t *)P(self);
    return U(n->encoding ? n->encoding : "q");
}
static u64 nn_stringValue(ARGS6) {
    UNUSED6;
    char buf[64];
    double d = 0; long long i = 0; int k = 0;
    mb_number_get(P(self), &d, &i, &k);
    const char *enc = (const char *)P(nn_objCType(self, sel, a2, a3, a4, a5));
    char t = enc ? enc[0] : 'q';
    if (t == 'd' || t == 'f') snprintf(buf, sizeof(buf), "%.17g", d);
    else snprintf(buf, sizeof(buf), "%lld", i);
    return U(mb_nsstring_from_cstr(buf));
}
static u64 nn_description(ARGS6) { return nn_stringValue(self, sel, a2, a3, a4, a5); }
static u64 nn_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    return (u64)mb_nsnumber_object_equal(P(self), P(a2));
}

/* ------------------------------------------------------------- class methods */

static u64 nn_class_int(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = number_new("i", (uint64_t)(int64_t)(int32_t)a2);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nn_class_long(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = number_new("q", (uint64_t)a2);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nn_class_longlong(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = number_new("q", (uint64_t)a2);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nn_class_unsigned(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = number_new("Q", (uint64_t)a2);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nn_class_unsignedLongLong(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = number_new("Q", (uint64_t)a2);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nn_class_bool(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = number_new("B", a2 ? 1 : 0);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nn_class_double(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    double d = mb_objc_fp_snapshot() ? mb_objc_fp_snapshot()->d[0] : 0.0;
    uint64_t bits = 0;
    memcpy(&bits, &d, sizeof(bits));
    void *o = number_new("d", bits);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nn_class_float(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    float f = 0.0f;
    if (mb_objc_fp_snapshot()) {
        uint64_t raw = 0;
        memcpy(&raw, &mb_objc_fp_snapshot()->d[0], sizeof(raw));
        uint32_t bits = (uint32_t)raw;
        memcpy(&f, &bits, sizeof(f));
    }
    uint32_t bits = 0;
    memcpy(&bits, &f, sizeof(bits));
    void *o = number_new("f", (uint64_t)bits);
    return U(o ? objc_autorelease(o) : NULL);
}

const mb_host_method_t *mb_nsnumber_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"intValue", "i16@0:8", (void *)nn_intValue},
        {"longValue", "q16@0:8", (void *)nn_longValue},
        {"longLongValue", "q16@0:8", (void *)nn_longLongValue},
        {"unsignedIntegerValue", "Q16@0:8", (void *)nn_unsignedIntegerValue},
        {"unsignedLongLongValue", "Q16@0:8",
         (void *)nn_unsignedLongLongValue},
        {"boolValue", "c16@0:8", (void *)nn_boolValue},
        {"floatValue", "f16@0:8", (void *)nn_floatValue},
        {"doubleValue", "d16@0:8", (void *)nn_doubleValue},
        {"getValue:", "v24@0:8^v16", (void *)nn_getValue},
        {"objCType", "*16@0:8", (void *)nn_objCType},
        {"stringValue", "@16@0:8", (void *)nn_stringValue},
        {"description", "@16@0:8", (void *)nn_description},
        {"isEqual:", "c24@0:8@16", (void *)nn_isEqual},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsnumber_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"numberWithInt:", "@20@0:8i16", (void *)nn_class_int},
        {"numberWithLong:", "@24@0:8q16", (void *)nn_class_long},
        {"numberWithLongLong:", "@24@0:8q16", (void *)nn_class_longlong},
        {"numberWithUnsignedInteger:", "@24@0:8Q16", (void *)nn_class_unsigned},
        {"numberWithUnsignedLongLong:", "@24@0:8Q16",
         (void *)nn_class_unsignedLongLong},
        {"numberWithBool:", "@20@0:8B16", (void *)nn_class_bool},
        {"numberWithFloat:", "@20@0:8f16", (void *)nn_class_float},
        {"numberWithDouble:", "@24@0:8d16", (void *)nn_class_double},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_nsnumber_string_value(void *obj) {
    return (void *)(uintptr_t)nn_stringValue(U(obj), 0, 0, 0, 0, 0);
}
