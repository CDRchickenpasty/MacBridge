/*
 * ns_window.c — NSWindow over the X11 backend (agent D, T8).
 *
 * Windows are plain host objects (process lifetime). The X11 window is
 * created lazily when the window is first shown; styleMask is stored for
 * semantics (Xvfb has no WM decorations). close/orderOut/close-button paths
 * are routed through mb_appkit_after_window_closed in ns_application.c.
 */
#define _GNU_SOURCE
#include "ns_appkit_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void window_init(struct mb_nswindow *w, const NSRect *rect,
                        unsigned long style_mask, unsigned long backing,
                        int defer) {
    (void)defer;
    if (!w) return;
    w->head.magic = MB_NS_MAGIC;
    w->head.kind = MB_NS_KIND_WINDOW;
    if (w->trace_id == 0) w->trace_id = mb_appkit_next_id();
    if (rect) w->frame = *rect;
    else w->frame = NSMakeRect(100, 100, 480, 320);
    if (w->frame.size.width < 1) w->frame.size.width = 1;
    if (w->frame.size.height < 1) w->frame.size.height = 1;
    w->style_mask = style_mask;
    w->backing = backing;
    if (!w->title) {
        w->title = (char *)malloc(10);
        if (w->title) {
            memcpy(w->title, "MacBridge", 10);
            w->title_len = 9;
        }
    }
    if (!w->content_view) {
        NSRect content = NSMakeRect(0, 0, w->frame.size.width, w->frame.size.height);
        w->content_view = mb_appkit_view_create(&content, 0);
        if (w->content_view) w->content_view->window = w;
    } else {
        w->content_view->frame = NSMakeRect(0, 0, w->frame.size.width,
                                           w->frame.size.height);
        mb_appkit_view_set_window_recursive(w->content_view, w);
    }
    mb_appkit_app_add_window(w);
}

void *NSWindow_alloc_init(void *rect) {
    return NSWindow_alloc_initWithContentRect(rect,
        NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
        NSWindowStyleMaskMiniaturizable,
        NSBackingStoreBuffered, 0);
}

void *NSWindow_alloc_initWithContentRect(void *rect, unsigned long styleMask,
                                         unsigned long backingStoreType,
                                         int defer) {
    struct mb_nswindow *w = (struct mb_nswindow *)calloc(1, sizeof(*w));
    if (!w) { mb_cf_set_error("out of memory"); return NULL; }
    window_init(w, (const NSRect *)rect, styleMask, backingStoreType, defer);
    return w;
}

void *NSWindow_alloc(void) {
    struct mb_nswindow *w = (struct mb_nswindow *)calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->head.magic = MB_NS_MAGIC;
    w->head.kind = MB_NS_KIND_WINDOW;
    return w;
}

void *NSWindow_initWithContentRect(void *window, void *rect,
                                   unsigned long styleMask,
                                   unsigned long backingStoreType, int defer) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w) return NULL;
    window_init(w, (const NSRect *)rect, styleMask, backingStoreType, defer);
    return window;
}

void NSWindow_makeKeyAndOrderFront(void *window, void *sender) {
    (void)sender;
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return;
    if (w->has_xwindow || mb_x11_init()) {
        if (mb_x11_create_window(w)) {
            mb_x11_map_window(w);
            w->visible = 1;
            w->mapped = 1;
        } else {
            w->visible = 1;
            mb_appkit_trace("window %lu headless title=%s", w->trace_id,
                            w->title ? w->title : "");
        }
    } else {
        w->visible = 1;
        mb_appkit_trace("window %lu headless title=%s", w->trace_id,
                        w->title ? w->title : "");
    }
    mb_appkit_set_key_window(w);
}

void NSWindow_close(void *window) {
    mb_appkit_window_close_internal(window, "api");
}

void mb_appkit_window_close_internal(struct mb_nswindow *w, const char *source) {
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return;
    int was_visible = w->visible;
    if (w->has_xwindow) mb_x11_destroy_window(w);
    w->mapped = 0;
    w->visible = 0;
    if (w->content_view)
        mb_appkit_view_set_window_recursive(w->content_view, NULL);
    if (mb_appkit_app_key_window() == w) mb_appkit_set_key_window(NULL);
    if (was_visible) mb_appkit_after_window_closed(w, source);
}

void mb_appkit_window_destroyed_internal(struct mb_nswindow *w, const char *source) {
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return;
    int was_visible = w->visible;
    w->has_xwindow = 0;
    w->xwin = 0;
    w->mapped = 0;
    w->visible = 0;
    if (w->content_view)
        mb_appkit_view_set_window_recursive(w->content_view, NULL);
    if (mb_appkit_app_key_window() == w) mb_appkit_set_key_window(NULL);
    if (was_visible) mb_appkit_after_window_closed(w, source);
}

void NSWindow_orderOut(void *window) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return;
    if (w->has_xwindow && w->mapped) mb_x11_unmap_window(w);
    w->mapped = 0;
    w->visible = 0;
    if (mb_appkit_app_key_window() == w) mb_appkit_set_key_window(NULL);
}

void NSWindow_setTitle(void *window, void *nsstring) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return;
    char *title = NULL;
    size_t len = 0;
    if (mb_appkit_string_to_utf8(nsstring, &title, &len) != 0) {
        mb_appkit_trace("window %lu setTitle invalid string: %s", w->trace_id,
                        mb_cf_last_error());
        return;
    }
    free(w->title);
    w->title = title;
    w->title_len = len;
    mb_x11_set_title(w);
}

void *NSWindow_title(void *window) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(w->title ? w->title : "",
                                      w->title ? w->title_len : 0);
}

void NSWindow_setContentView(void *window, void *view) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    struct mb_nsview *v = (struct mb_nsview *)view;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return;
    if (v && (v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW))
        return;
    if (w->content_view) {
        mb_appkit_view_set_window_recursive(w->content_view, NULL);
        w->content_view->superview = NULL;
    }
    w->content_view = v;
    if (v) {
        v->superview = NULL;
        v->frame = NSMakeRect(0, 0, w->frame.size.width, w->frame.size.height);
        mb_appkit_view_set_window_recursive(v, w);
        v->needs_display = 1;
    }
    if (w->mapped) mb_x11_redraw_window(w);
}

void *NSWindow_contentView(void *window) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return NULL;
    return w->content_view;
}

int NSWindow_isVisible(void *window) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return 0;
    return w->visible ? 1 : 0;
}

void NSWindow_setStyleMask(void *window, unsigned long styleMask) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return;
    w->style_mask = styleMask;
}

unsigned long NSWindow_styleMask(void *window) {
    struct mb_nswindow *w = (struct mb_nswindow *)window;
    if (!w || w->head.magic != MB_NS_MAGIC || w->head.kind != MB_NS_KIND_WINDOW)
        return 0;
    return w->style_mask;
}
