/*
 * cf_dictionary.c — CFDictionary implementation for MacBridge (agent D, T4).
 *
 * Linear storage preserving insertion order; keys/values are retained and
 * released through the supplied callbacks (kCFType callbacks use CFEqual and
 * CFHash for key comparison; NULL callbacks mean pointer identity).
 */
#define _GNU_SOURCE
#define MB_CF_IMPL
#include "../mb_cf.h"

#include <stdlib.h>

static int key_equal(const struct __CFDictionary *d, const void *a, const void *b) {
    if (d->has_key_callbacks && d->key_callbacks.equal)
        return d->key_callbacks.equal(a, b) ? 1 : 0;
    return a == b;
}

static Boolean value_equal(const struct __CFDictionary *d, const void *a, const void *b) {
    if (d->has_value_callbacks && d->value_callbacks.equal)
        return d->value_callbacks.equal(a, b);
    return a == b;
}

CFDictionaryRef CFDictionaryCreate(CFAllocatorRef allocator, const void **keys,
                                    const void **values, CFIndex numValues,
                                    const CFDictionaryKeyCallBacks *keyCallBacks,
                                    const CFDictionaryValueCallBacks *valueCallBacks) {
    if (numValues < 0) {
        mb_cf_set_error("CFDictionaryCreate: negative count");
        return NULL;
    }
    if (numValues > 0 && (!keys || !values)) {
        mb_cf_set_error("CFDictionaryCreate: NULL keys/values");
        return NULL;
    }
    struct __CFDictionary *d =
        (struct __CFDictionary *)mb_cf_alloc(MB_CF_KIND_DICTIONARY, sizeof(*d));
    if (!d) { mb_cf_set_error("out of memory"); return NULL; }
    d->count = numValues;
    if (keyCallBacks) {
        d->key_callbacks = *keyCallBacks;
        d->has_key_callbacks = 1;
    }
    if (valueCallBacks) {
        d->value_callbacks = *valueCallBacks;
        d->has_value_callbacks = 1;
    }
    if (numValues > 0) {
        d->keys = (void **)malloc((size_t)numValues * sizeof(void *));
        d->values = (void **)malloc((size_t)numValues * sizeof(void *));
        if (!d->keys || !d->values) {
            free(d->keys);
            free(d->values);
            free(d);
            mb_cf_set_error("out of memory");
            return NULL;
        }
        for (CFIndex i = 0; i < numValues; i++) {
            const void *k = keys[i], *v = values[i];
            if (d->has_key_callbacks && d->key_callbacks.retain)
                k = d->key_callbacks.retain(allocator, k);
            if (d->has_value_callbacks && d->value_callbacks.retain)
                v = d->value_callbacks.retain(allocator, v);
            d->keys[i] = (void *)(uintptr_t)k;
            d->values[i] = (void *)(uintptr_t)v;
        }
    }
    return d;
}

CFDictionaryRef CFDictionaryCreateCopy(CFAllocatorRef allocator,
                                        CFDictionaryRef theDict) {
    struct __CFDictionary *d = (struct __CFDictionary *)(uintptr_t)theDict;
    if (!d || CFGetTypeID(theDict) != CFDictionaryGetTypeID()) {
        mb_cf_set_error("CFDictionaryCreateCopy: not a CFDictionary");
        return NULL;
    }
    return CFDictionaryCreate(allocator, (const void **)d->keys,
                              (const void **)d->values, d->count,
                              d->has_key_callbacks ? &d->key_callbacks : NULL,
                              d->has_value_callbacks ? &d->value_callbacks : NULL);
}

CFIndex CFDictionaryGetCount(CFDictionaryRef theDict) {
    struct __CFDictionary *d = (struct __CFDictionary *)(uintptr_t)theDict;
    if (!d || CFGetTypeID(theDict) != CFDictionaryGetTypeID()) return 0;
    return d->count;
}

Boolean CFDictionaryGetValueIfPresent(CFDictionaryRef theDict, const void *key,
                                      const void **value) {
    struct __CFDictionary *d = (struct __CFDictionary *)(uintptr_t)theDict;
    if (!d || CFGetTypeID(theDict) != CFDictionaryGetTypeID()) return 0;
    for (CFIndex i = 0; i < d->count; i++) {
        if (key_equal(d, key, d->keys[i])) {
            if (value) *value = d->values[i];
            return 1;
        }
    }
    return 0;
}

const void *CFDictionaryGetValue(CFDictionaryRef theDict, const void *key) {
    const void *value = NULL;
    if (!CFDictionaryGetValueIfPresent(theDict, key, &value)) return NULL;
    return value;
}

Boolean CFDictionaryContainsKey(CFDictionaryRef theDict, const void *key) {
    struct __CFDictionary *d = (struct __CFDictionary *)(uintptr_t)theDict;
    if (!d || CFGetTypeID(theDict) != CFDictionaryGetTypeID()) return 0;
    for (CFIndex i = 0; i < d->count; i++)
        if (key_equal(d, key, d->keys[i])) return 1;
    return 0;
}

CFTypeID CFDictionaryGetTypeID(void) { return MB_CF_KIND_DICTIONARY; }

void mb_cf_dictionary_free(struct __CFDictionary *d) {
    if (!d) return;
    for (CFIndex i = 0; i < d->count; i++) {
        if (d->has_key_callbacks && d->key_callbacks.release)
            d->key_callbacks.release(NULL, d->keys[i]);
        if (d->has_value_callbacks && d->value_callbacks.release)
            d->value_callbacks.release(NULL, d->values[i]);
    }
    free(d->keys);
    free(d->values);
    free(d);
}

/* value_equal is used by CFEqual in cf_string.c through the dictionary
 * representation above; keeping the helper static avoids exporting it. */
int mb_cf_dictionary_value_equal(const struct __CFDictionary *d,
                                 const void *a, const void *b) {
    return value_equal(d, a, b) ? 1 : 0;
}
