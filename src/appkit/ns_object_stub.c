/*
 * ns_object_stub.c — C-shim helpers, trace, unimplemented exception helper,
 * and the minimal fallback NSObject root used only when agent C's ObjC runtime
 * is absent.
 */
#define _GNU_SOURCE
#include "ns_appkit_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const mb_appkit_objc_bridge_t *g_bridge;

void mb_appkit_set_objc_bridge(const mb_appkit_objc_bridge_t *bridge) {
    g_bridge = bridge;
}

const mb_appkit_objc_bridge_t *mb_appkit_get_objc_bridge(void) {
    return g_bridge;
}

static int trace_on(void) {
    const char *e = getenv("MB_APPKIT_TRACE");
    static int cached = -1;
    if (cached < 0) {
        cached = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return cached;
}

void mb_appkit_trace(const char *fmt, ...) {
    if (!trace_on()) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "mb-appkit: ");
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    fflush(stderr);
}

static unsigned long g_next_id;

unsigned long mb_appkit_next_id(void) {
    return ++g_next_id;
}

void mb_appkit_unimplemented(const char *reason) {
    fprintf(stderr, "NSInternalInconsistencyException: %s\n",
            reason ? reason : "unimplemented AppKit API");
    fflush(stderr);
    abort();
}

/* Convert an AppKit string argument to a newly allocated UTF-8 copy. In the
 * C-shim path the argument is a CFStringRef; with the ObjC bridge installed
 * it is an NSString*. NULL is treated as the empty string. */
/* MB-STUB: agent-c mb_foundation_* */
int mb_appkit_string_to_utf8(void *nsstring, char **out, size_t *len) {
    if (out) *out = NULL;
    if (len) *len = 0;
    if (!out || !len) return -1;
    if (!nsstring) {
        char *e = (char *)malloc(1);
        if (!e) return -1;
        e[0] = '\0';
        *out = e;
        *len = 0;
        return 0;
    }
    const char *u = NULL;
    size_t n = 0;
    if (g_bridge && g_bridge->abi_version == MB_APPKIT_OBJC_BRIDGE_ABI) {
        u = g_bridge->utf8String ? g_bridge->utf8String(nsstring) : NULL;
        if (!u) {
            mb_cf_set_error("AppKit string argument is not an NSString");
            return -1;
        }
        n = strlen(u);
    } else {
        u = mb_cf_string_utf8((CFStringRef)nsstring, &n);
        if (!u) {
            mb_cf_set_error("AppKit string argument is not a CFString (no ObjC bridge)");
            return -1;
        }
    }
    char *copy = (char *)malloc(n + 1);
    if (!copy) { mb_cf_set_error("out of memory"); return -1; }
    memcpy(copy, u, n);
    copy[n] = '\0';
    *out = copy;
    *len = n;
    return 0;
}

/* Create a CFString (+1) in C-shim mode, or a +1 NSString via the bridge. */
void *mb_appkit_string_from_utf8(const char *s, size_t len) {
    if (!s) { s = ""; len = 0; }
    if (g_bridge && g_bridge->abi_version == MB_APPKIT_OBJC_BRIDGE_ABI) {
        if (!g_bridge->createNSStringUTF8) {
            mb_cf_set_error("AppKit: ObjC bridge has no createNSStringUTF8");
            return NULL;
        }
        return g_bridge->createNSStringUTF8(s, len);
    }
    return (void *)(uintptr_t)CFStringCreateWithBytes(NULL, (const UInt8 *)s,
                                                      (CFIndex)len,
                                                      kCFStringEncodingUTF8, 0);
}

/* Minimal NSObject shim (fallback only; agent C's runtime supplies the real
 * NSObject). It records a class name and a refcount; AppKit does not use it
 * as an ObjC object. */
/* MB-STUB: agent-c mb_foundation_* */
typedef struct {
    uint32_t magic;
    uint32_t refs;
    char *class_name;
} mb_nsobject_t;

#define MB_NSOBJECT_MAGIC 0x4e534f42U /* 'NSOB' */

void *mb_nsobject_alloc(const char *class_name) {
    mb_nsobject_t *o = (mb_nsobject_t *)calloc(1, sizeof(*o));
    if (!o) return NULL;
    o->magic = MB_NSOBJECT_MAGIC;
    o->refs = 1;
    o->class_name = strdup(class_name ? class_name : "NSObject");
    if (!o->class_name) { free(o); return NULL; }
    return o;
}

const char *mb_nsobject_class_name(const void *obj) {
    const mb_nsobject_t *o = (const mb_nsobject_t *)obj;
    if (!o || o->magic != MB_NSOBJECT_MAGIC) return NULL;
    return o->class_name;
}
