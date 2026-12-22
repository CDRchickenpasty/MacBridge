/*
 * ns_view.c — NSView tree and NSTextField label for the MacBridge AppKit
 * subset (agent D, T8).
 *
 * Views are plain host objects (process lifetime); text fields render their
 * UTF-8 with the X11 backend's built-in 5x7 bitmap font. No CoreGraphics,
 * layers or Auto Layout. Rectangles are bottom-left NS coordinates.
 */
#define _GNU_SOURCE
#include "ns_appkit_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void mb_appkit_view_set_window_recursive(struct mb_nsview *v, struct mb_nswindow *w) {
    if (!v) return;
    v->window = w;
    for (size_t i = 0; i < v->nsubviews; i++)
        mb_appkit_view_set_window_recursive(v->subviews[i], w);
}

static void set_window_recursive(struct mb_nsview *v, struct mb_nswindow *w) {
    mb_appkit_view_set_window_recursive(v, w);
}

struct mb_nsview *mb_appkit_view_create(const NSRect *frame, int is_textfield) {
    struct mb_nsview *v;
    if (is_textfield)
        v = (struct mb_nsview *)calloc(1, sizeof(struct mb_nstextfield));
    else
        v = (struct mb_nsview *)calloc(1, sizeof(struct mb_nsview));
    if (!v) { mb_cf_set_error("out of memory"); return NULL; }
    v->head.magic = MB_NS_MAGIC;
    v->head.kind = MB_NS_KIND_VIEW;
    v->trace_id = mb_appkit_next_id();
    v->frame = frame ? *frame : NSZeroRectValue();
    v->is_textfield = is_textfield ? 1 : 0;
    v->editable = 0;
    v->needs_display = 1;
    v->view_class = is_textfield ? "NSTextField" : "NSView";
    v->role = is_textfield ? 3 : 0;
    v->enabled = 1;
    v->min_value = 0.0;
    v->max_value = 100.0;
    v->double_value = 0.0;
    v->selected_tab = -1;
    return v;
}

void *NSView_alloc_initWithFrame(void *rect) {
    const NSRect *r = (const NSRect *)rect;
    return mb_appkit_view_create(r, 0);
}

void *NSView_alloc(void) {
    return mb_appkit_view_create(NULL, 0);
}

void *NSView_initWithFrame(void *view, void *rect) {
    struct mb_nsview *v = (struct mb_nsview *)view;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW)
        return NULL;
    v->frame = rect ? *(const NSRect *)rect : NSZeroRectValue();
    v->needs_display = 1;
    return view;
}

void NSView_addSubview(void *parent, void *child) {
    struct mb_nsview *p = (struct mb_nsview *)parent;
    struct mb_nsview *c = (struct mb_nsview *)child;
    if (!p || !c || p->head.magic != MB_NS_MAGIC || c->head.magic != MB_NS_MAGIC ||
        p->head.kind != MB_NS_KIND_VIEW || c->head.kind != MB_NS_KIND_VIEW) return;
    if (p == c) return;
    if (c->superview) NSView_removeFromSuperview(child);
    if (p->nsubviews == p->subview_cap) {
        size_t ncap = p->subview_cap ? p->subview_cap * 2 : 4;
        struct mb_nsview **n = (struct mb_nsview **)realloc(
            p->subviews, ncap * sizeof(struct mb_nsview *));
        if (!n) { mb_cf_set_error("out of memory"); return; }
        p->subviews = n;
        p->subview_cap = ncap;
    }
    p->subviews[p->nsubviews++] = c;
    c->superview = p;
    set_window_recursive(c, p->window);
    p->needs_display = 1;
    if (p->window && p->window->mapped) mb_x11_redraw_window(p->window);
}

void NSView_removeFromSuperview(void *view) {
    struct mb_nsview *c = (struct mb_nsview *)view;
    if (!c || c->head.magic != MB_NS_MAGIC || c->head.kind != MB_NS_KIND_VIEW) return;
    struct mb_nsview *p = c->superview;
    if (!p) return;
    for (size_t i = 0; i < p->nsubviews; i++) {
        if (p->subviews[i] == c) {
            memmove(&p->subviews[i], &p->subviews[i + 1],
                    (p->nsubviews - i - 1) * sizeof(struct mb_nsview *));
            p->nsubviews--;
            break;
        }
    }
    c->superview = NULL;
    set_window_recursive(c, NULL);
    p->needs_display = 1;
    if (p->window && p->window->mapped) mb_x11_redraw_window(p->window);
}

void *NSView_superview(void *view) {
    struct mb_nsview *v = (struct mb_nsview *)view;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW)
        return NULL;
    return v->superview;
}

void NSView_setFrame(void *view, void *rect) {
    struct mb_nsview *v = (struct mb_nsview *)view;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW) return;
    if (rect) v->frame = *(const NSRect *)rect;
    v->needs_display = 1;
    if (v->window && v->window->mapped) mb_x11_redraw_window(v->window);
}

void NSView_getFrame(void *view, void *out_rect) {
    struct mb_nsview *v = (struct mb_nsview *)view;
    if (!out_rect) return;
    NSRect *out = (NSRect *)out_rect;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW) {
        *out = NSZeroRectValue();
        return;
    }
    *out = v->frame;
}

void NSView_getBounds(void *view, void *out_rect) {
    struct mb_nsview *v = (struct mb_nsview *)view;
    if (!out_rect) return;
    NSRect *out = (NSRect *)out_rect;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW) {
        *out = NSZeroRectValue();
        return;
    }
    out->origin = NSMakePoint(0, 0);
    out->size = v->frame.size;
}

void NSView_setNeedsDisplay(void *view) {
    struct mb_nsview *v = (struct mb_nsview *)view;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW) return;
    v->needs_display = 1;
    if (v->window && v->window->mapped) mb_x11_redraw_window(v->window);
}

/* ---------------------------------------------------------------- NSTextField */

static struct mb_nsview *textfield_view(void *field) {
    struct mb_nsview *v = (struct mb_nsview *)field;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != MB_NS_KIND_VIEW ||
        !v->is_textfield)
        return NULL;
    return v;
}

void *NSTextField_alloc_initWithFrame(void *rect) {
    const NSRect *r = (const NSRect *)rect;
    return mb_appkit_view_create(r, 1);
}

void *NSTextField_alloc(void) {
    return mb_appkit_view_create(NULL, 1);
}

void *NSTextField_initWithFrame(void *field, void *rect) {
    struct mb_nsview *v = textfield_view(field);
    if (!v) return NULL;
    v->frame = rect ? *(const NSRect *)rect : NSZeroRectValue();
    v->needs_display = 1;
    return field;
}

void *NSTextField_labelWithString(void *nsstring) {
    NSRect frame = NSMakeRect(0, 0, 200, 24);
    struct mb_nsview *v = mb_appkit_view_create(&frame, 1);
    if (!v) return NULL;
    v->editable = 0;
    NSTextField_setStringValue(v, nsstring);
    return v;
}

void NSTextField_setDelegate(void *field, void *delegate) {
    struct mb_nsview *v = textfield_view(field);
    if (v) v->delegate = delegate;
}

void *NSTextField_delegate(void *field) {
    struct mb_nsview *v = textfield_view(field);
    return v ? v->delegate : NULL;
}

static void notify_text_changed(struct mb_nsview *v) {
    if (!v || !v->delegate) return;
    const mb_appkit_objc_bridge_t *b = mb_appkit_get_objc_bridge();
    if (!b || b->abi_version != MB_APPKIT_OBJC_BRIDGE_ABI) return;
    if (b->respondsToSelector && b->msgSend1 &&
        b->respondsToSelector(v->delegate, "controlTextDidChange:"))
        b->msgSend1(v->delegate, "controlTextDidChange:", NULL);
}

void NSTextField_setStringValue(void *field, void *nsstring) {
    struct mb_nsview *v = textfield_view(field);
    if (!v) return;
    char *text = NULL;
    size_t len = 0;
    if (mb_appkit_string_to_utf8(nsstring, &text, &len) != 0) {
        mb_appkit_trace("text %lu \"\" (invalid string: %s)", v->trace_id,
                        mb_cf_last_error());
        text = (char *)malloc(1);
        if (!text) return;
        text[0] = '\0';
        len = 0;
    }
    free(v->text);
    v->text = text;
    v->text_len = len;
    v->needs_display = 1;
    mb_appkit_trace("text %lu \"%s\"", v->trace_id, v->text ? v->text : "");
    notify_text_changed(v);
    if (v->window && v->window->mapped) mb_x11_redraw_window(v->window);
}

void *NSTextField_stringValue(void *field) {
    struct mb_nsview *v = textfield_view(field);
    if (!v) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(v->text ? v->text : "", v->text_len);
}

void NSTextField_setEditable(void *field, int editable) {
    struct mb_nsview *v = textfield_view(field);
    if (!v) return;
    v->editable = editable ? 1 : 0;
}

int NSTextField_isEditable(void *field) {
    struct mb_nsview *v = textfield_view(field);
    return v ? v->editable : 0;
}
