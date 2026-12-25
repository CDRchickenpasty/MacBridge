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

typedef struct {
    void *isa;
    void *ptr;
} mb_objc_generic_t;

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

/* Match obj's class or any superclass by name.  Guest subclasses of the
 * AppKit classes (for example a custom NSView with -drawRect:) therefore
 * unwrap and dispatch through the same C object as their AppKit superclass. */
static int class_is_named(void *obj, const char *want) {
    if (!obj || !want) return 0;
    void *cls = object_getClass(obj);
    for (int depth = 0; cls && depth < 64; depth++) {
        const char *n = class_getName(cls);
        if (n && strcmp(n, want) == 0) return 1;
        cls = class_getSuperclass(cls);
    }
    return 0;
}

static int class_is_any(void *obj, const char *const *names) {
    for (size_t i = 0; names[i]; i++)
        if (class_is_named(obj, names[i])) return 1;
    return 0;
}

static const char *const g_view_class_names[] = {
    "NSView", "NSControl", "NSButton", "NSTextField", "NSTextView",
    "NSScrollView", "NSProgressIndicator", "NSTabView", NULL
};

static const char *const g_window_class_names[] = {
    "NSWindow", "NSPanel", NULL
};

static const char *const g_generic_class_names[] = {
    "NSMenu", "NSMenuItem", "NSAlert", "NSWindowController",
    "NSTabViewItem", NULL
};

static struct mb_nswindow *unwrap_window(void *self) {
    if (!self) return NULL;
    if (class_is_any(self, g_window_class_names))
        return ((mb_objc_nswindow_t *)self)->window;
    return NULL;
}

static struct mb_nsview *unwrap_view(void *self) {
    if (!self) return NULL;
    if (!class_is_any(self, g_view_class_names)) return NULL;
    return ((mb_objc_nsview_t *)self)->view;
}

static struct mb_nsapplication *unwrap_app(void *self) {
    if (!self) return NULL;
    if (class_is_named(self, "NSApplication"))
        return ((mb_objc_nsapplication_t *)self)->app;
    return NULL;
}

void *mb_generic_unwrap(void *self, const char *class_name) {
    if (!self || !class_name || !class_is_named(self, class_name))
        return NULL;
    return ((mb_objc_generic_t *)self)->ptr;
}

static void *unwrap_generic(void *self, const char *class_name) {
    if (!self || !class_name || !class_is_any(self, g_generic_class_names))
        return NULL;
    if (!class_is_named(self, class_name)) return NULL;
    return ((mb_objc_generic_t *)self)->ptr;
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
static mb_wrap_entry_t g_generic_cache[MB_WRAP_CACHE];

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

static void *wrap_new_object(void *cptr, const char *class_name,
                             mb_wrap_entry_t *cache) {
    if (!cptr || !class_name) return NULL;
    void *cached = wrap_cache_find(cache, cptr);
    if (cached) return cached;
    void *cls = objc_getClass(class_name);
    if (!cls) return NULL;
    mb_objc_generic_t *w = (mb_objc_generic_t *)objc_alloc(cls);
    if (!w) return NULL;
    w->ptr = cptr;
    wrap_cache_add(cache, cptr, w);
    return objc_autorelease(w);
}

static void *wrap_view(struct mb_nsview *v) {
    if (!v) return NULL;
    void *cached = wrap_cache_find(g_view_cache, v);
    if (cached) return cached;
    const char *name = v->view_class ? v->view_class :
                       (v->is_textfield ? "NSTextField" : "NSView");
    void *cls = objc_getClass(name);
    if (!cls) cls = objc_getClass("NSView");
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
    void *cls = objc_getClass(win->is_panel ? "NSPanel" : "NSWindow");
    if (!cls) cls = objc_getClass("NSWindow");
    if (!cls) return NULL;
    mb_objc_nswindow_t *w = (mb_objc_nswindow_t *)objc_alloc(cls);
    if (!w) return NULL;
    w->window = win;
    wrap_cache_add(g_window_cache, win, w);
    return objc_autorelease(w);
}

void *mb_appkit_objc_wrap_view(struct mb_nsview *v) {
    return wrap_view(v);
}

void *mb_appkit_objc_wrap_window(struct mb_nswindow *w) {
    return wrap_window(w);
}

void *mb_appkit_objc_wrap_new(void *cptr, const char *class_name) {
    if (!cptr || !class_name) return NULL;
    return wrap_new_object(cptr, class_name, g_generic_cache);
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
    if (h->kind == MB_NS_KIND_MENU)
        return wrap_new_object(p, "NSMenu", g_generic_cache);
    if (h->kind == MB_NS_KIND_MENUITEM)
        return wrap_new_object(p, "NSMenuItem", g_generic_cache);
    if (h->kind == MB_NS_KIND_ALERT)
        return wrap_new_object(p, "NSAlert", g_generic_cache);
    if (h->kind == MB_NS_KIND_WINDOWCONTROLLER)
        return wrap_new_object(p, "NSWindowController", g_generic_cache);
    if (h->kind == MB_NS_KIND_TABVIEWITEM)
        return wrap_new_object(p, "NSTabViewItem", g_generic_cache);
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
    struct mb_nswindow *win;
    if (class_is_named(P(self), "NSPanel"))
        win = (struct mb_nswindow *)NSPanel_alloc_initWithContentRect(
            &rect, (unsigned long)a2, (unsigned long)a3, (int)a4);
    else
        win = (struct mb_nswindow *)NSWindow_alloc_initWithContentRect(
            &rect, (unsigned long)a2, (unsigned long)a3, (int)a4);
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
    void *s = P(self);
    struct mb_nsview *v = NULL;
    if (class_is_named(s, "NSButton"))
        v = (struct mb_nsview *)NSButton_alloc_initWithFrame(&rect);
    else if (class_is_named(s, "NSTextView"))
        v = (struct mb_nsview *)NSTextView_alloc_initWithFrame(&rect);
    else if (class_is_named(s, "NSScrollView"))
        v = (struct mb_nsview *)NSScrollView_alloc_initWithFrame(&rect);
    else if (class_is_named(s, "NSProgressIndicator"))
        v = (struct mb_nsview *)NSProgressIndicator_alloc_initWithFrame(&rect);
    else if (class_is_named(s, "NSTabView"))
        v = (struct mb_nsview *)NSTabView_alloc_initWithFrame(&rect);
    else if (class_is_named(s, "NSTextField"))
        v = (struct mb_nsview *)NSTextField_alloc_initWithFrame(&rect);
    else
        v = (struct mb_nsview *)NSView_alloc_initWithFrame(&rect);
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

/* ------------------------------------------------------- Wave 3 controls/menus */

static uint64_t a_control_set_target(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSControl_setTarget(v, P(a2));
    return 0;
}

static uint64_t a_control_target(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return U(v ? NSControl_target(v) : NULL);
}

static uint64_t a_control_set_action(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSControl_setAction(v, P(a2));
    return 0;
}

static uint64_t a_control_action(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return U(v ? NSControl_action(v) : NULL);
}

static uint64_t a_control_set_enabled(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSControl_setEnabled(v, (int)a2);
    return 0;
}

static uint64_t a_control_is_enabled(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return v ? (uint64_t)NSControl_isEnabled(v) : 0;
}

static uint64_t a_button_with_title(ARGS6) {
    (void)sel; (void)a5;
    struct mb_nsview *v = (struct mb_nsview *)NSButton_buttonWithTitle(
        P(a2), P(a3), P(a4));
    return U(wrap_view(v));
}

static uint64_t a_button_set_title(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSButton_setTitle(v, P(a2));
    return 0;
}

static uint64_t a_button_title(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return U(v ? NSButton_title(v) : NULL);
}

static uint64_t a_button_perform_click(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSButton_performClick(v, P(a2));
    return 0;
}

static uint64_t a_textfield_set_delegate(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSTextField_setDelegate(v, P(a2));
    return 0;
}

static uint64_t a_textfield_delegate(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return U(v ? NSTextField_delegate(v) : NULL);
}

static uint64_t a_textview_set_string(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSTextView_setString(v, P(a2));
    return 0;
}

static uint64_t a_textview_string(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return U(v ? NSTextView_string(v) : NULL);
}

static uint64_t a_textview_set_editable(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSTextView_setEditable(v, (int)a2);
    return 0;
}

static uint64_t a_textview_is_editable(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return v ? (uint64_t)NSTextView_isEditable(v) : 0;
}

static uint64_t a_alert_init(ARGS6) {
    UNUSED6;
    mb_objc_generic_t *w = (mb_objc_generic_t *)P(self);
    if (!w) return 0;
    if (!w->ptr) {
        w->ptr = NSAlert_alloc_init();
        if (w->ptr) wrap_cache_add(g_generic_cache, w->ptr, w);
    }
    return U(self);
}

static uint64_t a_alert_set_message(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *a = unwrap_generic(P(self), "NSAlert");
    if (a) NSAlert_setMessageText(a, P(a2));
    return 0;
}

static uint64_t a_alert_message(ARGS6) {
    UNUSED6;
    void *a = unwrap_generic(P(self), "NSAlert");
    return U(a ? NSAlert_messageText(a) : NULL);
}

static uint64_t a_alert_set_informative(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *a = unwrap_generic(P(self), "NSAlert");
    if (a) NSAlert_setInformativeText(a, P(a2));
    return 0;
}

static uint64_t a_alert_informative(ARGS6) {
    UNUSED6;
    void *a = unwrap_generic(P(self), "NSAlert");
    return U(a ? NSAlert_informativeText(a) : NULL);
}

static uint64_t a_alert_add_button(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *a = unwrap_generic(P(self), "NSAlert");
    return a ? (uint64_t)NSAlert_addButtonWithTitle(a, P(a2)) : 0;
}

static uint64_t a_alert_run_modal(ARGS6) {
    UNUSED6;
    void *a = unwrap_generic(P(self), "NSAlert");
    return a ? (uint64_t)NSAlert_runModal(a) : 0;
}

static uint64_t a_wc_init_nib(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_objc_generic_t *w = (mb_objc_generic_t *)P(self);
    if (!w) return 0;
    if (!w->ptr) {
        w->ptr = NSWindowController_alloc_initWithWindowNibName(P(a2));
        if (w->ptr) wrap_cache_add(g_generic_cache, w->ptr, w);
    }
    return U(self);
}

static uint64_t a_wc_init_window(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_objc_generic_t *w = (mb_objc_generic_t *)P(self);
    if (!w) return 0;
    if (!w->ptr) {
        w->ptr = NSWindowController_alloc_initWithWindowNibName(NULL);
        if (w->ptr) wrap_cache_add(g_generic_cache, w->ptr, w);
    }
    if (w->ptr) NSWindowController_initWithWindow(w->ptr,
                                                  unwrap_window(P(a2)));
    return U(self);
}

static uint64_t a_wc_window(ARGS6) {
    UNUSED6;
    void *c = unwrap_generic(P(self), "NSWindowController");
    return U(c ? wrap_window(NSWindowController_window(c)) : NULL);
}

static uint64_t a_wc_set_window(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *c = unwrap_generic(P(self), "NSWindowController");
    if (c) NSWindowController_setWindow(c, unwrap_window(P(a2)));
    return 0;
}

static uint64_t a_wc_show_window(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *c = unwrap_generic(P(self), "NSWindowController");
    if (c) NSWindowController_showWindow(c, P(a2));
    return 0;
}

static uint64_t a_wc_close(ARGS6) {
    UNUSED6;
    void *c = unwrap_generic(P(self), "NSWindowController");
    if (c) NSWindowController_close(c);
    return 0;
}

static uint64_t a_panel_set_floating(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nswindow *w = unwrap_window(P(self));
    if (w) NSPanel_setFloatingPanel(w, (int)a2);
    return 0;
}

static uint64_t a_panel_is_floating(ARGS6) {
    UNUSED6;
    struct mb_nswindow *w = unwrap_window(P(self));
    return w ? (uint64_t)NSPanel_isFloatingPanel(w) : 0;
}

static uint64_t a_scroll_set_doc(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSScrollView_setDocumentView(v, unwrap_view(P(a2)));
    return 0;
}

static uint64_t a_scroll_doc(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return U(v ? wrap_view(NSScrollView_documentView(v)) : NULL);
}

static uint64_t a_scroll_set_vertical(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSScrollView_setHasVerticalScroller(v, (int)a2);
    return 0;
}

static uint64_t a_scroll_vertical(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return v ? (uint64_t)NSScrollView_hasVerticalScroller(v) : 0;
}

static uint64_t a_progress_set_indeterminate(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSProgressIndicator_setIndeterminate(v, (int)a2);
    return 0;
}

static uint64_t a_progress_indeterminate(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return v ? (uint64_t)NSProgressIndicator_isIndeterminate(v) : 0;
}

static uint64_t a_progress_set_double(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    const mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    double value = fp ? fp->d[0] : 0.0;
    if (v) NSProgressIndicator_setDoubleValue(v, value);
    return 0;
}

/* Host IMPs whose type encoding starts with 'd' are dispatched by agent C's
 * guest stub with kind MB_IMP_HOST_DOUBLE: the stub moves x0 into d0, so
 * the adapter must return the IEEE-754 bits in x0 rather than in xmm0. */
static uint64_t double_bits(double v) {
    uint64_t bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
}

static uint64_t a_progress_double(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return double_bits(v ? NSProgressIndicator_doubleValue(v) : 0.0);
}

static uint64_t a_progress_set_min(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    const mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    if (v) NSProgressIndicator_setMinValue(v, fp ? fp->d[0] : 0.0);
    return 0;
}

static uint64_t a_progress_min(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return double_bits(v ? NSProgressIndicator_minValue(v) : 0.0);
}

static uint64_t a_progress_set_max(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    const mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    if (v) NSProgressIndicator_setMaxValue(v, fp ? fp->d[0] : 0.0);
    return 0;
}

static uint64_t a_progress_max(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return double_bits(v ? NSProgressIndicator_maxValue(v) : 0.0);
}

static uint64_t a_progress_start(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSProgressIndicator_startAnimation(v, P(a2));
    return 0;
}

static uint64_t a_progress_stop(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSProgressIndicator_stopAnimation(v, P(a2));
    return 0;
}

static uint64_t a_tabitem_init(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_objc_generic_t *w = (mb_objc_generic_t *)P(self);
    if (!w) return 0;
    if (!w->ptr) {
        w->ptr = NSTabViewItem_alloc_initWithIdentifier(P(a2));
        if (w->ptr) wrap_cache_add(g_generic_cache, w->ptr, w);
    }
    return U(self);
}

static uint64_t a_tabitem_set_label(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *it = unwrap_generic(P(self), "NSTabViewItem");
    if (it) NSTabViewItem_setLabel(it, P(a2));
    return 0;
}

static uint64_t a_tabitem_label(ARGS6) {
    UNUSED6;
    void *it = unwrap_generic(P(self), "NSTabViewItem");
    return U(it ? NSTabViewItem_label(it) : NULL);
}

static uint64_t a_tabitem_set_view(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *it = unwrap_generic(P(self), "NSTabViewItem");
    if (it) NSTabViewItem_setView(it, unwrap_view(P(a2)));
    return 0;
}

static uint64_t a_tabitem_view(ARGS6) {
    UNUSED6;
    void *it = unwrap_generic(P(self), "NSTabViewItem");
    return U(it ? wrap_view(NSTabViewItem_view(it)) : NULL);
}

static uint64_t a_tabview_add_item(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSTabView_addTabViewItem(v,
        unwrap_generic(P(a2), "NSTabViewItem"));
    return 0;
}

static uint64_t a_tabview_select(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (v) NSTabView_selectTabViewItemAtIndex(v, (long)a2);
    return 0;
}

static uint64_t a_tabview_index(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    return v ? (uint64_t)NSTabView_indexOfTabViewItem(v,
        unwrap_generic(P(a2), "NSTabViewItem")) : (uint64_t)-1;
}

static uint64_t a_tabview_count(ARGS6) {
    UNUSED6;
    struct mb_nsview *v = unwrap_view(P(self));
    return v ? (uint64_t)NSTabView_numberOfTabViewItems(v) : 0;
}

static uint64_t a_menu_init(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_objc_generic_t *w = (mb_objc_generic_t *)P(self);
    if (!w) return 0;
    if (!w->ptr) {
        w->ptr = NSMenu_alloc_initWithTitle(P(a2));
        if (w->ptr) wrap_cache_add(g_generic_cache, w->ptr, w);
    }
    return U(self);
}

static uint64_t a_menu_set_title(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *m = unwrap_generic(P(self), "NSMenu");
    if (m) NSMenu_setTitle(m, P(a2));
    return 0;
}

static uint64_t a_menu_title(ARGS6) {
    UNUSED6;
    void *m = unwrap_generic(P(self), "NSMenu");
    return U(m ? NSMenu_title(m) : NULL);
}

static uint64_t a_menu_add_title(ARGS6) {
    (void)sel; (void)a5;
    void *m = unwrap_generic(P(self), "NSMenu");
    if (!m) return 0;
    return U(wrap_new_object(NSMenu_addItemWithTitle(m, P(a2), P(a3), P(a4)),
                             "NSMenuItem", g_generic_cache));
}

static uint64_t a_menu_add_item(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *m = unwrap_generic(P(self), "NSMenu");
    if (m) NSMenu_addItem(m, unwrap_generic(P(a2), "NSMenuItem"));
    return 0;
}

static uint64_t a_menu_remove_all(ARGS6) {
    UNUSED6;
    void *m = unwrap_generic(P(self), "NSMenu");
    if (m) NSMenu_removeAllItems(m);
    return 0;
}

static uint64_t a_menu_count(ARGS6) {
    UNUSED6;
    void *m = unwrap_generic(P(self), "NSMenu");
    return m ? (uint64_t)NSMenu_numberOfItems(m) : 0;
}

static uint64_t a_menu_item_at(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *m = unwrap_generic(P(self), "NSMenu");
    if (!m) return 0;
    return U(wrap_new_object(NSMenu_itemAtIndex(m, (long)a2),
                             "NSMenuItem", g_generic_cache));
}

static uint64_t a_menu_perform_action(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *m = unwrap_generic(P(self), "NSMenu");
    if (m) NSMenu_performActionForItemAtIndex(m, (long)a2);
    return 0;
}

static uint64_t a_menuitem_init(ARGS6) {
    (void)sel; (void)a5;
    mb_objc_generic_t *w = (mb_objc_generic_t *)P(self);
    if (!w) return 0;
    if (!w->ptr) {
        w->ptr = NSMenuItem_alloc_initWithTitle(P(a2), P(a3), P(a4));
        if (w->ptr) wrap_cache_add(g_generic_cache, w->ptr, w);
    }
    return U(self);
}

static uint64_t a_menuitem_set_title(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    if (it) NSMenuItem_setTitle(it, P(a2));
    return 0;
}

static uint64_t a_menuitem_title(ARGS6) {
    UNUSED6;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    return U(it ? NSMenuItem_title(it) : NULL);
}

static uint64_t a_menuitem_set_action(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    if (it) NSMenuItem_setAction(it, P(a2));
    return 0;
}

static uint64_t a_menuitem_action(ARGS6) {
    UNUSED6;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    return U(it ? NSMenuItem_action(it) : NULL);
}

static uint64_t a_menuitem_set_target(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    if (it) NSMenuItem_setTarget(it, P(a2));
    return 0;
}

static uint64_t a_menuitem_target(ARGS6) {
    UNUSED6;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    return U(it ? NSMenuItem_target(it) : NULL);
}

static uint64_t a_menuitem_set_submenu(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    if (it) NSMenuItem_setSubmenu(it, unwrap_generic(P(a2), "NSMenu"));
    return 0;
}

static uint64_t a_menuitem_submenu(ARGS6) {
    UNUSED6;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    return U(it ? wrap_new_object(NSMenuItem_submenu(it), "NSMenu",
                                  g_generic_cache) : NULL);
}

static uint64_t a_menuitem_set_enabled(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    if (it) NSMenuItem_setEnabled(it, (int)a2);
    return 0;
}

static uint64_t a_menuitem_is_enabled(ARGS6) {
    UNUSED6;
    void *it = unwrap_generic(P(self), "NSMenuItem");
    return it ? (uint64_t)NSMenuItem_isEnabled(it) : 0;
}

static uint64_t a_view_draw_rect(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    struct mb_nsview *v = unwrap_view(P(self));
    if (!v) return 0;
    v->uses_draw_rect = 1;
    /* The default NSView -drawRect: draws nothing; the 5x7 X11 renderer
     * paints text/control subviews after the CG blit.  Do not call
     * NSView_setFrame here (it would trigger a recursive redraw). */
    void *ctx = mb_appkit_current_cg_context();
    if (ctx) {
        mb_appkit_trace("drawRect view %lu has CG context", v->trace_id);
    } else {
        mb_appkit_trace("drawRect view %lu (CG context unavailable)",
                        v->trace_id);
    }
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
    AM("setNeedsDisplay:", "v20@0:8c16", a_view_set_needs_display),
    AM("drawRect:", "v48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16",
       a_view_draw_rect)
};

static const mb_objc_class_method_t g_nscontrol_methods[] = {
    AM("setTarget:", "v24@0:8@16", a_control_set_target),
    AM("target", "@16@0:8", a_control_target),
    AM("setAction:", "v24@0:8:16", a_control_set_action),
    AM("action", ":16@0:8", a_control_action),
    AM("setEnabled:", "v20@0:8c16", a_control_set_enabled),
    AM("isEnabled", "c16@0:8", a_control_is_enabled)
};

static const mb_objc_class_method_t g_nsbutton_methods[] = {
    AM("setTitle:", "v24@0:8@16", a_button_set_title),
    AM("title", "@16@0:8", a_button_title),
    AM("performClick:", "v24@0:8@16", a_button_perform_click)
};

static const mb_objc_class_method_t g_nsbutton_class_methods[] = {
    AM("buttonWithTitle:target:action:", "@40@0:8@16@24:32",
       a_button_with_title)
};

static const mb_objc_class_method_t g_nstextfield_methods[] = {
    AM("initWithFrame:", "@48@0:8{NSRect={NSPoint=dd}{NSSize=dd}}16",
       a_textfield_init),
    AM("setStringValue:", "v24@0:8@16", a_textfield_set_string_value),
    AM("stringValue", "@16@0:8", a_textfield_string_value),
    AM("setEditable:", "v20@0:8c16", a_textfield_set_editable),
    AM("isEditable", "c16@0:8", a_textfield_is_editable),
    AM("setDelegate:", "v24@0:8@16", a_textfield_set_delegate),
    AM("delegate", "@16@0:8", a_textfield_delegate)
};

static const mb_objc_class_method_t g_nstextfield_class_methods[] = {
    AM("labelWithString:", "@24@0:8@16", a_textfield_label)
};

static const mb_objc_class_method_t g_nstextview_methods[] = {
    AM("setString:", "v24@0:8@16", a_textview_set_string),
    AM("string", "@16@0:8", a_textview_string),
    AM("setEditable:", "v20@0:8c16", a_textview_set_editable),
    AM("isEditable", "c16@0:8", a_textview_is_editable)
};

static const mb_objc_class_method_t g_nsalert_methods[] = {
    AM("init", "@16@0:8", a_alert_init),
    AM("setMessageText:", "v24@0:8@16", a_alert_set_message),
    AM("messageText", "@16@0:8", a_alert_message),
    AM("setInformativeText:", "v24@0:8@16", a_alert_set_informative),
    AM("informativeText", "@16@0:8", a_alert_informative),
    AM("addButtonWithTitle:", "q24@0:8@16", a_alert_add_button),
    AM("runModal", "q16@0:8", a_alert_run_modal)
};

static const mb_objc_class_method_t g_nswindowcontroller_methods[] = {
    AM("initWithWindowNibName:", "@24@0:8@16", a_wc_init_nib),
    AM("initWithWindow:", "@24@0:8@16", a_wc_init_window),
    AM("window", "@16@0:8", a_wc_window),
    AM("setWindow:", "v24@0:8@16", a_wc_set_window),
    AM("showWindow:", "v24@0:8@16", a_wc_show_window),
    AM("close", "v16@0:8", a_wc_close)
};

static const mb_objc_class_method_t g_nspanel_methods[] = {
    AM("setFloatingPanel:", "v20@0:8c16", a_panel_set_floating),
    AM("isFloatingPanel", "c16@0:8", a_panel_is_floating)
};

static const mb_objc_class_method_t g_nsscrollview_methods[] = {
    AM("setDocumentView:", "v24@0:8@16", a_scroll_set_doc),
    AM("documentView", "@16@0:8", a_scroll_doc),
    AM("setHasVerticalScroller:", "v20@0:8c16", a_scroll_set_vertical),
    AM("hasVerticalScroller", "c16@0:8", a_scroll_vertical)
};

static const mb_objc_class_method_t g_nsprogress_methods[] = {
    AM("setIndeterminate:", "v20@0:8c16", a_progress_set_indeterminate),
    AM("isIndeterminate", "c16@0:8", a_progress_indeterminate),
    AM("setDoubleValue:", "v24@0:8d16", a_progress_set_double),
    AM("doubleValue", "d16@0:8", a_progress_double),
    AM("setMinValue:", "v24@0:8d16", a_progress_set_min),
    AM("minValue", "d16@0:8", a_progress_min),
    AM("setMaxValue:", "v24@0:8d16", a_progress_set_max),
    AM("maxValue", "d16@0:8", a_progress_max),
    AM("startAnimation:", "v24@0:8@16", a_progress_start),
    AM("stopAnimation:", "v24@0:8@16", a_progress_stop)
};

static const mb_objc_class_method_t g_nstabview_methods[] = {
    AM("addTabViewItem:", "v24@0:8@16", a_tabview_add_item),
    AM("selectTabViewItemAtIndex:", "v24@0:8q16", a_tabview_select),
    AM("indexOfTabViewItem:", "q24@0:8@16", a_tabview_index),
    AM("numberOfTabViewItems", "q16@0:8", a_tabview_count)
};

static const mb_objc_class_method_t g_nstabviewitem_methods[] = {
    AM("initWithIdentifier:", "@24@0:8@16", a_tabitem_init),
    AM("setLabel:", "v24@0:8@16", a_tabitem_set_label),
    AM("label", "@16@0:8", a_tabitem_label),
    AM("setView:", "v24@0:8@16", a_tabitem_set_view),
    AM("view", "@16@0:8", a_tabitem_view)
};

static const mb_objc_class_method_t g_nsmenu_methods[] = {
    AM("initWithTitle:", "@24@0:8@16", a_menu_init),
    AM("setTitle:", "v24@0:8@16", a_menu_set_title),
    AM("title", "@16@0:8", a_menu_title),
    AM("addItemWithTitle:action:keyEquivalent:", "@40@0:8@16:24@32",
       a_menu_add_title),
    AM("addItem:", "v24@0:8@16", a_menu_add_item),
    AM("removeAllItems", "v16@0:8", a_menu_remove_all),
    AM("numberOfItems", "q16@0:8", a_menu_count),
    AM("itemAtIndex:", "@24@0:8q16", a_menu_item_at),
    AM("performActionForItemAtIndex:", "v24@0:8q16", a_menu_perform_action)
};

static const mb_objc_class_method_t g_nsmenuitem_methods[] = {
    AM("initWithTitle:action:keyEquivalent:", "@40@0:8@16:24@32",
       a_menuitem_init),
    AM("setTitle:", "v24@0:8@16", a_menuitem_set_title),
    AM("title", "@16@0:8", a_menuitem_title),
    AM("setAction:", "v24@0:8:16", a_menuitem_set_action),
    AM("action", ":16@0:8", a_menuitem_action),
    AM("setTarget:", "v24@0:8@16", a_menuitem_set_target),
    AM("target", "@16@0:8", a_menuitem_target),
    AM("setSubmenu:", "v24@0:8@16", a_menuitem_set_submenu),
    AM("submenu", "@16@0:8", a_menuitem_submenu),
    AM("setEnabled:", "v20@0:8c16", a_menuitem_set_enabled),
    AM("isEnabled", "c16@0:8", a_menuitem_is_enabled)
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

static int add_methods(void *cls, const mb_objc_class_method_t *m, size_t n,
                       int is_class) {
    return cls && (!n || mb_objc_class_bridge_add_methods(cls, m, n, is_class));
}

int mb_objc_register_appkit_classes(void) {
    if (g_appkit_registered) return 1;
    if (!mb_objc_register_foundation_classes()) return 0;
    size_t wrap_size = sizeof(mb_objc_nswindow_t);
    if (wrap_size < sizeof(mb_objc_nsview_t)) wrap_size = sizeof(mb_objc_nsview_t);
    if (wrap_size < sizeof(mb_objc_nsapplication_t))
        wrap_size = sizeof(mb_objc_nsapplication_t);
    if (wrap_size < sizeof(mb_objc_generic_t))
        wrap_size = sizeof(mb_objc_generic_t);

    void *nsresponder = create_appkit_class("NSResponder", "NSObject", wrap_size);
    void *nsevent = create_appkit_class("NSEvent", "NSObject", wrap_size);
    void *nsview = create_appkit_class("NSView", "NSResponder", wrap_size);
    void *nscontrol = create_appkit_class("NSControl", "NSView", wrap_size);
    void *nsbutton = create_appkit_class("NSButton", "NSControl", wrap_size);
    void *nstextfield = create_appkit_class("NSTextField", "NSControl", wrap_size);
    void *nstextview = create_appkit_class("NSTextView", "NSView", wrap_size);
    void *nsscroll = create_appkit_class("NSScrollView", "NSView", wrap_size);
    void *nsprogress = create_appkit_class("NSProgressIndicator", "NSView", wrap_size);
    void *nstabview = create_appkit_class("NSTabView", "NSView", wrap_size);
    void *nstabitem = create_appkit_class("NSTabViewItem", "NSObject", wrap_size);
    void *nsalert = create_appkit_class("NSAlert", "NSObject", wrap_size);
    void *nsmenu = create_appkit_class("NSMenu", "NSObject", wrap_size);
    void *nsmenuitem = create_appkit_class("NSMenuItem", "NSObject", wrap_size);
    void *nswc = create_appkit_class("NSWindowController", "NSResponder", wrap_size);
    void *nswindow = create_appkit_class("NSWindow", "NSResponder", wrap_size);
    void *nspanel = create_appkit_class("NSPanel", "NSWindow", wrap_size);
    void *nsapp = create_appkit_class("NSApplication", "NSResponder", wrap_size);
    if (!nsresponder || !nsevent || !nsview || !nscontrol || !nsbutton ||
        !nstextfield || !nstextview || !nsscroll || !nsprogress ||
        !nstabview || !nstabitem || !nsalert || !nsmenu || !nsmenuitem ||
        !nswc || !nswindow || !nspanel || !nsapp)
        return 0;
    if (!add_methods(nsresponder, g_nsresponder_methods,
                     N_OF(g_nsresponder_methods), 0)) return 0;
    if (!add_methods(nsview, g_nsview_methods, N_OF(g_nsview_methods), 0))
        return 0;
    if (!add_methods(nscontrol, g_nscontrol_methods,
                     N_OF(g_nscontrol_methods), 0)) return 0;
    if (!add_methods(nsbutton, g_nsbutton_methods,
                     N_OF(g_nsbutton_methods), 0)) return 0;
    if (!add_methods(nsbutton, g_nsbutton_class_methods,
                     N_OF(g_nsbutton_class_methods), 1)) return 0;
    if (!add_methods(nstextfield, g_nstextfield_methods,
                     N_OF(g_nstextfield_methods), 0)) return 0;
    if (!add_methods(nstextfield, g_nstextfield_class_methods,
                     N_OF(g_nstextfield_class_methods), 1)) return 0;
    if (!add_methods(nstextview, g_nstextview_methods,
                     N_OF(g_nstextview_methods), 0)) return 0;
    if (!add_methods(nsalert, g_nsalert_methods,
                     N_OF(g_nsalert_methods), 0)) return 0;
    if (!add_methods(nswc, g_nswindowcontroller_methods,
                     N_OF(g_nswindowcontroller_methods), 0)) return 0;
    if (!add_methods(nspanel, g_nspanel_methods,
                     N_OF(g_nspanel_methods), 0)) return 0;
    if (!add_methods(nsscroll, g_nsscrollview_methods,
                     N_OF(g_nsscrollview_methods), 0)) return 0;
    if (!add_methods(nsprogress, g_nsprogress_methods,
                     N_OF(g_nsprogress_methods), 0)) return 0;
    if (!add_methods(nstabview, g_nstabview_methods,
                     N_OF(g_nstabview_methods), 0)) return 0;
    if (!add_methods(nstabitem, g_nstabviewitem_methods,
                     N_OF(g_nstabviewitem_methods), 0)) return 0;
    if (!add_methods(nsmenu, g_nsmenu_methods,
                     N_OF(g_nsmenu_methods), 0)) return 0;
    if (!add_methods(nsmenuitem, g_nsmenuitem_methods,
                     N_OF(g_nsmenuitem_methods), 0)) return 0;
    if (!add_methods(nswindow, g_nswindow_methods,
                     N_OF(g_nswindow_methods), 0)) return 0;
    if (!add_methods(nsapp, g_nsapplication_methods,
                     N_OF(g_nsapplication_methods), 0)) return 0;
    if (!add_methods(nsapp, g_nsapplication_class_methods,
                     N_OF(g_nsapplication_class_methods), 1)) return 0;
    g_appkit_registered = 1;
    return 1;
}

/* Wave 3 implementation units.  They are compiled as part of this
 * translation unit so the branch builds with the existing Makefile source
 * list before the coordinator applies the registration script; each file
 * keeps its own guarded includes. */
#define MB_WAVE3_UNITY 1
#include "ns_wave3_controls.c"
#include "ns_nib_loader.c"
#include "../cf/cf_runloop_dispatch.c"
#undef MB_WAVE3_UNITY
