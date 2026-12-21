/*
 * ns_appkit_classes.c — native Objective-C AppKit classes for MacBridge.
 *
 * Registers NSResponder, NSEvent (shell), NSView, NSTextField, NSWindow and
 * NSApplication with agent C's runtime via objc_allocateClassPair /
 * per-method add / objc_registerClassPair (DD-E1 a).  Existing C AppKit
 * objects are wrapped by thin ObjC objects with isa at offset 0 plus an
 * underlying mb_ns* pointer, so the C-shim TestApp and C structs are
 * byte-for-byte unchanged (DD-E1 wrapper layout addendum).
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ns_appkit_internal.h"
#include "ns_objc_bridge_returns.h"
#include "../mb_appkit.h"
#include "../mb_objc.h"
#include "../mb_objc_class_bridge.h"
#include "../objc_internal.h"

typedef struct {
    void *isa;
    struct mb_nswindow *window;
} mb_objc_nswindow_t;

typedef struct {
    void *isa;
    struct mb_nsview *view;
} mb_objc_nsview_t;

typedef struct {
    void *isa;
    struct mb_nsapplication *app;
} mb_objc_nsapplication_t;

#define ARGS6 uint64_t self, uint64_t sel, uint64_t a2, uint64_t a3, \
              uint64_t a4, uint64_t a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5
#define U(x) ((uint64_t)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))

static int g_appkit_registered;
static void *g_app_wrapper;

static NSRect rect_from_fp(void) {
    NSRect r = NSZeroRectValue();
    const mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    if (fp) {
        r.origin.x = fp->d[0];
        r.origin.y = fp->d[1];
        r.size.width = fp->d[2];
        r.size.height = fp->d[3];
    }
    return r;
}

static int class_is_named(void *obj, const char *want) {
    if (!obj || !want) return 0;
    const char *n = class_getName(object_getClass(obj));
    return n && strcmp(n, want) == 0;
}

static struct mb_nswindow *unwrap_window(void *self) {
    if (!self) return NULL;
    if (class_is_named(self, "NSWindow"))
        return ((mb_objc_nswindow_t *)self)->window;
    return NULL;
}

static struct mb_nsview *unwrap_view(void *self) {
    if (!self) return NULL;
    if (!class_is_named(self, "NSView") &&
        !class_is_named(self, "NSTextField"))
        return NULL;
    return ((mb_objc_nsview_t *)self)->view;
}

static struct mb_nsapplication *unwrap_app(void *self) {
    if (!self) return NULL;
    if (class_is_named(self, "NSApplication"))
        return ((mb_objc_nsapplication_t *)self)->app;
    return NULL;
}

static void *unwrap_responder(void *self) {
    struct mb_nsview *v = unwrap_view(self);
    if (v) return v;
    struct mb_nswindow *w = unwrap_window(self);
    if (w) return w;
    struct mb_nsapplication *a = unwrap_app(self);
    if (a) return a;
    return NULL;
}

#define MB_WRAP_CACHE 96
typedef struct {
    void *cptr;
    void *wrapper;
} mb_wrap_entry_t;
static mb_wrap_entry_t g_view_cache[MB_WRAP_CACHE];
static mb_wrap_entry_t g_window_cache[MB_WRAP_CACHE];
static mb_wrap_entry_t g_app_cache[MB_WRAP_CACHE];

static void *wrap_cache_find(mb_wrap_entry_t *cache, void *cptr) {
    for (size_t i = 0; i < MB_WRAP_CACHE; i++)
        if (cache[i].cptr == cptr) return cache[i].wrapper;
    return NULL;
}

static void wrap_cache_add(mb_wrap_entry_t *cache, void *cptr, void *wrapper) {
    for (size_t i = 0; i < MB_WRAP_CACHE; i++) {
        if (!cache[i].cptr) {
            cache[i].cptr = cptr;
            cache[i].wrapper = wrapper;
            objc_retain(wrapper);
            return;
        }
    }
}

static void *wrap_view(struct mb_nsview *v) {
    if (!v) return NULL;
    void *cached = wrap_cache_find(g_view_cache, v);
    if (cached) return cached;
    void *cls = objc_getClass(v->is_textfield ? "NSTextField" : "NSView");
    if (!cls) return NULL;
    mb_objc_nsview_t *w = (mb_objc_nsview_t *)objc_alloc(cls);
    if (!w) return NULL;
    w->view = v;
    wrap_cache_add(g_view_cache, v, w);
    return objc_autorelease(w);
}

static void *wrap_window(struct mb_nswindow *win) {
    if (!win) return NULL;
    void *cached = wrap_cache_find(g_window_cache, win);
    if (cached) return cached;
    void *cls = objc_getClass("NSWindow");
    if (!cls) return NULL;
    mb_objc_nswindow_t *w = (mb_objc_nswindow_t *)objc_alloc(cls);
    if (!w) return NULL;
    w->window = win;
    wrap_cache_add(g_window_cache, win, w);
    return objc_autorelease(w);
}

static void *wrap_app(struct mb_nsapplication *app) {
    if (!app) return NULL;
    if (g_app_wrapper) return g_app_wrapper;
    void *cached = wrap_cache_find(g_app_cache, app);
    if (cached) { g_app_wrapper = cached; return cached; }
    void *cls = objc_getClass("NSApplication");
    if (!cls) return NULL;
    mb_objc_nsapplication_t *w =
        (mb_objc_nsapplication_t *)objc_alloc(cls);
    if (!w) return NULL;
    w->app = app;
    wrap_cache_add(g_app_cache, app, w);
    g_app_wrapper = w;
    return w;
}

static void *wrap_appkit_ptr(void *p) {
    if (!p) return NULL;
    mb_ns_head_t *h = (mb_ns_head_t *)p;
    if (h->magic != MB_NS_MAGIC) return NULL;
    if (h->kind == MB_NS_KIND_VIEW) return wrap_view((struct mb_nsview *)p);
    if (h->kind == MB_NS_KIND_WINDOW)
        return wrap_window((struct mb_nswindow *)p);
    if (h->kind == MB_NS_KIND_APPLICATION)
        return wrap_app((struct mb_nsapplication *)p);
    return NULL;
}

/* ------------------------------------------------------------ NSApplication */

static uint64_t a_app_shared(ARGS6) {
    UNUSED6;
    if (g_app_wrapper) return U(g_app_wrapper);
    void *cls = P(self);
    struct mb_nsapplication *app =
        (struct mb_nsapplication *)NSApplication_sharedApplication();
    if (!app || !cls) return 0;
    mb_objc_nsapplication_t *w =
        (mb_objc_nsapplication_t *)objc_alloc(cls);
    if (!w) return 0;
    w->app = app;
    g_app_wrapper = w;
    objc_retain(w); /* stable singleton; +0 return to ARC callers */
    return U(w);
}

static uint64_t a_app_delegate(ARGS6) {
    UNUSED6;
    struct mb_nsapplication *a = unwrap_app(P(self));
    return U(a ? NSApplication_delegate(a) : NULL);
}

static uint64_t a_app_set_delegate(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsapplication *a = unwrap_app(P(self));
    if (a) NSApplication_setDelegate(a, P(a2));
    return 0;
}

static uint64_t a_app_run(ARGS6) {
    UNUSED6;
    NSApplication_run();
    return 0;
}

static uint64_t a_app_terminate(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsapplication *a = unwrap_app(P(self));
    if (a) NSApplication_terminate(a, P(a2));
    return 0;
}

static uint64_t a_app_stop(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsapplication *a = unwrap_app(P(self));
    if (a) NSApplication_stop(a);
    return 0;
}

static uint64_t a_app_reply_terminate(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsapplication *a = unwrap_app(P(self));
    if (a) NSApplication_replyToApplicationShouldTerminate(a, (int)a2);
    return 0;
}

static uint64_t a_app_keydown(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsapplication *a = unwrap_app(P(self));
    if (a) NSApplication_keyDown(a, P(a2));
    return 0;
}

/* ------------------------------------------------------------------ NSWindow */

static uint64_t a_window_init(ARGS6) {
    (void)sel; (void)a5;
    mb_objc_nswindow_t *w = (mb_objc_nswindow_t *)P(self);
    if (!w || w->window) return U(self);
    NSRect rect = rect_from_fp();
    struct mb_nswindow *win = (struct mb_nswindow *)
        NSWindow_alloc_initWithContentRect(&rect, (unsigned long)a2,
                                           (unsigned long)a3, (int)a4);
    if (!win) return 0;
    w->window = win;
    wrap_cache_add(g_window_cache, win, w);
    return U(self);
}

static uint64_t a_window_make_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (w) NSWindow_makeKeyAndOrderFront(w, P(a2));
    return 0;
}

static uint64_t a_window_close(ARGS6) {
    UNUSED6;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (w) NSWindow_close(w);
    return 0;
}

static uint64_t a_window_order_out(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (w) NSWindow_orderOut(w);
    return 0;
}

static uint64_t a_window_set_title(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (w) NSWindow_setTitle(w, P(a2));
    return 0;
}

static uint64_t a_window_title(ARGS6) {
    UNUSED6;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (!w) return 0;
    void *s = NSWindow_title(w);
    if (!s) return 0;
    objc_autorelease(s);
    return U(s);
}

static uint64_t a_window_content_view(ARGS6) {
    UNUSED6;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (!w) return 0;
    return U(wrap_view(NSWindow_contentView(w)));
}

static uint64_t a_window_set_content_view(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (!w) return 0;
    struct mb_nsview *v = unwrap_view(P(a2));
    if (P(a2) && !v) return 0;
    NSWindow_setContentView(w, v);
    return 0;
}

static uint64_t a_window_is_visible(ARGS6) {
    UNUSED6;
    struct mb_nswindow *w = unwrap_window(P(self));
    return w ? (uint64_t)NSWindow_isVisible(w) : 0;
}

static uint64_t a_window_set_style(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (w) NSWindow_setStyleMask(w, (unsigned long)a2);
    return 0;
}

static uint64_t a_window_style(ARGS6) {
    UNUSED6;
    struct mb_nswindow *w = unwrap_window(P(self));
    return w ? (uint64_t)NSWindow_styleMask(w) : 0;
}

/* -------------------------------------------------------------------- NSView */

static uint64_t a_view_init(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_objc_nsview_t *w = (mb_objc_nsview_t *)P(self);
    if (!w || w->view) return U(self);
    NSRect rect = rect_from_fp();
    struct mb_nsview *v = (struct mb_nsview *)NSView_alloc_initWithFrame(&rect);
    if (!v) return 0;
    w->view = v;
    wrap_cache_add(g_view_cache, v, w);
    return U(self);
}

static uint64_t a_view_add_subview(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *p = unwrap_view(P(self));
    struct mb_nsview *c = unwrap_view(P(a2));
    if (p && c) NSView_addSubview(p, c);
    return 0;
}

static uint64_t a_view_remove(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSView_removeFromSuperview(v);
    return 0;
}

static uint64_t a_view_superview(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    if (!v) return 0;
    return U(wrap_view(NSView_superview(v)));
}

static uint64_t a_view_set_frame(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (!v) return 0;
    NSRect rect = rect_from_fp();
    NSView_setFrame(v, &rect);
    return 0;
}

static uint64_t a_view_set_needs_display(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    (void)a2; /* BOOL flag: the C helper redraws unconditionally */
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSView_setNeedsDisplay(v);
    return 0;
}

/* --------------------------------------------------------------- NSTextField */

static uint64_t a_textfield_init(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_objc_nsview_t *w = (mb_objc_nsview_t *)P(self);
    if (!w || w->view) return U(self);
    NSRect rect = rect_from_fp();
    struct mb_nsview *v = (struct mb_nsview *)
        NSTextField_alloc_initWithFrame(&rect);
    if (!v) return 0;
    w->view = v;
    wrap_cache_add(g_view_cache, v, w);
    return U(self);
}

static uint64_t a_textfield_label(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *cls = P(self);
    void *arg = P(a2);
    if (!cls) return 0;
    struct mb_nsview *v = (struct mb_nsview *)NSTextField_labelWithString(arg);
    if (!v) return 0;
    mb_objc_nsview_t *w = (mb_objc_nsview_t *)objc_alloc(cls);
    if (!w) return 0;
    w->view = v;
    wrap_cache_add(g_view_cache, v, w);
    return U(objc_autorelease(w));
}

static uint64_t a_textfield_string_value(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    if (!v) return 0;
    void *s = NSTextField_stringValue(v);
    if (!s) return 0;
    objc_autorelease(s);
    return U(s);
}

static uint64_t a_textfield_set_string_value(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSTextField_setStringValue(v, P(a2));
    return 0;
}

static uint64_t a_textfield_set_editable(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSTextField_setEditable(v, (int)a2);
    return 0;
}

static uint64_t a_textfield_is_editable(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return v ? (uint64_t)NSTextField_isEditable(v) : 0;
}

/* ---------------------------------------------------------------- NSResponder */

static uint64_t a_resp_keydown(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *r = unwrap_responder(P(self));
    if (r) NSResponder_keyDown(r, P(a2));
    return 0;
}

static uint64_t a_resp_keyup(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *r = unwrap_responder(P(self));
    if (r) NSResponder_keyUp(r, P(a2));
    return 0;
}

static uint64_t a_resp_flags(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *r = unwrap_responder(P(self));
    if (r) NSResponder_flagsChanged(r, P(a2));
    return 0;
}

static uint64_t a_resp_mousedown(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *r = unwrap_responder(P(self));
    if (r) NSResponder_mouseDown(r, P(a2));
    return 0;
}

static uint64_t a_resp_next(ARGS6) {
    UNUSED6;
    void *r = unwrap_responder(P(self));
    if (!r) return 0;
    return U(wrap_appkit_ptr(NSResponder_nextResponder(r)));
}

static uint64_t a_resp_set_next(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *r = unwrap_responder(P(self));
    if (!r) return 0;
    void *next = P(a2) ? unwrap_responder(P(a2)) : NULL;
    if (P(a2) && !next) return 0;
    NSResponder_setNextResponder(r, next);
    return 0;
}

/* --------------------------------------------------------------- registration */

#define AM(sel, types, fn) { sel, types, (void *)(uintptr_t)(fn) }

static const mb_objc_class_method_t g_nsresponder_methods[] = {
    AM("keyDown:", "v24@0:8@16", a_resp_keydown),
    AM("keyUp:", "v24@0:8@16", a_resp_keyup),
    AM("flagsChanged:", "v24@0:8@16", a_resp_flags),
    AM("mouseDown:", "v24@0:8@16", a_resp_mousedown),
    AM("nextResponder", "@16@0:8", a_resp_next),
    AM("setNextResponder:", "v24@0:8@16", a_resp_set_next)
};

static const mb_objc_class_method_t g_nsview_methods[] = {
    AM("initWithFrame:", "@48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16",
       a_view_init),
    AM("addSubview:", "v24@0:8@16", a_view_add_subview),
    AM("removeFromSuperview", "v16@0:8", a_view_remove),
    AM("superview", "@16@0:8", a_view_superview),
    AM("setFrame:", "v48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16",
       a_view_set_frame),
    AM("setNeedsDisplay:", "v20@0:8c16", a_view_set_needs_display)
};

static const mb_objc_class_method_t g_nstextfield_methods[] = {
    AM("initWithFrame:", "@48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16",
       a_textfield_init),
    AM("setStringValue:", "v24@0:8@16", a_textfield_set_string_value),
    AM("stringValue", "@16@0:8", a_textfield_string_value),
    AM("setEditable:", "v20@0:8c16", a_textfield_set_editable),
    AM("isEditable", "c16@0:8", a_textfield_is_editable)
};

static const mb_objc_class_method_t g_nstextfield_class_methods[] = {
    AM("labelWithString:", "@24@0:8@16", a_textfield_label)
};

static const mb_objc_class_method_t g_nswindow_methods[] = {
    AM("initWithContentRect:styleMask:backing:defer:",
       "@72@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16Q48Q56c64",
       a_window_init),
    AM("makeKeyAndOrderFront:", "v24@0:8@16", a_window_make_key),
    AM("close", "v16@0:8", a_window_close),
    AM("orderOut:", "v24@0:8@16", a_window_order_out),
    AM("setTitle:", "v24@0:8@16", a_window_set_title),
    AM("title", "@16@0:8", a_window_title),
    AM("contentView", "@16@0:8", a_window_content_view),
    AM("setContentView:", "v24@0:8@16", a_window_set_content_view),
    AM("isVisible", "c16@0:8", a_window_is_visible),
    AM("setStyleMask:", "v24@0:8Q16", a_window_set_style),
    AM("styleMask", "Q16@0:8", a_window_style)
};

static const mb_objc_class_method_t g_nsapplication_methods[] = {
    AM("delegate", "@16@0:8", a_app_delegate),
    AM("setDelegate:", "v24@0:8@16", a_app_set_delegate),
    AM("run", "v16@0:8", a_app_run),
    AM("terminate:", "v24@0:8@16", a_app_terminate),
    AM("stop:", "v24@0:8@16", a_app_stop),
    AM("replyToApplicationShouldTerminate:", "v20@0:8c16",
       a_app_reply_terminate),
    AM("keyDown:", "v24@0:8@16", a_app_keydown)
};

static const mb_objc_class_method_t g_nsapplication_class_methods[] = {
    AM("sharedApplication", "@16@0:8", a_app_shared)
};

#define N_OF(a) (sizeof(a) / sizeof((a)[0]))

static void *create_appkit_class(const char *name, const char *super_name,
                                 size_t required_size) {
    void *super = objc_getClass(super_name);
    if (!super) {
        fprintf(stderr, "mb-objc-bridge: AppKit superclass %s missing\n",
                super_name);
        return NULL;
    }
    long long ssize = class_getInstanceSize(super);
    size_t extra = required_size > (size_t)(ssize > 0 ? ssize : 0)
                       ? required_size - (size_t)(ssize > 0 ? ssize : 0)
                       : 0;
    void *cls = mb_objc_class_bridge_create_class(name, super_name, extra);
    if (!cls) return NULL;
    long long got = class_getInstanceSize(cls);
    if (got < (long long)required_size) {
        fprintf(stderr, "mb-objc-bridge: %s instance size %lld < %zu\n",
                name, got, required_size);
        return NULL;
    }
    return cls;
}

int mb_objc_register_appkit_classes(void) {
    if (g_appkit_registered) return 1;
    if (!mb_objc_register_foundation_classes()) return 0;
    size_t wrap_size = sizeof(mb_objc_nswindow_t);
    if (wrap_size < sizeof(mb_objc_nsview_t)) wrap_size = sizeof(mb_objc_nsview_t);
    if (wrap_size < sizeof(mb_objc_nsapplication_t))
        wrap_size = sizeof(mb_objc_nsapplication_t);

    void *nsresponder = create_appkit_class("NSResponder", "NSObject", wrap_size);
    void *nsevent = create_appkit_class("NSEvent", "NSObject", wrap_size);
    void *nsview = create_appkit_class("NSView", "NSResponder", wrap_size);
    void *nstextfield = create_appkit_class("NSTextField", "NSView", wrap_size);
    void *nswindow = create_appkit_class("NSWindow", "NSResponder", wrap_size);
    void *nsapp = create_appkit_class("NSApplication", "NSResponder", wrap_size);
    if (!nsresponder || !nsevent || !nsview || !nstextfield || !nswindow ||
        !nsapp)
        return 0;
    if (!mb_objc_class_bridge_add_methods(nsresponder, g_nsresponder_methods,
                                          N_OF(g_nsresponder_methods), 0))
        return 0;
    if (!mb_objc_class_bridge_add_methods(nsview, g_nsview_methods,
                                          N_OF(g_nsview_methods), 0))
        return 0;
    if (!mb_objc_class_bridge_add_methods(nstextfield, g_nstextfield_methods,
                                          N_OF(g_nstextfield_methods), 0))
        return 0;
    if (!mb_objc_class_bridge_add_methods(nstextfield,
                                          g_nstextfield_class_methods,
                                          N_OF(g_nstextfield_class_methods),
                                          1))
        return 0;
    if (!mb_objc_class_bridge_add_methods(nswindow, g_nswindow_methods,
                                          N_OF(g_nswindow_methods), 0))
        return 0;
    if (!mb_objc_class_bridge_add_methods(nsapp, g_nsapplication_methods,
                                          N_OF(g_nsapplication_methods), 0))
        return 0;
    if (!mb_objc_class_bridge_add_methods(nsapp,
                                          g_nsapplication_class_methods,
                                          N_OF(g_nsapplication_class_methods),
                                          1))
        return 0;
    g_appkit_registered = 1;
    return 1;
}
