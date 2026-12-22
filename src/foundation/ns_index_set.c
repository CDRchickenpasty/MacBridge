/*
 * ns_index_set.c — NSIndexSet (sorted non-overlapping index ranges) for
 * MacBridge (agent H, Wave 3).  Range pairs live in the guest arena;
 * keyed archiving is in ns_keyed_archiver.c / ns_keyed_unarchiver.c.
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

#define IX_MAX_RANGES (1u << 20)
#define IX_NOT_FOUND 0x7FFFFFFFFFFFFFFFULL

typedef struct {
    mb_class_t *isa;
    uint64_t count;
    uint64_t *ranges; /* count pairs of {location, length} in the guest arena */
} ix_obj_t;

static mb_class_t *g_ix_cls;

static mb_class_t *ix_cls(void) {
    if (!g_ix_cls) mb_h_io_register_index_set();
    return g_ix_cls;
}

int mb_h_io_is_indexset(void *obj) {
    if (!obj || !ix_cls()) return 0;
    return object_getClass(obj) == (void *)g_ix_cls ? 1 : 0;
}

int mb_h_io_indexset_ranges(void *obj, const uint64_t **ranges,
                            size_t *count) {
    if (!obj || !mb_h_io_is_indexset(obj)) return 0;
    ix_obj_t *ix = (ix_obj_t *)obj;
    if (ranges) *ranges = ix->ranges;
    if (count) *count = (size_t)ix->count;
    return 1;
}

static int ix_normalize(const uint64_t *in, size_t n, uint64_t *out,
                        size_t *out_n) {
    uint64_t *tmp = NULL;
    size_t m = 0;
    if (n) {
        tmp = (uint64_t *)malloc(n * 2 * sizeof(uint64_t));
        if (!tmp) return 0;
        for (size_t i = 0; i < n; i++) {
            uint64_t loc = in[i * 2], len = in[i * 2 + 1];
            if (len == 0) continue;
            if (loc > UINT64_MAX - len) { free(tmp); return 0; }
            tmp[m * 2] = loc;
            tmp[m * 2 + 1] = len;
            m++;
        }
        /* Sort by location (insertion sort; tests use few ranges). */
        for (size_t i = 1; i < m; i++) {
            uint64_t l0 = tmp[i * 2], n0 = tmp[i * 2 + 1];
            size_t j = i;
            while (j > 0 && tmp[(j - 1) * 2] > l0) {
                tmp[j * 2] = tmp[(j - 1) * 2];
                tmp[j * 2 + 1] = tmp[(j - 1) * 2 + 1];
                j--;
            }
            tmp[j * 2] = l0;
            tmp[j * 2 + 1] = n0;
        }
        size_t k = 0;
        for (size_t i = 0; i < m; i++) {
            uint64_t loc = tmp[i * 2], len = tmp[i * 2 + 1];
            if (k > 0) {
                uint64_t prev_loc = out[(k - 1) * 2];
                uint64_t prev_end = prev_loc + out[(k - 1) * 2 + 1];
                if (loc <= prev_end) {
                    uint64_t end = loc + len;
                    if (end > prev_end) out[(k - 1) * 2 + 1] = end - prev_loc;
                    continue;
                }
            }
            out[k * 2] = loc;
            out[k * 2 + 1] = len;
            k++;
        }
        free(tmp);
        *out_n = k;
        return 1;
    }
    *out_n = 0;
    return 1;
}

void *mb_h_io_indexset_new(const uint64_t *ranges, size_t count) {
    if (count > IX_MAX_RANGES) return NULL;
    mb_class_t *cls = ix_cls();
    if (!cls) return NULL;
    uint64_t *norm = NULL;
    size_t n = 0;
    if (count) {
        norm = (uint64_t *)calloc(count * 2, sizeof(uint64_t));
        if (!norm) return NULL;
        if (!ix_normalize(ranges, count, norm, &n)) {
            free(norm);
            return NULL;
        }
    }
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) { free(norm); return NULL; }
    ix_obj_t *ix = (ix_obj_t *)obj;
    ix->count = n;
    if (n) {
        uint64_t *g = (uint64_t *)mb_objc_guest_alloc(n * 2 * sizeof(uint64_t));
        if (!g) { objc_release(obj); free(norm); return NULL; }
        memcpy(g, norm, n * 2 * sizeof(uint64_t));
        ix->ranges = g;
    }
    free(norm);
    return objc_autorelease(obj);
}

static u64 ix_class_empty(ARGS6) {
    UNUSED6;
    return U(mb_h_io_indexset_new(NULL, 0));
}

static u64 ix_class_with_index(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    uint64_t r[2];
    r[0] = a2;
    r[1] = 1;
    return U(mb_h_io_indexset_new(r, 1));
}

static u64 ix_class_with_range(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (a3 == 0) return U(mb_h_io_indexset_new(NULL, 0));
    uint64_t r[2];
    r[0] = a2;
    r[1] = a3;
    return U(mb_h_io_indexset_new(r, 1));
}

static u64 ix_count(ARGS6) {
    UNUSED6;
    if (!mb_h_io_is_indexset(P(self))) return 0;
    ix_obj_t *ix = (ix_obj_t *)P(self);
    uint64_t total = 0;
    for (uint64_t i = 0; i < ix->count; i++) {
        uint64_t len = ix->ranges[i * 2 + 1];
        if (total > UINT64_MAX - len) return UINT64_MAX;
        total += len;
    }
    return total;
}

static u64 ix_contains_index(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!mb_h_io_is_indexset(P(self))) return 0;
    ix_obj_t *ix = (ix_obj_t *)P(self);
    uint64_t idx = a2;
    for (uint64_t i = 0; i < ix->count; i++) {
        uint64_t loc = ix->ranges[i * 2];
        uint64_t len = ix->ranges[i * 2 + 1];
        if (idx >= loc && idx - loc < len) return 1;
        if (loc > idx) break;
    }
    return 0;
}

static u64 ix_first_index(ARGS6) {
    UNUSED6;
    if (!mb_h_io_is_indexset(P(self))) return IX_NOT_FOUND;
    ix_obj_t *ix = (ix_obj_t *)P(self);
    if (ix->count == 0) return IX_NOT_FOUND;
    return ix->ranges[0];
}

static u64 ix_last_index(ARGS6) {
    UNUSED6;
    if (!mb_h_io_is_indexset(P(self))) return IX_NOT_FOUND;
    ix_obj_t *ix = (ix_obj_t *)P(self);
    if (ix->count == 0) return IX_NOT_FOUND;
    uint64_t loc = ix->ranges[(ix->count - 1) * 2];
    uint64_t len = ix->ranges[(ix->count - 1) * 2 + 1];
    return loc + len - 1;
}

static u64 ix_is_equal(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other || !mb_h_io_is_indexset(other)) return 0;
    ix_obj_t *a = (ix_obj_t *)P(self), *b = (ix_obj_t *)other;
    if (a->count != b->count) return 0;
    for (uint64_t i = 0; i < a->count; i++) {
        if (a->ranges[i * 2] != b->ranges[i * 2] ||
            a->ranges[i * 2 + 1] != b->ranges[i * 2 + 1])
            return 0;
    }
    return 1;
}

static const mb_host_method_t *indexset_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"count", "Q16@0:8", (void *)ix_count},
        {"containsIndex:", "c24@0:8Q16", (void *)ix_contains_index},
        {"firstIndex", "Q16@0:8", (void *)ix_first_index},
        {"lastIndex", "Q16@0:8", (void *)ix_last_index},
        {"isEqualToIndexSet:", "c24@0:8@16", (void *)ix_is_equal},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *indexset_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"indexSet", "@16@0:8", (void *)ix_class_empty},
        {"indexSetWithIndex:", "@24@0:8Q16", (void *)ix_class_with_index},
        {"indexSetWithIndexesInRange:", "@40@0:8QQ16",
         (void *)ix_class_with_range},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_index_set(void) {
    if (g_ix_cls) return g_ix_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_ix_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSIndexSet", (void *)super, 24, indexset_instance_methods(),
        indexset_class_methods());
    return g_ix_cls;
}

void *NSIndexSet_class(void) {
    return (void *)mb_h_io_register_index_set();
}
