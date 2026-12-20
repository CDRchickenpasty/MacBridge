/*
 * objc_arc.c — ARC entry points, weak references and autorelease pools.
 * Single-threaded fallback: no locks, pool stack is per-process.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

/* ------------------------------------------------------------- autorelease */

#define MB_POOL_MAX_OBJS 1024
#define MB_POOL_DEPTH 64
typedef struct {
    void *objs[MB_POOL_MAX_OBJS];
    int n;
} mb_pool_frame_t;
static mb_pool_frame_t g_pools[MB_POOL_DEPTH];
static int g_pool_depth;

void *objc_autoreleasePoolPush(void) {
    if (g_pool_depth >= MB_POOL_DEPTH) return NULL;
    g_pools[g_pool_depth].n = 0;
    void *token = &g_pools[g_pool_depth];
    g_pool_depth++;
    return token;
}

void objc_autoreleasePoolPop(void *pool) {
    if (!pool) return;
    int target = -1;
    for (int i = 0; i < MB_POOL_DEPTH; i++)
        if ((void *)&g_pools[i] == pool) { target = i; break; }
    if (target < 0 || target >= g_pool_depth) return;
    for (int d = g_pool_depth - 1; d >= target; d--) {
        mb_pool_frame_t *f = &g_pools[d];
        for (int i = f->n - 1; i >= 0; i--)
            mb_objc_release_internal(f->objs[i]);
        f->n = 0;
    }
    g_pool_depth = target;
}

void *objc_autorelease(void *obj) {
    if (!obj) return NULL;
    if (g_pool_depth > 0) {
        mb_pool_frame_t *f = &g_pools[g_pool_depth - 1];
        if (f->n < MB_POOL_MAX_OBJS)
            f->objs[f->n++] = obj;
    }
    return obj;
}

/* ------------------------------------------------------------- ARC entries */

void *objc_retain(void *obj) { return mb_objc_retain_internal(obj); }
void objc_release(void *obj) { mb_objc_release_internal(obj); }
void *objc_autoreleaseReturnValue(void *obj) { return objc_autorelease(obj); }
void *objc_retainAutoreleasedReturnValue(void *obj) { return objc_retain(obj); }
void *objc_retainAutorelease(void *obj) {
    objc_retain(obj);
    return objc_autorelease(obj);
}
void *objc_retainBlock(void *block) { return objc_retain(block); }
void *objc_unsafeClaimAutoreleasedReturnValue(void *obj) { return obj; }

void objc_storeStrong(void **location, void *obj) {
    if (!location) return;
    void *old = *location;
    if (old == obj) return;
    *location = obj;
    if (obj) objc_retain(obj);
    if (old) objc_release(old);
}

/* ------------------------------------------------------------------ weak */

typedef struct {
    void **location;
    void *obj;
} mb_weak_entry_t;
#define MB_WEAK_MAX 2048
static mb_weak_entry_t g_weaks[MB_WEAK_MAX];
static int g_nweaks;

static void mb_weak_remove_at(int i) {
    g_weaks[i] = g_weaks[g_nweaks - 1];
    g_nweaks--;
}

void mb_objc_weak_zero(const void *obj) {
    for (int i = 0; i < g_nweaks; ) {
        if (g_weaks[i].obj == obj) {
            if (g_weaks[i].location) *g_weaks[i].location = NULL;
            mb_weak_remove_at(i);
        } else {
            i++;
        }
    }
}

void objc_initWeak(void **location, void *obj) {
    if (!location) return;
    *location = NULL;
    if (!obj) return;
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            g_weaks[i].obj = obj;
            *location = obj;
            return;
        }
    }
    if (g_nweaks >= MB_WEAK_MAX) return;
    g_weaks[g_nweaks].location = location;
    g_weaks[g_nweaks].obj = obj;
    g_nweaks++;
    *location = obj;
}

void objc_destroyWeak(void **location) {
    if (!location) return;
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            mb_weak_remove_at(i);
            break;
        }
    }
    *location = NULL;
}

void *objc_loadWeakRetained(void **location) {
    if (!location || !*location) return NULL;
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            void *obj = g_weaks[i].obj;
            if (!obj) { *location = NULL; return NULL; }
            return objc_retain(obj);
        }
    }
    return objc_retain(*location);
}

void *objc_storeWeak(void **location, void *obj) {
    if (!location) return NULL;
    void *old = *location;
    if (!obj) {
        objc_destroyWeak(location);
        return old;
    }
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            g_weaks[i].obj = obj;
            *location = obj;
            return old;
        }
    }
    if (g_nweaks >= MB_WEAK_MAX) return old;
    g_weaks[g_nweaks].location = location;
    g_weaks[g_nweaks].obj = obj;
    g_nweaks++;
    *location = obj;
    return old;
}

/* ------------------------------------------------------------ host helpers */

void *mb_objc_host_call1(void *imp, void *self, void *sel, uint64_t a2) {
    uint64_t (*fn)(uint64_t, uint64_t, uint64_t);
    memcpy(&fn, &imp, sizeof(fn));
    return (void *)(uintptr_t)fn((uint64_t)(uintptr_t)self,
                                 (uint64_t)(uintptr_t)sel, a2);
}
uint64_t mb_objc_host_call_u64(void *imp, void *self, void *sel, uint64_t a2,
                               uint64_t a3, uint64_t a4) {
    uint64_t (*fn)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    memcpy(&fn, &imp, sizeof(fn));
    return fn((uint64_t)(uintptr_t)self, (uint64_t)(uintptr_t)sel, a2, a3, a4);
}
