/*
 * ns_object_stub.c — C-shim helpers, trace, unimplemented exception helper,
 * and the minimal fallback NSObject root used only when agent C's ObjC runtime
 * is absent.
 */
#define _GNU_SOURCE
#include "ns_appkit_internal.h"
#include "../mb_objc_class_bridge.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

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

const char *mb_appkit_last_error(void) {
    return mb_cf_last_error();
}

/* Convert an AppKit string argument to a newly allocated UTF-8 copy. A bridge
 * NSString is converted through the runtime's UTF8String IMP; a CFStringRef is
 * accepted for C-shim applications (including the C-shim TestApp). NULL is
 * treated as the empty string. */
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
        if (u) n = strlen(u);
    }
    if (!u && CFGetTypeID((CFTypeRef)nsstring) == CFStringGetTypeID()) {
        u = mb_cf_string_utf8((CFStringRef)nsstring, &n);
    }
    if (!u) {
        mb_cf_set_error(g_bridge &&
                        g_bridge->abi_version == MB_APPKIT_OBJC_BRIDGE_ABI
                        ? "AppKit string argument is neither NSString nor CFString"
                        : "AppKit string argument is not a CFString (no ObjC bridge)");
        return -1;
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

/* Minimal NSObject shim (C-shim fallback when no ObjC class is involved;
 * agent C's runtime supplies the real NSObject). It records a class name and
 * a refcount; AppKit does not use it as an ObjC object. */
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

/* ---------------------------------------------------------------- shim dispatch */

typedef struct {
    const char *name;
    void *ptr;
    int is_data;
} appkit_shim_entry_t;

#define AK_F(n) { "_" #n, (void *)(uintptr_t)&n, 0 }
#define AK_D(n) { "_" #n, (void *)(uintptr_t)&n, 1 }

static const appkit_shim_entry_t g_appkit_shims[] = {
    AK_F(NSApplication_sharedApplication), AK_F(NSApplication_setDelegate),
    AK_F(NSApplication_delegate), AK_F(NSApplication_run),
    AK_F(NSApplication_terminate), AK_F(NSApplication_stop),
    AK_F(NSApplication_replyToApplicationShouldTerminate),
    AK_F(NSApplication_keyDown), AK_F(NSApplicationMain),
    AK_F(NSResponder_keyDown), AK_F(NSResponder_keyUp),
    AK_F(NSResponder_flagsChanged), AK_F(NSResponder_mouseDown),
    AK_F(NSResponder_nextResponder), AK_F(NSResponder_setNextResponder),
    AK_F(NSWindow_alloc_init), AK_F(NSWindow_makeKeyAndOrderFront),
    AK_F(NSWindow_close), AK_F(NSWindow_alloc_initWithContentRect),
    AK_F(NSWindow_orderOut), AK_F(NSWindow_setTitle), AK_F(NSWindow_title),
    AK_F(NSWindow_setContentView), AK_F(NSWindow_contentView),
    AK_F(NSWindow_isVisible), AK_F(NSWindow_setStyleMask),
    AK_F(NSWindow_styleMask), AK_F(NSWindow_alloc),
    AK_F(NSWindow_initWithContentRect),
    AK_F(NSView_alloc_initWithFrame), AK_F(NSView_addSubview),
    AK_F(NSView_removeFromSuperview), AK_F(NSView_superview),
    AK_F(NSView_setFrame), AK_F(NSView_getFrame), AK_F(NSView_getBounds),
    AK_F(NSView_setNeedsDisplay), AK_F(NSView_alloc),
    AK_F(NSView_initWithFrame),
    AK_F(NSTextField_alloc_initWithFrame), AK_F(NSTextField_labelWithString),
    AK_F(NSTextField_setStringValue), AK_F(NSTextField_stringValue),
    AK_F(NSTextField_setEditable), AK_F(NSTextField_isEditable),
    AK_F(NSTextField_alloc), AK_F(NSTextField_initWithFrame),
    AK_F(NSEvent_getType), AK_F(NSEvent_getKeyCode),
    AK_F(NSEvent_getModifierFlags), AK_F(NSEvent_getCharactersUTF8),
    AK_F(NSEvent_getLocationInWindow),
    AK_F(mb_appkit_set_objc_bridge), AK_F(mb_appkit_get_objc_bridge),
    AK_F(mb_appkit_set_link_ctx), AK_F(mb_appkit_unimplemented),
    AK_F(mb_appkit_last_error), AK_F(mb_appkit_get_classes),
    AK_F(mb_appkit_nib_available), AK_F(mb_nib_load_named),
    AK_F(mb_nib_load_path), AK_F(mb_appkit_runloop_pump),
    AK_F(mb_appkit_current_cg_context),
    /* Read-only Xlib queries for the DD3.4 a WM-hint/resize/event tests;
     * libX11 is already linked for the X11 backend. */
    AK_F(XOpenDisplay), AK_F(XCloseDisplay), AK_F(XDefaultRootWindow),
    AK_F(XInternAtom), AK_F(XQueryTree), AK_F(XFree),
    AK_F(XFetchName), AK_F(XGetClassHint), AK_F(XGetWMNormalHints),
    AK_F(XGetWMProtocols), AK_F(XGetTextProperty),
    AK_F(XKeysymToKeycode), AK_F(XSendEvent), AK_F(XSync),
    AK_F(XResizeWindow),
    AK_D(NSApp)
};

void *mb_appkit_shim_lookup(const char *name) {
    if (!name) return NULL;
    {
        void *cls = mb_objc_class_bridge_lookup_symbol(name);
        if (cls) return cls;
    }
    for (size_t i = 0; i < sizeof(g_appkit_shims) / sizeof(g_appkit_shims[0]); i++)
        if (strcmp(g_appkit_shims[i].name, name) == 0) return g_appkit_shims[i].ptr;
    return NULL;
}

static uint64_t appkit_generic_call(void *fn, const uint64_t a[6]) {
    typedef uint64_t (*generic_fn)(uint64_t, uint64_t, uint64_t,
                                   uint64_t, uint64_t, uint64_t);
    generic_fn f;
    memcpy(&f, &fn, sizeof(f));
    return f(a[0], a[1], a[2], a[3], a[4], a[5]);
}

int mb_appkit_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (!fn || !args || !ret) return 0;
    for (size_t i = 0; i < sizeof(g_appkit_shims) / sizeof(g_appkit_shims[0]); i++) {
        if (g_appkit_shims[i].is_data || g_appkit_shims[i].ptr != fn) continue;
        *ret = appkit_generic_call(fn, args);
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- class registration table */

#define AK_M(sel, fn) { sel, #fn, (void *)(uintptr_t)&fn }

static const mb_appkit_method_t g_nsapplication_methods[] = {
    AK_M("sharedApplication", NSApplication_sharedApplication),
    AK_M("setDelegate:", NSApplication_setDelegate),
    AK_M("delegate", NSApplication_delegate),
    AK_M("run", NSApplication_run),
    AK_M("terminate:", NSApplication_terminate),
    AK_M("stop:", NSApplication_stop),
    AK_M("replyToApplicationShouldTerminate:", NSApplication_replyToApplicationShouldTerminate),
    AK_M("keyDown:", NSApplication_keyDown)
};

static const mb_appkit_method_t g_nsresponder_methods[] = {
    AK_M("keyDown:", NSResponder_keyDown),
    AK_M("keyUp:", NSResponder_keyUp),
    AK_M("flagsChanged:", NSResponder_flagsChanged),
    AK_M("mouseDown:", NSResponder_mouseDown),
    AK_M("nextResponder", NSResponder_nextResponder),
    AK_M("setNextResponder:", NSResponder_setNextResponder)
};

static const mb_appkit_method_t g_nswindow_methods[] = {
    AK_M("alloc", NSWindow_alloc),
    AK_M("initWithContentRect:styleMask:backing:defer:", NSWindow_initWithContentRect),
    AK_M("makeKeyAndOrderFront:", NSWindow_makeKeyAndOrderFront),
    AK_M("close", NSWindow_close),
    AK_M("orderOut:", NSWindow_orderOut),
    AK_M("setTitle:", NSWindow_setTitle),
    AK_M("title", NSWindow_title),
    AK_M("contentView", NSWindow_contentView),
    AK_M("setContentView:", NSWindow_setContentView),
    AK_M("isVisible", NSWindow_isVisible),
    AK_M("setStyleMask:", NSWindow_setStyleMask),
    AK_M("styleMask", NSWindow_styleMask)
};

static const mb_appkit_method_t g_nsview_methods[] = {
    AK_M("alloc", NSView_alloc),
    AK_M("initWithFrame:", NSView_initWithFrame),
    AK_M("addSubview:", NSView_addSubview),
    AK_M("removeFromSuperview", NSView_removeFromSuperview),
    AK_M("superview", NSView_superview),
    AK_M("setFrame:", NSView_setFrame),
    AK_M("bounds", NSView_getBounds),
    AK_M("setNeedsDisplay:", NSView_setNeedsDisplay)
};

static const mb_appkit_method_t g_nstextfield_methods[] = {
    AK_M("alloc", NSTextField_alloc),
    AK_M("initWithFrame:", NSTextField_initWithFrame),
    AK_M("labelWithString:", NSTextField_labelWithString),
    AK_M("setStringValue:", NSTextField_setStringValue),
    AK_M("stringValue", NSTextField_stringValue),
    AK_M("setEditable:", NSTextField_setEditable),
    AK_M("isEditable", NSTextField_isEditable)
};

static const mb_appkit_method_t g_nsevent_methods[] = {
    AK_M("type", NSEvent_getType),
    AK_M("keyCode", NSEvent_getKeyCode),
    AK_M("modifierFlags", NSEvent_getModifierFlags),
    AK_M("locationInWindow", NSEvent_getLocationInWindow)
};

static const mb_appkit_class_t g_appkit_classes[] = {
    { "NSEvent", "NSObject", g_nsevent_methods,
      sizeof(g_nsevent_methods) / sizeof(g_nsevent_methods[0]) },
    { "NSResponder", "NSObject", g_nsresponder_methods,
      sizeof(g_nsresponder_methods) / sizeof(g_nsresponder_methods[0]) },
    { "NSView", "NSResponder", g_nsview_methods,
      sizeof(g_nsview_methods) / sizeof(g_nsview_methods[0]) },
    { "NSTextField", "NSView", g_nstextfield_methods,
      sizeof(g_nstextfield_methods) / sizeof(g_nstextfield_methods[0]) },
    { "NSWindow", "NSResponder", g_nswindow_methods,
      sizeof(g_nswindow_methods) / sizeof(g_nswindow_methods[0]) },
    { "NSApplication", "NSResponder", g_nsapplication_methods,
      sizeof(g_nsapplication_methods) / sizeof(g_nsapplication_methods[0]) }
};

const mb_appkit_class_t *mb_appkit_get_classes(size_t *count) {
    if (count) *count = sizeof(g_appkit_classes) / sizeof(g_appkit_classes[0]);
    return g_appkit_classes;
}
