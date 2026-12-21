/*
 * ns_operation_queue.c — minimal NSOperation / NSOperationQueue Objective-C
 * classes for MacBridge (agent E, DE-E5).
 *
 * Scope: +[NSOperation blockOperationWithBlock:], -[NSOperationQueue
 * addOperationWithBlock:], addOperation:, waitUntilAllOperationsAreFinished,
 * maxConcurrentOperationCount, suspend, resume, +mainQueue, operationCount.
 * Operations run on an internal dispatch queue (serial for an effective
 * concurrency of 1, concurrent otherwise).  Subclassing NSOperation (-main /
 * -start), dependencies and KVO are documented gaps.
 *
 * Classes are registered through D's mb_objc_class_bridge.h when present and
 * otherwise through agent C's host-class runtime API in objc_internal.h.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>

#include "../mb_dispatch.h"

#if defined(__has_include)
#  if __has_include("../objc_internal.h")
#    include "../objc_internal.h"
#  endif
#  if __has_include("../mb_objc_class_bridge.h")
#    include "../mb_objc_class_bridge.h"
#    define MB_NSOP_USE_BRIDGE 1
#  elif __has_include("../objc_internal.h")
#    define MB_NSOP_USE_INTERNAL 1
#  endif
#  if __has_include("../mb_blocks.h")
#    include "../mb_blocks.h"
#    define MB_NSOP_HAVE_BLOCKS 1
#  endif
#endif

#if defined(MB_NSOP_USE_BRIDGE) || defined(MB_NSOP_USE_INTERNAL)

/* The branch tree's Makefile compiles this foundation wildcard before the
 * registration script adds src/libdispatch/dispatch.c.  Keep the libdispatch
 * references weak so an unregistered PR build links; the registration turns
 * them into strong definitions for the real run. */
#if defined(__GNUC__) || defined(__clang__)
#pragma weak mb_dispatch_queue_create_internal
#pragma weak mb_dispatch_get_main_queue
#pragma weak mb_dispatch_suspend
#pragma weak mb_dispatch_resume
#pragma weak mb_dispatch_submit_guest
#pragma weak mb_dispatch_test_note_nsop_completed
#pragma weak mb_dispatch_test_note_nsopqueue
#endif

typedef unsigned long long u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static void *g_nsobject_cls;
static void *g_nsoperation_cls;
static void *g_nsoperationqueue_cls;
static int g_nsop_inited;
static int g_nsop_main_queue_obj; /* not used; keeps the singleton probe */
static void *g_main_queue_obj;

/* --------------------------------------------------------- operation table */

typedef struct mb_nsop_entry {
    void *obj;
    void *block;
    int own_block;
    int finished;
    struct mb_nsopq *queue;
    struct mb_nsop_entry *next;
} mb_nsop_entry;

typedef struct mb_nsopq {
    void *obj;
    uint64_t dq;
    int max_value;
    int effective_max;
    int suspended;
    long opcount;
    int is_main;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    struct mb_nsopq *next;
} mb_nsopq;

static pthread_mutex_t g_nsop_lock = PTHREAD_MUTEX_INITIALIZER;
static mb_nsop_entry *g_nsop_entries;
static mb_nsopq *g_nsop_queues;

static void *nsop_copy_block(void *block) {
    if (!block) return NULL;
#ifdef MB_NSOP_HAVE_BLOCKS
    return _Block_copy(block);
#else
    return block;
#endif
}

static int nsop_block_owned(void *block) {
#ifdef MB_NSOP_HAVE_BLOCKS
    return block != NULL;
#else
    (void)block;
    return 0;
#endif
}

static void nsop_release_block(void *block) {
#ifdef MB_NSOP_HAVE_BLOCKS
    if (block) _Block_release(block);
#else
    (void)block;
#endif
}

static uint64_t nsop_block_invoke(void *block) {
    void *invoke = NULL;
    if (!block) return 0;
    memcpy(&invoke, (const unsigned char *)block + 16, sizeof(invoke));
    return U(invoke);
}

static mb_nsop_entry *nsop_entry_locked(void *obj) {
    for (mb_nsop_entry *e = g_nsop_entries; e; e = e->next)
        if (e->obj == obj) return e;
    return NULL;
}

static mb_nsop_entry *nsop_entry_new_locked(void *obj) {
    mb_nsop_entry *e = (mb_nsop_entry *)calloc(1, sizeof(*e));
    if (!e) return NULL;
    e->obj = obj;
    e->next = g_nsop_entries;
    g_nsop_entries = e;
    return e;
}

static void nsop_entry_remove_locked(void *obj) {
    mb_nsop_entry **pp = &g_nsop_entries;
    while (*pp) {
        if ((*pp)->obj == obj) {
            mb_nsop_entry *e = *pp;
            *pp = e->next;
            e->next = NULL;
            if (e->own_block && e->block) nsop_release_block(e->block);
            free(e);
            return;
        }
        pp = &(*pp)->next;
    }
}

static mb_nsopq *nsopq_find_locked(void *obj) {
    for (mb_nsopq *q = g_nsop_queues; q; q = q->next)
        if (q->obj == obj) return q;
    return NULL;
}

static uint64_t nsopq_make_dq(int effective_max, int suspended) {
    if (!mb_dispatch_queue_create_internal) return 0;
    uint64_t dq = mb_dispatch_queue_create_internal(effective_max);
    if (dq && suspended > 0 && mb_dispatch_suspend)
        for (int i = 0; i < suspended; i++) (void)mb_dispatch_suspend(dq);
    return dq;
}

static mb_nsopq *nsopq_for_obj(void *obj, int create) {
    if (!obj) return NULL;
    pthread_mutex_lock(&g_nsop_lock);
    mb_nsopq *q = nsopq_find_locked(obj);
    if (q) { pthread_mutex_unlock(&g_nsop_lock); return q; }
    if (!create) { pthread_mutex_unlock(&g_nsop_lock); return NULL; }
    q = (mb_nsopq *)calloc(1, sizeof(*q));
    if (!q) { pthread_mutex_unlock(&g_nsop_lock); return NULL; }
    q->obj = obj;
    q->max_value = 1;
    q->effective_max = 1;
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->cond, NULL);
    q->dq = nsopq_make_dq(q->effective_max, 0);
    if (!q->dq) {
        free(q);
        pthread_mutex_unlock(&g_nsop_lock);
        return NULL;
    }
    q->next = g_nsop_queues;
    g_nsop_queues = q;
    if (mb_dispatch_test_note_nsopqueue) mb_dispatch_test_note_nsopqueue();
    pthread_mutex_unlock(&g_nsop_lock);
    return q;
}

static void nsopq_op_done(void *ctx) {
    void *op = ctx;
    mb_nsopq *q = NULL;
    pthread_mutex_lock(&g_nsop_lock);
    mb_nsop_entry *e = nsop_entry_locked(op);
    if (e) {
        e->finished = 1;
        q = e->queue;
    }
    pthread_mutex_unlock(&g_nsop_lock);
    pthread_mutex_lock(&g_nsop_lock);
    nsop_entry_remove_locked(op);
    pthread_mutex_unlock(&g_nsop_lock);
    if (q) {
        pthread_mutex_lock(&q->lock);
        if (q->opcount > 0) q->opcount--;
        pthread_cond_broadcast(&q->cond);
        pthread_mutex_unlock(&q->lock);
    }
    if (mb_dispatch_test_note_nsop_completed)
        mb_dispatch_test_note_nsop_completed();
    objc_release(op);
}

/* Add op to q and submit its stored block (if any) to q's dispatch queue.
 * Takes a queue retain on op for the submission.  Returns 1 on success. */
static int nsopq_add(void *qobj, void *op) {
    if (!qobj || !op) return 0;
    mb_nsopq *q = nsopq_for_obj(qobj, 1);
    if (!q) return 0;
    uint64_t invoke = 0;
    uint64_t block_ptr = 0;
    pthread_mutex_lock(&g_nsop_lock);
    mb_nsop_entry *e = nsop_entry_locked(op);
    if (!e) e = nsop_entry_new_locked(op);
    if (!e) { pthread_mutex_unlock(&g_nsop_lock); return 0; }
    e->queue = q;
    if (e->block) {
        block_ptr = U(e->block);
        invoke = nsop_block_invoke(e->block);
    }
    pthread_mutex_unlock(&g_nsop_lock);

    pthread_mutex_lock(&q->lock);
    q->opcount++;
    pthread_mutex_unlock(&q->lock);
    objc_retain(op);
    if (!mb_dispatch_submit_guest ||
        !mb_dispatch_submit_guest(q->dq, invoke, block_ptr, 0,
                                  nsopq_op_done, op)) {
        pthread_mutex_lock(&q->lock);
        if (q->opcount > 0) q->opcount--;
        pthread_cond_broadcast(&q->cond);
        pthread_mutex_unlock(&q->lock);
        objc_release(op);
        return 0;
    }
    return 1;
}

/* -------------------------------------------------------- NSOperation API */

static u64 nso_blockOperationWithBlock(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    if (!a2) return 0;
    void *op = objc_alloc(g_nsoperation_cls);
    if (!op) return 0;
    pthread_mutex_lock(&g_nsop_lock);
    mb_nsop_entry *e = nsop_entry_new_locked(op);
    if (e) {
        e->block = nsop_copy_block(P(a2));
        e->own_block = nsop_block_owned(e->block);
    }
    pthread_mutex_unlock(&g_nsop_lock);
    if (!e) { objc_release(op); return 0; }
    return U(op);
}

/* --------------------------------------------------- NSOperationQueue API */

static u64 nsoq_addOperationWithBlock(ARGS6) {
    (void)a3; (void)a4; (void)a5;
    if (!self || !a2) return 0;
    void *op = objc_alloc(g_nsoperation_cls);
    if (!op) return 0;
    pthread_mutex_lock(&g_nsop_lock);
    mb_nsop_entry *e = nsop_entry_new_locked(op);
    if (e) {
        e->block = nsop_copy_block(P(a2));
        e->own_block = nsop_block_owned(e->block);
    }
    pthread_mutex_unlock(&g_nsop_lock);
    if (!e) { objc_release(op); return 0; }
    if (!nsopq_add(P(self), op)) {
        objc_release(op);
        return 0;
    }
    /* Drop the creation reference; the queue holds its own retain until the
     * operation completes. */
    objc_release(op);
    (void)sel;
    return 0;
}

static u64 nsoq_addOperation(ARGS6) {
    UNUSED6;
    if (!self || !a2) return 0;
    (void)nsopq_add(P(self), P(a2));
    return 0;
}

static u64 nsoq_waitUntilAllOperationsAreFinished(ARGS6) {
    UNUSED6;
    mb_nsopq *q = nsopq_for_obj(P(self), 0);
    if (!q) return 0;
    pthread_mutex_lock(&q->lock);
    while (q->opcount > 0) pthread_cond_wait(&q->cond, &q->lock);
    pthread_mutex_unlock(&q->lock);
    return 0;
}

static u64 nsoq_maxConcurrentOperationCount(ARGS6) {
    UNUSED6;
    mb_nsopq *q = nsopq_for_obj(P(self), 0);
    return q ? (u64)(long long)q->max_value : (u64)(long long)-1;
}

static u64 nsoq_setMaxConcurrentOperationCount(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!self) return 0;
    mb_nsopq *q = nsopq_for_obj(P(self), 1);
    if (!q) return 0;
    int v = (int)a2;
    int eff = v >= 1 ? v : 4;
    pthread_mutex_lock(&q->lock);
    q->max_value = v;
    int old_eff = q->effective_max;
    uint64_t old_dq = q->dq;
    int susp = q->suspended;
    pthread_mutex_unlock(&q->lock);
    if (eff != old_eff) {
        uint64_t ndq = nsopq_make_dq(eff, susp);
        if (ndq) {
            pthread_mutex_lock(&q->lock);
            q->effective_max = eff;
            q->dq = ndq;
            pthread_mutex_unlock(&q->lock);
            (void)old_dq;
        }
    }
    return 0;
}

static u64 nsoq_suspend(ARGS6) {
    UNUSED6;
    mb_nsopq *q = nsopq_for_obj(P(self), 1);
    if (!q) return 0;
    pthread_mutex_lock(&q->lock);
    q->suspended++;
    uint64_t dq = q->dq;
    pthread_mutex_unlock(&q->lock);
    if (mb_dispatch_suspend) (void)mb_dispatch_suspend(dq);
    return 0;
}

static u64 nsoq_resume(ARGS6) {
    UNUSED6;
    mb_nsopq *q = nsopq_for_obj(P(self), 1);
    if (!q) return 0;
    int do_resume = 0;
    uint64_t dq = 0;
    pthread_mutex_lock(&q->lock);
    if (q->suspended > 0) {
        q->suspended--;
        dq = q->dq;
        do_resume = 1;
    }
    pthread_mutex_unlock(&q->lock);
    if (do_resume && mb_dispatch_resume) (void)mb_dispatch_resume(dq);
    return 0;
}

static u64 nsoq_operationCount(ARGS6) {
    UNUSED6;
    mb_nsopq *q = nsopq_for_obj(P(self), 0);
    if (!q) return 0;
    pthread_mutex_lock(&q->lock);
    long n = q->opcount;
    pthread_mutex_unlock(&q->lock);
    return (u64)n;
}

static u64 nsoq_mainQueue(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    pthread_mutex_lock(&g_nsop_lock);
    if (g_main_queue_obj) {
        void *obj = g_main_queue_obj;
        pthread_mutex_unlock(&g_nsop_lock);
        return U(obj);
    }
    void *obj = objc_alloc(g_nsoperationqueue_cls);
    if (!obj) { pthread_mutex_unlock(&g_nsop_lock); return 0; }
    mb_nsopq *q = (mb_nsopq *)calloc(1, sizeof(*q));
    if (!q) {
        pthread_mutex_unlock(&g_nsop_lock);
        objc_release(obj);
        return 0;
    }
    q->obj = obj;
    q->max_value = 1;
    q->effective_max = 1;
    q->is_main = 1;
    if (mb_dispatch_get_main_queue) q->dq = mb_dispatch_get_main_queue();
    if (!q->dq) {
        free(q);
        pthread_mutex_unlock(&g_nsop_lock);
        objc_release(obj);
        return 0;
    }
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->cond, NULL);
    q->next = g_nsop_queues;
    g_nsop_queues = q;
    g_main_queue_obj = obj;
    objc_retain(obj); /* singleton stays alive */
    if (mb_dispatch_test_note_nsopqueue) mb_dispatch_test_note_nsopqueue();
    pthread_mutex_unlock(&g_nsop_lock);
    (void)g_nsop_main_queue_obj;
    return U(obj);
}

/* --------------------------------------------------------- class setup */

static const mb_host_method_t *nsoperation_instance_methods(void) {
    static const mb_host_method_t m[] = { {NULL, NULL, NULL} };
    return m;
}

static const mb_host_method_t *nsoperation_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"blockOperationWithBlock:", "@24@0:8@?16",
         (void *)nso_blockOperationWithBlock},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *nsoperationqueue_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"addOperationWithBlock:", "v24@0:8@?16",
         (void *)nsoq_addOperationWithBlock},
        {"addOperation:", "v24@0:8@16", (void *)nsoq_addOperation},
        {"waitUntilAllOperationsAreFinished", "v16@0:8",
         (void *)nsoq_waitUntilAllOperationsAreFinished},
        {"maxConcurrentOperationCount", "q16@0:8",
         (void *)nsoq_maxConcurrentOperationCount},
        {"setMaxConcurrentOperationCount:", "v24@0:8q16",
         (void *)nsoq_setMaxConcurrentOperationCount},
        {"suspend", "v16@0:8", (void *)nsoq_suspend},
        {"resume", "v16@0:8", (void *)nsoq_resume},
        {"operationCount", "Q16@0:8", (void *)nsoq_operationCount},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *nsoperationqueue_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"mainQueue", "@16@0:8", (void *)nsoq_mainQueue},
        {NULL, NULL, NULL}
    };
    return m;
}

#ifdef MB_NSOP_USE_BRIDGE
static void *nsop_make_class(const char *name, size_t extra) {
    void *c = mb_objc_class_bridge_create_class(name, "NSObject", extra);
    return c;
}

static void nsop_add_methods(void *cls, const mb_host_method_t *m, int meta) {
    for (; m && m->name; m++)
        (void)mb_objc_class_bridge_add_method(cls, m->name, m->types, m->imp,
                                               meta);
}
#else
static void *nsop_make_class(const char *name, size_t extra) {
    mb_class_t *super = mb_foundation_nsobject_class();
    uint32_t start = super && mb_objc_class_ro(super)
                         ? mb_objc_class_ro(super)->instanceSize : 8;
    uint32_t size = (uint32_t)(start + (extra ? extra : 8));
    return mb_objc_host_class_create(name, super, size, NULL);
}

static void nsop_add_methods(void *cls, const mb_host_method_t *m, int meta) {
    mb_objc_host_add_methods((mb_class_t *)cls, meta, m);
}
#endif

static void nsop_init_classes(void) {
    if (g_nsop_inited) return;
    g_nsop_inited = 1;
#ifdef MB_NSOP_USE_BRIDGE
    /* Bridge create resolves NSObject through the runtime; make sure the
     * foundation classes are registered first. */
    (void)mb_objc_class_bridge_class_named("NSObject");
#else
    mb_objc_runtime_init();
    g_nsobject_cls = mb_foundation_nsobject_class();
#endif
#ifdef MB_NSOP_USE_BRIDGE
    g_nsoperation_cls = nsop_make_class("NSOperation", 8);
    g_nsoperationqueue_cls = nsop_make_class("NSOperationQueue", 8);
#else
    g_nsoperation_cls = nsop_make_class("NSOperation", 8);
    g_nsoperationqueue_cls = nsop_make_class("NSOperationQueue", 8);
#endif
    if (g_nsoperation_cls) {
        nsop_add_methods(g_nsoperation_cls, nsoperation_instance_methods(), 0);
        nsop_add_methods(g_nsoperation_cls, nsoperation_class_methods(), 1);
    }
    if (g_nsoperationqueue_cls) {
        nsop_add_methods(g_nsoperationqueue_cls,
                         nsoperationqueue_instance_methods(), 0);
        nsop_add_methods(g_nsoperationqueue_cls,
                         nsoperationqueue_class_methods(), 1);
    }
}

void *mb_dispatch_nsoperation_lookup(const char *name) {
    if (!name) return NULL;
    static const char class_prefix[] = "_OBJC_CLASS_$_";
    static const char meta_prefix[] = "_OBJC_METACLASS_$_";
    int meta = 0;
    const char *cn = NULL;
    if (strncmp(name, class_prefix, sizeof(class_prefix) - 1) == 0)
        cn = name + sizeof(class_prefix) - 1;
    else if (strncmp(name, meta_prefix, sizeof(meta_prefix) - 1) == 0) {
        cn = name + sizeof(meta_prefix) - 1;
        meta = 1;
    } else {
        return NULL;
    }
    if (strcmp(cn, "NSOperation") != 0 &&
        strcmp(cn, "NSOperationQueue") != 0)
        return NULL;
    nsop_init_classes();
    void *cls = NULL;
    if (strcmp(cn, "NSOperation") == 0) cls = g_nsoperation_cls;
    else cls = g_nsoperationqueue_cls;
    if (!cls) return NULL;
    if (!meta) return cls;
#ifdef MB_NSOP_USE_BRIDGE
    return ((mb_class_t *)cls)->isa;
#else
    return ((mb_class_t *)cls)->isa;
#endif
}

#endif /* MB_NSOP_USE_BRIDGE || MB_NSOP_USE_INTERNAL */
