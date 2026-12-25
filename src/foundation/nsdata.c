/*
 * nsdata.c — immutable NSData: { isa; uint8_t *bytes; uint64_t length; }.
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
    uint8_t *bytes;
    uint64_t length;
} mb_data_t;

void mb_nsdata_cleanup(void *obj) {
    if (!obj) return;
    mb_data_t *d = (mb_data_t *)obj;
    /* bytes live in the guest stack arena */
    d->bytes = NULL;
    d->length = 0;
}

static u64 nd_length(ARGS6) { UNUSED6; return ((mb_data_t *)P(self))->length; }
static u64 nd_bytes(ARGS6) { UNUSED6; return U(((mb_data_t *)P(self))->bytes); }
static u64 nd_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other || !mb_nsdata_is_obj(other)) return 0;
    mb_data_t *a = (mb_data_t *)P(self), *b = (mb_data_t *)other;
    if (a->length != b->length) return 0;
    return a->length == 0 || memcmp(a->bytes, b->bytes, (size_t)a->length) == 0;
}
static u64 nd_description(ARGS6) {
    UNUSED6;
    return U(mb_nsstring_from_cstr("<NSData>"));
}
static u64 nd_class_withBytes(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *src = P(a2);
    uint64_t len = a3;
    mb_class_t *cls = NULL;
    mb_class_t *md = mb_foundation_nsmutabledata_class();
    if (md && (mb_class_t *)P(self) == md) cls = md;
    if (!cls) cls = mb_foundation_nscfdata_class();
    if (!cls) cls = mb_foundation_nsdata_class();
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return 0;
    mb_data_t *d = (mb_data_t *)obj;
    uint8_t *g = (uint8_t *)mb_objc_guest_alloc((size_t)len + 1);
    if (!g) { objc_release(obj); return 0; }
    if (src && len) memcpy(g, src, (size_t)len);
    d->bytes = g;
    d->length = len;
    return U(objc_autorelease(obj));
}

const mb_host_method_t *mb_nsdata_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"length", "Q16@0:8", (void *)nd_length},
        {"bytes", "*16@0:8", (void *)nd_bytes},
        {"isEqual:", "c24@0:8@16", (void *)nd_isEqual},
        {"description", "@16@0:8", (void *)nd_description},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsdata_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"dataWithBytes:length:", "@32@0:8*16Q24", (void *)nd_class_withBytes},
        {NULL, NULL, NULL}
    };
    return m;
}
