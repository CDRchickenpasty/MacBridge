/*
 * objc_arc.c — ARC entry points, weak references and autorelease pools.
 * The pool stack, weak table and refcount table are serialised through
 * mb_objc_lock() (an mb_pthread_mutex_t when src/mb_thread.h is present,
 * a no-op in the single-threaded fallback build).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

/* ------------------------------------------------------------- autorelease */

/* ARC return-value handshake: objc_autoreleaseReturnValue defers the
 * autorelease of a +1 return value in a thread-local slot; the caller's
 * objc_retainAutoreleasedReturnValue (or unsafeClaim) claims that +1
 * without a retain.  An unclaimed slot is flushed to the current pool on
 * the next handshake or pool pop, so the retain balance is unchanged when
 * a caller does not claim. */
#if defined(__GNUC__) || defined(__clang__)
static __thread void *g_arc_retval;
#else
static void *g_arc_retval;
#endif
static void mb_arc_flush_pending(void);

#define MB_POOL_MAX_OBJS 1024
#define MB_POOL_DEPTH 64
typedef struct {
    void *objs[MB_POOL_MAX_OBJS];
    int n;
} mb_pool_frame_t;
static mb_pool_frame_t g_pools[MB_POOL_DEPTH];
static int g_pool_depth;

void *objc_autoreleasePoolPush(void) {
    mb_objc_lock();
    if (g_pool_depth >= MB_POOL_DEPTH) { mb_objc_unlock(); return NULL; }
    g_pools[g_pool_depth].n = 0;
    void *token = &g_pools[g_pool_depth];
    g_pool_depth++;
    mb_objc_unlock();
    return token;
}

void objc_autoreleasePoolPop(void *pool) {
    if (!pool) return;
    mb_arc_flush_pending();
    for (;;) {
        void *objs[MB_POOL_MAX_OBJS];
        int n = 0, done = 0;
        mb_objc_lock();
        int target = -1;
        for (int i = 0; i < MB_POOL_DEPTH; i++)
            if ((void *)&g_pools[i] == pool) { target = i; break; }
        if (target < 0 || target >= g_pool_depth) {
            mb_objc_unlock();
            return;
        }
        int d = g_pool_depth - 1;
        mb_pool_frame_t *f = &g_pools[d];
        n = f->n;
        if (n > MB_POOL_MAX_OBJS) n = MB_POOL_MAX_OBJS;
        for (int i = 0; i < n; i++) objs[i] = f->objs[i];
        f->n = 0;
        g_pool_depth = d;
        done = (d == target);
        mb_objc_unlock();
        for (int i = n - 1; i >= 0; i--)
            if (objs[i]) mb_objc_release_internal(objs[i]);
        if (done) return;
    }
}

void *objc_autorelease(void *obj) {
    if (!obj) return NULL;
    mb_objc_lock();
    if (g_pool_depth > 0) {
        mb_pool_frame_t *f = &g_pools[g_pool_depth - 1];
        if (f->n < MB_POOL_MAX_OBJS)
            f->objs[f->n++] = obj;
    }
    mb_objc_unlock();
    return obj;
}

/* ------------------------------------------------------------- ARC entries */

static void mb_arc_flush_pending(void) {
    if (g_arc_retval) {
        void *v = g_arc_retval;
        g_arc_retval = NULL;
        objc_autorelease(v);
    }
}

void *objc_retain(void *obj) { return mb_objc_retain_internal(obj); }
void objc_release(void *obj) { mb_objc_release_internal(obj); }
void *objc_autoreleaseReturnValue(void *obj) {
    if (!obj) return NULL;
    mb_arc_flush_pending();
    g_arc_retval = obj;
    return obj;
}
void *objc_retainAutoreleasedReturnValue(void *obj) {
    if (!obj) return NULL;
    if (g_arc_retval == obj) {
        g_arc_retval = NULL;
        return obj;     /* claim the callee's +1 without retaining */
    }
    mb_arc_flush_pending();
    return objc_retain(obj);
}
void *objc_retainAutorelease(void *obj) {
    objc_retain(obj);
    return objc_autorelease(obj);
}
void *objc_retainBlock(void *block) { return mb_blocks_retain(block); }
void *objc_unsafeClaimAutoreleasedReturnValue(void *obj) {
    if (!obj) return NULL;
    if (g_arc_retval == obj) {
        g_arc_retval = NULL;
        return obj;
    }
    mb_arc_flush_pending();
    return obj;
}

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
    mb_objc_lock();
    for (int i = 0; i < g_nweaks; ) {
        if (g_weaks[i].obj == obj) {
            if (g_weaks[i].location) *g_weaks[i].location = NULL;
            mb_weak_remove_at(i);
        } else {
            i++;
        }
    }
    mb_objc_unlock();
}

void objc_initWeak(void **location, void *obj) {
    if (!location) return;
    mb_objc_lock();
    *location = NULL;
    if (!obj) { mb_objc_unlock(); return; }
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            g_weaks[i].obj = obj;
            *location = obj;
            mb_objc_unlock();
            return;
        }
    }
    if (g_nweaks < MB_WEAK_MAX) {
        g_weaks[g_nweaks].location = location;
        g_weaks[g_nweaks].obj = obj;
        g_nweaks++;
        *location = obj;
    }
    mb_objc_unlock();
}

void objc_destroyWeak(void **location) {
    if (!location) return;
    mb_objc_lock();
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            mb_weak_remove_at(i);
            break;
        }
    }
    *location = NULL;
    mb_objc_unlock();
}

void *objc_loadWeakRetained(void **location) {
    if (!location) return NULL;
    void *retained = NULL;
    mb_objc_lock();
    void *obj = NULL;
    int found = 0;
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            found = 1;
            obj = g_weaks[i].obj;
            break;
        }
    }
    if (!found) obj = *location;
    if (obj) {
        /* Retain while holding the runtime lock so a concurrent last
         * release (which zeroes weak slots) cannot free it first. */
        retained = mb_objc_retain_locked(obj);
        if (!retained) *location = NULL;
    }
    mb_objc_unlock();
    return retained;
}

void *objc_storeWeak(void **location, void *obj) {
    if (!location) return NULL;
    void *old = NULL;
    mb_objc_lock();
    old = *location;
    if (!obj) {
        for (int i = 0; i < g_nweaks; i++) {
            if (g_weaks[i].location == location) {
                mb_weak_remove_at(i);
                break;
            }
        }
        *location = NULL;
        mb_objc_unlock();
        return old;
    }
    for (int i = 0; i < g_nweaks; i++) {
        if (g_weaks[i].location == location) {
            g_weaks[i].obj = obj;
            *location = obj;
            mb_objc_unlock();
            return old;
        }
    }
    if (g_nweaks < MB_WEAK_MAX) {
        g_weaks[g_nweaks].location = location;
        g_weaks[g_nweaks].obj = obj;
        g_nweaks++;
        *location = obj;
    }
    mb_objc_unlock();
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
