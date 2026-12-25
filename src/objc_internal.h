/*
 * objc_internal.h — shared definitions for the MacBridge ObjC runtime and
 * minimal Foundation.  Layouts mirror clang/objc4's non-fragile ABI (ABI 2)
 * on 64-bit Darwin.
 */
#ifndef MB_OBJC_INTERNAL_H
#define MB_OBJC_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "macho.h"
#include "mb_objc.h"
#include "mb_foundation.h"
#include "mb_blocks.h"
#include "mb_objc_protocol.h"
#include "mb_objc_assoc.h"

/* Agent A threading substrate (src/mb_thread.h on main).  When the header is
 * present the refcount table, weak table and autorelease pool are serialised
 * through one mb_pthread_mutex_t; otherwise they stay single-threaded
 * (branch-local fallback for a tree without the header). */
#if defined(__has_include)
#  if __has_include("mb_thread.h")
#    include "mb_thread.h"
#    define MB_OBJC_HAVE_THREADS 1
#  endif
#endif
/* Agent A's mb_thread.h is present on main: the lock helpers below wrap
 * mb_pthread_once/mutex; the no-op single-threaded fallback compiles only
 * for a tree without the header. */
void mb_objc_lock_init(void);
void mb_objc_lock(void);
void mb_objc_unlock(void);

/* class_ro_t flags (clang-emitted ABI values) */
#define MB_RO_META               (1u << 0)
#define MB_RO_ROOT               (1u << 1)
#define MB_RO_HAS_CXX_STRUCTORS  (1u << 2)
#define MB_RO_HIDDEN             (1u << 4)
#define MB_RO_EXCEPTION          (1u << 5)
#define MB_RO_IS_ARC             (1u << 7)
#define MB_RO_HAS_CXX_DTOR_ONLY  (1u << 8)
#define MB_RO_HAS_WEAK_NO_ARC    (1u << 9)
/* Runtime-only bit marking classes/objects owned by this host runtime. */
#define MB_RO_HOST               (1u << 20)

/* Method list flags */
#define MB_ML_SMALL_FLAG   0x80000000u
#define MB_ML_DIRECT_FLAG  0x40000000u
#define MB_ML_FLAG_MASK    0xffff0003u

/* IMP kinds returned to the guest dispatch stub. */
enum {
    MB_IMP_HOST_NORMAL = 0,  /* host C IMP, x0 result */
    MB_IMP_HOST_DOUBLE = 1,  /* host C IMP returns double bits in x0 */
    MB_IMP_HOST_FLOAT  = 2,  /* host C IMP returns float bits in x0 */
    MB_IMP_GUEST       = 3,  /* guest ARM64 IMP: standard AAPCS64 result */
    MB_IMP_HOOK        = 4,  /* stub runs callSelf/callSel/callImp, then retries */
    MB_IMP_NONE        = 5,  /* no method found: stub returns nil */
};

typedef struct mb_class_t mb_class_t;

/* Host method descriptor used by Foundation setup. */
typedef struct mb_host_method {
    const char *name;
    const char *types;
    void *imp;
} mb_host_method_t;

typedef struct mb_class_ro_t {
    uint32_t flags;
    uint32_t instanceStart;
    uint32_t instanceSize;
    uint32_t reserved;
    const uint8_t *ivarLayout;
    const char *name;
    void *baseMethods;
    void *baseProtocols;
    const void *ivars;
    const uint8_t *weakIvarLayout;
    void *baseProperties;
} mb_class_ro_t;

struct mb_class_t {
    mb_class_t *isa;
    mb_class_t *superclass;
    void *cache;
    void *vtable;
    uintptr_t data;
};

typedef struct mb_method_entry {
    const char *name;      /* canonical SEL (interned string pointer) */
    const char *types;
    void *imp;
    int imp_kind;
    int category;          /* 1 if attached from a category */
    int category_seq;      /* attachment order (higher = attached later) */
    struct mb_method_entry *next;
} mb_method_entry_t;

typedef struct mb_class_info {
    mb_class_t *cls;
    mb_class_ro_t *ro;
    const char *name;
    int is_meta;
    int host;
    int initialized;
    int initialize_scheduled;
    int init_state;            /* 0 none, 1 initializing, 2 done */
    unsigned long init_owner;  /* host thread running +initialize */
    mb_method_entry_t *methods;   /* category methods prepended */
    struct mb_class_info *next;
} mb_class_info_t;

/* The scratch struct the guest stub passes to the lookup helper. */
typedef struct mb_lookup_out {
    uint64_t imp;      /* +0  */
    uint64_t kind;     /* +8  */
    uint64_t fp_ptr;   /* +16 */
    uint64_t self;     /* +24 */
    uint64_t sel;      /* +32 */
    uint64_t reserved; /* +40 */
} mb_lookup_out_t;

typedef struct mb_fp_snapshot {
    double d[8];
} mb_fp_snapshot_t;

extern mb_fp_snapshot_t *mb_objc_fp_snapshot(void);
/* Caller SP of the message send being dispatched (Apple ARM64 variadic ABI
 * stack arguments); set by the dispatch stub through the scratch struct. */
uint64_t mb_objc_vararg_stack(void);

/* Core runtime (objc_runtime.c) */
void mb_objc_runtime_init(void);
void *mb_objc_alloc_raw(mb_class_t *cls, size_t extra);
mb_class_ro_t *mb_objc_class_ro(mb_class_t *cls);
mb_class_info_t *mb_objc_info_for_class(mb_class_t *cls);
mb_class_info_t *mb_objc_info_for_name(const char *name, int is_meta);
mb_class_t *mb_objc_meta_owner(mb_class_t *meta);
mb_class_info_t *mb_objc_register_info(mb_class_t *cls);
void mb_objc_register_info_ptr(mb_class_info_t *info);
void mb_objc_info_add_method(mb_class_info_t *info, const char *name,
                             const char *types, void *imp, int imp_kind,
                             int category, int seq);
mb_method_entry_t *mb_objc_info_find_method(mb_class_info_t *info,
                                            const char *name);
mb_class_t *mb_objc_host_class_create(const char *name, mb_class_t *super,
                                      uint32_t instance_size,
                                      const mb_host_method_t *methods);
void mb_objc_host_add_methods(mb_class_t *cls, int is_meta,
                              const mb_host_method_t *methods);
void mb_objc_object_cleanup(void *obj);
void mb_objc_destroy_object(void *obj);
void mb_objc_dealloc_enqueue(void *obj);
void mb_objc_set_dealloc_hook(void *obj, mb_class_t *cls, const mb_method_entry_t *m);
void mb_objc_set_init_hook(void *obj, mb_class_t *cls, const mb_method_entry_t *m);
void mb_objc_set_destruct_hook(void *obj, mb_method_entry_t *m);
void mb_objc_schedule_destruct(void *obj);
int mb_objc_selreg_rewrite_selrefs(void *img);
const char *mb_objc_intern_sel(const char *s);
int mb_objc_is_host_class(mb_class_t *cls);
int mb_objc_is_meta_class(mb_class_t *cls);
void mb_objc_weak_zero(const void *obj);
int mb_objc_eq(void *a, void *b);
void *mb_objc_retain_internal(void *obj);
void mb_objc_release_internal(void *obj);

/* Metadata parsing (objc_methods.c, objc_categories.c, objc_class_register.c,
 * objc_properties.c) */
int mb_objc_parse_method_list(mb_class_info_t *info, const void *ml,
                              int guest, int category, int seq);
int mb_objc_find_macho_section(void *img, const char *seg, const char *sect,
                               uint64_t *addr, uint64_t *size);
/* Adapter over agent B's mb_dyld_objc_sections contract (main image):
 * list counts are pointer-entry counts; cstring count is bytes. */
int mb_objc_objc_sections(void *img,
                          uint64_t *classlist, uint64_t *classlist_count,
                          uint64_t *selrefs, uint64_t *selrefs_count,
                          uint64_t *protolist, uint64_t *protolist_count,
                          uint64_t *cstring, uint64_t *cstring_count);
int mb_objc_attach_categories(void);
int mb_objc_attach_categories_at(uint64_t addr, uint64_t count);
int mb_objc_catlist(void *handle_or_img, void *local_img, uint64_t *addr,
                    uint64_t *count);
int mb_objc_selreg_rewrite_selrefs_at(uint64_t addr, uint64_t count);
void mb_objc_collect_loads(void);
int mb_objc_install_initialize_hook(void);
int mb_objc_install_load_hook(mb_lookup_out_t *out);
int mb_objc_install_dealloc_hook(mb_lookup_out_t *out);
void mb_objc_properties_init(void);
mb_method_entry_t *mb_objc_lookup_method_entry(mb_class_t *start,
                                               const char *sel_name);
mb_method_entry_t *mb_objc_find_own_method(mb_class_t *cls, const char *name);
void *mb_objc_ivar_list_find(mb_class_t *cls, const char *name);
long mb_objc_ivar_offset(void *ivar);
int mb_objc_try_hook(mb_lookup_out_t *out);
void mb_objc_hook_done(void);
void mb_objc_install_class_registration(void *img);
int mb_objc_prepare_initialize(uint64_t receiver, mb_lookup_out_t *out);

/* Foundation helpers shared between foundation files */
mb_class_t *mb_foundation_get_class(const char *name);
void *mb_nsstring_from_cstr(const char *s);
void *mb_nsstring_from_bytes(const char *s, size_t len);
void *mb_nsstring_new_owned(char *buf, size_t len, size_t cap);
const char *mb_nsstring_cstr(void *str, size_t *len_out);
void mb_nsstring_append_format(char **buf, size_t *len, size_t *cap,
                               const char *fmt, va_list *vargs, uint64_t *iregs,
                               int niregs, const mb_fp_snapshot_t *fp);
void *mb_nsstring_format_va(const char *fmt, uint64_t *iregs, int niregs,
                            int *fp_used, const mb_fp_snapshot_t *fp);
void *mb_nsstring_format_owned(const char *fmt, uint64_t *iregs, int niregs,
                               const mb_fp_snapshot_t *fp);
void *mb_nsstring_format_from_regs(const char *fmt, uint64_t *iregs, int niregs,
                                   const mb_fp_snapshot_t *fp);
char *mb_format_build(const char *fmt, uint64_t *iregs, int niregs,
                      const mb_fp_snapshot_t *fp, size_t *out_len);
void *mb_nslog_format(void *fmt, uint64_t *iregs, int niregs,
                      const mb_fp_snapshot_t *fp);
uint64_t mb_nslog_shim(uint64_t fmt, uint64_t a1, uint64_t a2, uint64_t a3,
                       uint64_t a4, uint64_t a5);
int mb_objc_object_is_string(void *obj);
void *mb_objc_object_description(void *obj);
int mb_objc_objects_equal(void *a, void *b);

/* Foundation internal class getters implemented in foundation_init.c */
mb_class_t *mb_foundation_nsobject_class(void);
mb_class_t *mb_foundation_nsstring_class(void);
mb_class_t *mb_foundation_nsarray_class(void);
mb_class_t *mb_foundation_nsmutablearray_class(void);
mb_class_t *mb_foundation_nsdictionary_class(void);
mb_class_t *mb_foundation_nsmutabledictionary_class(void);
mb_class_t *mb_foundation_nsnumber_class(void);
mb_class_t *mb_foundation_nsdata_class(void);
mb_class_t *mb_foundation_nsexception_class(void);
mb_class_t *mb_foundation_nserror_class(void);
mb_class_t *mb_foundation_nsrunloop_class(void);
mb_class_t *mb_foundation_nsthread_class(void);
mb_class_t *mb_foundation_nsmutablestring_class(void);
void *mb_objc_host_call1(void *imp, void *self, void *sel, uint64_t a2);
void *mb_objc_host_call2(void *imp, void *self, void *sel, uint64_t a2, uint64_t a3);
void *mb_objc_host_call3(void *imp, void *self, void *sel, uint64_t a2, uint64_t a3, uint64_t a4);
uint64_t mb_objc_host_call_u64(void *imp, void *self, void *sel, uint64_t a2, uint64_t a3, uint64_t a4);
void mb_objc_host_call_void(void *imp, void *self, void *sel);
void *mb_objc_get_args_snapshot(void);
long mb_objc_refcount(void *obj);
void *mb_objc_guest_alloc(size_t n);
/* 1 when p lies in the guest bump arena (host free must skip it). */
int mb_objc_guest_ptr(const void *p);
void mb_objc_debug_dump(void);
/* Retain an object whose refcount is still positive while mb_objc_lock()
 * is held (used by objc_loadWeakRetained so a concurrent last release
 * cannot free the object before the retain).  Returns NULL when the object
 * is already at refcount 0; untracked objects (no slot) are returned as-is. */
void *mb_objc_retain_locked(void *obj);

/* Property synthesis and accessors (objc_properties.c).  Properties without
 * a matching ivar are not synthesized (normal nil/0 lookup). */
void mb_objc_property_synthesize(mb_class_info_t *info);
void *mb_objc_copy_value(void *obj);
void *class_getProperty(void *cls, const char *name);
void *class_getClassProperty(void *cls, const char *name);
void **class_copyPropertyList(void *cls, unsigned int *out_count);
const char *property_getName(void *prop);
const char *property_getAttributes(void *prop);
void *objc_getProperty(void *self, void *sel, long offset, int atomic);
void *objc_getProperty_nonatomic(void *self, void *sel, long offset);
void *objc_getProperty_nonatomic_copy(void *self, void *sel, long offset);
void objc_setProperty(void *self, void *sel, void *newValue, long offset,
                      int atomic, int shouldCopy);
void objc_setProperty_atomic(void *self, void *sel, void *newValue,
                             long offset);
void objc_setProperty_atomic_copy(void *self, void *sel, void *newValue,
                                  long offset);
void objc_setProperty_nonatomic(void *self, void *sel, void *newValue,
                                long offset);
void objc_setProperty_nonatomic_copy(void *self, void *sel, void *newValue,
                                     long offset);

/* Blocks (objc_blocks.c).  Guest copy/dispose helpers cannot be invoked
 * from host C; _Block_copy moves __block byrefs and copies/references
 * captured blocks and objects generically (documented gap for byref
 * keep/destroy helpers). */
void *mb_blocks_retain(void *block);
void mb_blocks_object_cleanup(void *obj);

/* Protocol registry count (objc_protocol.c). */
long mb_objc_protocol_count(void);
/* Register the protocol_list_t adopted by a class (objc_class_register.c). */
int mb_objc_register_protocols(void *protolist);

/* Image registration helper: the image passed to mb_objc_bootstrap. */
void *mb_objc_bootstrap_image(void);
void *mb_objc_registration_image(void);

/* Image registration helpers (objc_class_register.c). */
int mb_objc_register_sections(uint64_t classlist, uint64_t classlist_count,
                              uint64_t selrefs, uint64_t selrefs_count,
                              uint64_t protolist, uint64_t protolist_count);
int mb_objc_register_sections_full(uint64_t classlist,
                                   uint64_t classlist_count,
                                   uint64_t selrefs, uint64_t selrefs_count,
                                   uint64_t protolist,
                                   uint64_t protolist_count,
                                   uint64_t catlist, uint64_t catlist_count);
long mb_objc_class_count(void);
int mb_objc_collect_loads_for(void *img);

/* Stack-passed varargs source (objc_varargs.c): the caller SP published by
 * the arm64.c do_branch weak hook for direct libSystem C calls (_NSLog). */
uint64_t mb_objc_shim_call_sp(void);

/* Unified stack-slot formatter (nsstring.c) and NSLog stack varargs. */
char *mb_format_build_slots(const char *fmt, uint64_t sp, size_t *out_len);
void *mb_nsstring_format_slots_owned(const char *fmt, uint64_t sp);
uint64_t mb_nslog_va_shim(uint64_t fmt_u, uint64_t sp);

/* Cross-file Foundation helpers */
int mb_nsstring_is_obj(void *obj);
int mb_nsstring_object_equal(void *a, void *b);
void mb_nsstring_cleanup(void *obj);
int mb_nsarray_is_obj(void *obj);
void mb_nsarray_cleanup(void *obj);
int mb_nsdictionary_is_obj(void *obj);
void mb_nsdictionary_cleanup(void *obj);
int mb_nsdata_is_obj(void *obj);
void mb_nsdata_cleanup(void *obj);
int mb_nsexception_is_obj(void *obj);
void mb_nsexception_cleanup(void *obj);
int mb_nsnumber_is_obj(void *obj);
int mb_nsnumber_object_equal(void *a, void *b);
double mb_nsnumber_double_value(void *obj);
const mb_host_method_t *mb_nsobject_instance_methods(void);
const mb_host_method_t *mb_nsobject_class_methods(void);
const mb_host_method_t *mb_nsstring_instance_methods(void);
const mb_host_method_t *mb_nsstring_class_methods(void);
const mb_host_method_t *mb_nsmutablestring_instance_methods(void);
const mb_host_method_t *mb_nsmutablestring_class_methods(void);
const mb_host_method_t *mb_nsarray_instance_methods(void);
const mb_host_method_t *mb_nsarray_class_methods(void);
const mb_host_method_t *mb_nsmutablearray_instance_methods(void);
const mb_host_method_t *mb_nsdictionary_instance_methods(void);
const mb_host_method_t *mb_nsdictionary_class_methods(void);
const mb_host_method_t *mb_nsmutabledictionary_instance_methods(void);
const mb_host_method_t *mb_nsnumber_instance_methods(void);
const mb_host_method_t *mb_nsnumber_class_methods(void);
const mb_host_method_t *mb_nsdata_instance_methods(void);
const mb_host_method_t *mb_nsdata_class_methods(void);
const mb_host_method_t *mb_nsexception_instance_methods(void);
const mb_host_method_t *mb_nsexception_class_methods(void);
const mb_host_method_t *mb_nserror_instance_methods(void);
const mb_host_method_t *mb_nserror_class_methods(void);
const mb_host_method_t *mb_nsthread_instance_methods(void);
const mb_host_method_t *mb_nsthread_class_methods(void);
const mb_host_method_t *mb_nsrunloop_instance_methods(void);
const mb_host_method_t *mb_nsrunloop_class_methods(void);

/* ------------------------------------------------- Wave 3 runtime breadth */
typedef struct {
    uint64_t x0;   /* integer/pointer/object result */
    uint64_t x1;   /* second 8-byte word for 16-byte composite results */
    double v0;     /* floating-point result (d0) */
    double v[4];   /* v0..v3 floating-point results (HFA/double) */
    int ok;        /* 1 when the call ran */
} mb_objc_call_result_t;

/* Guest call bridge (objc_guest_call.c): enter a guest ARM64 IMP from host
 * C through a synthetic trampoline page, capturing x0/x1 and v0..v3; d0 is
 * passed to the callee (mb_objc_guest_call) or d0..d3 (mb_objc_guest_call_v,
 * gp = x0..x5 and fp = d0..d3 bit patterns).  Nested calls keep every
 * caller's stack acceptable to mem_ok(). */
int mb_objc_guest_call(uint64_t fn, uint64_t x0, uint64_t x1, uint64_t x2,
                       uint64_t x3, uint64_t x4, uint64_t x5, uint64_t d0,
                       mb_objc_call_result_t *out);
int mb_objc_guest_call_v(uint64_t fn, const uint64_t gp[6],
                         const uint64_t fp[4], mb_objc_call_result_t *out);
int mb_objc_call_entry(void *imp, int imp_kind, uint64_t self, uint64_t sel,
                       uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                       uint64_t d0, mb_objc_call_result_t *out);
int mb_objc_send_result(void *target, void *sel, uint64_t a2, uint64_t a3,
                        uint64_t a4, uint64_t a5, mb_objc_call_result_t *out);
int mb_objc_add_image_segment(void *addr, size_t size, int prot,
                              const char *name);
int mb_objc_imp_is_guest_code(const void *imp);
int mb_objc_imp_kind_for(const void *imp, const char *types);
void *mb_objc_struct_get_trampoline(void);
void *mb_objc_hfa_get_trampoline(void);
void *mb_objc_host_trampoline(void *host_fn);

/* KVC / KVO / invocation / fastenum method tables for Foundation setup. */
const mb_host_method_t *mb_objc_kvc_instance_methods(void);
const mb_host_method_t *mb_objc_kvc_class_methods(void);
const mb_host_method_t *mb_objc_kvo_instance_methods(void);
const mb_host_method_t *mb_objc_invocation_instance_methods(void);
const mb_host_method_t *mb_objc_invocation_class_methods(void);
const mb_host_method_t *mb_objc_invocation_nsobject_methods(void);
int mb_objc_is_method_signature_object(void *obj);
void mb_objc_method_signature_cleanup(void *obj);
int mb_objc_invocation_get_return_bits(void *inv_obj, uint64_t *bits_out);
const mb_host_method_t *mb_objc_fastenum_array_methods(void);
const mb_host_method_t *mb_objc_fastenum_dict_methods(void);
void mb_objc_invocation_init(void);
void mb_objc_notification_center_init(void);
void mb_objc_proxy_init(void);
void mb_objc_invocation_object_cleanup(void *obj);
int mb_objc_is_invocation_object(void *obj);
int mb_objc_is_notification_object(void *obj);
void mb_notification_cleanup(void *obj);
void mb_objc_kvo_object_cleanup(void *obj);
int mb_objc_kvo_has_observer(void *obj, const char *key);
int mb_objc_kvo_change_begin(void *obj, const char *key, void *oldv);
void mb_objc_kvo_change_end(void *obj, const char *key, void *oldv,
                            void *newv);
void *mb_objc_kvo_collection_will_change(void *obj);
void mb_objc_kvo_collection_did_change(void *obj, void *oldv);
void mb_objc_bridge_object_cleanup(void *obj);
void *mb_objc_proxy_forward_imp(void);
int mb_objc_proxy_forward(void *self, void *sel, uint64_t a2, uint64_t a3,
                          uint64_t a4, uint64_t a5,
                          mb_objc_call_result_t *out);
void *mb_objc_proxy_class(void);
void *mb_objc_kvo_lookup_symbol(const char *name);
void mb_objc_kvo_attach_slots(void *img);
void *mb_objc_prop_struct_get(void *self, void *sel);
void *mb_objc_prop_hfa_get(void *self, void *sel);
const char *mb_objc_ivar_type_encoding(void *ivar);

/* Concrete class-cluster getters (foundation_init.c). */
mb_class_t *mb_foundation_nscfstring_class(void);
mb_class_t *mb_foundation_nscfarray_class(void);
mb_class_t *mb_foundation_nscfdictionary_class(void);
mb_class_t *mb_foundation_nscfnumber_class(void);
mb_class_t *mb_foundation_nscfdata_class(void);
mb_class_t *mb_foundation_nsinvocation_class(void);
mb_class_t *mb_foundation_nsmethodsignature_class(void);
mb_class_t *mb_foundation_nsproxy_class(void);
mb_class_t *mb_foundation_nsnotification_class(void);
mb_class_t *mb_foundation_nsnotificationcenter_class(void);
mb_class_t *mb_foundation_nsnotificationqueue_class(void);
mb_class_t *mb_foundation_nsmutabledata_class(void);
mb_class_t *mb_foundation_nsset_class(void);
mb_class_t *mb_foundation_nsmutableset_class(void);
mb_class_t *mb_foundation_nsorderedset_class(void);
mb_class_t *mb_foundation_nsindexpath_class(void);

/* Wave 4 collections / bridging (ns_mutable_data.c, ns_set.c,
 * ns_indexpath.c, objc_cluster.c). */
const mb_host_method_t *mb_nsmutabledata_instance_methods(void);
const mb_host_method_t *mb_nsmutabledata_class_methods(void);
const mb_host_method_t *mb_nsset_instance_methods(void);
const mb_host_method_t *mb_nsset_class_methods(void);
const mb_host_method_t *mb_nsmutableset_instance_methods(void);
const mb_host_method_t *mb_nsorderedset_instance_methods(void);
const mb_host_method_t *mb_nsorderedset_class_methods(void);
const mb_host_method_t *mb_nsindexpath_instance_methods(void);
const mb_host_method_t *mb_nsindexpath_class_methods(void);
void mb_nsset_cleanup(void *obj);
/* CFDictionary -> NSDictionary conversion with a caller-supplied key list
 * (D's public CFDictionary API has no key enumeration); implemented in
 * objc_cluster.c, declared in mb_objc_bridge.h. */

#endif
