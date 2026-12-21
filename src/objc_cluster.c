/*
 * objc_cluster.c — toll-free bridging between the Foundation class
 * clusters and CoreFoundation (agent C, Wave 3, DC3.3 a').
 *
 * The Foundation classes are Objective-C objects (isa at offset 0) and
 * D's CF objects start with the mb_cf_header_t magic/kind header, so the
 * bridge owns the conversion and caches identity: repeated conversion of
 * the same object returns the same pointer, and a CF object returned by
 * mb_objc_bridge_ns_to_cf maps back to the original NS object through
 * mb_objc_bridge_cf_to_ns.
 *
 * Documented gaps: calling CFGetTypeID()/CFString* directly on an NS
 * object sees no CF header; CFDictionary has no key-enumeration API in
 * the CF subset, so CFDictionary -> NSDictionary is not bridged
 * (NSDictionary -> CFDictionary works); CFBoolean/CFURL/CFDate are not
 * bridged; mutable Foundation classes are not cluster subclasses.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_bridge.h"

#define MB_BRIDGE_MAX 64

typedef struct {
    void *ns;      /* NS object (unretained; removed when destroyed) */
    CFTypeRef cf;  /* CF object (bridge owns +1; CFRelease on removal) */
} mb_bridge_entry_t;

static mb_bridge_entry_t g_bridge[MB_BRIDGE_MAX];
static int g_nbridge;

typedef struct {
    mb_class_t *isa;
    uint64_t count;
    void **items;
} mb_br_array_t;

typedef struct {
    mb_class_t *isa;
    uint64_t hashOptions;
    uint64_t count;
    void **keys;
    void **objects;
} mb_br_dict_t;

typedef struct {
    mb_class_t *isa;
    uint8_t *bytes;
    uint64_t length;
} mb_br_data_t;

static void *mb_br_cache_find_ns(void *ns) {
    for (int i = 0; i < g_nbridge; i++)
        if (g_bridge[i].ns == ns) return (void *)(uintptr_t)g_bridge[i].cf;
    return NULL;
}

static void *mb_br_cache_find_cf(CFTypeRef cf) {
    for (int i = 0; i < g_nbridge; i++)
        if (g_bridge[i].cf == cf) return g_bridge[i].ns;
    return NULL;
}

static void mb_br_cache_add(void *ns, CFTypeRef cf) {
    if (g_nbridge >= MB_BRIDGE_MAX) return;
    for (int i = 0; i < g_nbridge; i++) {
        if (g_bridge[i].ns == ns) {
            CFRelease(g_bridge[i].cf);
            g_bridge[i].cf = cf;
            return;
        }
        if (g_bridge[i].cf == cf) return;
    }
    g_bridge[g_nbridge].ns = ns;
    g_bridge[g_nbridge].cf = cf;
    g_nbridge++;
}

int mb_objc_bridge_is_cf(const void *obj) {
    if (!obj) return 0;
    /* A real CF object carries the CF header magic at offset 0; check it
     * first so an NS class walk never treats that header as an isa. */
    if (CFGetTypeID((CFTypeRef)obj) != 0) return 1;
    return 0;
}

CFTypeID mb_objc_bridge_get_type_id(const void *obj) {
    if (!obj) return 0;
    /* Real CF object (header magic valid): its CF type ID directly.
     * Otherwise the object is an NS class-cluster instance. */
    CFTypeID cft = CFGetTypeID((CFTypeRef)obj);
    if (cft) return cft;
    if (mb_nsstring_is_obj((void *)obj)) return CFStringGetTypeID();
    if (mb_nsarray_is_obj((void *)obj)) return CFArrayGetTypeID();
    if (mb_nsdictionary_is_obj((void *)obj)) return CFDictionaryGetTypeID();
    if (mb_nsnumber_is_obj((void *)obj)) return CFNumberGetTypeID();
    if (mb_nsdata_is_obj((void *)obj)) return CFDataGetTypeID();
    return 0;
}

static CFTypeRef mb_br_string_to_cf(void *obj) {
    size_t len = 0;
    const char *s = mb_nsstring_cstr(obj, &len);
    if (!s) return NULL;
    return CFStringCreateWithBytes(kCFAllocatorDefault, (const UInt8 *)s,
                                   (CFIndex)len, kCFStringEncodingUTF8, 0);
}

static CFTypeRef mb_br_array_to_cf(void *obj) {
    mb_br_array_t *a = (mb_br_array_t *)obj;
    if (a->count > 65536) return NULL;
    size_t n = (size_t)a->count;
    const void **vals = n ? (const void **)calloc(n, sizeof(void *)) : NULL;
    if (n && !vals) return NULL;
    for (size_t i = 0; i < n; i++) {
        void *item = a->items ? a->items[i] : NULL;
        vals[i] = item ? mb_objc_bridge_ns_to_cf(item) : NULL;
    }
    CFArrayRef arr = CFArrayCreate(kCFAllocatorDefault, vals, (CFIndex)n,
                                    &kCFTypeArrayCallBacks);
    free(vals);
    return arr;
}

static CFTypeRef mb_br_dict_to_cf(void *obj) {
    mb_br_dict_t *d = (mb_br_dict_t *)obj;
    if (d->count > 65536) return NULL;
    size_t n = (size_t)d->count;
    const void **keys = n ? (const void **)calloc(n, sizeof(void *)) : NULL;
    const void **vals = n ? (const void **)calloc(n, sizeof(void *)) : NULL;
    if (n && (!keys || !vals)) { free(keys); free(vals); return NULL; }
    for (size_t i = 0; i < n; i++) {
        void *k = d->keys ? d->keys[i] : NULL;
        void *v = d->objects ? d->objects[i] : NULL;
        keys[i] = k ? mb_objc_bridge_ns_to_cf(k) : NULL;
        vals[i] = v ? mb_objc_bridge_ns_to_cf(v) : NULL;
    }
    CFDictionaryRef dict = CFDictionaryCreate(
        kCFAllocatorDefault, keys, vals, (CFIndex)n,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    free(keys);
    free(vals);
    return dict;
}

static CFTypeRef mb_br_number_to_cf(void *obj) {
    double d = mb_nsnumber_double_value(obj);
    return CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &d);
}

static CFTypeRef mb_br_data_to_cf(void *obj) {
    mb_br_data_t *d = (mb_br_data_t *)obj;
    if (d->length > (uint64_t)0x7fffffff) return NULL;
    return CFDataCreate(kCFAllocatorDefault, d->bytes, (CFIndex)d->length);
}

CFTypeRef mb_objc_bridge_ns_to_cf(void *obj) {
    if (!obj) return NULL;
    void *cached = mb_br_cache_find_ns(obj);
    if (cached) return (CFTypeRef)cached;
    CFTypeRef cf = NULL;
    if (mb_nsstring_is_obj(obj))
        cf = mb_br_string_to_cf(obj);
    else if (mb_nsarray_is_obj(obj))
        cf = mb_br_array_to_cf(obj);
    else if (mb_nsdictionary_is_obj(obj))
        cf = mb_br_dict_to_cf(obj);
    else if (mb_nsnumber_is_obj(obj))
        cf = mb_br_number_to_cf(obj);
    else if (mb_nsdata_is_obj(obj))
        cf = mb_br_data_to_cf(obj);
    if (!cf) return NULL;
    mb_br_cache_add(obj, cf);
    return cf;
}

static void *mb_br_make_ns(CFTypeRef cf) {
    CFTypeID kind = CFGetTypeID(cf);
    if (kind == CFStringGetTypeID()) {
        char buf[1024];
        if (!CFStringGetCString((CFStringRef)cf, buf, (CFIndex)sizeof(buf),
                                kCFStringEncodingUTF8))
            return NULL;
        return mb_nsstring_from_cstr(buf);
    }
    if (kind == CFArrayGetTypeID()) {
        CFIndex n = CFArrayGetCount((CFArrayRef)cf);
        if (n < 0 || n > 65536) return NULL;
        void *mcls = mb_foundation_class_named("NSMutableArray");
        if (!mcls) return NULL;
        mb_objc_call_result_t r;
        if (!mb_objc_send_result(mcls, sel_registerName("array"), 0, 0, 0, 0,
                                 &r) || !r.x0)
            return NULL;
        void *arr = (void *)(uintptr_t)r.x0;
        for (CFIndex i = 0; i < n; i++) {
            CFTypeRef item = (CFTypeRef)CFArrayGetValueAtIndex(
                (CFArrayRef)cf, i);
            void *nsitem = item ? mb_objc_bridge_cf_to_ns(item) : NULL;
            if (!nsitem) continue;
            mb_objc_send_result(arr, sel_registerName("addObject:"),
                                (uint64_t)(uintptr_t)nsitem, 0, 0, 0, &r);
        }
        return arr;
    }
    if (kind == CFNumberGetTypeID()) {
        double d = 0.0;
        if (!CFNumberGetValue((CFNumberRef)cf, kCFNumberDoubleType, &d))
            return NULL;
        mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
        if (fp) fp->d[0] = d;
        mb_objc_call_result_t r;
        if (!mb_objc_send_result((void *)mb_foundation_nsnumber_class(),
                                 sel_registerName("numberWithDouble:"), 0, 0,
                                 0, 0, &r) || !r.x0)
            return NULL;
        return (void *)(uintptr_t)r.x0;
    }
    if (kind == CFDataGetTypeID()) {
        CFIndex n = CFDataGetLength((CFDataRef)cf);
        const UInt8 *b = CFDataGetBytePtr((CFDataRef)cf);
        if (n < 0) return NULL;
        mb_objc_call_result_t r;
        if (!mb_objc_send_result(
                (void *)mb_foundation_class_named("NSData"),
                sel_registerName("dataWithBytes:length:"),
                (uint64_t)(uintptr_t)b, (uint64_t)n, 0, 0, &r) || !r.x0)
            return NULL;
        return (void *)(uintptr_t)r.x0;
    }
    return NULL;
}

void *mb_objc_bridge_cf_to_ns(CFTypeRef cf) {
    if (!cf) return NULL;
    void *cached = mb_br_cache_find_cf(cf);
    if (cached) return cached;
    void *ns = mb_br_make_ns(cf);
    if (!ns) return NULL;
    mb_br_cache_add(ns, CFRetain(cf));
    return ns;
}

void mb_objc_bridge_object_cleanup(void *obj) {
    if (!obj) return;
    for (int i = 0; i < g_nbridge; i++) {
        if (g_bridge[i].ns == obj) {
            CFTypeRef cf = g_bridge[i].cf;
            g_bridge[i] = g_bridge[g_nbridge - 1];
            g_nbridge--;
            if (cf) CFRelease(cf);
            return;
        }
    }
}
