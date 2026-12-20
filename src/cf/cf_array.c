/*
 * cf_array.c — CFArray implementation for MacBridge (agent D, T4).
 *
 * Linear storage; values are copied and retained/released through the supplied
 * callbacks (kCFTypeArrayCallBacks retains via CFRetain). Lookup is by index;
 * CFArrayCreate(NULL callbacks) stores raw pointers without ownership.
 */
#define _GNU_SOURCE
#define MB_CF_IMPL
#include "../mb_cf.h"

#include <stdlib.h>
#include <string.h>

CFArrayRef CFArrayCreate(CFAllocatorRef allocator, const void **values,
                         CFIndex numValues, const CFArrayCallBacks *callBacks) {
    if (numValues < 0) { mb_cf_set_error("CFArrayCreate: negative count"); return NULL; }
    if (numValues > 0 && !values) {
        mb_cf_set_error("CFArrayCreate: NULL values with non-zero count");
        return NULL;
    }
    struct __CFArray *a = (struct __CFArray *)mb_cf_alloc(MB_CF_KIND_ARRAY, sizeof(*a));
    if (!a) { mb_cf_set_error("out of memory"); return NULL; }
    a->count = numValues;
    if (callBacks) {
        a->callbacks = *callBacks;
        a->has_callbacks = 1;
    }
    if (numValues > 0) {
        a->values = (const void **)malloc((size_t)numValues * sizeof(void *));
        if (!a->values) {
            free(a);
            mb_cf_set_error("out of memory");
            return NULL;
        }
        for (CFIndex i = 0; i < numValues; i++) {
            const void *v = values[i];
            if (a->has_callbacks && a->callbacks.retain)
                v = a->callbacks.retain(allocator, v);
            a->values[i] = v;
        }
    }
    return a;
}

CFArrayRef CFArrayCreateCopy(CFAllocatorRef allocator, CFArrayRef theArray) {
    struct __CFArray *a = (struct __CFArray *)(uintptr_t)theArray;
    if (!a || CFGetTypeID(theArray) != CFArrayGetTypeID()) {
        mb_cf_set_error("CFArrayCreateCopy: not a CFArray");
        return NULL;
    }
    return CFArrayCreate(allocator, a->values, a->count,
                         a->has_callbacks ? &a->callbacks : NULL);
}

CFIndex CFArrayGetCount(CFArrayRef theArray) {
    struct __CFArray *a = (struct __CFArray *)(uintptr_t)theArray;
    if (!a || CFGetTypeID(theArray) != CFArrayGetTypeID()) return 0;
    return a->count;
}

const void *CFArrayGetValueAtIndex(CFArrayRef theArray, CFIndex idx) {
    struct __CFArray *a = (struct __CFArray *)(uintptr_t)theArray;
    if (!a || CFGetTypeID(theArray) != CFArrayGetTypeID()) return NULL;
    if (idx < 0 || idx >= a->count) return NULL;
    return a->values ? a->values[idx] : NULL;
}

CFTypeID CFArrayGetTypeID(void) { return MB_CF_KIND_ARRAY; }

void mb_cf_array_free(struct __CFArray *a) {
    if (!a) return;
    if (a->has_callbacks && a->callbacks.release && a->values) {
        for (CFIndex i = 0; i < a->count; i++)
            a->callbacks.release(NULL, a->values[i]);
    }
    free(a->values);
    free(a);
}
