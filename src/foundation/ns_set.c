/*
 * ns_set.c — NSSet / NSMutableSet and NSOrderedSet (agent C, Wave 4,
 * DC4.4).
 *
 * Both are linear item arrays { isa; uint64_t count; void **items; } —
 * the same prefix layout as NSArray, so the array fast-enumeration batch
 * helper (objc_fastenum.c) is registered on them too: `for (id x in set)`
 * iterates the members in insertion order.  Sets keep their elements
 * unique and unordered (insertion order is the storage order, which
 * Apple does not promise); isEqual: compares membership.  NSOrderedSet
 * keeps insertion order and compares order-sensitively; its array
 * method returns an NSArray copy.  Elements are retained and released on
 * removal/cleanup.  Documented gaps: no hashing (linear search), no
 * NSMutableOrderedSet, no set operators (union/intersection), no
 * description formatting of contents.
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
    uint64_t count;
    void **items;
} mb_set_t;

static mb_class_t *set_class_from_self(u64 self, mb_class_t *mutable_cls,
                                        mb_class_t *immutable_cls) {
    mb_class_t *c = (mb_class_t *)P(self);
    if (c && c->isa && mb_objc_is_meta_class(c->isa)) {
        if (mutable_cls && c == mutable_cls) return c;
    }
    return immutable_cls;
}

/* Append obj if not already present (mb_objc_eq); retains obj. */
static int set_insert_unique(mb_set_t *s, void *obj) {
    if (!s || !obj) return 0;
    for (uint64_t i = 0; i < s->count; i++)
        if (mb_objc_eq(s->items[i], obj)) return 1;
    void **n = (void **)realloc(s->items, (size_t)(s->count + 1) * sizeof(void *));
    if (!n) return 0;
    s->items = n;
    s->items[s->count] = obj;
    objc_retain(obj);
    s->count++;
    return 1;
}

static void *set_alloc(mb_class_t *cls, const void **items, uint64_t count,
                       int unique) {
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_set_t *s = (mb_set_t *)obj;
    if (items && count) {
        for (uint64_t i = 0; i < count; i++) {
            if (!items[i]) continue;
            if (!unique) {
                void **n = (void **)realloc(s->items,
                                            (size_t)(s->count + 1) * sizeof(void *));
                if (!n) { objc_release(obj); return NULL; }
                s->items = n;
                s->items[s->count] = (void *)items[i];
                objc_retain(s->items[s->count]);
                s->count++;
            } else if (!set_insert_unique(s, (void *)items[i])) {
                objc_release(obj);
                return NULL;
            }
        }
    }
    return obj;
}

void mb_nsset_cleanup(void *obj) {
    if (!obj) return;
    mb_set_t *s = (mb_set_t *)obj;
    if (s->items) {
        for (uint64_t i = 0; i < s->count; i++)
            if (s->items[i]) objc_release(s->items[i]);
        free(s->items);
        s->items = NULL;
    }
    s->count = 0;
}

/* ------------------------------------------------------------------ NSSet */

static u64 ns_count(ARGS6) { UNUSED6; return ((mb_set_t *)P(self))->count; }
static u64 ns_containsObject(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_set_t *s = (mb_set_t *)P(self);
    if (!s || !a2) return 0;
    for (uint64_t i = 0; i < s->count; i++)
        if (mb_objc_eq(s->items[i], P(a2))) return 1;
    return 0;
}
static u64 ns_anyObject(ARGS6) {
    UNUSED6;
    mb_set_t *s = (mb_set_t *)P(self);
    return s && s->count > 0 ? U(s->items[0]) : 0;
}
static u64 ns_allObjects(ARGS6) {
    UNUSED6;
    mb_set_t *s = (mb_set_t *)P(self);
    if (!s) return 0;
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (!mb_objc_send_result((void *)mb_foundation_nsarray_class(),
                             sel_registerName("arrayWithObjects:count:"),
                             U(s->items ? (void *)s->items : NULL), s->count,
                             0, 0, &r) || !r.ok)
        return 0;
    return r.x0;
}
static u64 ns_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *other = P(a2);
    mb_set_t *a = (mb_set_t *)P(self);
    if (!a || !other) return 0;
    mb_set_t *b = (mb_set_t *)other;
    /* membership equality (sets have no order): every element of other
     * is in self and the counts match */
    if (a->count != b->count) return 0;
    for (uint64_t i = 0; i < b->count; i++) {
        int found = 0;
        for (uint64_t j = 0; j < a->count; j++)
            if (mb_objc_eq(a->items[j], b->items[i])) { found = 1; break; }
        if (!found) return 0;
    }
    return 1;
}
static u64 ns_description(ARGS6) {
    UNUSED6;
    return U(mb_nsstring_from_cstr("<NSSet>"));
}

static u64 ns_class_set(ARGS6) {
    UNUSED6;
    mb_class_t *cls = set_class_from_self(self,
                                           mb_foundation_nsmutableset_class(),
                                           mb_foundation_nsset_class());
    void *o = set_alloc(cls, NULL, 0, 1);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 ns_class_setWithObject(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    const void *one = P(a2);
    if (!one) return 0;
    mb_class_t *cls = set_class_from_self(self,
                                           mb_foundation_nsmutableset_class(),
                                           mb_foundation_nsset_class());
    void *o = set_alloc(cls, &one, 1, 1);
    return U(o ? objc_autorelease(o) : NULL);
}
/* Collect the variadic object arguments of +setWithObjects: /
 * +orderedSetWithObjects: (up to max).  The named `first` argument arrives
 * in a2; Apple's ARM64 variadic ABI passes the remaining arguments on the
 * guest stack at the caller's SP (8-byte slots), which the dispatch stub
 * publishes through mb_objc_vararg_stack().  Without a captured SP the
 * fallback reads a3..a5. */
static uint64_t set_collect_varargs(uint64_t first, uint64_t a3, uint64_t a4,
                                    uint64_t a5, const void **vals,
                                    uint64_t max) {
    uint64_t n = 0;
    if (!first || !vals || max == 0) return 0;
    vals[n++] = P(first);
    uint64_t sp = mb_objc_vararg_stack();
    if (sp) {
        const uint64_t *slots = (const uint64_t *)(uintptr_t)sp;
        for (uint64_t i = 0; n < max; i++) {
            uint64_t v = slots[i];
            if (!v) break;
            vals[n++] = P(v);
        }
        return n;
    }
    uint64_t raw[3] = { a3, a4, a5 };
    for (int i = 0; i < 3 && n < max; i++) {
        if (!raw[i]) break;
        vals[n++] = P(raw[i]);
    }
    return n;
}

static u64 ns_class_setWithObjects(ARGS6) {
    (void)sel;
    const void *vals[4];
    uint64_t n = set_collect_varargs(a2, a3, a4, a5, vals, 4);
    mb_class_t *cls = set_class_from_self(self,
                                           mb_foundation_nsmutableset_class(),
                                           mb_foundation_nsset_class());
    void *o = set_alloc(cls, vals, n, 1);
    return U(o ? objc_autorelease(o) : NULL);
}

const mb_host_method_t *mb_nsset_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"count", "Q16@0:8", (void *)ns_count},
        {"containsObject:", "c24@0:8@16", (void *)ns_containsObject},
        {"anyObject", "@16@0:8", (void *)ns_anyObject},
        {"allObjects", "@16@0:8", (void *)ns_allObjects},
        {"isEqual:", "c24@0:8@16", (void *)ns_isEqual},
        {"description", "@16@0:8", (void *)ns_description},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsset_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"set", "@16@0:8", (void *)ns_class_set},
        {"setWithObject:", "@24@0:8@16", (void *)ns_class_setWithObject},
        {"setWithObjects:", "@24@0:8@16", (void *)ns_class_setWithObjects},
        {NULL, NULL, NULL}
    };
    return m;
}

/* ------------------------------------------------------------ NSMutableSet */

static u64 nms_addObject(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_set_t *s = (mb_set_t *)P(self);
    if (!s || !a2) return 0;
    (void)set_insert_unique(s, P(a2));
    return 0;
}
static u64 nms_removeObject(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_set_t *s = (mb_set_t *)P(self);
    if (!s || !a2) return 0;
    for (uint64_t i = 0; i < s->count; i++) {
        if (mb_objc_eq(s->items[i], P(a2))) {
            void *old = s->items[i];
            s->count--;
            if (i < s->count) s->items[i] = s->items[s->count];
            if (old) objc_release(old);
            return 0;
        }
    }
    return 0;
}
static u64 nms_removeAllObjects(ARGS6) {
    UNUSED6;
    mb_set_t *s = (mb_set_t *)P(self);
    if (!s) return 0;
    while (s->count > 0) {
        s->count--;
        if (s->items[s->count]) objc_release(s->items[s->count]);
    }
    return 0;
}

const mb_host_method_t *mb_nsmutableset_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"addObject:", "v24@0:8@16", (void *)nms_addObject},
        {"removeObject:", "v24@0:8@16", (void *)nms_removeObject},
        {"removeAllObjects", "v16@0:8", (void *)nms_removeAllObjects},
        {NULL, NULL, NULL}
    };
    return m;
}

/* --------------------------------------------------------------- NSOrderedSet */

static u64 nos_class_orderedSetWithObjects(ARGS6) {
    (void)sel;
    const void *vals[4];
    uint64_t n = set_collect_varargs(a2, a3, a4, a5, vals, 4);
    mb_class_t *cls = mb_foundation_nsorderedset_class();
    if (!cls) return 0;
    void *o = set_alloc(cls, vals, n, 1);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nos_objectAtIndex(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_set_t *s = (mb_set_t *)P(self);
    uint64_t idx = (uint64_t)a2;
    if (!s || idx >= s->count || !s->items) return 0;
    return U(s->items[idx]);
}
static u64 nos_indexOfObject(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_set_t *s = (mb_set_t *)P(self);
    if (!s || !a2) return (u64)-1;
    for (uint64_t i = 0; i < s->count; i++)
        if (mb_objc_eq(s->items[i], P(a2))) return i;
    return (u64)-1;
}
static u64 nos_firstObject(ARGS6) {
    UNUSED6;
    mb_set_t *s = (mb_set_t *)P(self);
    return s && s->count > 0 ? U(s->items[0]) : 0;
}
static u64 nos_lastObject(ARGS6) {
    UNUSED6;
    mb_set_t *s = (mb_set_t *)P(self);
    return s && s->count > 0 ? U(s->items[s->count - 1]) : 0;
}
static u64 nos_array(ARGS6) {
    UNUSED6;
    mb_set_t *s = (mb_set_t *)P(self);
    if (!s) return 0;
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (!mb_objc_send_result((void *)mb_foundation_nsarray_class(),
                             sel_registerName("arrayWithObjects:count:"),
                             U(s->items ? (void *)s->items : NULL), s->count,
                             0, 0, &r) || !r.ok)
        return 0;
    return r.x0;
}
static u64 nos_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *other = P(a2);
    mb_set_t *a = (mb_set_t *)P(self);
    if (!a || !other) return 0;
    mb_set_t *b = (mb_set_t *)other;
    if (a->count != b->count) return 0;
    for (uint64_t i = 0; i < a->count; i++)
        if (!mb_objc_eq(a->items[i], b->items[i])) return 0;
    return 1;
}

const mb_host_method_t *mb_nsorderedset_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"count", "Q16@0:8", (void *)ns_count},
        {"objectAtIndex:", "@24@0:8Q16", (void *)nos_objectAtIndex},
        {"indexOfObject:", "Q24@0:8@16", (void *)nos_indexOfObject},
        {"containsObject:", "c24@0:8@16", (void *)ns_containsObject},
        {"firstObject", "@16@0:8", (void *)nos_firstObject},
        {"lastObject", "@16@0:8", (void *)nos_lastObject},
        {"array", "@16@0:8", (void *)nos_array},
        {"isEqual:", "c24@0:8@16", (void *)nos_isEqual},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsorderedset_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"orderedSetWithObjects:", "@24@0:8@16",
         (void *)nos_class_orderedSetWithObjects},
        {NULL, NULL, NULL}
    };
    return m;
}
