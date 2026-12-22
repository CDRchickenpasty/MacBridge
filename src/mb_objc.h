/*
 * mb_objc.h — Objective-C runtime API exported to guest Mach-O code.
 *
 * Call convention: guest ARM64 code calls objc_msgSend through the
 * guest-side stub (tests/programs/agent-c/objc_msgsend_stub.S), which uses
 * the host lookup helper mb_objc_lookup_imp to find the IMP, preserves the
 * AAPCS64 argument registers, calls the IMP and returns its result.  The
 * exported objc_* symbols below have the ordinary C ABI so clang -fobjc-arc
 * code links against them directly (they only take/return x0).
 */
#ifndef MB_OBJC_H
#define MB_OBJC_H

#include <stdint.h>
#include <stddef.h>

typedef void *mb_objc_class_t;

/* Class lookup */
mb_objc_class_t mb_objc_get_class(const char *name);

/* ARC entry points: ordinary symbols so clang -fobjc-arc code links. */
void *objc_retain(void *obj);
void  objc_release(void *obj);
void *objc_autorelease(void *obj);
void *objc_autoreleaseReturnValue(void *obj);
void *objc_retainAutoreleasedReturnValue(void *obj);
void  objc_storeStrong(void **location, void *obj);
void *objc_alloc(void *cls);
void *objc_alloc_init(void *cls);
/* Variadic dispatch entry point.  Guest binaries normally link the ARM64
 * stub defined in objc_msgsend_stub.S; this host symbol is the fallback for
 * integer/pointer message sends without a guest stub. */
void *objc_msgSend(void *self, void *op, ...);
void *objc_msgSend_fpret(void *self, void *op, ...);
void *objc_msgSend_stret(void *self, void *op, ...);
void *objc_autoreleasePoolPush(void);
void  objc_autoreleasePoolPop(void *pool);

/* Weak references.  The weak/ref tables and the autorelease pool are
 * serialised with an mb_pthread_mutex_t when src/mb_thread.h is present
 * (no-op single-threaded fallback only when the header is absent). */
void  objc_initWeak(void **location, void *obj);
void  objc_destroyWeak(void **location);
void *objc_loadWeakRetained(void **location);
void *objc_storeWeak(void **location, void *obj);

/* Extra ARC helpers emitted by clang for some constructs. */
void *objc_retainAutorelease(void *obj);
void *objc_retainBlock(void *block);
void *objc_unsafeClaimAutoreleasedReturnValue(void *obj);

/* Meta/runtime introspection used by clang-emitted code and Foundation. */
void *objc_getClass(const char *name);
void *objc_lookUpClass(const char *name);
void *objc_getMetaClass(const char *name);
void *object_getClass(void *obj);
const char *object_getClassName(void *obj);
void *class_getSuperclass(void *cls);
const char *class_getName(void *cls);
void *class_getInstanceMethod(void *cls, void *sel);
void *class_getClassMethod(void *cls, void *sel);
void *sel_registerName(const char *name);
void *sel_getUid(const char *name);
const char *sel_getName(void *sel);
int sel_isEqual(void *a, void *b);
const char *method_getTypeEncoding(void *method);
void *method_getName(void *method);
void *method_getImplementation(void *method);
void *class_getMethodImplementation(void *cls, void *sel);
void *class_getMethodImplementation_stret(void *cls, void *sel);
int class_respondsToSelector(void *cls, void *sel);
int object_respondsToSelector(void *obj, void *sel);
/* Method swizzling / replacement surface (Wave 3, DC3.7 a). */
int class_addMethod(void *cls, void *sel, void *imp, const char *types);
void *class_replaceMethod(void *cls, void *sel, void *imp, const char *types);
void *method_setImplementation(void *method, void *imp);
void method_exchangeImplementations(void *m1, void *m2);
unsigned method_getNumberOfArguments(void *method);
void method_getArgumentType(void *method, unsigned index, char *dst,
                            size_t dst_len);
void method_getReturnType(void *method, char *dst, size_t dst_len);
char *method_copyArgumentType(void *method, unsigned index);
char *method_copyReturnType(void *method);
void *object_setClass(void *obj, void *cls);

/* @synchronized (DC3.4 a): per-object recursive mutex. */
int objc_sync_enter(void *obj);
int objc_sync_exit(void *obj);

/* NSFastEnumeration mutation callback (DC3.5 a; no-op in this subset). */
void objc_enumerationMutation(void *obj);
void *class_getInstanceVariable(void *cls, const char *name);
void *object_getIvar(void *obj, void *ivar);
void object_setIvar(void *obj, void *ivar, void *value);
long long class_getInstanceSize(void *cls);
void *objc_allocateClassPair(void *super, const char *name, size_t extra);
void objc_registerClassPair(void *cls);
void *class_createInstance(void *cls, size_t extra);
void *objc_allocWithZone(void *cls);
void *objc_autoreleasePoolPush(void);

/* Runtime bootstrap (called by main.c after linking, before guest entry). */
int mb_objc_bootstrap(void *image);
/* 1 when the image has a non-empty __objc_classlist (post-merge AppKit
 * wiring installs the ObjC bridge only for ObjC applications). */
int mb_objc_image_has_classes(void *image);
/* Register another image's Objective-C metadata (agent B contract):
 *   handle_or_img == NULL means the main image; an mb_image_t * from the
 *   image graph or an mb_dyld_dlopen() handle is accepted.
 * Walks __objc_protolist -> __objc_classlist (superclass before subclass)
 * -> __objc_catlist (category after class; later category wins) ->
 * __objc_selrefs, then queues +load (+load order: superclass before
 * subclass, base class before category).  Sections are read through
 * mb_dyld_objc_sections/mb_dyld_get_section when mb_dyld.h is present.
 * Idempotent per image (handle/classlist): a repeated call is a no-op.
 * Returns MB_OK (0) or a negative MB_ERR_* for an invalid handle. */
int mb_objc_register_image(void *handle_or_img);

/* Host lookup helper called by the guest ARM64 dispatch stub. */
uint64_t mb_objc_lookup_imp(uint64_t receiver, uint64_t sel, uint64_t out);
uint64_t mb_objc_lookup_super2_imp(uint64_t super_obj, uint64_t sel, uint64_t out);
uint64_t mb_objc_lookup_super_imp(uint64_t super_obj, uint64_t sel, uint64_t out);
/* Resolve an ObjC-related Mach-O symbol (via ctx.lookup_shim). */
void *mb_objc_lookup_symbol(const char *name);
/* Fallback dispatch for mb_shim_call when fn is not a libSystem shim. */
int mb_objc_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

/* Internal counters for the ARC balance / leak proof tests. */
long mb_objc_live_object_count(void);
long mb_objc_total_alloc_count(void);
long mb_objc_total_free_count(void);
long mb_objc_balance_error_count(void);

#endif
