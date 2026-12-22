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
 * NSNotificationQueue: +defaultQueue and enqueueNotification:postingStyle:
 * coalesceMask:forModes: post synchronously on the posting thread.
 *
 * Documented gaps: the queue argument of addObserverForName: is accepted
 * but delivery is synchronous on the posting thread (no run-loop/queue
 * scheduling or coalescing); observers/tokens that are never removed keep
 * their block alive; the notification's object is not retained.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../objc_internal.h"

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
} mb_nc_deliv_t;

static void mb_nc_deliver_one(const mb_nc_deliv_t *d, void *notif) {
    if (!d || !notif) return;
    if (d->is_block) {
        if (!d->block) return;
        uint64_t invoke = 0;
        memcpy(&invoke, (const char *)d->block + 16, sizeof(invoke));
        if (!invoke) return;
        mb_objc_call_result_t r;
        mb_objc_guest_call(invoke, U(d->block), U(notif), 0, 0, 0, 0, 0, &r);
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
                            void *token) {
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
    mb_nc_add_entry(observer, selv, name, P(a5), 0, NULL, NULL);
    return 0;
}

static u64 nc_addObserverBlock(ARGS6) {
    (void)sel;
    const char *nm = mb_nc_nsstr(P(a2));
    char *name = nm ? strdup(nm) : NULL;
    void *object = P(a3);
    /* a4 is the queue (accepted; delivery is synchronous) */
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
    mb_nc_add_entry(tok, NULL, name, object, 1, bb, tok);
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

/* ----------------------------------------------------- NSNotificationQueue */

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
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    void *notif = P(a2);
    if (!notif) return 0;
    mb_nc_post(notif);
    return 0;
}

static const mb_host_method_t *queue_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"enqueueNotification:postingStyle:coalesceMask:forModes:",
         "v48@0:8@16Q24Q32@40", (void *)nq_enqueue},
        {"enqueueNotification:", "v24@0:8@16", (void *)nq_enqueue},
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
