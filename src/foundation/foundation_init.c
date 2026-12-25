/*
 * foundation_init.c — host class setup for the minimal Foundation surface,
 * NSObject implementation, description/equality helpers and object cleanup.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_NSObject;
static mb_class_t *g_NSString, *g_NSConstantString, *g_NSMutableString;
static mb_class_t *g_NSArray, *g_NSConstantArray, *g_NSMutableArray;
static mb_class_t *g_NSDictionary, *g_NSConstantDictionary, *g_NSMutableDictionary;
static mb_class_t *g_NSNumber, *g_NSConstantIntegerNumber;
static mb_class_t *g_NSConstantFloatNumber, *g_NSConstantDoubleNumber;
static mb_class_t *g_NSData;
static mb_class_t *g_NSException, *g_NSError;
static mb_class_t *g_NSThread, *g_NSRunLoop;
static mb_class_t *g___NSCFString, *g___NSCFArray, *g___NSCFDictionary;
static mb_class_t *g___NSCFNumber, *g___NSCFData;
static mb_class_t *g_NSMutableData;
static mb_class_t *g_NSSet, *g_NSMutableSet, *g_NSOrderedSet;
static mb_class_t *g_NSIndexPath;

static int mb_is_kind_of_class(void *obj, mb_class_t *want) {
    if (!obj || !want) return 0;
    mb_class_t *c = *(mb_class_t **)obj;
    for (int i = 0; c && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}

int mb_nsstring_is_obj(void *obj) {
    return obj && g_NSString && mb_is_kind_of_class(obj, g_NSString);
}
int mb_nsarray_is_obj(void *obj) {
    return obj && g_NSArray && mb_is_kind_of_class(obj, g_NSArray);
}
int mb_nsdictionary_is_obj(void *obj) {
    return obj && g_NSDictionary && mb_is_kind_of_class(obj, g_NSDictionary);
}
int mb_nsnumber_is_obj(void *obj) {
    return obj && g_NSNumber && mb_is_kind_of_class(obj, g_NSNumber);
}
int mb_nsdata_is_obj(void *obj) {
    return obj && g_NSData && mb_is_kind_of_class(obj, g_NSData);
}
int mb_nsexception_is_obj(void *obj) {
    return obj && g_NSException && mb_is_kind_of_class(obj, g_NSException);
}
static int mb_nserror_is_obj(void *obj) {
    return obj && g_NSError && mb_is_kind_of_class(obj, g_NSError);
}

int mb_objc_object_is_string(void *obj) { return mb_nsstring_is_obj(obj); }

void *mb_objc_object_description(void *obj) {
    if (!obj) return NULL;
    if (mb_nsstring_is_obj(obj)) return obj;
    if (mb_nsnumber_is_obj(obj)) {
        extern void *mb_nsnumber_string_value(void *obj);
        return mb_nsnumber_string_value(obj);
    }
    char buf[256];
    const char *cname = object_getClassName(obj);
    snprintf(buf, sizeof(buf), "<%s: %p>", cname ? cname : "?", obj);
    return mb_nsstring_from_cstr(buf);
}

int mb_objc_objects_equal(void *a, void *b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    if (mb_nsstring_is_obj(a) && mb_nsstring_is_obj(b))
        return mb_nsstring_object_equal(a, b);
    if (mb_nsnumber_is_obj(a) && mb_nsnumber_is_obj(b))
        return mb_nsnumber_object_equal(a, b);
    return 0;
}

/* ------------------------------------------------------------------ NSObject */

static u64 nb_init(ARGS6) { UNUSED6; return self; }
static u64 nb_retain(ARGS6) { UNUSED6; return U(objc_retain(P(self))); }
static u64 nb_release(ARGS6) { UNUSED6; objc_release(P(self)); return 0; }
static u64 nb_autorelease(ARGS6) { UNUSED6; return U(objc_autorelease(P(self))); }
static u64 nb_retainCount(ARGS6) {
    UNUSED6;
    long c = mb_objc_refcount(P(self));
    return c < 0 ? 0x7fffffffUL : (u64)c;
}
static u64 nb_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    return (u64)mb_objc_objects_equal(P(self), P(a2));
}
static u64 nb_hash(ARGS6) {
    UNUSED6;
    uintptr_t x = (uintptr_t)P(self);
    return (u64)((x >> 4) ^ (x >> 20));
}
static u64 nb_description(ARGS6) {
    UNUSED6;
    return U(mb_objc_object_description(P(self)));
}
static u64 nb_instance_class(ARGS6) {
    UNUSED6;
    void *isa = self ? *(void **)P(self) : NULL;
    return U(isa);
}
static u64 nb_instance_superclass(ARGS6) {
    UNUSED6;
    if (!self) return 0;
    mb_class_t *c = *(mb_class_t **)P(self);
    return U(c ? c->superclass : NULL);
}
static u64 nb_isKindOfClass(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_class_t *c = *(mb_class_t **)P(self);
    mb_class_t *want = (mb_class_t *)P(a2);
    for (int i = 0; c && want && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}
static u64 nb_isMemberOfClass(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *c = self ? *(void **)P(self) : NULL;
    return c == P(a2) ? 1 : 0;
}
static u64 nb_respondsToSelector(ARGS6) {
    UNUSED6;
    return (u64)object_respondsToSelector(P(self), P(a2));
}
static u64 nb_copy(ARGS6) {
    UNUSED6;
    return U(objc_retain(P(self)));
}
static u64 nb_dealloc(ARGS6) { UNUSED6; return 0; }
static u64 nb_self(ARGS6) { UNUSED6; return self; }
static u64 nb_debugDescription(ARGS6) {
    UNUSED6;
    return U(mb_objc_object_description(P(self)));
}
static u64 nb_conformsToProtocol(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return (u64)object_conformsToProtocol(P(self), P(a2));
}
static u64 nb_class_isKindOf(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_class_t *c = (mb_class_t *)P(self);
    mb_class_t *want = (mb_class_t *)P(a2);
    for (int i = 0; c && want && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}
static u64 nb_class_alloc(ARGS6) {
    UNUSED6;
    return U(objc_alloc(P(self)));
}
static u64 nb_class_new(ARGS6) {
    UNUSED6;
    void *obj = objc_alloc(P(self));
    if (!obj) return 0;
    mb_method_entry_t *m = mb_objc_lookup_method_entry((mb_class_t *)P(self), "init");
    if (m && m->imp_kind != MB_IMP_GUEST) {
        typedef u64 (*fn6_t)(u64, u64, u64, u64, u64, u64);
        fn6_t fn;
        memcpy(&fn, &m->imp, sizeof(fn));
        u64 r = fn(U(obj), U(mb_objc_intern_sel("init")), 0, 0, 0, 0);
        if (r) obj = P(r);
    }
    return U(obj);
}
static u64 nb_class_class(ARGS6) { UNUSED6; return self; }
static u64 nb_class_superclass(ARGS6) {
    UNUSED6;
    mb_class_t *c = (mb_class_t *)P(self);
    return U(c ? c->superclass : NULL);
}
static u64 nb_class_instancesRespond(ARGS6) {
    UNUSED6;
    return mb_objc_lookup_method_entry((mb_class_t *)P(self), (const char *)P(a2))
               ? 1 : 0;
}
static u64 nb_class_isSubclassOf(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_class_t *c = (mb_class_t *)P(self);
    mb_class_t *want = (mb_class_t *)P(a2);
    for (int i = 0; c && want && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}

const mb_host_method_t *mb_nsobject_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"init", "@16@0:8", (void *)nb_init},
        {"retain", "@16@0:8", (void *)nb_retain},
        {"release", "v16@0:8", (void *)nb_release},
        {"autorelease", "@16@0:8", (void *)nb_autorelease},
        {"retainCount", "Q16@0:8", (void *)nb_retainCount},
        {"isEqual:", "c24@0:8@16", (void *)nb_isEqual},
        {"hash", "Q16@0:8", (void *)nb_hash},
        {"description", "@16@0:8", (void *)nb_description},
        {"class", "#16@0:8", (void *)nb_instance_class},
        {"superclass", "#16@0:8", (void *)nb_instance_superclass},
        {"isKindOfClass:", "c24@0:8#16", (void *)nb_isKindOfClass},
        {"isMemberOfClass:", "c24@0:8#16", (void *)nb_isMemberOfClass},
        {"respondsToSelector:", "c24@0:8:16", (void *)nb_respondsToSelector},
        {"copy", "@16@0:8", (void *)nb_copy},
        {"self", "@16@0:8", (void *)nb_self},
        {"debugDescription", "@16@0:8", (void *)nb_debugDescription},
        {"conformsToProtocol:", "c24@0:8@16", (void *)nb_conformsToProtocol},
        {"dealloc", "v16@0:8", (void *)nb_dealloc},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsobject_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"alloc", "@16@0:8", (void *)nb_class_alloc},
        {"new", "@16@0:8", (void *)nb_class_new},
        {"class", "#16@0:8", (void *)nb_class_class},
        {"superclass", "#16@0:8", (void *)nb_class_superclass},
        {"instancesRespondToSelector:", "c24@0:8:16", (void *)nb_class_instancesRespond},
        {"isSubclassOfClass:", "c24@0:8#16", (void *)nb_class_isSubclassOf},
        {"isKindOfClass:", "c24@0:8#16", (void *)nb_class_isKindOf},
        {NULL, NULL, NULL}
    };
    return m;
}

/* ------------------------------------------------------------------ cleanup */

void mb_objc_object_cleanup(void *obj) {
    if (!obj) return;
    if (mb_objc_is_invocation_object(obj)) {
        mb_objc_invocation_object_cleanup(obj);
        return;
    }
    if (mb_objc_is_method_signature_object(obj)) {
        mb_objc_method_signature_cleanup(obj);
        return;
    }
    if (mb_objc_is_notification_object(obj)) {
        mb_notification_cleanup(obj);
        return;
    }
    if (mb_nsstring_is_obj(obj)) { mb_nsstring_cleanup(obj); return; }
    if (mb_nsarray_is_obj(obj)) { mb_nsarray_cleanup(obj); return; }
    if (mb_nsdictionary_is_obj(obj)) { mb_nsdictionary_cleanup(obj); return; }
    if (mb_nsdata_is_obj(obj)) { mb_nsdata_cleanup(obj); return; }
    if (g_NSSet && mb_is_kind_of_class(obj, g_NSSet)) {
        mb_nsset_cleanup(obj);
        return;
    }
    if (g_NSOrderedSet && mb_is_kind_of_class(obj, g_NSOrderedSet)) {
        mb_nsset_cleanup(obj);
        return;
    }
    if (mb_nsexception_is_obj(obj) || mb_nserror_is_obj(obj)) {
        mb_nsexception_cleanup(obj);
        return;
    }
}

/* ------------------------------------------------------------------ setup */

void mb_foundation_init(void) {
    if (g_NSObject) return;
    mb_objc_proxy_init();
    g_NSObject = mb_objc_host_class_create("NSObject", NULL, 8,
                                           mb_nsobject_instance_methods());
    if (g_NSObject)
        mb_objc_host_add_methods(g_NSObject, 1, mb_nsobject_class_methods());

    g_NSString = mb_objc_host_class_create("NSString", g_NSObject, 24,
                                           mb_nsstring_instance_methods());
    if (g_NSString)
        mb_objc_host_add_methods(g_NSString, 1, mb_nsstring_class_methods());
    g___NSCFString = mb_objc_host_class_create("__NSCFString", g_NSString, 24,
                                               NULL);
    if (!g___NSCFString) g___NSCFString = g_NSString;
    g_NSConstantString = mb_objc_host_class_create(
        "NSConstantString", g___NSCFString, 24, NULL);
    g_NSMutableString = mb_objc_host_class_create(
        "NSMutableString", g_NSString, 32,
        mb_nsmutablestring_instance_methods());
    if (g_NSMutableString)
        mb_objc_host_add_methods(g_NSMutableString, 1,
                                 mb_nsmutablestring_class_methods());

    g_NSArray = mb_objc_host_class_create("NSArray", g_NSObject, 24,
                                          mb_nsarray_instance_methods());
    if (g_NSArray)
        mb_objc_host_add_methods(g_NSArray, 1, mb_nsarray_class_methods());
    g___NSCFArray = mb_objc_host_class_create("__NSCFArray", g_NSArray, 24,
                                              NULL);
    if (!g___NSCFArray) g___NSCFArray = g_NSArray;
    g_NSConstantArray = mb_objc_host_class_create("NSConstantArray",
                                                  g___NSCFArray, 24, NULL);
    g_NSMutableArray = mb_objc_host_class_create(
        "NSMutableArray", g_NSArray, 24, mb_nsmutablearray_instance_methods());

    g_NSDictionary = mb_objc_host_class_create("NSDictionary", g_NSObject, 40,
                                               mb_nsdictionary_instance_methods());
    if (g_NSDictionary)
        mb_objc_host_add_methods(g_NSDictionary, 1,
                                 mb_nsdictionary_class_methods());
    g___NSCFDictionary = mb_objc_host_class_create("__NSCFDictionary",
                                                   g_NSDictionary, 40, NULL);
    if (!g___NSCFDictionary) g___NSCFDictionary = g_NSDictionary;
    g_NSConstantDictionary = mb_objc_host_class_create(
        "NSConstantDictionary", g___NSCFDictionary, 40, NULL);
    g_NSMutableDictionary = mb_objc_host_class_create(
        "NSMutableDictionary", g_NSDictionary, 40,
        mb_nsmutabledictionary_instance_methods());

    g_NSNumber = mb_objc_host_class_create("NSNumber", g_NSObject, 24,
                                           mb_nsnumber_instance_methods());
    if (g_NSNumber)
        mb_objc_host_add_methods(g_NSNumber, 1, mb_nsnumber_class_methods());
    g___NSCFNumber = mb_objc_host_class_create("__NSCFNumber", g_NSNumber, 24,
                                               NULL);
    if (!g___NSCFNumber) g___NSCFNumber = g_NSNumber;
    g_NSConstantIntegerNumber = mb_objc_host_class_create(
        "NSConstantIntegerNumber", g_NSNumber, 24, NULL);
    g_NSConstantFloatNumber = mb_objc_host_class_create(
        "NSConstantFloatNumber", g_NSNumber, 16, NULL);
    g_NSConstantDoubleNumber = mb_objc_host_class_create(
        "NSConstantDoubleNumber", g_NSNumber, 16, NULL);

    g_NSData = mb_objc_host_class_create("NSData", g_NSObject, 24,
                                         mb_nsdata_instance_methods());
    if (g_NSData)
        mb_objc_host_add_methods(g_NSData, 1, mb_nsdata_class_methods());
    g___NSCFData = mb_objc_host_class_create("__NSCFData", g_NSData, 24, NULL);
    if (!g___NSCFData) g___NSCFData = g_NSData;

    /* Wave 4: NSMutableData, NSSet/NSMutableSet, NSOrderedSet,
     * NSIndexPath. */
    g_NSMutableData = mb_objc_host_class_create(
        "NSMutableData", g_NSData, 32, mb_nsmutabledata_instance_methods());
    if (g_NSMutableData)
        mb_objc_host_add_methods(g_NSMutableData, 1,
                                 mb_nsmutabledata_class_methods());
    g_NSSet = mb_objc_host_class_create("NSSet", g_NSObject, 24,
                                        mb_nsset_instance_methods());
    if (g_NSSet)
        mb_objc_host_add_methods(g_NSSet, 1, mb_nsset_class_methods());
    g_NSMutableSet = mb_objc_host_class_create(
        "NSMutableSet", g_NSSet, 24, mb_nsmutableset_instance_methods());
    g_NSOrderedSet = mb_objc_host_class_create(
        "NSOrderedSet", g_NSObject, 24, mb_nsorderedset_instance_methods());
    if (g_NSOrderedSet)
        mb_objc_host_add_methods(g_NSOrderedSet, 1,
                                 mb_nsorderedset_class_methods());
    g_NSIndexPath = mb_objc_host_class_create(
        "NSIndexPath", g_NSObject, 24, mb_nsindexpath_instance_methods());
    if (g_NSIndexPath)
        mb_objc_host_add_methods(g_NSIndexPath, 1,
                                 mb_nsindexpath_class_methods());

    g_NSException = mb_objc_host_class_create(
        "NSException", g_NSObject, 32, mb_nsexception_instance_methods());
    if (g_NSException)
        mb_objc_host_add_methods(g_NSException, 1,
                                 mb_nsexception_class_methods());
    g_NSError = mb_objc_host_class_create("NSError", g_NSObject, 32,
                                          mb_nserror_instance_methods());
    if (g_NSError)
        mb_objc_host_add_methods(g_NSError, 1, mb_nserror_class_methods());

    g_NSThread = mb_objc_host_class_create("NSThread", g_NSObject, 8,
                                           mb_nsthread_instance_methods());
    if (g_NSThread)
        mb_objc_host_add_methods(g_NSThread, 1, mb_nsthread_class_methods());
    g_NSRunLoop = mb_objc_host_class_create("NSRunLoop", g_NSObject, 8,
                                            mb_nsrunloop_instance_methods());
    if (g_NSRunLoop)
        mb_objc_host_add_methods(g_NSRunLoop, 1, mb_nsrunloop_class_methods());

    /* Wave 3: KVC/KVO/performSelector method tables on NSObject, fast
     * enumeration on the collection classes, NSInvocation/NSMethodSignature
     * classes and the notification classes. */
    if (g_NSObject) {
        mb_objc_host_add_methods(g_NSObject, 0,
                                 mb_objc_kvc_instance_methods());
        mb_objc_host_add_methods(g_NSObject, 1, mb_objc_kvc_class_methods());
        mb_objc_host_add_methods(g_NSObject, 0,
                                 mb_objc_kvo_instance_methods());
        mb_objc_host_add_methods(g_NSObject, 0,
                                 mb_objc_invocation_nsobject_methods());
        mb_objc_host_add_methods(g_NSObject, 1,
                                 mb_objc_invocation_class_methods());
    }
    if (g_NSArray)
        mb_objc_host_add_methods(g_NSArray, 0,
                                 mb_objc_fastenum_array_methods());
    if (g_NSDictionary)
        mb_objc_host_add_methods(g_NSDictionary, 0,
                                 mb_objc_fastenum_dict_methods());
    if (g_NSSet)
        mb_objc_host_add_methods(g_NSSet, 0,
                                 mb_objc_fastenum_array_methods());
    if (g_NSOrderedSet)
        mb_objc_host_add_methods(g_NSOrderedSet, 0,
                                 mb_objc_fastenum_array_methods());
    mb_objc_invocation_init();
    mb_objc_notification_center_init();
}

void *mb_foundation_class_named(const char *name) {
    mb_foundation_init();
    if (!name) return NULL;
    if (strcmp(name, "NSObject") == 0) return g_NSObject;
    if (strcmp(name, "NSString") == 0) return g_NSString;
    if (strcmp(name, "NSConstantString") == 0) return g_NSConstantString;
    if (strcmp(name, "NSMutableString") == 0) return g_NSMutableString;
    if (strcmp(name, "NSArray") == 0) return g_NSArray;
    if (strcmp(name, "NSConstantArray") == 0) return g_NSConstantArray;
    if (strcmp(name, "NSMutableArray") == 0) return g_NSMutableArray;
    if (strcmp(name, "NSDictionary") == 0) return g_NSDictionary;
    if (strcmp(name, "NSConstantDictionary") == 0) return g_NSConstantDictionary;
    if (strcmp(name, "NSMutableDictionary") == 0) return g_NSMutableDictionary;
    if (strcmp(name, "NSNumber") == 0) return g_NSNumber;
    if (strcmp(name, "NSConstantIntegerNumber") == 0)
        return g_NSConstantIntegerNumber;
    if (strcmp(name, "NSConstantFloatNumber") == 0)
        return g_NSConstantFloatNumber;
    if (strcmp(name, "NSConstantDoubleNumber") == 0)
        return g_NSConstantDoubleNumber;
    if (strcmp(name, "NSData") == 0) return g_NSData;
    if (strcmp(name, "NSMutableData") == 0) return g_NSMutableData;
    if (strcmp(name, "NSSet") == 0) return g_NSSet;
    if (strcmp(name, "NSMutableSet") == 0) return g_NSMutableSet;
    if (strcmp(name, "NSOrderedSet") == 0) return g_NSOrderedSet;
    if (strcmp(name, "NSIndexPath") == 0) return g_NSIndexPath;
    if (strcmp(name, "NSException") == 0) return g_NSException;
    if (strcmp(name, "NSError") == 0) return g_NSError;
    if (strcmp(name, "NSThread") == 0) return g_NSThread;
    if (strcmp(name, "NSRunLoop") == 0) return g_NSRunLoop;
    if (strcmp(name, "__NSCFString") == 0) return g___NSCFString;
    if (strcmp(name, "__NSCFArray") == 0) return g___NSCFArray;
    if (strcmp(name, "__NSCFDictionary") == 0) return g___NSCFDictionary;
    if (strcmp(name, "__NSCFNumber") == 0) return g___NSCFNumber;
    if (strcmp(name, "__NSCFData") == 0) return g___NSCFData;
    if (strcmp(name, "NSProxy") == 0) return mb_objc_proxy_class();
    if (strcmp(name, "NSInvocation") == 0) return mb_foundation_nsinvocation_class();
    if (strcmp(name, "NSMethodSignature") == 0)
        return mb_foundation_nsmethodsignature_class();
    if (strcmp(name, "NSNotification") == 0)
        return mb_foundation_nsnotification_class();
    if (strcmp(name, "NSNotificationCenter") == 0)
        return mb_foundation_nsnotificationcenter_class();
    if (strcmp(name, "NSNotificationQueue") == 0)
        return mb_foundation_nsnotificationqueue_class();
    return NULL;
}

mb_class_t *mb_foundation_get_class(const char *name) {
    return mb_foundation_class_named(name);
}

mb_class_t *mb_foundation_nsobject_class(void) { mb_foundation_init(); return g_NSObject; }
mb_class_t *mb_foundation_nsstring_class(void) { mb_foundation_init(); return g_NSString; }
mb_class_t *mb_foundation_nsmutablestring_class(void) {
    mb_foundation_init();
    return g_NSMutableString;
}
mb_class_t *mb_foundation_nsarray_class(void) { mb_foundation_init(); return g_NSArray; }
mb_class_t *mb_foundation_nsmutablearray_class(void) { mb_foundation_init(); return g_NSMutableArray; }
mb_class_t *mb_foundation_nsdictionary_class(void) { mb_foundation_init(); return g_NSDictionary; }
mb_class_t *mb_foundation_nsmutabledictionary_class(void) { mb_foundation_init(); return g_NSMutableDictionary; }
mb_class_t *mb_foundation_nsnumber_class(void) { mb_foundation_init(); return g_NSNumber; }
mb_class_t *mb_foundation_nsdata_class(void) { mb_foundation_init(); return g_NSData; }
mb_class_t *mb_foundation_nsexception_class(void) { mb_foundation_init(); return g_NSException; }
mb_class_t *mb_foundation_nserror_class(void) { mb_foundation_init(); return g_NSError; }
mb_class_t *mb_foundation_nsrunloop_class(void) { mb_foundation_init(); return g_NSRunLoop; }
mb_class_t *mb_foundation_nsthread_class(void) { mb_foundation_init(); return g_NSThread; }
mb_class_t *mb_foundation_nscfstring_class(void) {
    mb_foundation_init();
    return g___NSCFString;
}
mb_class_t *mb_foundation_nscfarray_class(void) {
    mb_foundation_init();
    return g___NSCFArray;
}
mb_class_t *mb_foundation_nscfdictionary_class(void) {
    mb_foundation_init();
    return g___NSCFDictionary;
}
mb_class_t *mb_foundation_nscfnumber_class(void) {
    mb_foundation_init();
    return g___NSCFNumber;
}
mb_class_t *mb_foundation_nscfdata_class(void) {
    mb_foundation_init();
    return g___NSCFData;
}
mb_class_t *mb_foundation_nsproxy_class(void) {
    mb_foundation_init();
    return (mb_class_t *)mb_objc_proxy_class();
}
mb_class_t *mb_foundation_nsmutabledata_class(void) {
    mb_foundation_init();
    return g_NSMutableData;
}
mb_class_t *mb_foundation_nsset_class(void) {
    mb_foundation_init();
    return g_NSSet;
}
mb_class_t *mb_foundation_nsmutableset_class(void) {
    mb_foundation_init();
    return g_NSMutableSet;
}
mb_class_t *mb_foundation_nsorderedset_class(void) {
    mb_foundation_init();
    return g_NSOrderedSet;
}
mb_class_t *mb_foundation_nsindexpath_class(void) {
    mb_foundation_init();
    return g_NSIndexPath;
}

void *NSObject_class(void) { return mb_foundation_nsobject_class(); }
void *NSString_class(void) { return mb_foundation_nsstring_class(); }
void *NSMutableString_class(void) { return mb_foundation_nsmutablestring_class(); }
void *NSArray_class(void) { return mb_foundation_nsarray_class(); }
void *NSMutableArray_class(void) { return mb_foundation_nsmutablearray_class(); }
void *NSDictionary_class(void) { return mb_foundation_nsdictionary_class(); }
void *NSMutableDictionary_class(void) { return mb_foundation_nsmutabledictionary_class(); }
void *NSNumber_class(void) { return mb_foundation_nsnumber_class(); }
void *NSData_class(void) { return mb_foundation_nsdata_class(); }
void *NSException_class(void) { return mb_foundation_nsexception_class(); }
void *NSError_class(void) { return mb_foundation_nserror_class(); }
void *NSRunLoop_class(void) { return mb_foundation_nsrunloop_class(); }
void *NSThread_class(void) { return mb_foundation_nsthread_class(); }
