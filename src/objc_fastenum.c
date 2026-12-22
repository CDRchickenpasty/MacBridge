/*
 * objc_fastenum.c — NSFastEnumeration for NSArray and NSDictionary
 * (agent C, Wave 3, DC3.5 a).
 *
 * Clang's for-in lowering calls
 *   - (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
 *                                     objects:(id *)buffer
 *                                       count:(NSUInteger)len;
 * and reads itemsPtr[i] and *mutationsPtr directly from guest memory, so
 * every batch is copied into the guest bump arena and mutationsPtr points
 * at a guest-arena zero word.  NSArray enumerates elements, NSDictionary
 * enumerates keys.  Mutation during enumeration is not detected and
 * objc_enumerationMutation is a no-op (documented gaps); the caller's
 * buffer is not used.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_fastenum.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5

typedef struct {
    mb_class_t *isa;
    uint64_t count;
    void **items;
} mb_fe_array_t;

typedef struct {
    mb_class_t *isa;
    uint64_t hashOptions;
    uint64_t count;
    void **keys;
    void **objects;
} mb_fe_dict_t;

static unsigned long *g_mut_word;

static unsigned long *mb_fe_mutations_word(void) {
    if (!g_mut_word)
        g_mut_word = (unsigned long *)mb_objc_guest_alloc(sizeof(unsigned long));
    if (g_mut_word) *g_mut_word = 0;
    return g_mut_word;
}

static u64 mb_fe_array_batch(ARGS6) {
    (void)sel; (void)a3; (void)a4;
    mb_nsfastenum_state_t *st =
        (mb_nsfastenum_state_t *)(uintptr_t)a2;
    mb_fe_array_t *a = (mb_fe_array_t *)(uintptr_t)self;
    if (!st || !a) return 0;
    uint64_t start = (uint64_t)st->state;
    if (start >= a->count || !a->items) {
        st->state = 0;
        st->itemsPtr = NULL;
        st->mutationsPtr = mb_fe_mutations_word();
        return 0;
    }
    uint64_t n = a->count - start;
    if (n > 16) n = 16;
    void **slot = (void **)mb_objc_guest_alloc((size_t)n * sizeof(void *));
    if (!slot) return 0;
    for (uint64_t i = 0; i < n; i++)
        slot[i] = a->items[start + i];
    st->state = start + n;
    st->itemsPtr = slot;
    st->mutationsPtr = mb_fe_mutations_word();
    return (u64)n;
}

static u64 mb_fe_dict_batch(ARGS6) {
    (void)sel; (void)a3; (void)a4;
    mb_nsfastenum_state_t *st =
        (mb_nsfastenum_state_t *)(uintptr_t)a2;
    mb_fe_dict_t *d = (mb_fe_dict_t *)(uintptr_t)self;
    if (!st || !d) return 0;
    uint64_t start = (uint64_t)st->state;
    if (start >= d->count || !d->keys) {
        st->state = 0;
        st->itemsPtr = NULL;
        st->mutationsPtr = mb_fe_mutations_word();
        return 0;
    }
    uint64_t n = d->count - start;
    if (n > 16) n = 16;
    void **slot = (void **)mb_objc_guest_alloc((size_t)n * sizeof(void *));
    if (!slot) return 0;
    for (uint64_t i = 0; i < n; i++)
        slot[i] = d->keys[start + i];
    st->state = start + n;
    st->itemsPtr = slot;
    st->mutationsPtr = mb_fe_mutations_word();
    return (u64)n;
}

const mb_host_method_t *mb_objc_fastenum_array_methods(void) {
    static const mb_host_method_t m[] = {
        {"countByEnumeratingWithState:objects:count:",
         "Q40@0:8^v16^@24Q32", (void *)mb_fe_array_batch},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_objc_fastenum_dict_methods(void) {
    static const mb_host_method_t m[] = {
        {"countByEnumeratingWithState:objects:count:",
         "Q40@0:8^v16^@24Q32", (void *)mb_fe_dict_batch},
        {NULL, NULL, NULL}
    };
    return m;
}

void objc_enumerationMutation(void *obj) { (void)obj; }
