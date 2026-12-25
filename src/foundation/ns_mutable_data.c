/*
 * ns_mutable_data.c — NSMutableData (agent C, Wave 4, DC4.4).
 *
 * Subclass of NSData with a prefix-compatible layout
 * { isa; uint8_t *bytes; uint64_t length; uint64_t capacity; }: the
 * inherited NSData methods (length, bytes, isEqual:) read the same
 * offsets.  The byte buffer lives in the guest bump arena (mem_ok accepts
 * it); growing appends a new arena buffer and copies the old contents.
 * Class factories return NSMutableData when called on NSMutableData.
 * No NSDataMutableNoCopy/capacity introspection; resetBytesInRange: and
 * replaceBytesInRange:withBytes: are not implemented (documented).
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
    uint64_t capacity;
} mb_mdata_t;

static mb_class_t *mdata_class_from_self(u64 self) {
    mb_class_t *c = (mb_class_t *)P(self);
    if (c && c->isa && mb_objc_is_meta_class(c->isa)) {
        mb_class_t *md = mb_foundation_nsmutabledata_class();
        if (md && c == md) return c;
    }
    return mb_foundation_nsmutabledata_class();
}

static void *mdata_alloc(mb_class_t *cls, uint64_t cap, uint64_t length) {
    if (!cls) return NULL;
    if (length > cap) cap = length;
    if (cap > (uint64_t)256 * 1024 * 1024) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_mdata_t *d = (mb_mdata_t *)obj;
    if (cap) {
        uint8_t *g = (uint8_t *)mb_objc_guest_alloc((size_t)cap);
        if (!g) { objc_release(obj); return NULL; }
        d->bytes = g;      /* guest_alloc zero-fills */
        d->capacity = cap;
    }
    d->length = length;
    return obj;
}

static int mdata_ensure(mb_mdata_t *d, uint64_t need) {
    if (!d) return 0;
    if (need <= d->capacity) return 1;
    if (need > (uint64_t)256 * 1024 * 1024) return 0;
    uint64_t cap = d->capacity ? d->capacity : 16;
    while (cap < need) cap *= 2;
    uint8_t *g = (uint8_t *)mb_objc_guest_alloc((size_t)cap);
    if (!g) return 0;
    if (d->bytes && d->length) memcpy(g, d->bytes, (size_t)d->length);
    d->bytes = g;
    d->capacity = cap;
    return 1;
}

static u64 md_class_withCapacity(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    uint64_t cap = (uint64_t)a2;
    void *o = mdata_alloc(mdata_class_from_self(self), cap, 0);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 md_class_withLength(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    uint64_t n = (uint64_t)a2;
    void *o = mdata_alloc(mdata_class_from_self(self), n, n);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 md_class_withBytesLength(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    const void *src = P(a2);
    uint64_t n = (uint64_t)a3;
    void *o = mdata_alloc(mdata_class_from_self(self), n, n);
    if (!o) return 0;
    mb_mdata_t *d = (mb_mdata_t *)o;
    if (src && n && d->bytes) memcpy(d->bytes, src, (size_t)n);
    return U(objc_autorelease(o));
}

static u64 md_mutableBytes(ARGS6) {
    UNUSED6;
    mb_mdata_t *d = (mb_mdata_t *)P(self);
    if (!d) return 0;
    if (!d->bytes) (void)mdata_ensure(d, 1);
    return U(d->bytes);
}

static u64 md_appendBytesLength(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_mdata_t *d = (mb_mdata_t *)P(self);
    const void *src = P(a2);
    uint64_t n = (uint64_t)a3;
    if (!d || (!src && n)) return 0;
    if (d->length + n < d->length) return 0;
    if (!mdata_ensure(d, d->length + n)) return 0;
    if (n && d->bytes) memcpy(d->bytes + d->length, src, (size_t)n);
    d->length += n;
    return 0;
}

static u64 md_appendData(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_mdata_t *d = (mb_mdata_t *)P(self);
    void *other = P(a2);
    if (!d || !other) return 0;
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (!mb_objc_send_result(other, sel_registerName("length"), 0, 0, 0, 0,
                             &r) || !r.ok)
        return 0;
    uint64_t n = r.x0;
    memset(&r, 0, sizeof(r));
    if (!mb_objc_send_result(other, sel_registerName("bytes"), 0, 0, 0, 0,
                             &r) || !r.ok)
        return 0;
    const void *src = P(r.x0);
    if (!src && n) return 0;
    if (d->length + n < d->length) return 0;
    if (!mdata_ensure(d, d->length + n)) return 0;
    if (n && d->bytes) memcpy(d->bytes + d->length, src, (size_t)n);
    d->length += n;
    return 0;
}

static u64 md_setLength(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_mdata_t *d = (mb_mdata_t *)P(self);
    uint64_t n = (uint64_t)a2;
    if (!d) return 0;
    if (n > d->length) {
        if (!mdata_ensure(d, n)) return 0;
        if (d->bytes)
            memset(d->bytes + d->length, 0, (size_t)(n - d->length));
    }
    d->length = n;
    return 0;
}

const mb_host_method_t *mb_nsmutabledata_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"mutableBytes", "^v16@0:8", (void *)md_mutableBytes},
        {"appendBytes:length:", "v32@0:8*16Q24",
         (void *)md_appendBytesLength},
        {"appendData:", "v24@0:8@16", (void *)md_appendData},
        {"setLength:", "v24@0:8Q16", (void *)md_setLength},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsmutabledata_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"dataWithCapacity:", "@24@0:8Q16", (void *)md_class_withCapacity},
        {"dataWithLength:", "@24@0:8Q16", (void *)md_class_withLength},
        {"dataWithBytes:length:", "@32@0:8*16Q24",
         (void *)md_class_withBytesLength},
        {NULL, NULL, NULL}
    };
    return m;
}
