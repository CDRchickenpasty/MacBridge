/*
 * objc_runtime_dylib_bootstrap.c — symbol surface consumed by the loader's
 * dyld bind resolver (ctx.lookup_shim for the main image and dylibs).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "objc_internal.h"
#include "mb_objc_bridge.h"

/* Static data symbols referenced by clang-emitted class metadata. */
static uint64_t g_objc_empty_cache[2];
static void *g_objc_empty_vtable;

typedef struct {
    const void **vtable;
    const char *name;
    mb_class_t *cls;
} mb_ehtype_t;

static void *g_objc_empty_vtable_storage[2];
static mb_ehtype_t g_nsexception_ehtype = {
    (const void **)g_objc_empty_vtable_storage, "NSException", NULL
};
static mb_ehtype_t g_id_ehtype = {
    (const void **)g_objc_empty_vtable_storage, "id", NULL
};
static uint64_t mb_dyld_stub_binder(uint64_t a, uint64_t b, uint64_t c,
                                    uint64_t d, uint64_t e, uint64_t f) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
    return 0;
}

/* Minimal exception entry points (guest stack unwinding is not modelled;
 * @throw/@catch syntax compiles and NSException works as an object). */
static void *g_pending_exception;
static int mb_exc_try_enter(void *data) { (void)data; return 0; }
static void mb_exc_try_exit(void *data) { (void)data; }
static void *mb_exc_extract(void *data) { (void)data; return g_pending_exception; }
static int mb_exc_match(void *cls, void *exc) { (void)cls; (void)exc; return 1; }
static void mb_exc_throw(void *exc) { g_pending_exception = exc; }
static void mb_exc_rethrow(void) { }
static void *mb_objc_begin_catch(void *exc) { return exc; }
static void mb_objc_end_catch(void) { }
static uint64_t mb_exc_personality(void) { return 0; }
static void mb_unwind_resume(void *ctx) { (void)ctx; }

void objc_exception_throw(void *exc);
void mb_objc_exception_throw_host(void *exc) { objc_exception_throw(exc); }

extern uint64_t mb_objc_msgSend_host(void *self, void *op, ...);
extern void *mb_nslog_format(void *fmt, uint64_t *iregs, int niregs,
                             const mb_fp_snapshot_t *fp);

#define S(name, fn) { name, (void *)(fn) }
typedef struct { const char *name; void *addr; } sym_t;

static void *mb_lookup_core(const char *name) {
    static const sym_t tab[] = {
        /* guest dispatch helpers */
        S("_mb_objc_lookup_imp", mb_objc_lookup_imp),
        S("_mb_objc_lookup_super2_imp", mb_objc_lookup_super2_imp),
        S("_mb_objc_lookup_super_imp", mb_objc_lookup_super_imp),
        S("_mb_objc_hook_done", mb_objc_hook_done),
        /* dispatch fallbacks (host integer/pointer ABI) */
        S("_objc_msgSend", mb_objc_msgSend_host),
        S("_objc_msgSend_fpret", mb_objc_msgSend_host),
        S("_objc_msgSend_stret", mb_objc_msgSend_host),
        /* ARC */
        S("_objc_retain", objc_retain),
        S("_objc_release", objc_release),
        S("_objc_autorelease", objc_autorelease),
        S("_objc_autoreleaseReturnValue", objc_autoreleaseReturnValue),
        S("_objc_retainAutoreleasedReturnValue", objc_retainAutoreleasedReturnValue),
        S("_objc_unsafeClaimAutoreleasedReturnValue",
          objc_unsafeClaimAutoreleasedReturnValue),
        S("_objc_storeStrong", objc_storeStrong),
        S("_objc_alloc", objc_alloc),
        S("_objc_alloc_init", objc_alloc_init),
        S("_objc_allocWithZone", objc_allocWithZone),
        S("_objc_autoreleasePoolPush", objc_autoreleasePoolPush),
        S("_objc_autoreleasePoolPop", objc_autoreleasePoolPop),
        S("_objc_initWeak", objc_initWeak),
        S("_objc_destroyWeak", objc_destroyWeak),
        S("_objc_loadWeakRetained", objc_loadWeakRetained),
        S("_objc_storeWeak", objc_storeWeak),
        S("_objc_retainAutorelease", objc_retainAutorelease),
        S("_objc_retainBlock", objc_retainBlock),
        /* blocks (libclosure; Mach-O names carry the leading _) */
        S("__Block_copy", _Block_copy),
        S("__Block_release", _Block_release),
        S("_Block_copy", Block_copy),
        S("_Block_release", Block_release),
        S("__Block_object_assign", _Block_object_assign),
        S("__Block_object_dispose", _Block_object_dispose),
        /* protocols */
        S("_objc_getProtocol", objc_getProtocol),
        S("_protocol_getName", protocol_getName),
        S("_protocol_conformsToProtocol", protocol_conformsToProtocol),
        S("_protocol_isEqual", protocol_isEqual),
        S("_class_conformsToProtocol", class_conformsToProtocol),
        S("_object_conformsToProtocol", object_conformsToProtocol),
        S("_protocol_getMethodDescription", protocol_getMethodDescription),
        /* associated objects */
        S("_objc_setAssociatedObject", objc_setAssociatedObject),
        S("_objc_getAssociatedObject", objc_getAssociatedObject),
        S("_objc_removeAssociatedObjects", objc_removeAssociatedObjects),
        /* properties */
        S("_objc_getProperty", objc_getProperty),
        S("_objc_getProperty_nonatomic", objc_getProperty_nonatomic),
        S("_objc_getProperty_nonatomic_copy",
          objc_getProperty_nonatomic_copy),
        S("_objc_setProperty", objc_setProperty),
        S("_objc_setProperty_atomic", objc_setProperty_atomic),
        S("_objc_setProperty_atomic_copy", objc_setProperty_atomic_copy),
        S("_objc_setProperty_nonatomic", objc_setProperty_nonatomic),
        S("_objc_setProperty_nonatomic_copy",
          objc_setProperty_nonatomic_copy),
        S("_class_getProperty", class_getProperty),
        S("_class_getClassProperty", class_getClassProperty),
        S("_class_copyPropertyList", class_copyPropertyList),
        S("_property_getName", property_getName),
        S("_property_getAttributes", property_getAttributes),
        /* image registration / probes */
        S("_mb_objc_register_image", mb_objc_register_image),
        S("_mb_objc_register_sections", mb_objc_register_sections),
        S("_mb_objc_class_count", mb_objc_class_count),
        S("_mb_objc_protocol_count", mb_objc_protocol_count),
        /* introspection */
        S("_objc_getClass", objc_getClass),
        S("_objc_lookUpClass", objc_lookUpClass),
        S("_objc_getMetaClass", objc_getMetaClass),
        S("_object_getClass", object_getClass),
        S("_object_getClassName", object_getClassName),
        S("_class_getSuperclass", class_getSuperclass),
        S("_class_getName", class_getName),
        S("_class_getInstanceMethod", class_getInstanceMethod),
        S("_class_getClassMethod", class_getClassMethod),
        S("_class_getMethodImplementation", class_getMethodImplementation),
        S("_class_respondsToSelector", class_respondsToSelector),
        S("_object_respondsToSelector", object_respondsToSelector),
        S("_class_getInstanceSize", class_getInstanceSize),
        S("_class_createInstance", class_createInstance),
        S("_sel_registerName", sel_registerName),
        S("_sel_getUid", sel_getUid),
        S("_sel_getName", sel_getName),
        S("_sel_isEqual", sel_isEqual),
        S("_method_getTypeEncoding", method_getTypeEncoding),
        S("_method_getName", method_getName),
        S("_method_getImplementation", method_getImplementation),
        /* Wave 3 swizzling / sync / fast enumeration surface */
        S("_class_addMethod", class_addMethod),
        S("_class_replaceMethod", class_replaceMethod),
        S("_method_setImplementation", method_setImplementation),
        S("_method_exchangeImplementations", method_exchangeImplementations),
        S("_method_getNumberOfArguments", method_getNumberOfArguments),
        S("_method_getArgumentType", method_getArgumentType),
        S("_method_getReturnType", method_getReturnType),
        S("_method_copyArgumentType", method_copyArgumentType),
        S("_method_copyReturnType", method_copyReturnType),
        S("_object_setClass", object_setClass),
        S("_class_getMethodImplementation_stret",
          class_getMethodImplementation_stret),
        S("_objc_sync_enter", objc_sync_enter),
        S("_objc_sync_exit", objc_sync_exit),
        S("_objc_enumerationMutation", objc_enumerationMutation),
        S("_class_getInstanceVariable", class_getInstanceVariable),
        S("_object_getIvar", object_getIvar),
        S("_object_setIvar", object_setIvar),
        /* Wave 3 bridging surface (mb_objc_bridge.h) */
        S("_mb_objc_bridge_get_type_id", mb_objc_bridge_get_type_id),
        S("_mb_objc_bridge_is_cf", mb_objc_bridge_is_cf),
        S("_mb_objc_bridge_ns_to_cf", mb_objc_bridge_ns_to_cf),
        S("_mb_objc_bridge_cf_to_ns", mb_objc_bridge_cf_to_ns),
        S("_mb_objc_bridge_cf_dictionary_to_ns",
          mb_objc_bridge_cf_dictionary_to_ns),
        S("_mb_objc_bridge_cf_boolean", mb_objc_bridge_cf_boolean),
        S("_mb_objc_bridge_cf_date_create_bits",
          mb_objc_bridge_cf_date_create_bits),
        S("_mb_objc_bridge_cf_date_bits", mb_objc_bridge_cf_date_bits),
        /* Foundation C entry points */
        S("_NSLog", mb_nslog_shim),
        S("_mb_nslog_va_shim", mb_nslog_va_shim),
        /* clang ObjC EH / personality imports */
        S("_objc_begin_catch", mb_objc_begin_catch),
        S("_objc_end_catch", mb_objc_end_catch),
        S("_objc_exception_throw", mb_exc_throw),
        S("_objc_exception_rethrow", mb_exc_rethrow),
        S("_objc_exception_extract", mb_exc_extract),
        S("_objc_exception_match", mb_exc_match),
        S("_objc_exception_try_enter", mb_exc_try_enter),
        S("_objc_exception_try_exit", mb_exc_try_exit),
        S("__gxx_personality_v0", mb_exc_personality),
        S("___gxx_personality_v0", mb_exc_personality),
        S("__objc_personality_v0", mb_exc_personality),
        S("___objc_personality_v0", mb_exc_personality),
        S("__Unwind_Resume", mb_unwind_resume),
        S("_OBJC_EHTYPE_id", &g_id_ehtype),
        S("dyld_stub_binder", mb_dyld_stub_binder),
        S("_dyld_stub_binder", mb_dyld_stub_binder),
        /* ARC/objc runtime global data symbols (Mach-O adds _) */
        S("__objc_empty_cache", g_objc_empty_cache),
        S("__objc_empty_vtable", &g_objc_empty_vtable),
        /* internal test probes */
        S("_mb_objc_lookup_symbol", mb_objc_lookup_symbol),
        S("_mb_objc_refcount", mb_objc_refcount),
        S("_mb_objc_live_object_count", mb_objc_live_object_count),
        S("_mb_objc_total_alloc_count", mb_objc_total_alloc_count),
        S("_mb_objc_total_free_count", mb_objc_total_free_count),
        S("_mb_objc_balance_error_count", mb_objc_balance_error_count),
        { NULL, NULL }
    };
    for (size_t i = 0; tab[i].name; i++)
        if (strcmp(tab[i].name, name) == 0) return tab[i].addr;
    return NULL;
}

void *mb_objc_lookup_symbol(const char *name) {
    if (!name) return NULL;
    mb_objc_runtime_init();
    void *kv = mb_objc_kvo_lookup_symbol(name);
    if (kv) return kv;
    static const char class_prefix[] = "_OBJC_CLASS_$_";
    static const char meta_prefix[] = "_OBJC_METACLASS_$_";
    static const char eh_prefix[] = "_OBJC_EHTYPE_$_";
    if (strncmp(name, class_prefix, sizeof(class_prefix) - 1) == 0)
        return mb_foundation_class_named(name + sizeof(class_prefix) - 1);
    if (strncmp(name, meta_prefix, sizeof(meta_prefix) - 1) == 0) {
        mb_class_t *c = mb_foundation_class_named(name + sizeof(meta_prefix) - 1);
        return c ? c->isa : NULL;
    }
    if (strncmp(name, eh_prefix, sizeof(eh_prefix) - 1) == 0) {
        const char *cn = name + sizeof(eh_prefix) - 1;
        if (strcmp(cn, "NSException") == 0) {
            g_nsexception_ehtype.cls = mb_foundation_nsexception_class();
            return &g_nsexception_ehtype;
        }
        mb_class_t *c = mb_foundation_class_named(cn);
        if (c) {
            g_nsexception_ehtype.cls = c;
            return &g_nsexception_ehtype;
        }
        return NULL;
    }
    static const char proto_prefix[] = "_OBJC_PROTOCOL_$_";
    if (strncmp(name, proto_prefix, sizeof(proto_prefix) - 1) == 0) {
        const char *pn = name + sizeof(proto_prefix) - 1;
        void *proto = mb_objc_protocol_named(pn);
        if (proto) return proto;
        /* Reserved prefix: also try the plain protocol name as a symbol. */
        return mb_lookup_core(pn);
    }
    /* Constant NSString literals: Apple clang's default
     * -fconstant-cfstrings mode emits the literal's isa as the data symbol
     * ___CFConstantStringClassReference (C name
     * __CFConstantStringClassReference; the string object's isa slot is
     * bound to the symbol's address).  Resolve it to the constant-string
     * class object — the same value as _OBJC_CLASS_$_NSConstantString —
     * so a bound literal's isa is the NSConstantString class object and
     * objc_msgSend on the literal works.  The Mach-O spelling (three
     * leading underscores) and the C spelling are both accepted. */
    if (strcmp(name, "___CFConstantStringClassReference") == 0 ||
        strcmp(name, "__CFConstantStringClassReference") == 0)
        return mb_foundation_class_named("NSConstantString");
    /* Concrete block classes are data symbols whose value is the class
     * object pointer placed directly into the GOT slot. */
    if (strcmp(name, "__NSConcreteStackBlock") == 0 ||
        strcmp(name, "_NSConcreteStackBlock") == 0)
        return mb_blocks_class_named("NSConcreteStackBlock");
    if (strcmp(name, "__NSConcreteMallocBlock") == 0 ||
        strcmp(name, "_NSConcreteMallocBlock") == 0)
        return mb_blocks_class_named("NSConcreteMallocBlock");
    if (strcmp(name, "__NSConcreteGlobalBlock") == 0 ||
        strcmp(name, "_NSConcreteGlobalBlock") == 0)
        return mb_blocks_class_named("NSConcreteGlobalBlock");
    return mb_lookup_core(name);
}

void *mb_foundation_lookup_symbol(const char *name) {
    return mb_objc_lookup_symbol(name);
}

int mb_objc_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (!fn) return 0;
    typedef uint64_t (*fn6_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                              uint64_t, uint64_t);
    fn6_t f;
    memcpy(&f, &fn, sizeof(f));
    uint64_t r = f(args[0], args[1], args[2], args[3], args[4], args[5]);
    if (ret) *ret = r;
    return 1;
}
