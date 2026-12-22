/*
 * objc_runtime.c — core Objective-C runtime state: selectors, class
 * registry, object allocation and reference counts.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>

#include "objc_internal.h"

/* ------------------------------------------------------------------ locking */

#if defined(MB_OBJC_HAVE_THREADS)
static mb_pthread_mutex_t g_objc_mutex;
static mb_pthread_once_t g_objc_mutex_once = MB_PTHREAD_ONCE_INIT;

static void mb_objc_mutex_init_once(void) {
    mb_pthread_mutex_init(&g_objc_mutex, NULL);
}
void mb_objc_lock_init(void) {
    mb_pthread_once(&g_objc_mutex_once, mb_objc_mutex_init_once);
}
void mb_objc_lock(void) {
    mb_pthread_once(&g_objc_mutex_once, mb_objc_mutex_init_once);
    mb_pthread_mutex_lock(&g_objc_mutex);
}
void mb_objc_unlock(void) {
    mb_pthread_mutex_unlock(&g_objc_mutex);
}
#else
void mb_objc_lock_init(void) { }
void mb_objc_lock(void) { }
void mb_objc_unlock(void) { }
#endif

/* ------------------------------------------------------------------ selectors */

typedef struct mb_sel_entry {
    char *name;
    struct mb_sel_entry *next;
} mb_sel_entry_t;

#define MB_SEL_BUCKETS 1024
static mb_sel_entry_t *g_sel_buckets[MB_SEL_BUCKETS];

static unsigned mb_str_hash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

const char *mb_objc_intern_sel(const char *s) {
    if (!s) return NULL;
    unsigned b = mb_str_hash(s) % MB_SEL_BUCKETS;
    for (mb_sel_entry_t *e = g_sel_buckets[b]; e; e = e->next)
        if (strcmp(e->name, s) == 0) return e->name;
    mb_sel_entry_t *e = (mb_sel_entry_t *)malloc(sizeof(*e));
    if (!e) return s;
    e->name = strdup(s);
    e->next = g_sel_buckets[b];
    g_sel_buckets[b] = e;
    return e->name;
}

void *sel_registerName(const char *name) { return (void *)mb_objc_intern_sel(name); }
void *sel_getUid(const char *name) { return (void *)mb_objc_intern_sel(name); }
const char *sel_getName(void *sel) { return (const char *)sel; }
int sel_isEqual(void *a, void *b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    return strcmp((const char *)a, (const char *)b) == 0;
}

/* ------------------------------------------------------------------ classes */

static mb_class_info_t **g_infos;
static size_t g_ninfos, g_capinfos;

mb_class_ro_t *mb_objc_class_ro(mb_class_t *cls) {
    if (!cls) return NULL;
    uintptr_t d = cls->data & ~(uintptr_t)7;
    if (!d) return NULL;
    return (mb_class_ro_t *)d;
}

int mb_objc_is_host_class(mb_class_t *cls) {
    mb_class_ro_t *ro = mb_objc_class_ro(cls);
    return ro && (ro->flags & MB_RO_HOST);
}

int mb_objc_is_meta_class(mb_class_t *cls) {
    mb_class_ro_t *ro = mb_objc_class_ro(cls);
    return ro && (ro->flags & MB_RO_META);
}

mb_class_info_t *mb_objc_info_for_class(mb_class_t *cls) {
    for (size_t i = 0; i < g_ninfos; i++)
        if (g_infos[i]->cls == cls) return g_infos[i];
    return NULL;
}

/* The class whose metaclass is `meta` (used for class property ivars). */
mb_class_t *mb_objc_meta_owner(mb_class_t *meta) {
    if (!meta) return NULL;
    for (size_t i = 0; i < g_ninfos; i++) {
        mb_class_info_t *ci = g_infos[i];
        if (!ci || ci->is_meta || !ci->cls) continue;
        if (ci->cls->isa == meta) return ci->cls;
    }
    return NULL;
}

long mb_objc_class_count(void) {
    long n = 0;
    for (size_t i = 0; i < g_ninfos; i++)
        if (!g_infos[i]->is_meta && !g_infos[i]->host) n++;
    return n;
}

mb_class_info_t *mb_objc_info_for_name(const char *name, int is_meta) {
    if (!name) return NULL;
    for (size_t i = 0; i < g_ninfos; i++) {
        if (!g_infos[i]->name) continue;
        if (g_infos[i]->is_meta == is_meta &&
            strcmp(g_infos[i]->name, name) == 0)
            return g_infos[i];
    }
    return NULL;
}

void mb_objc_register_info_ptr(mb_class_info_t *info) {
    if (g_ninfos == g_capinfos) {
        size_t cap = g_capinfos ? g_capinfos * 2 : 32;
        mb_class_info_t **n = (mb_class_info_t **)realloc(g_infos, cap * sizeof(*n));
        if (!n) return;
        g_infos = n; g_capinfos = cap;
    }
    g_infos[g_ninfos++] = info;
}

mb_class_info_t *mb_objc_register_info(mb_class_t *cls) {
    if (!cls) return NULL;
    mb_class_info_t *existing = mb_objc_info_for_class(cls);
    if (existing) return existing;
    mb_class_ro_t *ro = mb_objc_class_ro(cls);
    if (!ro) return NULL;

    mb_class_info_t *info = (mb_class_info_t *)calloc(1, sizeof(*info));
    if (!info) return NULL;
    info->cls = cls;
    info->ro = ro;
    info->name = ro->name;
    info->is_meta = (ro->flags & MB_RO_META) != 0;
    info->host = (ro->flags & MB_RO_HOST) != 0;
    mb_objc_register_info_ptr(info);
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "objc: class %s%s%s flags=0x%x size=%u\n",
                info->name ? info->name : "?", info->is_meta ? " [meta]" : "",
                info->host ? " [host]" : "", ro->flags, ro->instanceSize);

    if (!info->host && ro->baseMethods)
        mb_objc_parse_method_list(info, ro->baseMethods, 1, 0, 0);
    if (!info->host && ro->baseProtocols)
        mb_objc_register_protocols(ro->baseProtocols);
    if (!info->host)
        mb_objc_property_synthesize(info);

    if (cls->isa && cls->isa != cls)
        mb_objc_register_info(cls->isa);
    if (cls->superclass)
        mb_objc_register_info(cls->superclass);
    return info;
}

void mb_objc_info_add_method(mb_class_info_t *info, const char *name,
                             const char *types, void *imp, int imp_kind,
                             int category, int seq) {
    if (!info || !name) return;
    mb_method_entry_t *e = (mb_method_entry_t *)calloc(1, sizeof(*e));
    if (!e) return;
    e->name = mb_objc_intern_sel(name);
    e->types = types ? types : "";
    e->imp = imp;
    e->imp_kind = imp_kind;
    e->category = category;
    e->category_seq = seq;
    /* Category methods are inserted at the front so they override the
     * class's own methods; later categories win over earlier ones. */
    if (category) {
        mb_method_entry_t **pp = &info->methods;
        while (*pp && (*pp)->category && (*pp)->category_seq >= seq)
            pp = &(*pp)->next;
        e->next = *pp;
        *pp = e;
    } else {
        mb_method_entry_t **pp = &info->methods;
        while (*pp) pp = &(*pp)->next;
        *pp = e;
    }
}

mb_method_entry_t *mb_objc_info_find_method(mb_class_info_t *info,
                                            const char *name) {
    if (!info || !name) return NULL;
    const char *sel = mb_objc_intern_sel(name);
    for (mb_method_entry_t *e = info->methods; e; e = e->next)
        if (e->name == sel || strcmp(e->name, name) == 0) return e;
    return NULL;
}

mb_method_entry_t *mb_objc_find_own_method(mb_class_t *cls, const char *name) {
    mb_class_info_t *info = mb_objc_register_info(cls);
    return mb_objc_info_find_method(info, name);
}

static int mb_imp_kind_from_types(const char *types) {
    if (!types) return MB_IMP_HOST_NORMAL;
    while (*types == 'r' || *types == 'n' || *types == 'N' ||
           *types == 'o' || *types == 'O' || *types == 'R' || *types == 'V')
        types++;
    while (*types >= '0' && *types <= '9') types++;
    if (*types == 'd') return MB_IMP_HOST_DOUBLE;
    if (*types == 'f') return MB_IMP_HOST_FLOAT;
    return MB_IMP_HOST_NORMAL;
}

void mb_objc_host_add_methods(mb_class_t *cls, int is_meta,
                              const mb_host_method_t *methods) {
    if (!cls || !methods) return;
    mb_class_info_t *info = NULL;
    if (is_meta)
        info = mb_objc_register_info(cls->isa ? cls->isa : cls);
    else
        info = mb_objc_register_info(cls);
    if (!info) return;
    for (const mb_host_method_t *m = methods; m->name; m++) {
        mb_objc_info_add_method(info, m->name, m->types, m->imp,
                                mb_imp_kind_from_types(m->types), 0, 0);
    }
}

mb_class_t *mb_objc_host_class_create(const char *name, mb_class_t *super,
                                      uint32_t instance_size,
                                      const mb_host_method_t *methods) {
    mb_class_t *meta = (mb_class_t *)calloc(1, sizeof(*meta));
    mb_class_t *cls = (mb_class_t *)calloc(1, sizeof(*cls));
    mb_class_ro_t *mro = (mb_class_ro_t *)calloc(1, sizeof(*mro));
    mb_class_ro_t *cro = (mb_class_ro_t *)calloc(1, sizeof(*cro));
    if (!meta || !cls || !mro || !cro) {
        free(meta); free(cls); free(mro); free(cro);
        return NULL;
    }
    mb_class_ro_t *sro = super ? mb_objc_class_ro(super) : NULL;
    uint32_t start = sro ? sro->instanceSize : 0;

    mro->flags = MB_RO_HOST | MB_RO_META;
    mro->instanceStart = (uint32_t)sizeof(mb_class_t);
    mro->instanceSize = (uint32_t)sizeof(mb_class_t);
    mro->name = strdup(name);

    cro->flags = MB_RO_HOST | (super ? 0u : MB_RO_ROOT);
    cro->instanceStart = start;
    cro->instanceSize = instance_size > start ? instance_size : start + 8;
    cro->name = strdup(name);

    meta->isa = super ? super->isa : meta;
    meta->superclass = super ? super->isa : NULL;
    meta->data = (uintptr_t)mro;

    cls->isa = meta;
    cls->superclass = super;
    cls->data = (uintptr_t)cro;

    mb_objc_register_info(meta);
    mb_objc_register_info(cls);
    if (methods) mb_objc_host_add_methods(cls, 0, methods);
    return cls;
}

static mb_class_t *mb_find_class_by_name(const char *name, int meta) {
    mb_class_info_t *info = mb_objc_info_for_name(name, meta);
    if (info) return info->cls;
    mb_class_t *c = mb_foundation_class_named(name);
    if (c) {
        if (meta && !mb_objc_is_meta_class(c)) return c->isa;
        return c;
    }
    return NULL;
}

void *objc_getClass(const char *name) { return mb_find_class_by_name(name, 0); }
void *objc_lookUpClass(const char *name) { return mb_find_class_by_name(name, 0); }
void *objc_getMetaClass(const char *name) {
    mb_class_t *c = mb_find_class_by_name(name, 0);
    return c ? c->isa : NULL;
}
mb_objc_class_t mb_objc_get_class(const char *name) { return objc_getClass(name); }

void *objc_allocateClassPair(void *super, const char *name, size_t extra) {
    if (!name || !*name) return NULL;
    mb_objc_runtime_init();
    if (mb_objc_info_for_name(name, 0)) return NULL; /* name already taken */
    mb_class_t *s = (mb_class_t *)super;
    mb_class_ro_t *sro = s ? mb_objc_class_ro(s) : NULL;
    uint32_t ssize = sro ? sro->instanceSize : 0;
    if (extra > (size_t)(0xffffffffu - ssize)) return NULL;
    /* Host-created class pair; instance layout starts after the superclass
     * (mb_objc_host_class_create keeps at least 8 extra bytes for isa). */
    return mb_objc_host_class_create(name, s, ssize + (uint32_t)extra, NULL);
}

void objc_registerClassPair(void *cls) {
    if (!cls) return;
    mb_objc_runtime_init();
    mb_objc_register_info((mb_class_t *)cls);
}

void *object_getClass(void *obj) {
    if (!obj) return NULL;
    return *(void **)obj;
}
const char *class_getName(void *cls) {
    mb_class_ro_t *ro = mb_objc_class_ro((mb_class_t *)cls);
    return ro && ro->name ? ro->name : "";
}
const char *object_getClassName(void *obj) {
    if (!obj) return "nil";
    mb_class_t *cls = *(mb_class_t **)obj;
    return class_getName(cls);
}
void *class_getSuperclass(void *cls) {
    if (!cls) return NULL;
    mb_class_t *c = (mb_class_t *)cls;
    if (c == NULL) return NULL;
    return c->superclass;
}
long long class_getInstanceSize(void *cls) {
    mb_class_ro_t *ro = mb_objc_class_ro((mb_class_t *)cls);
    return ro ? ro->instanceSize : 0;
}
int class_respondsToSelector(void *cls, void *sel) {
    if (!cls || !sel) return 0;
    mb_method_entry_t *m = (mb_method_entry_t *)mb_objc_lookup_method_entry(
        (mb_class_t *)cls, (const char *)sel);
    return m != NULL;
}

/* ------------------------------------------------------------------ allocation */

#define MB_OBJ_HDR 16
#define MB_REF_CAP 8192
typedef struct {
    void *obj;
    long long rc;
    int used;
    int pending;
    int removed;
} mb_ref_slot_t;
static mb_ref_slot_t g_refs[MB_REF_CAP];
static long g_live, g_allocs, g_frees, g_balance_errors;
/* Guest bump arena range (stack window bottom); objects/buffers allocated
 * there must not be passed to free() even after a guest thread moves the
 * engine's global stack-bounds window. */
static uint64_t g_arena_heap, g_arena_limit, g_arena_lo, g_arena_hi;

static size_t mb_ptr_hash(void *p) {
    uintptr_t x = (uintptr_t)p >> 4;
    x ^= x >> 33; x *= 0xff51afd7ed558ccdULL; x ^= x >> 33;
    return (size_t)x & (MB_REF_CAP - 1);
}

/* Refcount table: all access goes through mb_ref_find_locked() /
 * mb_ref_insert_locked() with mb_objc_lock() held. */
static mb_ref_slot_t *mb_ref_find_locked(void *obj) {
    if (!obj) return NULL;
    size_t i = mb_ptr_hash(obj);
    for (size_t n = 0; n < MB_REF_CAP; n++) {
        mb_ref_slot_t *s = &g_refs[(i + n) & (MB_REF_CAP - 1)];
        if (!s->used && !s->removed) return NULL;
        if (s->used && s->obj == obj) return s;
    }
    return NULL;
}

static mb_ref_slot_t *mb_ref_insert_locked(void *obj, long long rc) {
    size_t i = mb_ptr_hash(obj);
    for (size_t n = 0; n < MB_REF_CAP; n++) {
        mb_ref_slot_t *s = &g_refs[(i + n) & (MB_REF_CAP - 1)];
        if (!s->used) {
            s->obj = obj; s->rc = rc; s->used = 1;
            s->pending = 0; s->removed = 0;
            return s;
        }
    }
    return NULL;
}

void *mb_objc_alloc_raw(mb_class_t *cls, size_t extra) {
    mb_class_ro_t *ro = mb_objc_class_ro(cls);
    if (!ro) return NULL;
    size_t size = ro->instanceSize;
    if (size < sizeof(void *)) size = sizeof(void *);
    unsigned char *raw = (unsigned char *)mb_objc_guest_alloc(MB_OBJ_HDR + size + extra);
    if (!raw) return NULL;
    void *obj = raw + MB_OBJ_HDR;
    *(mb_class_t **)obj = cls;
    mb_objc_lock();
    int ok = mb_ref_insert_locked(obj, 1) != NULL;
    if (ok) { g_live++; g_allocs++; }
    mb_objc_unlock();
    if (!ok) return NULL;
    return obj;
}

void *objc_alloc(void *cls) { return mb_objc_alloc_raw((mb_class_t *)cls, 0); }
void *objc_allocWithZone(void *cls) { return objc_alloc(cls); }
void *class_createInstance(void *cls, size_t extra) {
    return mb_objc_alloc_raw((mb_class_t *)cls, extra);
}
void *objc_alloc_init(void *cls) {
    void *obj = objc_alloc(cls);
    if (!obj || !cls) return obj;
    mb_method_entry_t *m = mb_objc_lookup_method_entry((mb_class_t *)cls, "init");
    if (m && m->imp_kind == MB_IMP_GUEST) {
        /* A guest init cannot be called from host C; run it as a stub hook
         * before the first message sent to the new object. */
        mb_objc_set_init_hook(obj, (mb_class_t *)cls, m);
        return obj;
    }
    if (m) {
        typedef uint64_t (*fn6_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                                  uint64_t, uint64_t);
        fn6_t fn;
        memcpy(&fn, &m->imp, sizeof(fn));
        uint64_t r = fn((uint64_t)(uintptr_t)obj,
                        (uint64_t)(uintptr_t)mb_objc_intern_sel("init"),
                        0, 0, 0, 0);
        if (r) obj = (void *)(uintptr_t)r;
    }
    return obj;
}

void *mb_objc_retain_internal(void *obj) {
    if (!obj) return NULL;
    mb_objc_lock();
    mb_ref_slot_t *s = mb_ref_find_locked(obj);
    if (s && s->rc >= 0) s->rc++;
    mb_objc_unlock();
    return obj;
}

static void mb_objc_free_raw(void *obj) {
    if (!obj) return;
    unsigned char *raw = (unsigned char *)obj - MB_OBJ_HDR;
    mb_objc_lock();
    mb_ref_slot_t *s = mb_ref_find_locked(obj);
    if (s) { s->used = 0; s->removed = 1; s->obj = NULL; }
    g_live--; g_frees++;
    mb_objc_unlock();
    uint64_t lo = 0, hi = 0;
    mb_stack_bounds(&lo, &hi);
    int in_stack = lo && (uintptr_t)raw >= lo && (uintptr_t)raw < hi;
    int in_arena = g_arena_lo && (uintptr_t)raw >= g_arena_lo &&
                   (uintptr_t)raw < g_arena_hi;
    if (!in_stack && !in_arena)
        free(raw);
}

void mb_objc_destroy_object(void *obj) {
    if (!obj) return;
    mb_objc_kvo_object_cleanup(obj);
    mb_objc_bridge_object_cleanup(obj);
    mb_objc_assoc_remove_all(obj);
    mb_blocks_object_cleanup(obj);
    mb_objc_object_cleanup(obj);
    mb_objc_free_raw(obj);
}

/* After the (optional) guest -dealloc, ARC's hidden `.cxx_destruct` method
 * releases the object's strong ivars; then the object is destroyed. */
void mb_objc_schedule_destruct(void *obj) {
    if (!obj) return;
    mb_class_t *cls = NULL;
    memcpy(&cls, obj, sizeof(cls));
    mb_method_entry_t *d =
        cls ? mb_objc_lookup_method_entry(cls, ".cxx_destruct") : NULL;
    if (d && d->imp_kind == MB_IMP_GUEST) {
        mb_objc_set_destruct_hook(obj, d);
        return;
    }
    mb_objc_destroy_object(obj);
}

void mb_objc_dealloc_enqueue(void *obj) {
    if (!obj) return;
    int already = 0;
    mb_objc_lock();
    mb_ref_slot_t *s = mb_ref_find_locked(obj);
    if (s) {
        if (s->pending) already = 1;
        else s->pending = 1;
    }
    mb_objc_unlock();
    if (already) return;
    mb_objc_weak_zero(obj);

    mb_class_t *cls = *(mb_class_t **)obj;
    mb_method_entry_t *m = (mb_method_entry_t *)mb_objc_lookup_method_entry(cls, "dealloc");
    if (m && m->imp_kind == MB_IMP_GUEST) {
        mb_objc_set_dealloc_hook(obj, cls, m);
        return;
    }
    mb_objc_schedule_destruct(obj);
}

void mb_objc_release_internal(void *obj) {
    if (!obj) return;
    int zero = 0;
    mb_objc_lock();
    mb_ref_slot_t *s = mb_ref_find_locked(obj);
    if (s && s->rc > 0) {
        s->rc--;
        if (s->rc == 0) zero = 1;
    }
    mb_objc_unlock();
    if (zero) mb_objc_dealloc_enqueue(obj);
}

long mb_objc_refcount(void *obj) {
    mb_objc_lock();
    mb_ref_slot_t *s = mb_ref_find_locked(obj);
    long rc = s ? (long)s->rc : -1;
    mb_objc_unlock();
    return rc;
}

/* Retain while mb_objc_lock() is held (objc_loadWeakRetained): fails when
 * the object is already at refcount 0; untracked objects stay as-is. */
void *mb_objc_retain_locked(void *obj) {
    if (!obj) return NULL;
    mb_ref_slot_t *s = mb_ref_find_locked(obj);
    if (!s) return obj;
    if (s->rc <= 0) return NULL;
    s->rc++;
    return obj;
}

/* Guest-visible bump arena at the bottom of the guest stack. The interpreter's
 * mem_ok only accepts image and stack addresses, so C strings and NSData
 * bytes returned to guest code must live here rather than in host malloc. */
void *mb_objc_guest_alloc(size_t n) {
    n = (n + 15) & ~(size_t)15;
    if (!n) n = 16;
    mb_objc_lock();
    if (!g_arena_heap) {
        uint64_t lo = 0, hi = 0;
        mb_stack_bounds(&lo, &hi);
        if (lo && hi > lo + 0x2000) {
            g_arena_heap = (lo + 0x400 + 15) & ~(uint64_t)15;
            g_arena_lo = g_arena_heap;
            g_arena_limit = hi - 0x1000;
            g_arena_hi = g_arena_limit;
        }
    }
    void *p = NULL;
    if (g_arena_heap && g_arena_heap + n <= g_arena_limit) {
        p = (void *)(uintptr_t)g_arena_heap;
        g_arena_heap += n;
    }
    mb_objc_unlock();
    if (p) {
        memset(p, 0, n);
        return p;
    }
    return calloc(1, n);
}

int mb_objc_guest_ptr(const void *p) {
    uintptr_t a = (uintptr_t)p;
    return g_arena_lo && a >= g_arena_lo && a < g_arena_hi;
}

void mb_objc_debug_dump(void) {
    for (size_t i = 0; i < g_ninfos; i++) {
        mb_class_info_t *info = g_infos[i];
        if (info->host) continue;
        fprintf(stderr, "objcdbg %s%s methods:", info->name ? info->name : "?",
                info->is_meta ? "*" : "");
        int count = 0;
        for (mb_method_entry_t *e = info->methods; e; e = e->next) {
            if (count < 16) fprintf(stderr, " %s(%d)", e->name, e->imp_kind);
            count++;
        }
        fprintf(stderr, " [%d]\n", count);
    }
}

long mb_objc_live_object_count(void) {
    mb_objc_lock();
    long v = g_live;
    mb_objc_unlock();
    return v;
}
long mb_objc_total_alloc_count(void) {
    mb_objc_lock();
    long v = g_allocs;
    mb_objc_unlock();
    return v;
}
long mb_objc_total_free_count(void) {
    mb_objc_lock();
    long v = g_frees;
    mb_objc_unlock();
    return v;
}
long mb_objc_balance_error_count(void) {
    mb_objc_lock();
    long v = g_balance_errors;
    mb_objc_unlock();
    return v;
}

/* ------------------------------------------------------------------ lifecycle */

void mb_objc_runtime_init(void) {
    static int inited;
    if (inited) return;
    inited = 1;
    mb_objc_lock_init();
    mb_foundation_init();
    mb_blocks_init();
    mb_objc_protocols_init();
    mb_objc_properties_init();
}

int mb_objc_eq(void *a, void *b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    return mb_objc_objects_equal(a, b);
}

/* Rewrite __objc_selrefs entries from cstring pointers to canonical SELs. */
int mb_objc_selreg_rewrite_selrefs_at(uint64_t addr, uint64_t count) {
    if (!addr && count) return -1;
    if (count > 65536) return -1;
    for (uint64_t i = 0; i < count; i++) {
        char **slot = (char **)(uintptr_t)(addr + i * 8);
        char *name = *slot;
        if (!name) continue;
        *slot = (char *)mb_objc_intern_sel(name);
    }
    return 0;
}

int mb_objc_selreg_rewrite_selrefs(void *img) {
    uint64_t addr = 0, count = 0;
    if (mb_objc_objc_sections(img, NULL, NULL, &addr, &count,
                              NULL, NULL, NULL, NULL) != 0 ||
        !addr || !count)
        return 0;
    mb_objc_selreg_rewrite_selrefs_at(addr, count);
    return 0;
}

void *mb_objc_get_args_snapshot(void) { return mb_objc_fp_snapshot(); }
