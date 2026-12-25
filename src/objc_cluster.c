/*
 * objc_cluster.c — toll-free bridging between the Foundation class
 * clusters and CoreFoundation (agent C; Wave 3 DC3.3 a', Wave 4 DC4.5).
 *
 * The Foundation classes are Objective-C objects (isa at offset 0) and
 * D's CF objects start with the mb_cf_header_t magic/kind header, so the
 * bridge owns the conversion and caches identity: repeated conversion of
 * the same object returns the same pointer, and a CF object returned by
 * mb_objc_bridge_ns_to_cf maps back to the original NS object through
 * mb_objc_bridge_cf_to_ns.
 *
 * Wave 4 (DC4.5) bridging set (D's public mb_cf.h API only):
 *   - mb_objc_bridge_get_type_id maps the __NSCF* / Foundation class
 *     clusters (NSString/NSArray/NSDictionary/NSNumber/NSData/NSURL/
 *     NSDate, bool NSNumbers -> CFBooleanGetTypeID()) and real CF objects;
 *   - CFBoolean <-> NSNumber(bool) (kCFBooleanTrue/False are immortal),
 *   - CFNumber -> NSNumber (integer CFNumbers -> numberWithLongLong:,
 *     float/double -> numberWithDouble:; NSNumber integer/double ->
 *     CFNumberCreate with kCFNumberLongLongType/kCFNumberDoubleType),
 *   - CFURL <-> NSURL for file URLs (CFURLCreateWithFileSystemPath /
 *     CFURLCopyPath),
 *   - CFDate <-> NSDate (CF absolute time is 978307200 s after the Unix
 *     epoch NSDate stores),
 *   - CFDictionary -> NSDictionary: a CFDictionary created by
 *     mb_objc_bridge_ns_to_cf maps back by cache identity;
 *     mb_objc_bridge_cf_dictionary_to_ns(cf, keys, nkeys) rebuilds an
 *     NSMutableDictionary from a foreign CFDictionary using a caller key
 *     list, because D's public CFDictionary API (CFDictionaryGetCount /
 *     CFDictionaryGetValue / CFDictionaryGetValueIfPresent) has no key
 *     enumeration (coordination request to D: CFDictionaryGetKeysAndValues).
 *
 * Documented gaps: calling CFGetTypeID()/CFString* directly on an NS
 * object sees no CF header (use the bridge conversion); mutable
 * Foundation classes are not cluster subclasses; non-file NSURLs are not
 * bridged; CFDictionary -> NS without a key list only works for
 * dictionaries the bridge created.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_bridge.h"
/* The shared Foundation I/O helpers (mb_h_io_*) are declared under
 * MB_FOUNDATION_IO_IMPL in agent H's public header. */
#define MB_FOUNDATION_IO_IMPL
#include "mb_foundation_io.h"

#define MB_BRIDGE_MAX 64

/* NSDate's timeIntervalSince1970 base and CF absolute time (2001-01-01)
 * differ by this many seconds. */
#define MB_CF_DATE_EPOCH_OFFSET 978307200.0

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

static int mb_br_is_kind(const void *obj, mb_class_t *want) {
    if (!obj || !want) return 0;
    mb_class_t *c = *(mb_class_t *const *)obj;
    for (int i = 0; c && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}

static int mb_br_is_url(const void *obj) {
    return mb_br_is_kind(obj, (mb_class_t *)mb_h_io_register_url());
}

/* First character of an NSNumber's objCType ('B' for numberWithBool:). */
static char mb_br_number_enc(void *num) {
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (!mb_objc_send_result(num, sel_registerName("objCType"), 0, 0, 0, 0,
                             &r) || !r.ok || !r.x0)
        return 0;
    const char *enc = (const char *)(uintptr_t)r.x0;
    return enc ? enc[0] : 0;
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
    if (mb_nsnumber_is_obj((void *)obj)) {
        char enc = mb_br_number_enc((void *)obj);
        if (enc == 'B') return CFBooleanGetTypeID();
        return CFNumberGetTypeID();
    }
    if (mb_nsdata_is_obj((void *)obj)) return CFDataGetTypeID();
    if (mb_br_is_url(obj)) return CFURLGetTypeID();
    if (mb_h_io_is_nsdate((void *)obj)) return CFDateGetTypeID();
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
    char t = mb_br_number_enc(obj);
    if (t == 'B' || t == 'c') {
        /* boolean NSNumber -> the immortal CFBoolean singletons */
        mb_objc_call_result_t r;
        memset(&r, 0, sizeof(r));
        if (mb_objc_send_result(obj, sel_registerName("boolValue"), 0, 0, 0,
                                0, &r) && r.ok && r.x0)
            return (CFTypeRef)CFRetain(kCFBooleanTrue);
        return (CFTypeRef)CFRetain(kCFBooleanFalse);
    }
    if (t == 'd' || t == 'f') {
        double d = mb_nsnumber_double_value(obj);
        return CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &d);
    }
    /* integer NSNumber: keep the integer type */
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (mb_objc_send_result(obj, sel_registerName("longLongValue"), 0, 0, 0,
                            0, &r) && r.ok) {
        long long ll = (long long)r.x0;
        return CFNumberCreate(kCFAllocatorDefault, kCFNumberLongLongType, &ll);
    }
    double d = mb_nsnumber_double_value(obj);
    return CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &d);
}

static CFTypeRef mb_br_data_to_cf(void *obj) {
    mb_br_data_t *d = (mb_br_data_t *)obj;
    if (d->length > (uint64_t)0x7fffffff) return NULL;
    return CFDataCreate(kCFAllocatorDefault, d->bytes, (CFIndex)d->length);
}

static CFTypeRef mb_br_url_to_cf(void *obj) {
    mb_h_io_url_t *u = (mb_h_io_url_t *)obj;
    if (!u || !u->path) return NULL;
    if (!u->scheme || strcmp(u->scheme, "file") != 0) return NULL;
    CFStringRef cfPath = CFStringCreateWithCString(
        kCFAllocatorDefault, u->path, kCFStringEncodingUTF8);
    if (!cfPath) return NULL;
    CFURLRef url = CFURLCreateWithFileSystemPath(
        kCFAllocatorDefault, cfPath, kCFURLPOSIXPathStyle, 0);
    CFRelease(cfPath);
    return url;
}

static CFTypeRef mb_br_date_to_cf(void *obj) {
    double at = 0.0;
    if (!mb_h_io_nsdate_get(obj, &at)) return NULL;
    return CFDateCreate(kCFAllocatorDefault, at - MB_CF_DATE_EPOCH_OFFSET);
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
    else if (mb_br_is_url(obj))
        cf = mb_br_url_to_cf(obj);
    else if (mb_h_io_is_nsdate(obj))
        cf = mb_br_date_to_cf(obj);
    if (!cf) return NULL;
    mb_br_cache_add(obj, cf);
    return cf;
}

static int mb_br_cf_number_is_float(CFNumberType t) {
    return t == kCFNumberFloat32Type || t == kCFNumberFloat64Type ||
           t == kCFNumberFloatType || t == kCFNumberDoubleType ||
           t == kCFNumberCGFloatType;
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
    if (kind == CFBooleanGetTypeID()) {
        return mb_h_io_number_bool(CFBooleanGetValue((CFBooleanRef)cf) ? 1 : 0);
    }
    if (kind == CFNumberGetTypeID()) {
        CFNumberType nt = CFNumberGetType((CFNumberRef)cf);
        if (!mb_br_cf_number_is_float(nt)) {
            long long ll = 0;
            if (CFNumberGetValue((CFNumberRef)cf, kCFNumberLongLongType, &ll))
                return mb_h_io_number_ll(ll);
        }
        double d = 0.0;
        if (!CFNumberGetValue((CFNumberRef)cf, kCFNumberDoubleType, &d))
            return NULL;
        return mb_h_io_number_double(d);
    }
    if (kind == CFDataGetTypeID()) {
        CFIndex n = CFDataGetLength((CFDataRef)cf);
        const UInt8 *b = CFDataGetBytePtr((CFDataRef)cf);
        if (n < 0) return NULL;
        return mb_h_io_data(b, (size_t)n);
    }
    if (kind == CFURLGetTypeID()) {
        CFStringRef cfPath = CFURLCopyPath((CFURLRef)cf);
        if (!cfPath) return NULL;
        char buf[1024];
        Boolean ok = CFStringGetCString(cfPath, buf, (CFIndex)sizeof(buf),
                                        kCFStringEncodingUTF8);
        CFRelease(cfPath);
        if (!ok) return NULL;
        void *nsPath = mb_h_io_string(buf);
        if (!nsPath) return NULL;
        void *url_cls = mb_h_io_register_url();
        if (!url_cls) return NULL;
        uint64_t res = mb_h_io_call_class(url_cls, "fileURLWithPath:",
                                          (uint64_t)(uintptr_t)nsPath, 0, 0,
                                          0);
        return (void *)(uintptr_t)res;
    }
    if (kind == CFDateGetTypeID()) {
        double cfat = CFDateGetAbsoluteTime((CFDateRef)cf);
        return mb_h_io_nsdate_new(cfat + MB_CF_DATE_EPOCH_OFFSET);
    }
    if (kind == CFDictionaryGetTypeID()) {
        /* A dictionary the bridge produced maps back by cache identity;
         * a foreign CFDictionary needs mb_objc_bridge_cf_dictionary_to_ns
         * with a caller key list (no key enumeration API in the CF
         * subset). */
        return NULL;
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

void *mb_objc_bridge_cf_dictionary_to_ns(const void *cf, const void *const *keys,
                                         unsigned long nkeys) {
    if (!cf || !keys || !nkeys) return NULL;
    if (CFGetTypeID(cf) != CFDictionaryGetTypeID()) return NULL;
    void *cached = mb_br_cache_find_cf(cf);
    if (cached) return cached;
    void *dict = mb_h_io_mutable_dict_new();
    if (!dict) return NULL;
    for (unsigned long i = 0; i < nkeys; i++) {
        if (!keys[i]) continue;
        const void *val = NULL;
        if (!CFDictionaryGetValueIfPresent((CFDictionaryRef)cf, keys[i],
                                           &val) || !val)
            continue;
        void *nskey = mb_objc_bridge_cf_to_ns(keys[i]);
        void *nsval = mb_objc_bridge_cf_to_ns(val);
        if (!nskey || !nsval) continue;
        mb_h_io_dict_set(dict, nskey, nsval);
    }
    mb_br_cache_add(dict, CFRetain(cf));
    return dict;
}

/* CFDate helpers exchanging the double absolute time as a 64-bit bit
 * pattern: the CF shim ABI passes integer x0..x5 only, so guest code cannot
 * pass or return a double directly to CFDateCreate/CFDateGetAbsoluteTime. */
const void *mb_objc_bridge_cf_date_create_bits(uint64_t bits) {
    double at = 0.0;
    memcpy(&at, &bits, sizeof(at));
    return CFDateCreate(kCFAllocatorDefault, at);
}

int mb_objc_bridge_cf_date_bits(const void *cf, uint64_t *bits_out) {
    if (!cf || CFGetTypeID(cf) != CFDateGetTypeID()) return 0;
    double at = CFDateGetAbsoluteTime((CFDateRef)cf);
    if (bits_out) memcpy(bits_out, &at, sizeof(at));
    return 1;
}

/* Accessor for the immortal CFBoolean singletons.  Guest code cannot load
 * D's host .data symbols (kCFBooleanTrue/kCFBooleanFalse) in interpreter
 * mode because mem_ok rejects host data addresses, so the bridge exposes
 * their values through this call instead. */
const void *mb_objc_bridge_cf_boolean(int value) {
    return value ? (const void *)kCFBooleanTrue
                 : (const void *)kCFBooleanFalse;
}

void mb_objc_bridge_object_cleanup(void *obj) {    if (!obj) return;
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
