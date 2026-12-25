/*
 * ns_notification_center.c — NSNotification, NSNotificationCenter and
 * NSNotificationQueue (agent C, Wave 3).
 *
 * NSNotification: name/object/userInfo object; the name and userInfo are
 * retained and released by the object cleanup hook, the object is
 * unretained (Apple semantics).
 *
 * NSNotificationCenter: addObserver:selector:name:object: (the observer is
 * not retained; the selector is called with the notification on the
 * posting thread), addObserverForName:object:queue:usingBlock: (returns a
 * retained observer token; the block is copied with _Block_copy and
 * released when the token is removed), removeObserver:,
 * removeObserver:name:object:, postNotificationName:object:,
 * postNotificationName:object:userInfo: and postNotification:.  nil name
 * or object in an observation matches all names / objects.
 *
 * NSNotificationQueue (Wave 4 DC4.6): +defaultQueue; a pending list per
 * queue object (PostASAP / PostWhenIdle) with coalescing by name
 * (coalesceMask 1) or name+object (coalesceMask 2);
 * dequeueNotificationsMatching:coalesceMask: removes pending entries;
 * PostNow (and the legacy style 0 the Wave 3 test passes) posts
 * synchronously.  With E's dispatch present the pending flush is scheduled
 * on the main queue through a synthetic guest trampoline (the test drives
 * mb_dispatch_main_queue_pump); without it the pending entries flush
 * synchronously (documented fallback).
 *
 * Documented gaps: forModes: is accepted and ignored (no run-loop modes);
 * observers/tokens that are never removed keep their block alive; the
 * notification's object is not retained.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../objc_internal.h"

/* E's dispatch is optional: the queue flush and the queue parameter of
 * addObserverForName:object:queue:usingBlock: are scheduled through it
 * when the header is present; without it delivery stays synchronous
 * (documented fallback). */
#if defined(__has_include)
#  if __has_include("../mb_dispatch.h")
#    define MB_NC_HAVE_DISPATCH 1
#    include "../mb_dispatch.h"
#  endif
#endif

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5

typedef struct {
    mb_class_t *isa;
    void *name;      /* NSString * (retained) */
    void *object;    /* id (unretained) */
    void *userInfo;  /* id (retained) */
} mb_notif_layout_t;

typedef struct {
    void *observer;  /* selector observer or block token (unretained here) */
    void *sel;       /* SEL for selector observers */
    char *name;      /* strdup or NULL (nil matches all) */
    void *object;    /* unretained or NULL */
    int is_block;
    void *block;     /* retained heap block for block observers */
    void *token;     /* retained token object for block observers */
    void *queue;     /* dispatch queue handle (block observers), 0 = sync */
} mb_nc_entry_t;

#define MB_NC_MAX 256
static mb_nc_entry_t g_nc[MB_NC_MAX];
static int g_nnc;

static mb_class_t *g_notif_cls, *g_center_cls, *g_queue_cls;
static void *g_default_center, *g_default_queue;

static const char *mb_nc_nsstr(void *obj) {
    if (!obj) return NULL;
    if (mb_nsstring_is_obj(obj)) return mb_nsstring_cstr(obj, NULL);
    return (const char *)obj;
}

/* ------------------------------------------------------------ NSNotification */

void mb_notification_cleanup(void *obj) {
    if (!obj || !mb_objc_is_notification_object(obj)) return;
    mb_notif_layout_t *n = (mb_notif_layout_t *)obj;
    void *name = n->name, *ui = n->userInfo;
    n->name = NULL;
    n->userInfo = NULL;
    if (name) objc_release(name);
    if (ui) objc_release(ui);
}

int mb_objc_is_notification_object(void *obj) {
    if (!obj) return 0;
    mb_class_t *want = mb_foundation_nsnotification_class();
    if (!want) return 0;
    mb_class_t *c = *(mb_class_t **)obj;
    for (int i = 0; c && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}

static void *mb_nc_notification(void *name_obj, void *object, void *userInfo) {
    if (!g_notif_cls) return NULL;
    void *obj = mb_objc_alloc_raw(g_notif_cls, 0);
    if (!obj) return NULL;
    mb_notif_layout_t *n = (mb_notif_layout_t *)obj;
    n->name = name_obj ? objc_retain(name_obj) : NULL;
    n->object = object;
    n->userInfo = userInfo ? objc_retain(userInfo) : NULL;
    return obj;
}

static u64 nt_name(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_notif_layout_t *n = (mb_notif_layout_t *)P(self);
    return n ? U(n->name) : 0;
}
static u64 nt_object(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_notif_layout_t *n = (mb_notif_layout_t *)P(self);
    return n ? U(n->object) : 0;
}
static u64 nt_userInfo(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_notif_layout_t *n = (mb_notif_layout_t *)P(self);
    return n ? U(n->userInfo) : 0;
}
static u64 nt_initWithName(ARGS6) {
    (void)sel; (void)a5;
    if (!self) return 0;
    mb_notif_layout_t *n = (mb_notif_layout_t *)P(self);
    n->name = a2 ? objc_retain(P(a2)) : NULL;
    n->object = P(a3);
    n->userInfo = a4 ? objc_retain(P(a4)) : NULL;
    return self;
}
static u64 nt_class_withName(ARGS6) {
    (void)self; (void)sel; (void)a4; (void)a5;
    void *o = mb_nc_notification(P(a2), P(a3), NULL);
    return U(o ? objc_autorelease(o) : NULL);
}
static u64 nt_class_withNameUserInfo(ARGS6) {
    (void)self; (void)sel; (void)a5;
    void *o = mb_nc_notification(P(a2), P(a3), P(a4));
    return U(o ? objc_autorelease(o) : NULL);
}

static const mb_host_method_t *notification_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"name", "@16@0:8", (void *)nt_name},
        {"object", "@16@0:8", (void *)nt_object},
        {"userInfo", "@16@0:8", (void *)nt_userInfo},
        {"initWithName:object:userInfo:", "@40@0:8@16@24@32",
         (void *)nt_initWithName},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *notification_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"notificationWithName:object:", "@32@0:8@16@24",
         (void *)nt_class_withName},
        {"notificationWithName:object:userInfo:", "@40@0:8@16@24@32",
         (void *)nt_class_withNameUserInfo},
        {NULL, NULL, NULL}
    };
    return m;
}

/* -------------------------------------------------------- deliver / post */

typedef struct {
    void *observer;
    void *sel;
    int is_block;
    void *block;
    void *queue;
} mb_nc_deliv_t;

/* Block deliveries scheduled on a dispatch queue (DC4.6): the pending
 * items are drained by mb_nc_dispatch_pending, which the dispatch job
 * reaches through a synthetic guest trampoline (mb_objc_host_trampoline). */
typedef struct {
    void *block;
    void *notif;
    void *queue;
} mb_nc_async_t;
static mb_nc_async_t g_nc_async[64];
static int g_nc_nasync;

static void mb_nc_dispatch_pending(void *ctx) {
#if defined(MB_NC_HAVE_DISPATCH)
    void *queue = ctx;
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "nqdbg pending enter queue=%p n=%d\n", queue,
                g_nc_nasync);
    for (;;) {
        mb_nc_async_t item;
        int found = 0;
        mb_objc_lock();
        for (int i = 0; i < g_nc_nasync; i++) {
            if (g_nc_async[i].queue == queue) {
                item = g_nc_async[i];
                for (int j = i + 1; j < g_nc_nasync; j++)
                    g_nc_async[j - 1] = g_nc_async[j];
                g_nc_nasync--;
                found = 1;
                break;
            }
        }
        mb_objc_unlock();
        if (!found) return;
        if (item.block && item.notif) {
            uint64_t invoke = 0;
            memcpy(&invoke, (const char *)item.block + 16, sizeof(invoke));
            if (invoke) {
                mb_objc_call_result_t r;
                memset(&r, 0, sizeof(r));
                mb_objc_guest_call(invoke, U(item.block), U(item.notif), 0, 0,
                                   0, 0, 0, &r);
            }
        }
        if (item.block) objc_release(item.block);
        if (item.notif) objc_release(item.notif);
    }
#else
    (void)ctx;
#endif
}

static void mb_nc_deliver_one(const mb_nc_deliv_t *d, void *notif) {
    if (!d || !notif) return;
    if (d->is_block) {
        if (!d->block) return;
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "nqdbg deliver block=%p queue=%p\n", d->block,
                    d->queue);
#if defined(MB_NC_HAVE_DISPATCH)
        if (d->queue) {
            /* Retain outside mb_objc_lock: objc_retain/mb_blocks_retain take
             * the runtime lock themselves (non-recursive mutex). */
            void *rblock = mb_blocks_retain(d->block);
            void *rnotif = objc_retain(notif);
            int added = 0;
            mb_objc_lock();
            if (g_nc_nasync < 64 && rblock && rnotif) {
                g_nc_async[g_nc_nasync].block = rblock;
                g_nc_async[g_nc_nasync].notif = rnotif;
                g_nc_async[g_nc_nasync].queue = d->queue;
                g_nc_nasync++;
                added = 1;
            }
            mb_objc_unlock();
            if (!added) {
                if (rblock) objc_release(rblock);
                if (rnotif) objc_release(rnotif);
            } else {
                void *tramp =
                    mb_objc_host_trampoline((void *)&mb_nc_dispatch_pending);
                if (tramp) {
                    if (getenv("MB_OBJC_DEBUG"))
                        fprintf(stderr, "nqdbg deliver async queue=%p tramp=%p\n",
                                d->queue, tramp);
                    mb_dispatch_async_f((uint64_t)(uintptr_t)d->queue,
                                        (uint64_t)(uintptr_t)d->queue,
                                        (uint64_t)(uintptr_t)tramp);
                    if (getenv("MB_OBJC_DEBUG"))
                        fprintf(stderr, "nqdbg deliver async done\n");
                    return;
                }
                /* no trampoline page: pull the entry back out and deliver
                 * synchronously (releases happen outside the lock) */
                int pulled = 0;
                mb_objc_lock();
                for (int i = 0; i < g_nc_nasync; i++) {
                    if (g_nc_async[i].queue == d->queue &&
                        g_nc_async[i].block == rblock) {
                        for (int j = i + 1; j < g_nc_nasync; j++)
                            g_nc_async[j - 1] = g_nc_async[j];
                        g_nc_nasync--;
                        pulled = 1;
                        break;
                    }
                }
                mb_objc_unlock();
                if (pulled) {
                    objc_release(rblock);
                    objc_release(rnotif);
                }
            }
        }
#endif
        uint64_t invoke = 0;
        memcpy(&invoke, (const char *)d->block + 16, sizeof(invoke));
        if (!invoke) return;
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "nqdbg call block invoke=%llx\n",
                    (unsigned long long)invoke);
        mb_objc_call_result_t r;
        mb_objc_guest_call(invoke, U(d->block), U(notif), 0, 0, 0, 0, 0, &r);
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "nqdbg block returned ok=%d\n", r.ok);
        return;
    }
    if (!d->observer || !d->sel) return;
    mb_objc_call_result_t r;
    mb_objc_send_result(d->observer, d->sel, U(notif), 0, 0, 0, &r);
}

/* Deliver a notification object to the matching registered observers. */
static void mb_nc_post(void *notif) {
    if (!notif || !mb_objc_is_notification_object(notif)) return;
    mb_notif_layout_t *n = (mb_notif_layout_t *)notif;
    const char *nname = mb_nc_nsstr(n->name);
    void *nobject = n->object;
    mb_nc_deliv_t list[64];
    int cnt = 0;
    mb_objc_lock();
    for (int i = 0; i < g_nnc && cnt < 64; i++) {
        mb_nc_entry_t *e = &g_nc[i];
        if (e->name && (!nname || strcmp(e->name, nname) != 0)) continue;
        if (e->object && e->object != nobject) continue;
        list[cnt].observer = e->observer;
        list[cnt].sel = e->sel;
        list[cnt].is_block = e->is_block;
        list[cnt].block = e->block;
        list[cnt].queue = e->queue;
        cnt++;
    }
    mb_objc_unlock();
    for (int i = 0; i < cnt; i++) mb_nc_deliver_one(&list[i], notif);
}

static void *mb_nc_make_notif_named(void *name_obj, void *object,
                                    void *userInfo) {
    if (!name_obj) return NULL;
    void *notif = mb_nc_notification(name_obj, object, userInfo);
    if (!notif) return NULL;
    return notif;
}

/* ---------------------------------------------------- NSNotificationCenter */

static void mb_nc_add_entry(void *observer, void *sel, char *name,
                            void *object, int is_block, void *block,
                            void *token, void *queue) {
    mb_objc_lock();
    if (g_nnc < MB_NC_MAX) {
        mb_nc_entry_t *e = &g_nc[g_nnc++];
        e->observer = observer;
        e->sel = sel;
        e->name = name;
        e->object = object;
        e->is_block = is_block;
        e->block = block;
        e->token = token;
        e->queue = queue;
    } else if (name) {
        free(name);
    }
    mb_objc_unlock();
}

static u64 nc_defaultCenter(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    if (!g_default_center && g_center_cls) {
        void *o = mb_objc_alloc_raw(g_center_cls, 0);
        if (o) {
            objc_retain(o);
            g_default_center = o;
        }
    }
    return U(g_default_center);
}

static u64 nc_addObserver(ARGS6) {
    (void)sel;
    void *observer = P(a2);
    void *selv = P(a3);
    const char *nm = mb_nc_nsstr(P(a4));
    char *name = nm ? strdup(nm) : NULL;
    mb_nc_add_entry(observer, selv, name, P(a5), 0, NULL, NULL, NULL);
    return 0;
}

static u64 nc_addObserverBlock(ARGS6) {
    (void)sel;
    const char *nm = mb_nc_nsstr(P(a2));
    char *name = nm ? strdup(nm) : NULL;
    void *object = P(a3);
    /* a4 is the queue: with E's dispatch present the block is scheduled
     * on that queue, otherwise delivery is synchronous on the posting
     * thread (documented fallback). */
    void *queue = P(a4);
    void *block = P(a5);
    if (!block) { free(name); return 0; }
    void *bb = mb_blocks_retain(block);
    void *tok = mb_objc_alloc_raw(mb_foundation_nsobject_class(), 0);
    if (!bb || !tok) {
        free(name);
        if (bb) objc_release(bb);
        if (tok) objc_release(tok);
        return 0;
    }
    objc_retain(tok);
    mb_nc_add_entry(tok, NULL, name, object, 1, bb, tok, queue);
    return U(objc_autorelease(tok));
}

static void mb_nc_remove_matching(void *observer, const char *name,
                                   void *object, int use_name, int use_obj) {
    for (;;) {
        mb_nc_entry_t removed;
        int found = 0;
        mb_objc_lock();
        for (int i = 0; i < g_nnc; i++) {
            mb_nc_entry_t *e = &g_nc[i];
            if (observer && e->observer != observer) continue;
            if (use_name && (!e->name || !name || strcmp(e->name, name) != 0))
                continue;
            if (use_obj && e->object != object) continue;
            removed = *e;
            g_nc[i] = g_nc[g_nnc - 1];
            g_nnc--;
            found = 1;
            break;
        }
        mb_objc_unlock();
        if (!found) return;
        free(removed.name);
        if (removed.is_block) {
            if (removed.block) objc_release(removed.block);
            if (removed.token) objc_release(removed.token);
        }
    }
}

static u64 nc_removeObserver(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_nc_remove_matching(P(a2), NULL, NULL, 0, 0);
    return 0;
}
static u64 nc_removeObserverNameObject(ARGS6) {
    (void)sel;
    const char *nm = mb_nc_nsstr(P(a3));
    int use_name = a3 ? 1 : 0;
    int use_obj = a4 ? 1 : 0;
    mb_nc_remove_matching(P(a2), nm, P(a4), use_name, use_obj);
    return 0;
}
static u64 nc_postNotificationName(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *name = P(a2);
    if (!name) return 0;
    void *notif = mb_nc_make_notif_named(name, P(a3), NULL);
    if (!notif) return 0;
    mb_nc_post(notif);
    objc_release(notif);
    return 0;
}
static u64 nc_postNotificationNameUserInfo(ARGS6) {
    (void)sel; (void)a5;
    void *name = P(a2);
    if (!name) return 0;
    void *notif = mb_nc_make_notif_named(name, P(a3), P(a4));
    if (!notif) return 0;
    mb_nc_post(notif);
    objc_release(notif);
    return 0;
}
static u64 nc_postNotification(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_nc_post(P(a2));
    return 0;
}

static const mb_host_method_t *center_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"addObserver:selector:name:object:", "v48@0:8@16:24@32@40",
         (void *)nc_addObserver},
        {"addObserverForName:object:queue:usingBlock:", "@48@0:8@16@24@32@?40",
         (void *)nc_addObserverBlock},
        {"removeObserver:", "v24@0:8@16", (void *)nc_removeObserver},
        {"removeObserver:name:object:", "v40@0:8@16@24@32",
         (void *)nc_removeObserverNameObject},
        {"postNotificationName:object:", "v32@0:8@16@24",
         (void *)nc_postNotificationName},
        {"postNotificationName:object:userInfo:", "v40@0:8@16@24@32",
         (void *)nc_postNotificationNameUserInfo},
        {"postNotification:", "v24@0:8@16", (void *)nc_postNotification},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *center_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"defaultCenter", "@16@0:8", (void *)nc_defaultCenter},
        {NULL, NULL, NULL}
    };
    return m;
}

/* ----------------------------------------- NSNotificationQueue (DC4.6) */

/* Pending enqueue list (per queue object): PostNow posts synchronously;
 * PostASAP / PostWhenIdle append to the pending list; coalescing removes
 * earlier pending entries by name (mask 1) or name+object (mask 2).  With
 * E's dispatch present the flush is scheduled on the main queue through a
 * synthetic guest trampoline (the test drives mb_dispatch_main_queue_pump);
 * without it the pending entries flush synchronously (documented
 * fallback).  forModes: is accepted and ignored (no run-loop modes). */
#define MB_NQ_MAX 32
/* Apple posting styles: NSPostWhenIdle = 1, NSPostASAP = 2, NSPostNow = 3.
 * Any other value (the Wave 3 test passes postingStyle: 0) posts
 * synchronously like PostNow. */
#define MB_NQ_POST_WHEN_IDLE 1
#define MB_NQ_POST_ASAP 2
#define MB_NQ_POST_NOW 3

typedef struct {
    void *queue_obj;
    void *notif;      /* retained NSNotification */
    unsigned long style;
} mb_nq_pending_t;

static mb_nq_pending_t g_nq[MB_NQ_MAX];
static int g_nq_pending;

static void mb_nq_flush(void *ctx) {
    void *queue_obj = ctx;
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "nqdbg flush enter queue=%p pending=%d\n", queue_obj,
                g_nq_pending);
    for (;;) {
        mb_nq_pending_t item;
        int found = 0;
        mb_objc_lock();
        for (int i = 0; i < g_nq_pending; i++) {
            if (g_nq[i].queue_obj == queue_obj) {
                item = g_nq[i];
                for (int j = i + 1; j < g_nq_pending; j++)
                    g_nq[j - 1] = g_nq[j];
                g_nq_pending--;
                found = 1;
                break;
            }
        }
        mb_objc_unlock();
        if (!found) {
            if (getenv("MB_OBJC_DEBUG"))
                fprintf(stderr, "nqdbg flush done\n");
            return;
        }
        if (item.notif) {
            if (getenv("MB_OBJC_DEBUG"))
                fprintf(stderr, "nqdbg flush post %p\n", item.notif);
            mb_nc_post(item.notif);
            if (getenv("MB_OBJC_DEBUG"))
                fprintf(stderr, "nqdbg flush posted\n");
            objc_release(item.notif);
        }
    }
}

static int mb_nq_matches(mb_nq_pending_t *p, void *queue_obj, void *notif,
                         unsigned long mask) {
    if (!p || !p->notif || p->queue_obj != queue_obj) return 0;
    if ((mask & 3) == 0) return 0;
    mb_notif_layout_t *pn = (mb_notif_layout_t *)p->notif;
    mb_notif_layout_t *nn = (mb_notif_layout_t *)notif;
    const char *pn_name = mb_nc_nsstr(pn->name);
    const char *nn_name = mb_nc_nsstr(nn->name);
    int name_eq = (pn_name == NULL && nn_name == NULL) ||
                  (pn_name && nn_name && strcmp(pn_name, nn_name) == 0);
    if ((mask & 3) == 2) return name_eq && pn->object == nn->object;
    return name_eq;
}

static int mb_nq_enqueue_style(void *queue_obj, void *notif,
                               unsigned long style, unsigned long mask) {
    if (!notif || !mb_objc_is_notification_object(notif)) return 0;
    if (style != MB_NQ_POST_ASAP && style != MB_NQ_POST_WHEN_IDLE) {
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "nqdbg style=%lu sync queue=%p\n", style,
                    queue_obj);
        mb_nc_post(notif);
        return 1;
    }
    void *removed[MB_NQ_MAX];
    int nremoved = 0;
    /* objc_retain takes the runtime lock itself; retain before locking and
     * release the spare copy outside the lock if the list was full. */
    void *rnotif = objc_retain(notif);
    int appended = 0;
    mb_objc_lock();
    if (mask & 3) {
        for (int i = 0; i < g_nq_pending; ) {
            if (mb_nq_matches(&g_nq[i], queue_obj, notif, mask)) {
                if (nremoved < MB_NQ_MAX) removed[nremoved++] = g_nq[i].notif;
                for (int j = i + 1; j < g_nq_pending; j++)
                    g_nq[j - 1] = g_nq[j];
                g_nq_pending--;
            } else {
                i++;
            }
        }
    }
    if (g_nq_pending < MB_NQ_MAX) {
        g_nq[g_nq_pending].queue_obj = queue_obj;
        g_nq[g_nq_pending].notif = rnotif;
        g_nq[g_nq_pending].style = style;
        g_nq_pending++;
        appended = 1;
    }
    mb_objc_unlock();
    if (!appended && rnotif) objc_release(rnotif);
    for (int i = 0; i < nremoved; i++)
        if (removed[i]) objc_release(removed[i]);
#if defined(MB_NC_HAVE_DISPATCH)
    void *tramp = mb_objc_host_trampoline((void *)&mb_nq_flush);
    uint64_t mainq = mb_dispatch_get_main_queue();
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "nqdbg style=%lu queue=%p pending=%d tramp=%p mainq=%llx\n",
                style, queue_obj, g_nq_pending, tramp,
                (unsigned long long)mainq);
    if (tramp && mainq) {
        mb_dispatch_async_f(mainq, (uint64_t)(uintptr_t)queue_obj,
                            (uint64_t)(uintptr_t)tramp);
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "nqdbg async_f done\n");
        return 1;
    }
#endif
    /* no dispatch available: flush the pending entries synchronously */
    mb_nq_flush(queue_obj);
    return 1;
}

static u64 nq_defaultQueue(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    if (!g_default_queue && g_queue_cls) {
        void *o = mb_objc_alloc_raw(g_queue_cls, 0);
        if (o) {
            objc_retain(o);
            g_default_queue = o;
        }
    }
    return U(g_default_queue);
}
static u64 nq_enqueue(ARGS6) {
    (void)sel; (void)a5;
    return (u64)mb_nq_enqueue_style(P(self), P(a2), (unsigned long)a3,
                                    (unsigned long)a4);
}
static u64 nq_enqueue_style_default(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    /* -enqueueNotification: = PostASAP, no coalescing (documented) */
    return (u64)mb_nq_enqueue_style(P(self), P(a2), MB_NQ_POST_ASAP, 0);
}
static u64 nq_dequeueMatching(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *queue_obj = P(self);
    void *notif = P(a2);
    unsigned long mask = (unsigned long)a3;
    if (!notif || !mb_objc_is_notification_object(notif)) return 0;
    void *removed[MB_NQ_MAX];
    int nremoved = 0;
    mb_objc_lock();
    for (int i = 0; i < g_nq_pending; ) {
        if (mb_nq_matches(&g_nq[i], queue_obj, notif, mask)) {
            if (nremoved < MB_NQ_MAX) removed[nremoved++] = g_nq[i].notif;
            for (int j = i + 1; j < g_nq_pending; j++)
                g_nq[j - 1] = g_nq[j];
            g_nq_pending--;
        } else {
            i++;
        }
    }
    mb_objc_unlock();
    for (int i = 0; i < nremoved; i++)
        if (removed[i]) objc_release(removed[i]);
    return 0;
}

static const mb_host_method_t *queue_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"enqueueNotification:postingStyle:coalesceMask:forModes:",
         "v48@0:8@16Q24Q32@40", (void *)nq_enqueue},
        {"enqueueNotification:", "v24@0:8@16",
         (void *)nq_enqueue_style_default},
        {"dequeueNotificationsMatching:coalesceMask:", "v32@0:8@16Q24",
         (void *)nq_dequeueMatching},
        {NULL, NULL, NULL}
    };
    return m;
}
static const mb_host_method_t *queue_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"defaultQueue", "@16@0:8", (void *)nq_defaultQueue},
        {NULL, NULL, NULL}
    };
    return m;
}

void mb_objc_notification_center_init(void) {
    if (g_notif_cls) return;
    mb_class_t *nsobject = mb_foundation_nsobject_class();
    g_notif_cls = mb_objc_host_class_create("NSNotification", nsobject, 32,
                                             notification_instance_methods());
    if (g_notif_cls)
        mb_objc_host_add_methods(g_notif_cls, 1, notification_class_methods());
    g_center_cls = mb_objc_host_class_create("NSNotificationCenter", nsobject,
                                              8, center_instance_methods());
    if (g_center_cls)
        mb_objc_host_add_methods(g_center_cls, 1, center_class_methods());
    g_queue_cls = mb_objc_host_class_create("NSNotificationQueue", nsobject, 8,
                                             queue_instance_methods());
    if (g_queue_cls)
        mb_objc_host_add_methods(g_queue_cls, 1, queue_class_methods());
}

mb_class_t *mb_foundation_nsnotification_class(void) {
    mb_objc_notification_center_init();
    return g_notif_cls;
}
mb_class_t *mb_foundation_nsnotificationcenter_class(void) {
    mb_objc_notification_center_init();
    return g_center_cls;
}
mb_class_t *mb_foundation_nsnotificationqueue_class(void) {
    mb_objc_notification_center_init();
    return g_queue_cls;
}
