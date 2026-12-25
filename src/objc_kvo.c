/*
 * objc_kvo.c — Key-Value Observing for the MacBridge ObjC runtime
 * (agent C, Wave 3, DC3.1 b).
 *
 * Minimal subset: observe a single key with automatic KVO on property
 * setters.  The first observation of a key switches the object's isa to
 * a per-original-class NSKVONotifying_<Class> subclass whose observed
 * setter is a host-IMP override (the override derives the key from the
 * setter selector, computes old/new values through KVC, runs the original
 * setter and delivers observeValueForKeyPath:ofObject:change:context:).
 * The subclass's -class reports the original class.
 *
 * Options: New/Old (change dictionary keys), Initial (immediate
 * notification with the current value) and Prior (prior notification
 * with the old value and NotificationIsPrior = @YES before the setter).
 * The exported change-key data symbols resolve to NSString * slots
 * created lazily by the symbol lookup.
 *
 * Documented gaps: no collection KVO (Insertion/Removal/Replacement and
 * NSKeyValueChangeIndexesKey), dotted key paths are matched as one key,
 * observers are not retained (remove them before they are destroyed),
 * direct ivar writes without a setter need manual will/didChange, and
 * dependent keys / class properties are not observed.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "objc_internal.h"
#include "mb_objc_kvo.h"
#include "mb_objc_kvc.h"
#include "mb_objc_invocation.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5

#define MB_KVO_MAX 256
#define MB_KVO_CLASS_MAX 64
#define MB_KVO_KEY_MAX 128

typedef struct {
    void *obj;
    void *observer;
    char key[MB_KVO_KEY_MAX];
    unsigned long options;
    void *context;
} mb_kvo_entry_t;

static mb_kvo_entry_t g_kvo[MB_KVO_MAX];
static int g_nkvo;

typedef struct {
    mb_class_t *orig;
    mb_class_t *sub;
} mb_kvo_sub_t;
static mb_kvo_sub_t g_kvo_sub[MB_KVO_CLASS_MAX];
static int g_nkvo_sub;

/* --------------------------------------------- change key strings/symbols */

#define MB_KVO_KEY_SLOTS 6
static uint8_t *g_kvo_slots_page;
static const char *const g_kvo_key_names[MB_KVO_KEY_SLOTS] = {
    "NSKeyValueChangeKindKey",
    "NSKeyValueChangeNewKey",
    "NSKeyValueChangeOldKey",
    "NSKeyValueChangeIndexesKey",
    "NSKeyValueChangeNotificationIsPriorKey",
    "NSKeyValueChange",
};

/* The exported change-key symbols are pointer variables: guest code loads
 * the NSString * from the symbol's address, so the slot page must be in
 * guest-accessible memory (attached to the main image at bootstrap). */
static void **mb_kvo_slots(void) {
    if (!g_kvo_slots_page) {
        uint8_t *p = (uint8_t *)mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return NULL;
        memset(p, 0, 4096);
        g_kvo_slots_page = p;
    }
    return (void **)(uintptr_t)g_kvo_slots_page;
}

void mb_objc_kvo_attach_slots(void *img_v) {
    mb_image_t *img = (mb_image_t *)img_v;
    if (!img || !g_kvo_slots_page) return;
    uint64_t va = (uint64_t)(uintptr_t)g_kvo_slots_page;
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (va >= s->vmaddr && va + 4096 <= s->vmaddr + s->vmsize) return;
    }
    if (img->nsegs >= 256) return;
    mb_seg_map_t *ns = (mb_seg_map_t *)realloc(img->segs,
                                               (img->nsegs + 1) * sizeof(*ns));
    if (!ns) return;
    img->segs = ns;
    mb_seg_map_t *s = &ns[img->nsegs];
    memset(s, 0, sizeof(*s));
    memcpy(s->segname, "__MB_OBJC_KVOK", 15);
    s->vmaddr = va;
    s->vmsize = 4096;
    s->maxprot = 3;
    s->initprot = 3;
    s->mapped = 1;
    img->nsegs++;
}

static void *mb_kvo_key_at(int i) {
    if (i < 0 || i >= MB_KVO_KEY_SLOTS) return NULL;
    void **slots = mb_kvo_slots();
    if (!slots) return NULL;
    if (!slots[i]) {
        void *s = mb_nsstring_from_cstr(g_kvo_key_names[i]);
        if (!s) return NULL;
        objc_retain(s);
        slots[i] = s;
    }
    return slots[i];
}

void *mb_objc_kvo_change_key(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < MB_KVO_KEY_SLOTS; i++)
        if (strcmp(name, g_kvo_key_names[i]) == 0) return mb_kvo_key_at(i);
    return NULL;
}

void *mb_objc_kvo_lookup_symbol(const char *name) {
    if (!name) return NULL;
    static const char *const syms[MB_KVO_KEY_SLOTS] = {
        "_NSKeyValueChangeKindKey",
        "_NSKeyValueChangeNewKey",
        "_NSKeyValueChangeOldKey",
        "_NSKeyValueChangeIndexesKey",
        "_NSKeyValueChangeNotificationIsPriorKey",
        "_NSKeyValueChange",
    };
    for (int i = 0; i < MB_KVO_KEY_SLOTS; i++) {
        if (strcmp(name, syms[i]) == 0) {
            void **slots = mb_kvo_slots();
            if (!slots) return NULL;
            (void)mb_kvo_key_at(i);
            return &slots[i];
        }
    }
    return NULL;
}

/* -------------------------------------------------------- helper objects */

static void *mb_kvo_box_int(int64_t v) {
    void *cls = (void *)mb_foundation_nsnumber_class();
    if (!cls) return NULL;
    mb_class_t *meta = *(mb_class_t **)cls;
    const char *sname = mb_objc_intern_sel("numberWithLongLong:");
    mb_method_entry_t *m = mb_objc_lookup_method_entry(meta, sname);
    if (!m) return NULL;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(m->imp, m->imp_kind, U(cls), U(sname), (uint64_t)v,
                            0, 0, 0, 0, &r))
        return NULL;
    return P(r.x0);
}

static void *mb_kvo_dict_new(void) {
    void *mdcls = mb_foundation_class_named("NSMutableDictionary");
    if (!mdcls) return NULL;
    mb_class_t *meta = *(mb_class_t **)mdcls;
    const char *dsel = mb_objc_intern_sel("dictionary");
    mb_method_entry_t *dm = mb_objc_lookup_method_entry(meta, dsel);
    if (!dm) return NULL;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(dm->imp, dm->imp_kind, U(mdcls), U(dsel), 0, 0, 0,
                            0, 0, &r) || !r.ok)
        return NULL;
    return P(r.x0);
}

static void mb_kvo_dict_set(void *dict, const char *key_name, void *value) {
    if (!dict || !value) return;
    void *key = mb_objc_kvo_change_key(key_name);
    if (!key) return;
    mb_objc_call_result_t r;
    mb_objc_send_result(dict, sel_registerName("setObject:forKey:"), U(value),
                        U(key), 0, 0, &r);
}

/* ----------------------------------------------------------- observer list */

static void mb_kvo_copy_for(void *obj, const char *key, int prior_only,
                            mb_kvo_entry_t *out, int *n_out) {
    int n = 0;
    mb_objc_lock();
    for (int i = 0; i < g_nkvo && n < 64; i++) {
        mb_kvo_entry_t *e = &g_kvo[i];
        if (e->obj != obj || e->observer == NULL) continue;
        if (key && strcmp(e->key, key) != 0) continue;
        if (prior_only && !(e->options & MBKeyValueObservingOptionPrior))
            continue;
        out[n++] = *e;
    }
    mb_objc_unlock();
    *n_out = n;
}

static void mb_kvo_deliver(const mb_kvo_entry_t *e, void *obj, void *change) {
    if (!e || !e->observer || !obj || !change) return;
    void *keypath = mb_nsstring_from_cstr(e->key);
    if (!keypath) return;
    mb_objc_call_result_t r;
    mb_objc_send_result(e->observer,
                        sel_registerName("observeValueForKeyPath:ofObject:change:context:"),
                        U(keypath), U(obj), U(change), U(e->context), &r);
}

static void *mb_kvo_make_change(void *obj, const char *key, unsigned long options,
                                int prior, void *oldv, void *newv) {
    (void)obj; (void)key;
    void *dict = mb_kvo_dict_new();
    if (!dict) return NULL;
    void *kind = mb_kvo_box_int(MBKeyValueChangeSetting);
    mb_kvo_dict_set(dict, "NSKeyValueChangeKindKey", kind);
    if (prior) {
        if ((options & MBKeyValueObservingOptionOld) && oldv)
            mb_kvo_dict_set(dict, "NSKeyValueChangeOldKey", oldv);
        void *yes = mb_kvo_box_int(1);
        mb_kvo_dict_set(dict, "NSKeyValueChangeNotificationIsPriorKey", yes);
    } else {
        if ((options & MBKeyValueObservingOptionOld) && oldv)
            mb_kvo_dict_set(dict, "NSKeyValueChangeOldKey", oldv);
        if ((options & MBKeyValueObservingOptionNew) && newv)
            mb_kvo_dict_set(dict, "NSKeyValueChangeNewKey", newv);
    }
    return dict;
}

/* ------------------------------------------- manual change (collections) */

/* DC4.2 (a): collection count observation goes through manual
 * will/did-change notifications emitted by the collection mutation
 * methods (objc_proxy_collection.c). */

/* 1 when an observer is registered for obj/key on obj. */
int mb_objc_kvo_has_observer(void *obj, const char *key) {
    if (!obj || !key) return 0;
    int have = 0;
    mb_objc_lock();
    for (int i = 0; i < g_nkvo; i++)
        if (g_kvo[i].obj == obj && g_kvo[i].observer &&
            strcmp(g_kvo[i].key, key) == 0) { have = 1; break; }
    mb_objc_unlock();
    return have;
}

/* Send the prior notifications (Prior option observers) for a manual
 * change with the old value before the mutation.  Returns the number of
 * prior notifications delivered. */
int mb_objc_kvo_change_begin(void *obj, const char *key, void *oldv) {
    if (!obj || !key) return 0;
    mb_kvo_entry_t list[64];
    int n = 0;
    mb_kvo_copy_for(obj, key, 1, list, &n);
    for (int i = 0; i < n; i++) {
        void *c = mb_kvo_make_change(obj, key, list[i].options, 1, oldv, NULL);
        mb_kvo_deliver(&list[i], obj, c);
    }
    return n;
}

/* Send the did-change notifications for every observer of obj/key after
 * the mutation (old and new values in the change dictionary per the
 * observer's New/Old options). */
void mb_objc_kvo_change_end(void *obj, const char *key, void *oldv,
                             void *newv) {
    if (!obj || !key) return;
    mb_kvo_entry_t list[64];
    int n = 0;
    mb_kvo_copy_for(obj, key, 0, list, &n);
    for (int i = 0; i < n; i++) {
        void *chg = mb_kvo_make_change(obj, key, list[i].options, 0, oldv,
                                       newv);
        mb_kvo_deliver(&list[i], obj, chg);
    }
}

/* ---------------------------------------------------- NSKVONotifying class */

static char mb_kvo_lower_first(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* "setFoo:" -> "foo" */
static int mb_kvo_key_from_setter(const char *selname, char *out, size_t cap) {
    if (!selname || strncmp(selname, "set", 3) != 0) return 0;
    const char *p = selname + 3;
    size_t n = 0;
    if (!*p || *p == ':') return 0;
    if (n + 1 >= cap) return 0;
    out[n++] = mb_kvo_lower_first(*p++);
    while (*p && *p != ':' && n + 1 < cap) out[n++] = *p++;
    out[n] = '\0';
    return n > 0;
}

static int mb_kvo_setter_name(const char *key, char *out, size_t cap) {
    if (!key || !*key) return 0;
    size_t kl = strlen(key);
    if (kl + 6 >= cap) return 0;
    out[0] = 's'; out[1] = 'e'; out[2] = 't';
    for (size_t i = 0; i < kl; i++) {
        char c = key[i];
        if (i == 0 && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        out[3 + i] = c;
    }
    out[3 + kl] = ':';
    out[4 + kl] = '\0';
    return 1;
}

static u64 mb_kvo_class_method(ARGS6);

static mb_class_t *mb_kvo_orig_for_class(mb_class_t *cls) {
    if (!cls) return NULL;
    for (int i = 0; i < g_nkvo_sub; i++)
        if (g_kvo_sub[i].sub == cls) return g_kvo_sub[i].orig;
    return NULL;
}

static mb_class_t *mb_kvo_subclass_for(mb_class_t *orig) {
    for (int i = 0; i < g_nkvo_sub; i++)
        if (g_kvo_sub[i].orig == orig) return g_kvo_sub[i].sub;
    if (g_nkvo_sub >= MB_KVO_CLASS_MAX) return NULL;
    const char *oname = class_getName(orig);
    char name[256];
    snprintf(name, sizeof(name), "NSKVONotifying_%s", oname ? oname : "Class");
    mb_class_t *sub = (mb_class_t *)objc_allocateClassPair(orig, name, 0);
    if (!sub) {
        mb_class_t *existing = (mb_class_t *)objc_getClass(name);
        if (existing) sub = existing;
        else return NULL;
    }
    mb_class_ro_t *ogu = mb_objc_class_ro(orig);
    mb_class_ro_t *sro = mb_objc_class_ro(sub);
    if (ogu && sro) {
        sro->instanceStart = ogu->instanceStart;
        sro->instanceSize = ogu->instanceSize;
    }
    mb_class_info_t *si = mb_objc_register_info(sub);
    if (si)
        mb_objc_info_add_method(si, "class", "#16@0:8",
                                (void *)mb_kvo_class_method,
                                MB_IMP_HOST_NORMAL, 0, 0);
    g_kvo_sub[g_nkvo_sub].orig = orig;
    g_kvo_sub[g_nkvo_sub].sub = sub;
    g_nkvo_sub++;
    return sub;
}

static u64 mb_kvo_class_method(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    if (!self) return 0;
    mb_class_t *cls = *(mb_class_t **)P(self);
    mb_class_t *orig = mb_kvo_orig_for_class(cls);
    return U(orig ? orig : cls);
}

static u64 mb_kvo_setter(ARGS6);

static void mb_kvo_install_setter(mb_class_t *sub, mb_class_t *orig,
                                   const char *key) {
    char setter[300];
    if (!mb_kvo_setter_name(key, setter, sizeof(setter))) return;
    mb_class_info_t *si = mb_objc_register_info(sub);
    if (!si) return;
    if (mb_objc_info_find_method(si, setter)) return;
    mb_method_entry_t *om =
        mb_objc_lookup_method_entry(orig, mb_objc_intern_sel(setter));
    if (!om) return;
    mb_objc_info_add_method(si, setter, om->types ? om->types : "v24@0:8@16",
                            (void *)mb_kvo_setter, MB_IMP_HOST_NORMAL, 0, 0);
}

/* --------------------------------------------------------------- setter */

static u64 mb_kvo_setter(ARGS6) {
    (void)a3; (void)a4; (void)a5;
    void *obj = P(self);
    const char *selname = (const char *)P(sel);
    if (!obj || !selname) return 0;
    char key[MB_KVO_KEY_MAX];
    if (!mb_kvo_key_from_setter(selname, key, sizeof(key))) return 0;

    mb_class_t *cls = *(mb_class_t **)obj;
    mb_class_t *orig = mb_kvo_orig_for_class(cls);
    if (!orig) orig = cls;
    mb_method_entry_t *om =
        mb_objc_lookup_method_entry(orig, mb_objc_intern_sel(selname));
    if (!om) return 0;
    char at = mb_objc_type_char_at(om->types, 3);
    double incoming_d = 0.0;
    uint64_t d0bits = 0;
    if (at == 'd' || at == 'f') {
        mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
        uint64_t raw = 0;
        if (fp) memcpy(&raw, &fp->d[0], sizeof(raw));
        if (at == 'd') {
            memcpy(&incoming_d, &raw, sizeof(incoming_d));
            d0bits = raw;
        } else {
            uint32_t fb = (uint32_t)raw;
            float f = 0.0f;
            memcpy(&f, &fb, sizeof(f));
            incoming_d = (double)f;
            uint32_t bits = 0;
            memcpy(&bits, &f, sizeof(bits));
            d0bits = (uint64_t)bits;
        }
    }

    int have = 0;
    mb_objc_lock();
    for (int i = 0; i < g_nkvo; i++)
        if (g_kvo[i].obj == obj && g_kvo[i].observer &&
            strcmp(g_kvo[i].key, key) == 0) { have = 1; break; }
    mb_objc_unlock();

    if (!have) {
        mb_objc_call_result_t r;
        mb_objc_call_entry(om->imp, om->imp_kind, U(obj), U(sel), a2, a3, a4,
                           a5, d0bits, &r);
        return 0;
    }

    void *oldv = mb_objc_kvc_get(obj, key);

    /* prior notifications (before the original setter) */
    mb_kvo_entry_t list[64];
    int n = 0;
    mb_kvo_copy_for(obj, key, 1, list, &n);
    if (n > 0) {
        void *chg = mb_kvo_make_change(obj, key, 0, 1, 0, 0);
        for (int i = 0; i < n; i++) {
            unsigned long opts = list[i].options;
            void *c = mb_kvo_make_change(obj, key, opts, 1, oldv, NULL);
            mb_kvo_deliver(&list[i], obj, c ? c : chg);
        }
    }

    mb_objc_call_result_t r;
    mb_objc_call_entry(om->imp, om->imp_kind, U(obj), U(sel), a2, a3, a4, a5,
                       d0bits, &r);

    void *newv = mb_objc_kvc_get(obj, key);
    if ((at == 'd' || at == 'f') && !newv)
        newv = mb_kvo_box_int((int64_t)incoming_d);

    n = 0;
    mb_kvo_copy_for(obj, key, 0, list, &n);
    for (int i = 0; i < n; i++) {
        /* The Prior option adds a prior notification; the did-change
         * notification is still delivered to the same observer. */
        void *chg = mb_kvo_make_change(obj, key, list[i].options, 0, oldv, newv);
        mb_kvo_deliver(&list[i], obj, chg);
    }
    return 0;
}

/* --------------------------------------------------------------- API */

void mb_objc_kvo_add_observer(void *obj, void *observer, const char *key_path,
                              unsigned long options, void *context) {
    if (!obj || !observer || !key_path || !*key_path) return;
    if (strlen(key_path) >= MB_KVO_KEY_MAX) return;

    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls) return;
    mb_class_t *orig = mb_kvo_orig_for_class(cls);
    if (!orig) orig = cls;
    mb_class_t *sub = mb_kvo_subclass_for(orig);
    if (sub) {
        mb_kvo_install_setter(sub, orig, key_path);
        if (cls != sub) object_setClass(obj, sub);
    }

    int stored = 0;
    mb_objc_lock();
    if (g_nkvo < MB_KVO_MAX) {
        mb_kvo_entry_t *e = &g_kvo[g_nkvo++];
        e->obj = obj;
        e->observer = observer;
        memcpy(e->key, key_path, strlen(key_path) + 1);
        e->options = options;
        e->context = context;
        stored = 1;
    }
    mb_objc_unlock();
    if (!stored) return;

    if (options & MBKeyValueObservingOptionInitial) {
        void *cur = mb_objc_kvc_get(obj, key_path);
        void *chg = mb_kvo_make_change(obj, key_path, options, 0, NULL,
                                       (options & MBKeyValueObservingOptionNew)
                                           ? cur : NULL);
        mb_kvo_entry_t e;
        memset(&e, 0, sizeof(e));
        e.obj = obj;
        e.observer = observer;
        memcpy(e.key, key_path, strlen(key_path) + 1);
        e.options = options;
        e.context = context;
        mb_kvo_deliver(&e, obj, chg);
    }
}

void mb_objc_kvo_remove_observer(void *obj, void *observer,
                                 const char *key_path, const void *context,
                                 int match_context) {
    if (!obj && !observer) return;
    for (;;) {
        mb_kvo_entry_t removed;
        int found = 0;
        mb_objc_lock();
        for (int i = 0; i < g_nkvo; i++) {
            mb_kvo_entry_t *e = &g_kvo[i];
            if (obj && e->obj != obj) continue;
            if (observer && e->observer != observer) continue;
            if (key_path && strcmp(e->key, key_path) != 0) continue;
            if (match_context && e->context != context) continue;
            removed = *e;
            g_kvo[i] = g_kvo[g_nkvo - 1];
            g_nkvo--;
            found = 1;
            break;
        }
        mb_objc_unlock();
        if (!found) return;
        (void)removed;
    }
}

void mb_objc_kvo_object_cleanup(void *obj) {
    if (!obj) return;
    mb_objc_kvo_remove_observer(obj, NULL, NULL, NULL, 0);
}

/* --------------------------------------------------------- NSObject table */

static u64 kv_addObserver(ARGS6) {
    (void)sel; (void)a4;
    void *observer = P(a2);
    void *key = P(a3);
    if (!key) return 0;
    const char *kp = mb_nsstring_is_obj(key)
                         ? mb_nsstring_cstr(key, NULL)
                         : (const char *)key;
    mb_objc_kvo_add_observer(P(self), observer, kp, a4 ? (unsigned long)a4 : 0,
                             P(a5));
    return 0;
}
static u64 kv_removeObserver(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *key = P(a3);
    if (!key) return 0;
    const char *kp = mb_nsstring_is_obj(key)
                         ? mb_nsstring_cstr(key, NULL)
                         : (const char *)key;
    mb_objc_kvo_remove_observer(P(self), P(a2), kp, NULL, 0);
    return 0;
}
static u64 kv_removeObserverCtx(ARGS6) {
    (void)sel; (void)a5;
    void *key = P(a3);
    if (!key) return 0;
    const char *kp = mb_nsstring_is_obj(key)
                         ? mb_nsstring_cstr(key, NULL)
                         : (const char *)key;
    mb_objc_kvo_remove_observer(P(self), P(a2), kp, P(a4), 1);
    return 0;
}

const mb_host_method_t *mb_objc_kvo_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"addObserver:forKeyPath:options:context:", "v48@0:8@16@24Q32^v40",
         (void *)kv_addObserver},
        {"removeObserver:forKeyPath:", "v32@0:8@16@24",
         (void *)kv_removeObserver},
        {"removeObserver:forKeyPath:context:", "v40@0:8@16@24^v32",
         (void *)kv_removeObserverCtx},
        {NULL, NULL, NULL}
    };
    return m;
}
