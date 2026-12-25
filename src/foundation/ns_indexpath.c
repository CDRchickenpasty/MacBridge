/*
 * ns_indexpath.c — NSIndexPath (agent C, Wave 4, DC4.4).
 *
 * An index path is a list of unsigned indexes
 * { isa; uint64_t length; uint64_t *indexes; } with the index array in the
 * guest bump arena.  Constructors: indexPathWithIndex: and
 * indexPathWithIndexes:length:; instance methods: indexPathByAddingIndex:,
 * indexPathByRemovingLastIndex, indexAtPosition:, length, isEqual: and a
 * minimal description.  Not implemented (documented): indexPathByAddingIndexes:
 * / range-based table/row helpers (section/row/iOS-style helpers).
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
    uint64_t length;
    uint64_t *indexes;
} mb_indexpath_t;

static void *ip_alloc(mb_class_t *cls, const uint64_t *idx, uint64_t n) {
    if (!cls) return NULL;
    if (n > 1024) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_indexpath_t *p = (mb_indexpath_t *)obj;
    if (n) {
        uint64_t *g = (uint64_t *)mb_objc_guest_alloc((size_t)n * sizeof(uint64_t));
        if (!g) { objc_release(obj); return NULL; }
        if (idx) memcpy(g, idx, (size_t)n * sizeof(uint64_t));
        p->indexes = g;
    }
    p->length = n;
    return obj;
}

static u64 ip_class_withIndex(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    uint64_t one = (uint64_t)a2;
    void *o = ip_alloc(mb_foundation_nsindexpath_class(), &one, 1);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 ip_class_withIndexes(ARGS6) {
    (void)self; (void)sel; (void)a4; (void)a5;
    const uint64_t *idx = (const uint64_t *)P(a2);
    uint64_t n = (uint64_t)a3;
    if (!idx && n) return 0;
    void *o = ip_alloc(mb_foundation_nsindexpath_class(), idx, n);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 ip_byAddingIndex(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_indexpath_t *p = (mb_indexpath_t *)P(self);
    if (!p) return 0;
    uint64_t n = p->length;
    if (n + 1 > 1024) return 0;
    uint64_t *tmp = (uint64_t *)malloc((size_t)(n + 1) * sizeof(uint64_t));
    if (!tmp) return 0;
    if (n && p->indexes) memcpy(tmp, p->indexes, (size_t)n * sizeof(uint64_t));
    tmp[n] = (uint64_t)a2;
    void *o = ip_alloc(mb_foundation_nsindexpath_class(), tmp, n + 1);
    free(tmp);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 ip_byRemovingLastIndex(ARGS6) {
    UNUSED6;
    mb_indexpath_t *p = (mb_indexpath_t *)P(self);
    if (!p || p->length == 0) return 0;
    void *o = ip_alloc(mb_foundation_nsindexpath_class(), p->indexes,
                       p->length - 1);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 ip_indexAtPosition(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_indexpath_t *p = (mb_indexpath_t *)P(self);
    uint64_t pos = (uint64_t)a2;
    if (!p || pos >= p->length || !p->indexes) return 0;
    return p->indexes[pos];
}
static u64 ip_length(ARGS6) {
    UNUSED6;
    mb_indexpath_t *p = (mb_indexpath_t *)P(self);
    return p ? p->length : 0;
}
static u64 ip_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_indexpath_t *a = (mb_indexpath_t *)P(self);
    mb_indexpath_t *b = (mb_indexpath_t *)P(a2);
    if (!a || !b) return 0;
    if (a->length != b->length) return 0;
    for (uint64_t i = 0; i < a->length; i++)
        if (a->indexes[i] != b->indexes[i]) return 0;
    return 1;
}
static u64 ip_description(ARGS6) {
    UNUSED6;
    return U(mb_nsstring_from_cstr("<NSIndexPath>"));
}

const mb_host_method_t *mb_nsindexpath_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"indexPathByAddingIndex:", "@24@0:8Q16", (void *)ip_byAddingIndex},
        {"indexPathByRemovingLastIndex", "@16@0:8",
         (void *)ip_byRemovingLastIndex},
        {"indexAtPosition:", "Q24@0:8Q16", (void *)ip_indexAtPosition},
        {"length", "Q16@0:8", (void *)ip_length},
        {"isEqual:", "c24@0:8@16", (void *)ip_isEqual},
        {"description", "@16@0:8", (void *)ip_description},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsindexpath_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"indexPathWithIndex:", "@24@0:8Q16", (void *)ip_class_withIndex},
        {"indexPathWithIndexes:length:", "@32@0:8^Q16Q24",
         (void *)ip_class_withIndexes},
        {NULL, NULL, NULL}
    };
    return m;
}
