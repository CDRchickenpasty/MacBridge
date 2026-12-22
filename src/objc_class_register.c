/*
 * objc_class_register.c — Mach-O section discovery, __objc_classlist
 * registration, +load collection, per-image registration
 * (mb_objc_register_image) and the lazy hook protocol
 * (+load, +initialize, dealloc).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include "objc_internal.h"

typedef struct {
    uint32_t magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags,
        reserved;
} mb_mh64_t;

typedef struct {
    uint32_t cmd, cmdsize;
    char segname[16];
    uint64_t vmaddr, vmsize, fileoff, filesize;
    uint32_t maxprot, initprot, nsects, flags;
} mb_lc_seg64_t;

typedef struct {
    char sectname[16];
    char segname[16];
    uint64_t addr, size;
    uint32_t offset, align, reloff, nreloc, flags, reserved1, reserved2,
        reserved3;
} mb_lc_sect64_t;

/* ------------------------------------------------------------------------
 * Section readout adapter for agent B's dyld contract (src/mb_dyld.h):
 *   mb_dyld_get_section(handle_or_img, seg, sect, &data, &size)
 *     returns 1 when present, 0 when absent, negative MB_ERR_* for a bad handle
 *   mb_dyld_objc_sections(handle_or_img, &classlist, &classlist_count,
 *                         &selrefs, &selrefs_count,
 *                         &protolist, &protolist_count,
 *                         &cstring, &cstring_count)
 *     returns MB_OK (0) on success; missing sections give NULL/0.
 * handle_or_img == NULL means the main image.  List counts are pointer-entry
 * counts; the cstring count is a byte count (__TEXT,__objc_methname).  Every
 * returned pointer is the slid/mapped section address.
 *
 * Reads are strict per handle: a non-NULL image/handle is read through the
 * contract and never falls back to the main image (an invalid handle is
 * reported as MB_ERR_FORMAT).  The local Mach-O scan below is the fallback
 * only for a tree without mb_dyld.h.
 * ---------------------------------------------------------------------- */
#if defined(__has_include)
#  if __has_include("mb_dyld.h")
#    include "mb_dyld.h"
#    ifndef MB_DYLD_OBJC_SECTIONS_AVAILABLE
#      define MB_DYLD_OBJC_SECTIONS_AVAILABLE 1
#    endif
#  endif
#endif

#if !defined(MB_DYLD_OBJC_SECTIONS_AVAILABLE)
static int mb_name16_eq(const char *a, const char *b) {
    return strncmp(a, b, 16) == 0;
}
#endif

int mb_objc_find_macho_section(void *img_v, const char *seg, const char *sect,
                               uint64_t *addr, uint64_t *size) {
#if defined(MB_DYLD_OBJC_SECTIONS_AVAILABLE)
    void *data = NULL;
    size_t bytes = 0;
    if (!seg || !sect) return -1;
    int r = mb_dyld_get_section(img_v, seg, sect, &data, &bytes);
    if (r != 1 || !data || bytes == 0) return -1;
    if (addr) *addr = (uint64_t)(uintptr_t)data;
    if (size) *size = (uint64_t)bytes;
    return 0;
#else
    mb_image_t *img = (mb_image_t *)img_v;
    if (!img || !img->buf || img->size < sizeof(mb_mh64_t) + img->slice_off)
        return -1;
    const unsigned char *base = img->buf + img->slice_off;
    size_t avail = img->size - img->slice_off;
    mb_mh64_t mh;
    memcpy(&mh, base, sizeof(mh));
    if (mh.magic != MH_MAGIC_64) return -1;
    size_t off = sizeof(mb_mh64_t);
    for (uint32_t i = 0; i < mh.ncmds; i++) {
        if (off + sizeof(mb_lc_seg64_t) > avail) return -1;
        uint32_t cmd, cmdsize;
        memcpy(&cmd, base + off, 4);
        memcpy(&cmdsize, base + off + 4, 4);
        if (cmdsize < 8 || off + cmdsize > avail) return -1;
        if (cmd == LC_SEGMENT_64) {
            mb_lc_seg64_t sg;
            memcpy(&sg, base + off, sizeof(sg));
            for (uint32_t s = 0; s < sg.nsects; s++) {
                size_t so = off + sizeof(sg) + (size_t)s * sizeof(mb_lc_sect64_t);
                if (so + sizeof(mb_lc_sect64_t) > off + cmdsize) break;
                mb_lc_sect64_t sc;
                memcpy(&sc, base + so, sizeof(sc));
                if (mb_name16_eq(sc.segname, seg) &&
                    mb_name16_eq(sc.sectname, sect)) {
                    if (addr) *addr = sc.addr;
                    if (size) *size = sc.size;
                    return 0;
                }
            }
        }
        off += cmdsize;
    }
    return -1;
#endif
}

int mb_objc_objc_sections(void *img,
                          uint64_t *classlist, uint64_t *classlist_count,
                          uint64_t *selrefs, uint64_t *selrefs_count,
                          uint64_t *protolist, uint64_t *protolist_count,
                          uint64_t *cstring, uint64_t *cstring_count) {
    if (classlist) *classlist = 0;
    if (classlist_count) *classlist_count = 0;
    if (selrefs) *selrefs = 0;
    if (selrefs_count) *selrefs_count = 0;
    if (protolist) *protolist = 0;
    if (protolist_count) *protolist_count = 0;
    if (cstring) *cstring = 0;
    if (cstring_count) *cstring_count = 0;
#if defined(MB_DYLD_OBJC_SECTIONS_AVAILABLE)
    void *cl = NULL, *sr = NULL, *pl = NULL, *cs = NULL;
    size_t clc = 0, src = 0, plc = 0, csc = 0;
    int rc = mb_dyld_objc_sections(img, &cl, &clc, &sr, &src,
                                    &pl, &plc, &cs, &csc);
    if (rc != 0) return -1;
    if (classlist) *classlist = (uint64_t)(uintptr_t)cl;
    if (classlist_count) *classlist_count = (uint64_t)clc;
    if (selrefs) *selrefs = (uint64_t)(uintptr_t)sr;
    if (selrefs_count) *selrefs_count = (uint64_t)src;
    if (protolist) *protolist = (uint64_t)(uintptr_t)pl;
    if (protolist_count) *protolist_count = (uint64_t)plc;
    if (cstring) *cstring = (uint64_t)(uintptr_t)cs;
    if (cstring_count) *cstring_count = (uint64_t)csc;
    return 0;
#else
    uint64_t a = 0, sz = 0;
    if (mb_objc_find_macho_section(img, "__DATA", "__objc_classlist",
                                   &a, &sz) == 0) {
        if (classlist) *classlist = a;
        if (classlist_count) *classlist_count = sz / 8;
    }
    if (mb_objc_find_macho_section(img, "__DATA", "__objc_selrefs",
                                   &a, &sz) == 0) {
        if (selrefs) *selrefs = a;
        if (selrefs_count) *selrefs_count = sz / 8;
    }
    if (mb_objc_find_macho_section(img, "__DATA", "__objc_protolist",
                                   &a, &sz) == 0) {
        if (protolist) *protolist = a;
        if (protolist_count) *protolist_count = sz / 8;
    }
    if (mb_objc_find_macho_section(img, "__TEXT", "__objc_methname",
                                   &a, &sz) == 0) {
        if (cstring) *cstring = a;
        if (cstring_count) *cstring_count = sz;
    }
    return 0;
#endif
}

/* __objc_catlist is not part of the ObjC section bundle; read it through
 * mb_dyld_get_section (contract) or the local Mach-O scan fallback. */
int mb_objc_catlist(void *handle_or_img, void *local_img, uint64_t *addr,
                    uint64_t *count) {
    if (addr) *addr = 0;
    if (count) *count = 0;
#if defined(MB_DYLD_OBJC_SECTIONS_AVAILABLE)
    (void)local_img;
    void *data = NULL;
    size_t bytes = 0;
    int r = mb_dyld_get_section(handle_or_img, "__DATA", "__objc_catlist",
                                &data, &bytes);
    if (r < 0) return -1;
    if (r == 1 && data && bytes) {
        if (addr) *addr = (uint64_t)(uintptr_t)data;
        if (count) *count = (uint64_t)(bytes / 8);
        return 0;
    }
    data = NULL;
    bytes = 0;
    r = mb_dyld_get_section(handle_or_img, "__DATA_CONST", "__objc_catlist",
                            &data, &bytes);
    if (r < 0) return -1;
    if (r == 1 && data && bytes) {
        if (addr) *addr = (uint64_t)(uintptr_t)data;
        if (count) *count = (uint64_t)(bytes / 8);
    }
    return 0;
#else
    uint64_t a = 0, sz = 0;
    if (!local_img) return -1;
    if (mb_objc_find_macho_section(local_img, "__DATA", "__objc_catlist",
                                   &a, &sz) == 0 ||
        mb_objc_find_macho_section(local_img, "__DATA_CONST", "__objc_catlist",
                                   &a, &sz) == 0) {
        if (a && sz) {
            if (addr) *addr = a;
            if (count) *count = sz / 8;
        }
    }
    return 0;
#endif
}

/* ---------------------------------------------------------- hook protocol */

typedef struct {
    mb_class_t *cls;          /* class object to pass as self */
    mb_method_entry_t *m;
    int is_dealloc;
    void *dealloc_obj;
} mb_hook_t;

static mb_hook_t g_load_q[512];
static int g_nloads, g_load_pos;
static mb_hook_t g_dealloc_q[512];
static int g_ndealloc, g_dealloc_pos;
static mb_hook_t g_init_q[512];
static int g_ninit, g_init_pos;
static mb_hook_t g_cxx_q[512];
static int g_ncxx, g_cxx_pos;
static int g_hook_active;
static void *g_dealloc_active_obj;
static void *g_cxx_active_obj;

/* +initialize thread safety: one initializing class at a time, guarded by
 * a condition variable; other threads wait for the initializing thread to
 * finish before dispatching their message. */
static pthread_mutex_t g_init_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_init_cond = PTHREAD_COND_INITIALIZER;
static mb_class_info_t *g_init_running_info;
static unsigned long g_init_running_thread;

static void mb_init_finish_current(void) {
    unsigned long me = (unsigned long)pthread_self();
    pthread_mutex_lock(&g_init_lock);
    if (g_init_running_info && g_init_running_thread == me) {
        mb_class_info_t *ci = g_init_running_info;
        g_init_running_info = NULL;
        g_init_running_thread = 0;
        ci->init_state = 2;
        ci->init_owner = 0;
        pthread_cond_broadcast(&g_init_cond);
    }
    pthread_mutex_unlock(&g_init_lock);
}

static int mb_sel_eq(const char *a, const char *b) {
    return a && b && strcmp(a, b) == 0;
}

static void mb_objc_queue_loads_for(uint64_t cl_addr, uint64_t count) {
    if (!cl_addr && count) return;
    /* Sort non-meta, non-host classes by superclass depth so superclass
     * +load runs before subclass +load (stable by name within a depth). */
    size_t n = 0;
    mb_class_info_t **classes = NULL;
    if (!count) return;
    if (count > 65536) count = 65536;
    classes = (mb_class_info_t **)calloc((size_t)count, sizeof(*classes));
    if (!classes) return;
    for (uint64_t i = 0; i < count; i++) {
        mb_class_t *cls = *(mb_class_t *const *)(uintptr_t)(cl_addr + i * 8);
        if (!cls) continue;
        mb_class_info_t *info = mb_objc_register_info(cls);
        if (!info || info->is_meta || info->host) continue;
        classes[n++] = info;
    }
    /* insertion sort by depth (superclasses lower depth) then name */
    for (size_t i = 1; i < n; i++) {
        mb_class_info_t *key = classes[i];
        int kd = 0;
        for (mb_class_t *c = key->cls->superclass; c; c = c->superclass) {
            if (++kd > 1000) break;
        }
        size_t j = i;
        while (j > 0) {
            mb_class_info_t *prev = classes[j - 1];
            int pd = 0;
            for (mb_class_t *c = prev->cls->superclass; c; c = c->superclass) {
                if (++pd > 1000) break;
            }
            if (pd < kd || (pd == kd && strcmp(prev->name, key->name) <= 0))
                break;
            classes[j] = classes[j - 1];
            j--;
        }
        classes[j] = key;
    }
    for (size_t i = 0; i < n && g_nloads < 512; i++) {
        mb_class_info_t *ci = classes[i];
        if (!ci || !ci->cls || !ci->cls->isa) continue;
        mb_class_info_t *mi = mb_objc_register_info(ci->cls->isa);
        if (!mi) continue;
        for (int pass = 0; pass < 2; pass++) {
            for (mb_method_entry_t *e = mi->methods; e && g_nloads < 512;
                 e = e->next) {
                if ((pass == 0) != (e->category == 0)) continue;
                if (mb_sel_eq(e->name, "load")) {
                    g_load_q[g_nloads].cls = ci->cls;
                    g_load_q[g_nloads].m = e;
                    g_load_q[g_nloads].is_dealloc = 0;
                    g_load_q[g_nloads].dealloc_obj = NULL;
                    if (getenv("MB_OBJC_DEBUG"))
                        fprintf(stderr, "objc: load enqueue %s sel from %s%s\n",
                                e->name ? e->name : "?",
                                ci->name ? ci->name : "?",
                                e->category ? " (category)" : "");
                    g_nloads++;
                }
            }
        }
    }
    free(classes);
}

void mb_objc_collect_loads(void) {
    g_nloads = g_load_pos = 0;
    (void)mb_objc_collect_loads_for(mb_objc_bootstrap_image());
}

int mb_objc_collect_loads_for(void *img) {
    uint64_t addr = 0, count = 0;
    if (mb_objc_objc_sections(img, &addr, &count, NULL, NULL,
                              NULL, NULL, NULL, NULL) != 0)
        return -1;
    if (addr && count) mb_objc_queue_loads_for(addr, count);
    return 0;
}

void mb_objc_set_dealloc_hook(void *obj, mb_class_t *cls, const mb_method_entry_t *m) {
    if (g_ndealloc >= 512) {
        mb_objc_schedule_destruct(obj);
        return;
    }
    g_dealloc_q[g_ndealloc].dealloc_obj = obj;
    g_dealloc_q[g_ndealloc].cls = cls;
    g_dealloc_q[g_ndealloc].m = (mb_method_entry_t *)m;
    g_dealloc_q[g_ndealloc].is_dealloc = 1;
    g_ndealloc++;
}

/* ARC ivar destruction runs after the (optional) guest -dealloc; clang
 * emits it as the hidden `.cxx_destruct` method, which releases the
 * object's strong ivars (objc_storeStrong) and weak/retained captures. */
void mb_objc_set_destruct_hook(void *obj, mb_method_entry_t *m) {
    if (g_ncxx >= 512) {
        mb_objc_destroy_object(obj);
        return;
    }
    g_cxx_q[g_ncxx].dealloc_obj = obj;
    g_cxx_q[g_ncxx].cls = NULL;
    g_cxx_q[g_ncxx].m = m;
    g_cxx_q[g_ncxx].is_dealloc = 0;
    g_ncxx++;
}

void mb_objc_set_init_hook(void *obj, mb_class_t *cls, const mb_method_entry_t *m) {
    if (!obj || !m || g_ninit >= 512) return;
    g_init_q[g_ninit].dealloc_obj = obj;
    g_init_q[g_ninit].cls = cls;
    g_init_q[g_ninit].m = (mb_method_entry_t *)m;
    g_init_q[g_ninit].is_dealloc = 0;
    g_ninit++;
}

static mb_method_entry_t *mb_find_own_initialize(mb_class_t *cls) {
    if (!cls || !cls->isa) return NULL;
    mb_class_info_t *mi = mb_objc_register_info(cls->isa);
    return mb_objc_info_find_method(mi, "initialize");
}

int mb_objc_try_hook(mb_lookup_out_t *out) {
    if (g_hook_active) return 0;
    if (g_dealloc_pos < g_ndealloc) {
        mb_hook_t *h = &g_dealloc_q[g_dealloc_pos++];
        if (!h->dealloc_obj || !h->m) {
            if (h->dealloc_obj) mb_objc_schedule_destruct(h->dealloc_obj);
            return 0;
        }
        g_hook_active = 1;
        g_dealloc_active_obj = h->dealloc_obj;
        out->imp = (uint64_t)(uintptr_t)h->m->imp;
        out->kind = MB_IMP_HOOK;
        out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
        out->self = (uint64_t)(uintptr_t)h->dealloc_obj;
        out->sel = (uint64_t)(uintptr_t)mb_objc_intern_sel("dealloc");
        return 1;
    }
    if (g_cxx_pos < g_ncxx) {
        mb_hook_t *h = &g_cxx_q[g_cxx_pos++];
        if (!h->dealloc_obj || !h->m) {
            if (h->dealloc_obj) mb_objc_destroy_object(h->dealloc_obj);
            return 0;
        }
        g_hook_active = 1;
        g_cxx_active_obj = h->dealloc_obj;
        out->imp = (uint64_t)(uintptr_t)h->m->imp;
        out->kind = MB_IMP_HOOK;
        out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
        out->self = (uint64_t)(uintptr_t)h->dealloc_obj;
        out->sel = (uint64_t)(uintptr_t)mb_objc_intern_sel(".cxx_destruct");
        return 1;
    }
    if (g_load_pos < g_nloads) {
        mb_hook_t *h = &g_load_q[g_load_pos++];
        if (!h->cls || !h->m) { return 0; }
        g_hook_active = 1;
        out->imp = (uint64_t)(uintptr_t)h->m->imp;
        out->kind = MB_IMP_HOOK;
        out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
        out->self = (uint64_t)(uintptr_t)h->cls;
        out->sel = (uint64_t)(uintptr_t)mb_objc_intern_sel("load");
        return 1;
    }
    if (g_init_pos < g_ninit) {
        mb_hook_t *h = &g_init_q[g_init_pos++];
        if (!h->dealloc_obj || !h->m) return 0;
        g_hook_active = 1;
        out->imp = (uint64_t)(uintptr_t)h->m->imp;
        out->kind = MB_IMP_HOOK;
        out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
        out->self = (uint64_t)(uintptr_t)h->dealloc_obj;
        out->sel = (uint64_t)(uintptr_t)mb_objc_intern_sel("init");
        return 1;
    }
    return 0;
}

void mb_objc_hook_done(void) {
    mb_init_finish_current();
    if (g_dealloc_active_obj) {
        void *obj = g_dealloc_active_obj;
        g_dealloc_active_obj = NULL;
        mb_objc_schedule_destruct(obj);
    }
    if (g_cxx_active_obj) {
        void *obj = g_cxx_active_obj;
        g_cxx_active_obj = NULL;
        mb_objc_destroy_object(obj);
    }
    g_hook_active = 0;
}

int mb_objc_prepare_initialize(uint64_t receiver, mb_lookup_out_t *out) {
    unsigned long me = (unsigned long)pthread_self();
    if (!receiver) return 0;
    if (g_hook_active) {
        if (!g_init_running_info) return 0;          /* load/dealloc/cxx hook */
        if (g_init_running_thread == me) return 0;   /* nested in our own */
    }
    mb_class_t *rcls = *(mb_class_t **)(uintptr_t)receiver;
    if (!rcls) return 0;
    mb_class_t *target = mb_objc_is_meta_class(rcls) ? (mb_class_t *)(uintptr_t)receiver
                                                     : rcls;
    mb_class_t *chain[256];
    int n = 0;
    for (mb_class_t *c = target; c && n < 256; c = c->superclass) {
        chain[n++] = c;
        if (c->superclass == c) break;
    }
    /* rootmost first */
    for (int i = n - 1; i >= 0; i--) {
        mb_class_t *c = chain[i];
        mb_class_info_t *ci = mb_objc_register_info(c);
        if (!ci) continue;
        mb_method_entry_t *m = mb_find_own_initialize(c);
        pthread_mutex_lock(&g_init_lock);
        while (ci->init_state == 1 && ci->init_owner != me)
            pthread_cond_wait(&g_init_cond, &g_init_lock);
        if (ci->init_state == 2) {
            pthread_mutex_unlock(&g_init_lock);
            continue;
        }
        if (m) {
            ci->init_state = 1;
            ci->init_owner = me;
            ci->initialized = 1;
            g_init_running_info = ci;
            g_init_running_thread = me;
            pthread_mutex_unlock(&g_init_lock);
            g_hook_active = 1;
            out->imp = (uint64_t)(uintptr_t)m->imp;
            out->kind = MB_IMP_HOOK;
            out->fp_ptr = (uint64_t)(uintptr_t)mb_objc_fp_snapshot();
            out->self = (uint64_t)(uintptr_t)c;
            out->sel = (uint64_t)(uintptr_t)mb_objc_intern_sel("initialize");
            return 1;
        }
        ci->init_state = 2;
        ci->init_owner = 0;
        ci->initialized = 1;
        pthread_mutex_unlock(&g_init_lock);
    }
    return 0;
}

/* ------------------------------------------------------ image registration */

static void *g_bootstrap_image;
/* Image whose classes are being registered right now: dyld registers the
 * main image's ObjC metadata during link, before mb_appkit_set_link_ctx /
 * mb_objc_bootstrap, so segment appends made while synthesizing (the
 * struct-getter trampoline page) fall back to this image. */
static void *g_reg_image;

void *mb_objc_bootstrap_image(void) { return g_bootstrap_image; }
void *mb_objc_registration_image(void) { return g_reg_image; }

/* Per-image registration: walk protocols -> selrefs -> classes
 * (superclass-first through mb_objc_register_info's recursion) ->
 * categories -> queue +load.  Idempotent per image/handle/classlist. */
static void *mb_objc_resolve_handle(void *handle_or_img) {
#if defined(MB_DYLD_OBJC_SECTIONS_AVAILABLE)
    if (!handle_or_img) return (void *)mb_dyld_main_image();
    return handle_or_img;
#else
    if (!handle_or_img) return g_bootstrap_image;
    return handle_or_img;
#endif
}

typedef struct {
    void *handle;
    void *resolved;
    uint64_t classlist;
} mb_objc_img_reg_t;
static mb_objc_img_reg_t g_img_regs[32];
static int g_nimg_regs;

int mb_objc_register_sections_full(uint64_t classlist,
                                   uint64_t classlist_count,
                                   uint64_t selrefs, uint64_t selrefs_count,
                                   uint64_t protolist,
                                   uint64_t protolist_count,
                                   uint64_t catlist, uint64_t catlist_count) {
    mb_objc_runtime_init();
    if (classlist_count > 65536 || selrefs_count > 65536 ||
        protolist_count > 65536 || catlist_count > 65536)
        return MB_ERR_FORMAT;
    if ((classlist_count && !classlist) || (selrefs_count && !selrefs) ||
        (protolist_count && !protolist) || (catlist_count && !catlist))
        return MB_ERR_FORMAT;
    for (uint64_t i = 0; i < protolist_count; i++) {
        void *proto = *(void *const *)(uintptr_t)(protolist + i * 8);
        if (proto) mb_objc_register_protocol(proto);
    }
    if (selrefs && selrefs_count)
        mb_objc_selreg_rewrite_selrefs_at(selrefs, selrefs_count);
    for (uint64_t i = 0; i < classlist_count; i++) {
        mb_class_t *cls = *(mb_class_t *const *)(uintptr_t)(classlist + i * 8);
        if (cls) mb_objc_register_info(cls);
    }
    if (catlist && catlist_count)
        mb_objc_attach_categories_at(catlist, catlist_count);
    if (classlist && classlist_count)
        mb_objc_queue_loads_for(classlist, classlist_count);
    return MB_OK;
}

/* Test hook (6 guest arguments fit the shim-call register path; the
 * category list is read by mb_objc_register_image). */
int mb_objc_register_sections(uint64_t classlist, uint64_t classlist_count,
                              uint64_t selrefs, uint64_t selrefs_count,
                              uint64_t protolist, uint64_t protolist_count) {
    return mb_objc_register_sections_full(classlist, classlist_count,
                                          selrefs, selrefs_count,
                                          protolist, protolist_count,
                                          0, 0);
}

int mb_objc_register_image(void *handle_or_img) {
    mb_objc_runtime_init();
    void *resolved = mb_objc_resolve_handle(handle_or_img);
    uint64_t cl = 0, clc = 0, sr = 0, src = 0, pl = 0, plc = 0;
    if (mb_objc_objc_sections(handle_or_img, &cl, &clc, &sr, &src,
                              &pl, &plc, NULL, NULL) != 0)
        return MB_ERR_FORMAT;
    for (int i = 0; i < g_nimg_regs; i++) {
        if (resolved && g_img_regs[i].resolved == resolved) return MB_OK;
        if (cl && g_img_regs[i].classlist == cl) return MB_OK;
        if (!resolved && !cl && g_img_regs[i].handle == handle_or_img &&
            g_img_regs[i].resolved == NULL && g_img_regs[i].classlist == 0)
            return MB_OK;
    }
    uint64_t cat = 0, catc = 0;
    if (mb_objc_catlist(handle_or_img, resolved, &cat, &catc) != 0)
        return MB_ERR_FORMAT;
    void *prev_reg_image = g_reg_image;
    g_reg_image = resolved ? resolved : handle_or_img;
    int rc = mb_objc_register_sections_full(cl, clc, sr, src, pl, plc,
                                            cat, catc);
    g_reg_image = prev_reg_image;
    if (rc != MB_OK) return rc;
    if (g_nimg_regs < 32) {
        g_img_regs[g_nimg_regs].handle = handle_or_img;
        g_img_regs[g_nimg_regs].resolved = resolved;
        g_img_regs[g_nimg_regs].classlist = cl;
        g_nimg_regs++;
    }
    return MB_OK;
}

/* Legacy class-only walk kept for callers of the pre-register_image API. */
void mb_objc_install_class_registration(void *img) {
    if (!img) return;
    g_bootstrap_image = img;
    uint64_t addr = 0, count = 0;
    if (mb_objc_objc_sections(img, &addr, &count, NULL, NULL,
                              NULL, NULL, NULL, NULL) != 0 ||
        !addr || !count)
        return;
    for (uint64_t i = 0; i < count; i++) {
        mb_class_t *cls = *(mb_class_t **)(uintptr_t)(addr + i * 8);
        if (cls) mb_objc_register_info(cls);
    }
}

int mb_objc_bootstrap(void *img) {
    if (!img) return MB_ERR_FORMAT;
    mb_objc_runtime_init();
    g_bootstrap_image = img;
    mb_objc_kvo_attach_slots(img);
    int rc = mb_objc_register_image(img);
    if (rc != MB_OK) return rc;
    if (getenv("MB_OBJC_DEBUG")) mb_objc_debug_dump();
    return MB_OK;
}

int mb_objc_image_has_classes(void *img) {
    uint64_t addr = 0, count = 0;
    if (!img) return 0;
    if (mb_objc_objc_sections(img, &addr, &count, NULL, NULL,
                              NULL, NULL, NULL, NULL) != 0)
        return 0;
    return addr && count ? 1 : 0;
}
