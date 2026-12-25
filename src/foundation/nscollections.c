/*
 * nscollections.c — NSArray / NSMutableArray and NSDictionary /
 * NSMutableDictionary.  Layouts match clang's constant collection metadata:
 *   array:      { isa; uint64_t count; id *items; }
 *   dictionary: { isa; uint64_t hashOptions; uint64_t count;
 *                 id *keys; id *objects; }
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
} mb_array_t;

typedef struct {
    mb_class_t *isa;
    uint64_t hashOptions;
    uint64_t count;
    void **keys;
    void **objects;
} mb_dict_t;

/* ------------------------------------------------------------------ NSArray */

static mb_class_t *coll_class_from_self(u64 self, mb_class_t *fallback) {
    mb_class_t *c = (mb_class_t *)P(self);
    if (c && c->isa && mb_objc_is_meta_class(c->isa)) {
        /* class-cluster factories return the concrete __NSCF class */
        if (c == mb_foundation_nsarray_class())
            return mb_foundation_nscfarray_class();
        if (c == mb_foundation_nsdictionary_class())
            return mb_foundation_nscfdictionary_class();
        return c;
    }
    return fallback;
}

static void *array_alloc_class(mb_class_t *cls, const void **items,
                               uint64_t count) {
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_array_t *a = (mb_array_t *)obj;
    a->count = count;
    if (count) {
        a->items = (void **)calloc((size_t)count, sizeof(void *));
        if (!a->items) { objc_release(obj); return NULL; }
        for (uint64_t i = 0; i < count; i++) {
            a->items[i] = items ? (void *)items[i] : NULL;
            if (a->items[i]) objc_retain(a->items[i]);
        }
    }
    return obj;
}

void mb_nsarray_cleanup(void *obj) {
    if (!obj) return;
    mb_class_t *const_cls = mb_foundation_class_named("NSConstantArray");
    mb_class_t *cls = *(mb_class_t **)obj;
    if (cls == const_cls) return;
    mb_array_t *a = (mb_array_t *)obj;
    if (a->items) {
        for (uint64_t i = 0; i < a->count; i++)
            if (a->items[i]) mb_objc_release_internal(a->items[i]);
        free(a->items);
        a->items = NULL;
    }
    a->count = 0;
}

static u64 na_count(ARGS6) { UNUSED6; return ((mb_array_t *)P(self))->count; }
static u64 na_objectAtIndex(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_array_t *a = (mb_array_t *)P(self);
    uint64_t idx = a2;
    if (!a || idx >= a->count || !a->items) return 0;
    return U(a->items[idx]);
}
static u64 na_containsObject(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_array_t *a = (mb_array_t *)P(self);
    if (!a) return 0;
    for (uint64_t i = 0; i < a->count; i++)
        if (mb_objc_eq(a->items[i], P(a2))) return 1;
    return 0;
}
static u64 na_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other || !mb_nsarray_is_obj(other)) return 0;
    mb_array_t *a = (mb_array_t *)P(self), *b = (mb_array_t *)other;
    if (a->count != b->count) return 0;
    for (uint64_t i = 0; i < a->count; i++)
        if (!mb_objc_eq(a->items[i], b->items[i])) return 0;
    return 1;
}
static u64 na_description(ARGS6) {
    UNUSED6;
    return U(mb_nsstring_from_cstr("<NSArray>"));
}

static u64 nma_addObject(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_array_t *a = (mb_array_t *)P(self);
    void *obj = P(a2);
    if (!a || !obj) return 0;
    void *kvo_old = mb_objc_kvo_collection_will_change(P(self));
    void **n = (void **)realloc(a->items, (size_t)(a->count + 1) * sizeof(void *));
    if (!n) return 0;
    a->items = n;
    a->items[a->count] = obj;
    objc_retain(obj);
    a->count++;
    mb_objc_kvo_collection_did_change(P(self), kvo_old);
    return 0;
}
static u64 nma_removeLastObject(ARGS6) {
    UNUSED6;
    mb_array_t *a = (mb_array_t *)P(self);
    if (!a || a->count == 0) return 0;
    void *kvo_old = mb_objc_kvo_collection_will_change(P(self));
    void *last = a->items[a->count - 1];
    a->count--;
    if (last) objc_release(last);
    mb_objc_kvo_collection_did_change(P(self), kvo_old);
    return 0;
}

static u64 na_class_array(ARGS6) {
    UNUSED6;
    mb_class_t *cls = coll_class_from_self(self, mb_foundation_nsarray_class());
    void *o = array_alloc_class(cls, NULL, 0);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 na_class_arrayWithObject(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    const void *one = (const void *)P(a2);
    mb_class_t *cls = coll_class_from_self(self, mb_foundation_nsarray_class());
    void *o = array_alloc_class(cls, &one, 1);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 na_class_arrayWithObjects(ARGS6) {
    (void)sel;
    const void *vals[4];
    uint64_t n = 0;
    uint64_t raw[4] = {a2, a3, a4, a5};
    for (int i = 0; i < 4; i++) {
        if (!raw[i]) break;
        vals[n++] = (const void *)P(raw[i]);
    }
    mb_class_t *cls = coll_class_from_self(self, mb_foundation_nsarray_class());
    void *o = array_alloc_class(cls, vals, n);
    return U(o ? objc_autorelease(o) : NULL);
}
/* +arrayWithObjects:count: — used by clang's @[ ... ] literal expansion. */
static u64 na_class_arrayWithObjectsCount(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    const void **items = (const void **)P(a2);
    uint64_t count = (uint64_t)a3;
    if (!items || count > 4096) return 0;
    mb_class_t *cls = coll_class_from_self(self, mb_foundation_nsarray_class());
    void *o = array_alloc_class(cls, items, count);
    return U(o ? objc_autorelease(o) : NULL);
}

const mb_host_method_t *mb_nsarray_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"count", "Q16@0:8", (void *)na_count},
        {"objectAtIndex:", "@24@0:8Q16", (void *)na_objectAtIndex},
        {"containsObject:", "c24@0:8@16", (void *)na_containsObject},
        {"isEqual:", "c24@0:8@16", (void *)na_isEqual},
        {"description", "@16@0:8", (void *)na_description},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsarray_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"array", "@16@0:8", (void *)na_class_array},
        {"arrayWithObject:", "@24@0:8@16", (void *)na_class_arrayWithObject},
        {"arrayWithObjects:", "@24@0:8@16", (void *)na_class_arrayWithObjects},
        {"arrayWithObjects:count:", "@32@0:8^@16Q24",
         (void *)na_class_arrayWithObjectsCount},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsmutablearray_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"addObject:", "v24@0:8@16", (void *)nma_addObject},
        {"removeLastObject", "v16@0:8", (void *)nma_removeLastObject},
        {NULL, NULL, NULL}
    };
    return m;
}

/* ------------------------------------------------------------- NSDictionary */

static void *dict_alloc_class(mb_class_t *cls, const void **keys,
                              const void **vals, uint64_t count) {
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_dict_t *d = (mb_dict_t *)obj;
    d->count = count;
    if (count) {
        d->keys = (void **)calloc((size_t)count, sizeof(void *));
        d->objects = (void **)calloc((size_t)count, sizeof(void *));
        if (!d->keys || !d->objects) {
            free(d->keys); free(d->objects);
            d->keys = d->objects = NULL;
            objc_release(obj);
            return NULL;
        }
        for (uint64_t i = 0; i < count; i++) {
            d->keys[i] = keys ? (void *)keys[i] : NULL;
            d->objects[i] = vals ? (void *)vals[i] : NULL;
            if (d->keys[i]) objc_retain(d->keys[i]);
            if (d->objects[i]) objc_retain(d->objects[i]);
        }
    }
    return obj;
}

void mb_nsdictionary_cleanup(void *obj) {
    if (!obj) return;
    mb_class_t *const_cls = mb_foundation_class_named("NSConstantDictionary");
    mb_class_t *cls = *(mb_class_t **)obj;
    if (cls == const_cls) return;
    mb_dict_t *d = (mb_dict_t *)obj;
    for (uint64_t i = 0; i < d->count; i++) {
        if (d->keys && d->keys[i]) mb_objc_release_internal(d->keys[i]);
        if (d->objects && d->objects[i]) mb_objc_release_internal(d->objects[i]);
    }
    free(d->keys); free(d->objects);
    d->keys = d->objects = NULL;
    d->count = 0;
}

static u64 nd_count(ARGS6) { UNUSED6; return ((mb_dict_t *)P(self))->count; }
static u64 nd_objectForKey(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_dict_t *d = (mb_dict_t *)P(self);
    if (!d || !a2) return 0;
    for (uint64_t i = 0; i < d->count; i++)
        if (mb_objc_eq(d->keys[i], P(a2))) return U(d->objects[i]);
    return 0;
}
static u64 nd_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other || !mb_nsdictionary_is_obj(other)) return 0;
    mb_dict_t *a = (mb_dict_t *)P(self), *b = (mb_dict_t *)other;
    if (a->count != b->count) return 0;
    for (uint64_t i = 0; i < b->count; i++) {
        void *v = NULL;
        for (uint64_t j = 0; j < a->count; j++)
            if (mb_objc_eq(a->keys[j], b->keys[i])) { v = a->objects[j]; break; }
        if (!v || !mb_objc_eq(v, b->objects[i])) return 0;
    }
    return 1;
}
static u64 nd_description(ARGS6) {
    UNUSED6;
    return U(mb_nsstring_from_cstr("<NSDictionary>"));
}

static u64 nmd_setObjectForKey(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_dict_t *d = (mb_dict_t *)P(self);
    void *obj = P(a2), *key = P(a3);
    if (!d || !key) return 0;
    for (uint64_t i = 0; i < d->count; i++) {
        if (mb_objc_eq(d->keys[i], key)) {
            if (d->objects[i] != obj) {
                if (obj) objc_retain(obj);
                if (d->objects[i]) objc_release(d->objects[i]);
                d->objects[i] = obj;
            }
            return 0;
        }
    }
    if (!obj) return 0;
    /* A new key changes count: wrap the append in collection KVO. */
    void *kvo_old = mb_objc_kvo_collection_will_change(P(self));
    void **nk = (void **)realloc(d->keys, (size_t)(d->count + 1) * sizeof(void *));
    if (!nk) return 0;
    d->keys = nk;
    void **no = (void **)realloc(d->objects, (size_t)(d->count + 1) * sizeof(void *));
    if (!no) return 0;
    d->objects = no;
    d->keys[d->count] = key;
    d->objects[d->count] = obj;
    objc_retain(key);
    objc_retain(obj);
    d->count++;
    mb_objc_kvo_collection_did_change(P(self), kvo_old);
    return 0;
}
static u64 nmd_removeObjectForKey(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_dict_t *d = (mb_dict_t *)P(self);
    if (!d || !a2) return 0;
    for (uint64_t i = 0; i < d->count; i++) {
        if (mb_objc_eq(d->keys[i], P(a2))) {
            void *kvo_old = mb_objc_kvo_collection_will_change(P(self));
            void *k = d->keys[i], *o = d->objects[i];
            d->count--;
            if (i < d->count) {
                d->keys[i] = d->keys[d->count];
                d->objects[i] = d->objects[d->count];
            }
            if (k) objc_release(k);
            if (o) objc_release(o);
            mb_objc_kvo_collection_did_change(P(self), kvo_old);
            return 0;
        }
    }
    return 0;
}

static u64 nd_class_dictionary(ARGS6) {
    UNUSED6;
    mb_class_t *cls = coll_class_from_self(self, mb_foundation_nsdictionary_class());
    void *o = dict_alloc_class(cls, NULL, NULL, 0);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nd_class_dictionaryWithObjectsAndKeys(ARGS6) {
    (void)sel;
    const void *keys[2], *vals[2];
    uint64_t n = 0;
    uint64_t raw[4] = {a2, a3, a4, a5};
    for (int i = 0; i + 1 < 4; i += 2) {
        if (!raw[i] || !raw[i + 1]) break;
        vals[n] = (const void *)P(raw[i]);
        keys[n] = (const void *)P(raw[i + 1]);
        n++;
    }
    mb_class_t *cls = coll_class_from_self(self, mb_foundation_nsdictionary_class());
    void *o = dict_alloc_class(cls, keys, vals, n);
    return U(o ? objc_autorelease(o) : NULL);
}
/* +dictionaryWithObjects:forKeys:count: — used by clang's @{ ... } literal. */
static u64 nd_class_dictWithObjectsForKeysCount(ARGS6) {
    (void)sel; (void)a5;
    const void **objs = (const void **)P(a2);
    const void **keys = (const void **)P(a3);
    uint64_t count = (uint64_t)a4;
    if (!objs || !keys || count > 4096) return 0;
    mb_class_t *cls = coll_class_from_self(self, mb_foundation_nsdictionary_class());
    void *o = dict_alloc_class(cls, keys, objs, count);
    return U(o ? objc_autorelease(o) : NULL);
}

const mb_host_method_t *mb_nsdictionary_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"count", "Q16@0:8", (void *)nd_count},
        {"objectForKey:", "@24@0:8@16", (void *)nd_objectForKey},
        {"isEqual:", "c24@0:8@16", (void *)nd_isEqual},
        {"description", "@16@0:8", (void *)nd_description},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsdictionary_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"dictionary", "@16@0:8", (void *)nd_class_dictionary},
        {"dictionaryWithObjectsAndKeys:", "@24@0:8@16",
         (void *)nd_class_dictionaryWithObjectsAndKeys},
        {"dictionaryWithObjects:forKeys:count:", "@40@0:8^@16^@24Q32",
         (void *)nd_class_dictWithObjectsForKeysCount},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsmutabledictionary_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"setObject:forKey:", "v32@0:8@16@24", (void *)nmd_setObjectForKey},
        {"removeObjectForKey:", "v24@0:8@16", (void *)nmd_removeObjectForKey},
        {NULL, NULL, NULL}
    };
    return m;
}
