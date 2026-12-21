/*
 * ns_objc_bridge.c — AppKit <-> agent C Objective-C runtime bridge.
 *
 * Installs the mb_appkit_objc_bridge_t so AppKit delegate callbacks dispatch
 * through the runtime's objc_msgSend lookup, strings passed to/from AppKit are
 * real Foundation NSString objects, and ARC retain/release use agent C's
 * entry points. Host-IMP objects are called directly; guest IMPs run through
 * the ARM64 engine re-entry helper in ns_application.c.
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include "ns_appkit_internal.h"
#include "../mb_appkit.h"
#include "../mb_objc.h"
#include "../mb_foundation.h"
#include "../objc_internal.h"
#include "ns_objc_bridge_returns.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const mb_appkit_objc_bridge_t *g_installed;

static void *bridge_lookup(void *obj, const char *selector,
                           void **sel_out, int *kind_out) {
    if (!obj || !selector) return NULL;
    mb_objc_runtime_init();
    void *sel = sel_registerName(selector);
    mb_lookup_out_t out;
    memset(&out, 0, sizeof(out));
    uint64_t found = mb_objc_lookup_imp((uint64_t)(uintptr_t)obj,
                                         (uint64_t)(uintptr_t)sel,
                                         (uint64_t)(uintptr_t)&out);
    if (!found || out.kind == MB_IMP_NONE || out.kind == MB_IMP_HOOK)
        return NULL;
    if (sel_out) *sel_out = (void *)(uintptr_t)out.sel;
    if (kind_out) *kind_out = (int)out.kind;
    return (void *)(uintptr_t)out.imp;
}

static void *bridge_send(void *obj, const char *selector,
                         uint64_t arg1, uint64_t arg2) {
    void *sel = NULL;
    int kind = 0;
    void *imp = bridge_lookup(obj, selector, &sel, &kind);
    if (!imp) return NULL;
    if (kind == MB_IMP_GUEST) {
        mb_appkit_imp_result_t res;
        if (!mb_appkit_guest_imp_call((uint64_t)(uintptr_t)imp,
                                      (uint64_t)(uintptr_t)obj,
                                      (uint64_t)(uintptr_t)sel,
                                      arg1, arg2, 0, 0, &res))
            return NULL;
        return (void *)(uintptr_t)res.x0;
    }
    uint64_t ret = mb_objc_host_call_u64(imp, obj, sel, arg1, arg2, 0);
    return (void *)(uintptr_t)ret;
}

static void *bridge_msgSend0(void *obj, const char *selector) {
    return bridge_send(obj, selector, 0, 0);
}

static void *bridge_msgSend1(void *obj, const char *selector, void *arg1) {
    return bridge_send(obj, selector, (uint64_t)(uintptr_t)arg1, 0);
}

static void *bridge_msgSend2(void *obj, const char *selector, void *arg1,
                             void *arg2) {
    return bridge_send(obj, selector, (uint64_t)(uintptr_t)arg1,
                       (uint64_t)(uintptr_t)arg2);
}

static int bridge_respondsToSelector(void *obj, const char *selector) {
    if (!obj || !selector) return 0;
    mb_objc_runtime_init();
    return object_respondsToSelector(obj, sel_registerName(selector));
}

static void *bridge_retain(void *obj) { return objc_retain(obj); }

static void bridge_release(void *obj) { objc_release(obj); }

static const char *bridge_utf8String(void *obj) {
    if (!obj || !mb_nsstring_is_obj(obj)) return NULL;
    void *sel = sel_registerName("UTF8String");
    void *m = class_getInstanceMethod(object_getClass(obj), sel);
    if (!m) return NULL;
    void *imp = method_getImplementation(m);
    if (!imp) return NULL;
    return (const char *)mb_objc_host_call1(imp, obj, sel, 0);
}

static void *bridge_createNSStringUTF8(const char *bytes, size_t len) {
    char *buf = (char *)malloc(len + 1);
    if (!buf) return NULL;
    if (bytes && len) memcpy(buf, bytes, len);
    buf[len] = '\0';
    return mb_nsstring_new_owned(buf, len, len + 1);
}

static const mb_appkit_objc_bridge_t g_bridge = {
    MB_APPKIT_OBJC_BRIDGE_ABI,
    0,
    bridge_msgSend0,
    bridge_msgSend1,
    bridge_msgSend2,
    bridge_respondsToSelector,
    bridge_retain,
    bridge_release,
    bridge_utf8String,
    bridge_createNSStringUTF8
};

void mb_appkit_objc_bridge_install(void) {
    if (g_installed == &g_bridge) return;
    extern int mb_objc_register_foundation_classes(void);
    extern int mb_objc_register_appkit_classes(void);
    (void)mb_objc_register_foundation_classes();
    (void)mb_objc_register_appkit_classes();
    mb_appkit_set_objc_bridge(&g_bridge);
    g_installed = &g_bridge;
}
