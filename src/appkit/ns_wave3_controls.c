/*
 * ns_wave3_controls.c — Wave 3 AppKit controls, menus, alerts, controllers
 * and tab/scroll/progress views (agent D, DD3.3 / DD3.2).
 *
 * Compiled by ns_appkit_classes.c through the MB_WAVE3_UNITY include; a
 * standalone wildcard build sees an empty translation unit (no duplicate
 * definitions).
 */
#ifdef MB_WAVE3_UNITY
#define _GNU_SOURCE
#include "ns_appkit_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mb_appkit.h"
#include "../mb_cf.h"
#include "../mb_objc.h"

static struct mb_nsview *view_arg(void *p, uint32_t kind,
                                  const char *caller) {
    struct mb_nsview *v = (struct mb_nsview *)p;
    if (!v || v->head.magic != MB_NS_MAGIC || v->head.kind != kind) {
        mb_appkit_trace("%s: invalid view/control", caller);
        return NULL;
    }
    return v;
}

static char *copy_nsstring(void *nsstring, size_t *len_out) {
    char *s = NULL;
    size_t n = 0;
    if (mb_appkit_string_to_utf8(nsstring, &s, &n) != 0) {
        s = (char *)malloc(1);
        if (s) { s[0] = '\0'; n = 0; }
    }
    if (len_out) *len_out = n;
    return s;
}

static void set_text(struct mb_nsview *v, void *nsstring) {
    if (!v) return;
    size_t n = 0;
    char *s = copy_nsstring(nsstring, &n);
    if (!s) return;
    free(v->text);
    v->text = s;
    v->text_len = n;
    v->needs_display = 1;
    if (v->window && v->window->mapped) mb_x11_redraw_window(v->window);
}

static struct mb_nsview *new_view(void *rect, const char *class_name,
                                  int role) {
    const NSRect *r = (const NSRect *)rect;
    struct mb_nsview *v = mb_appkit_view_create(r, role == 3);
    if (!v) return NULL;
    v->view_class = class_name;
    v->role = role;
    v->enabled = 1;
    return v;
}

/* ------------------------------------------------------------------ NSControl */

void NSControl_setTarget(void *control, void *target) {
    struct mb_nsview *v = view_arg(control, MB_NS_KIND_VIEW, "NSControl_setTarget");
    if (v) v->target = target;
}

void *NSControl_target(void *control) {
    struct mb_nsview *v = view_arg(control, MB_NS_KIND_VIEW, "NSControl_target");
    return v ? v->target : NULL;
}

void NSControl_setAction(void *control, void *action) {
    struct mb_nsview *v = view_arg(control, MB_NS_KIND_VIEW, "NSControl_setAction");
    if (v) v->action = action;
}

void *NSControl_action(void *control) {
    struct mb_nsview *v = view_arg(control, MB_NS_KIND_VIEW, "NSControl_action");
    return v ? v->action : NULL;
}

void NSControl_setEnabled(void *control, int enabled) {
    struct mb_nsview *v = view_arg(control, MB_NS_KIND_VIEW, "NSControl_setEnabled");
    if (!v) return;
    v->enabled = enabled ? 1 : 0;
    v->needs_display = 1;
    if (v->window && v->window->mapped) mb_x11_redraw_window(v->window);
}

int NSControl_isEnabled(void *control) {
    struct mb_nsview *v = view_arg(control, MB_NS_KIND_VIEW, "NSControl_isEnabled");
    return v ? v->enabled : 0;
}

/* ------------------------------------------------------------------- NSButton */

void *NSButton_alloc_initWithFrame(void *rect) {
    return new_view(rect, "NSButton", 2);
}

void *NSButton_buttonWithTitle(void *title, void *target, void *action) {
    NSRect r = NSMakeRect(0, 0, 120, 28);
    struct mb_nsview *v = (struct mb_nsview *)NSButton_alloc_initWithFrame(&r);
    if (!v) return NULL;
    set_text(v, title);
    v->target = target;
    v->action = action;
    return v;
}

void NSButton_setTitle(void *button, void *title) {
    struct mb_nsview *v = view_arg(button, MB_NS_KIND_VIEW, "NSButton_setTitle");
    if (!v) return;
    set_text(v, title);
    mb_appkit_trace("button %lu title=\"%s\"", v->trace_id,
                    v->text ? v->text : "");
}

void *NSButton_title(void *button) {
    struct mb_nsview *v = view_arg(button, MB_NS_KIND_VIEW, "NSButton_title");
    if (!v) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(v->text ? v->text : "", v->text_len);
}

void NSButton_performClick(void *button, void *sender) {
    struct mb_nsview *v = view_arg(button, MB_NS_KIND_VIEW,
                                   "NSButton_performClick");
    if (!v) return;
    mb_appkit_trace("button %lu click title=\"%s\" enabled=%d", v->trace_id,
                    v->text ? v->text : "", v->enabled);
    if (!v->enabled || !v->target || !v->action) return;
    const mb_appkit_objc_bridge_t *b = mb_appkit_get_objc_bridge();
    if (!b || b->abi_version != MB_APPKIT_OBJC_BRIDGE_ABI || !b->msgSend1)
        return;
    const char *name = sel_getName(v->action);
    if (!name || !name[0]) return;
    void *self = mb_appkit_objc_wrap_view(v);
    if (!self) self = sender;
    if (self) b->msgSend1(v->target, name, self);
}

/* ---------------------------------------------------------------- NSTextView */

void *NSTextView_alloc_initWithFrame(void *rect) {
    return new_view(rect, "NSTextView", 4);
}

void NSTextView_setString(void *view, void *string) {
    struct mb_nsview *v = view_arg(view, MB_NS_KIND_VIEW, "NSTextView_setString");
    if (!v) return;
    set_text(v, string);
    mb_appkit_trace("textview %lu \"%s\"", v->trace_id,
                    v->text ? v->text : "");
}

void *NSTextView_string(void *view) {
    struct mb_nsview *v = view_arg(view, MB_NS_KIND_VIEW, "NSTextView_string");
    if (!v) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(v->text ? v->text : "", v->text_len);
}

void NSTextView_setEditable(void *view, int editable) {
    struct mb_nsview *v = view_arg(view, MB_NS_KIND_VIEW, "NSTextView_setEditable");
    if (v) v->editable = editable ? 1 : 0;
}

int NSTextView_isEditable(void *view) {
    struct mb_nsview *v = view_arg(view, MB_NS_KIND_VIEW, "NSTextView_isEditable");
    return v ? v->editable : 0;
}

/* ------------------------------------------------------------------- NSAlert */

void *NSAlert_alloc_init(void) {
    struct mb_nsalert *a = (struct mb_nsalert *)calloc(1, sizeof(*a));
    if (!a) { mb_cf_set_error("out of memory"); return NULL; }
    a->head.magic = MB_NS_MAGIC;
    a->head.kind = MB_NS_KIND_ALERT;
    a->trace_id = mb_appkit_next_id();
    return a;
}

static struct mb_nsalert *alert_arg(void *p) {
    struct mb_nsalert *a = (struct mb_nsalert *)p;
    if (!a || a->head.magic != MB_NS_MAGIC || a->head.kind != MB_NS_KIND_ALERT)
        return NULL;
    return a;
}

void NSAlert_setMessageText(void *alert, void *message) {
    struct mb_nsalert *a = alert_arg(alert);
    if (!a) return;
    free(a->message);
    a->message = copy_nsstring(message, &a->message_len);
}

void *NSAlert_messageText(void *alert) {
    struct mb_nsalert *a = alert_arg(alert);
    if (!a) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(a->message ? a->message : "",
                                      a->message_len);
}

void NSAlert_setInformativeText(void *alert, void *text) {
    struct mb_nsalert *a = alert_arg(alert);
    if (!a) return;
    free(a->informative);
    a->informative = copy_nsstring(text, &a->informative_len);
}

void *NSAlert_informativeText(void *alert) {
    struct mb_nsalert *a = alert_arg(alert);
    if (!a) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(a->informative ? a->informative : "",
                                      a->informative_len);
}

long NSAlert_addButtonWithTitle(void *alert, void *title) {
    struct mb_nsalert *a = alert_arg(alert);
    if (!a) return 0;
    if (a->nbuttons == a->button_cap) {
        size_t ncap = a->button_cap ? a->button_cap * 2 : 2;
        char **nb = (char **)realloc(a->buttons, ncap * sizeof(char *));
        if (!nb) return 0;
        a->buttons = nb;
        a->button_cap = ncap;
    }
    size_t n = 0;
    char *s = copy_nsstring(title, &n);
    if (!s) return 0;
    a->buttons[a->nbuttons++] = s;
    mb_appkit_trace("alert %lu button %zu \"%s\"", a->trace_id,
                    a->nbuttons, s);
    return (long)a->nbuttons;
}

long NSAlert_runModal(void *alert) {
    struct mb_nsalert *a = alert_arg(alert);
    if (!a) return 0;
    mb_appkit_trace("alert %lu runModal message=\"%s\" informative=\"%s\" "
                    "buttons=%zu", a->trace_id,
                    a->message ? a->message : "",
                    a->informative ? a->informative : "", a->nbuttons);
    NSRect r = NSMakeRect(120, 120, 360, 140);
    struct mb_nswindow *w = (struct mb_nswindow *)
        NSWindow_alloc_initWithContentRect(&r,
            NSWindowStyleMaskTitled | NSWindowStyleMaskClosable,
            NSBackingStoreBuffered, 0);
    if (!w) return 1;
    NSWindow_setTitle(w, mb_appkit_string_from_utf8(
        a->message ? a->message : "Alert",
        a->message ? a->message_len : 5));
    NSRect lr = NSMakeRect(16, 16, 320, 96);
    struct mb_nsview *label = (struct mb_nsview *)
        NSTextField_alloc_initWithFrame(&lr);
    if (label) {
        NSTextField_setStringValue(label,
            mb_appkit_string_from_utf8(a->informative ? a->informative :
                                       (a->message ? a->message : ""),
                                       a->informative ? a->informative_len :
                                       (a->message ? a->message_len : 0)));
        NSWindow_setContentView(w, label);
    }
    NSWindow_makeKeyAndOrderFront(w, NULL);
    mb_x11_pump();
    NSWindow_close(w);
    return 1;
}

/* ------------------------------------------------------- NSWindowController */

void *NSWindowController_alloc_initWithWindowNibName(void *nibName) {
    struct mb_nswindowcontroller *c =
        (struct mb_nswindowcontroller *)calloc(1, sizeof(*c));
    if (!c) { mb_cf_set_error("out of memory"); return NULL; }
    c->head.magic = MB_NS_MAGIC;
    c->head.kind = MB_NS_KIND_WINDOWCONTROLLER;
    c->trace_id = mb_appkit_next_id();
    c->nib_name = copy_nsstring(nibName, &c->nib_name_len);
    mb_appkit_trace("windowController %lu nib=\"%s\"", c->trace_id,
                    c->nib_name ? c->nib_name : "");
    return c;
}

void *NSWindowController_initWithWindow(void *controller, void *window) {
    struct mb_nswindowcontroller *c =
        (struct mb_nswindowcontroller *)controller;
    if (!c || c->head.magic != MB_NS_MAGIC ||
        c->head.kind != MB_NS_KIND_WINDOWCONTROLLER)
        return NULL;
    c->window = (struct mb_nswindow *)window;
    return controller;
}

static struct mb_nswindowcontroller *wc_arg(void *p) {
    struct mb_nswindowcontroller *c = (struct mb_nswindowcontroller *)p;
    if (!c || c->head.magic != MB_NS_MAGIC ||
        c->head.kind != MB_NS_KIND_WINDOWCONTROLLER)
        return NULL;
    return c;
}

void *NSWindowController_window(void *controller) {
    struct mb_nswindowcontroller *c = wc_arg(controller);
    return c ? c->window : NULL;
}

void NSWindowController_setWindow(void *controller, void *window) {
    struct mb_nswindowcontroller *c = wc_arg(controller);
    if (c) c->window = (struct mb_nswindow *)window;
}

void NSWindowController_showWindow(void *controller, void *sender) {
    struct mb_nswindowcontroller *c = wc_arg(controller);
    if (!c) return;
    if (!c->window && c->nib_name && mb_appkit_nib_available()) {
        void *top = mb_nib_load_named(c->nib_name, NULL);
        if (top) mb_appkit_trace("windowController %lu loaded nib \"%s\"",
                                  c->trace_id, c->nib_name);
    }
    if (c->window) NSWindow_makeKeyAndOrderFront(c->window, sender);
    else mb_appkit_trace("windowController %lu showWindow: no window",
                         c->trace_id);
}

void NSWindowController_close(void *controller) {
    struct mb_nswindowcontroller *c = wc_arg(controller);
    if (c && c->window) NSWindow_close(c->window);
}

/* ------------------------------------------------------------------- NSPanel */

void *NSPanel_alloc_initWithContentRect(void *rect, unsigned long styleMask,
                                         unsigned long backingStoreType,
                                         int defer) {
    struct mb_nswindow *w = (struct mb_nswindow *)
        NSWindow_alloc_initWithContentRect(rect, styleMask, backingStoreType,
                                            defer);
    if (w) w->is_panel = 1;
    return w;
}

void NSPanel_setFloatingPanel(void *panel, int flag) {
    struct mb_nswindow *w = (struct mb_nswindow *)panel;
    if (w && w->head.magic == MB_NS_MAGIC &&
        w->head.kind == MB_NS_KIND_WINDOW && w->is_panel)
        w->floating = flag ? 1 : 0;
}

int NSPanel_isFloatingPanel(void *panel) {
    struct mb_nswindow *w = (struct mb_nswindow *)panel;
    return (w && w->head.magic == MB_NS_MAGIC &&
            w->head.kind == MB_NS_KIND_WINDOW && w->is_panel)
               ? w->floating : 0;
}

/* -------------------------------------------------------------- NSScrollView */

void *NSScrollView_alloc_initWithFrame(void *rect) {
    return new_view(rect, "NSScrollView", 5);
}

void NSScrollView_setDocumentView(void *scroll, void *view) {
    struct mb_nsview *v = view_arg(scroll, MB_NS_KIND_VIEW, "NSScrollView_setDocumentView");
    if (!v) return;
    struct mb_nsview *d = view_arg(view, MB_NS_KIND_VIEW, "NSScrollView document");
    v->document_view = d;
    if (d && !d->superview) NSView_addSubview(v, d);
    v->needs_display = 1;
}

void *NSScrollView_documentView(void *scroll) {
    struct mb_nsview *v = view_arg(scroll, MB_NS_KIND_VIEW, "NSScrollView_documentView");
    return v ? v->document_view : NULL;
}

void NSScrollView_setHasVerticalScroller(void *scroll, int flag) {
    struct mb_nsview *v = view_arg(scroll, MB_NS_KIND_VIEW, "NSScrollView_setHasVerticalScroller");
    if (v) v->has_vertical_scroller = flag ? 1 : 0;
}

int NSScrollView_hasVerticalScroller(void *scroll) {
    struct mb_nsview *v = view_arg(scroll, MB_NS_KIND_VIEW, "NSScrollView_hasVerticalScroller");
    return v ? v->has_vertical_scroller : 0;
}

/* --------------------------------------------------------- NSProgressIndicator */

void *NSProgressIndicator_alloc_initWithFrame(void *rect) {
    struct mb_nsview *v = new_view(rect, "NSProgressIndicator", 6);
    if (v) {
        v->min_value = 0.0;
        v->max_value = 100.0;
        v->double_value = 0.0;
        v->indeterminate = 0;
    }
    return v;
}

void NSProgressIndicator_setIndeterminate(void *indicator, int flag) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_setIndeterminate");
    if (v) v->indeterminate = flag ? 1 : 0;
}

int NSProgressIndicator_isIndeterminate(void *indicator) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_isIndeterminate");
    return v ? v->indeterminate : 0;
}

void NSProgressIndicator_setDoubleValue(void *indicator, double value) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_setDoubleValue");
    if (!v) return;
    if (v->max_value > v->min_value) {
        if (value < v->min_value) value = v->min_value;
        if (value > v->max_value) value = v->max_value;
    }
    v->double_value = value;
    v->needs_display = 1;
    if (v->window && v->window->mapped) mb_x11_redraw_window(v->window);
}

double NSProgressIndicator_doubleValue(void *indicator) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_doubleValue");
    return v ? v->double_value : 0.0;
}

void NSProgressIndicator_setMinValue(void *indicator, double value) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_setMinValue");
    if (v) v->min_value = value;
}

double NSProgressIndicator_minValue(void *indicator) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_minValue");
    return v ? v->min_value : 0.0;
}

void NSProgressIndicator_setMaxValue(void *indicator, double value) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_setMaxValue");
    if (v) v->max_value = value;
}

double NSProgressIndicator_maxValue(void *indicator) {
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_maxValue");
    return v ? v->max_value : 0.0;
}

void NSProgressIndicator_startAnimation(void *indicator, void *sender) {
    (void)sender;
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_startAnimation");
    if (v) {
        v->indeterminate = 1;
        v->needs_display = 1;
        mb_appkit_trace("progress %lu start", v->trace_id);
    }
}

void NSProgressIndicator_stopAnimation(void *indicator, void *sender) {
    (void)sender;
    struct mb_nsview *v = view_arg(indicator, MB_NS_KIND_VIEW, "NSProgressIndicator_stopAnimation");
    if (v) {
        v->indeterminate = 0;
        v->needs_display = 1;
        mb_appkit_trace("progress %lu stop", v->trace_id);
    }
}

/* -------------------------------------------------------------- NSTabView */

void *NSTabViewItem_alloc_initWithIdentifier(void *identifier) {
    struct mb_nstabviewitem *it =
        (struct mb_nstabviewitem *)calloc(1, sizeof(*it));
    if (!it) { mb_cf_set_error("out of memory"); return NULL; }
    it->head.magic = MB_NS_MAGIC;
    it->head.kind = MB_NS_KIND_TABVIEWITEM;
    it->trace_id = mb_appkit_next_id();
    it->identifier = identifier;
    return it;
}

static struct mb_nstabviewitem *tabitem_arg(void *p) {
    struct mb_nstabviewitem *it = (struct mb_nstabviewitem *)p;
    if (!it || it->head.magic != MB_NS_MAGIC ||
        it->head.kind != MB_NS_KIND_TABVIEWITEM)
        return NULL;
    return it;
}

void NSTabViewItem_setLabel(void *item, void *label) {
    struct mb_nstabviewitem *it = tabitem_arg(item);
    if (!it) return;
    free(it->label);
    it->label = copy_nsstring(label, &it->label_len);
}

void *NSTabViewItem_label(void *item) {
    struct mb_nstabviewitem *it = tabitem_arg(item);
    if (!it) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(it->label ? it->label : "", it->label_len);
}

void NSTabViewItem_setView(void *item, void *view) {
    struct mb_nstabviewitem *it = tabitem_arg(item);
    if (it) it->view = (struct mb_nsview *)view;
}

void *NSTabViewItem_view(void *item) {
    struct mb_nstabviewitem *it = tabitem_arg(item);
    return it ? it->view : NULL;
}

void *NSTabView_alloc_initWithFrame(void *rect) {
    return new_view(rect, "NSTabView", 7);
}

void NSTabView_addTabViewItem(void *tabView, void *item) {
    struct mb_nsview *v = view_arg(tabView, MB_NS_KIND_VIEW, "NSTabView_addTabViewItem");
    struct mb_nstabviewitem *it = tabitem_arg(item);
    if (!v || !it) return;
    if (v->ntab_items == v->tab_item_cap) {
        size_t ncap = v->tab_item_cap ? v->tab_item_cap * 2 : 4;
        struct mb_nstabviewitem **n = (struct mb_nstabviewitem **)realloc(
            v->tab_items, ncap * sizeof(struct mb_nstabviewitem *));
        if (!n) return;
        v->tab_items = n;
        v->tab_item_cap = ncap;
    }
    v->tab_items[v->ntab_items++] = it;
    if (it->view) {
        it->view->hidden = 1;
        if (!it->view->superview) NSView_addSubview(v, it->view);
    }
    if (v->selected_tab < 0)
        NSTabView_selectTabViewItemAtIndex(v, 0);
}

void NSTabView_selectTabViewItemAtIndex(void *tabView, long index) {
    struct mb_nsview *v = view_arg(tabView, MB_NS_KIND_VIEW, "NSTabView_selectTabViewItemAtIndex");
    if (!v || index < 0 || (size_t)index >= v->ntab_items) return;
    for (size_t i = 0; i < v->ntab_items; i++) {
        struct mb_nsview *iv = v->tab_items[i] ? v->tab_items[i]->view : NULL;
        if (iv) iv->hidden = ((long)i == index) ? 0 : 1;
    }
    v->selected_tab = (int)index;
    v->needs_display = 1;
    if (v->window && v->window->mapped) mb_x11_redraw_window(v->window);
}

long NSTabView_indexOfTabViewItem(void *tabView, void *item) {
    struct mb_nsview *v = view_arg(tabView, MB_NS_KIND_VIEW, "NSTabView_indexOfTabViewItem");
    if (!v) return -1;
    for (size_t i = 0; i < v->ntab_items; i++)
        if ((void *)v->tab_items[i] == item) return (long)i;
    return -1;
}

long NSTabView_numberOfTabViewItems(void *tabView) {
    struct mb_nsview *v = view_arg(tabView, MB_NS_KIND_VIEW, "NSTabView_numberOfTabViewItems");
    return v ? (long)v->ntab_items : 0;
}

/* ------------------------------------------------------------------ NSMenu */

void *NSMenu_alloc_initWithTitle(void *title) {
    struct mb_nsmenu *m = (struct mb_nsmenu *)calloc(1, sizeof(*m));
    if (!m) { mb_cf_set_error("out of memory"); return NULL; }
    m->head.magic = MB_NS_MAGIC;
    m->head.kind = MB_NS_KIND_MENU;
    m->trace_id = mb_appkit_next_id();
    m->title = copy_nsstring(title, &m->title_len);
    return m;
}

static struct mb_nsmenu *menu_arg(void *p) {
    struct mb_nsmenu *m = (struct mb_nsmenu *)p;
    if (!m || m->head.magic != MB_NS_MAGIC || m->head.kind != MB_NS_KIND_MENU)
        return NULL;
    return m;
}

void NSMenu_setTitle(void *menu, void *title) {
    struct mb_nsmenu *m = menu_arg(menu);
    if (!m) return;
    free(m->title);
    m->title = copy_nsstring(title, &m->title_len);
}

void *NSMenu_title(void *menu) {
    struct mb_nsmenu *m = menu_arg(menu);
    if (!m) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(m->title ? m->title : "", m->title_len);
}

void *NSMenuItem_alloc_initWithTitle(void *title, void *action,
                                     void *keyEquivalent) {
    (void)keyEquivalent;
    struct mb_nsmenuitem *it = (struct mb_nsmenuitem *)calloc(1, sizeof(*it));
    if (!it) { mb_cf_set_error("out of memory"); return NULL; }
    it->head.magic = MB_NS_MAGIC;
    it->head.kind = MB_NS_KIND_MENUITEM;
    it->trace_id = mb_appkit_next_id();
    it->title = copy_nsstring(title, &it->title_len);
    it->action = action;
    it->enabled = 1;
    return it;
}

static struct mb_nsmenuitem *menuitem_arg(void *p) {
    struct mb_nsmenuitem *it = (struct mb_nsmenuitem *)p;
    if (!it || it->head.magic != MB_NS_MAGIC ||
        it->head.kind != MB_NS_KIND_MENUITEM)
        return NULL;
    return it;
}

void *NSMenu_addItemWithTitle(void *menu, void *title, void *action,
                              void *keyEquivalent) {
    struct mb_nsmenu *m = menu_arg(menu);
    if (!m) return NULL;
    struct mb_nsmenuitem *it = (struct mb_nsmenuitem *)
        NSMenuItem_alloc_initWithTitle(title, action, keyEquivalent);
    if (!it) return NULL;
    NSMenu_addItem(m, it);
    return it;
}

void NSMenu_addItem(void *menu, void *item) {
    struct mb_nsmenu *m = menu_arg(menu);
    struct mb_nsmenuitem *it = menuitem_arg(item);
    if (!m || !it) return;
    if (m->nitems == m->item_cap) {
        size_t ncap = m->item_cap ? m->item_cap * 2 : 4;
        struct mb_nsmenuitem **n = (struct mb_nsmenuitem **)realloc(
            m->items, ncap * sizeof(struct mb_nsmenuitem *));
        if (!n) return;
        m->items = n;
        m->item_cap = ncap;
    }
    m->items[m->nitems++] = it;
    mb_appkit_trace("menu %lu item %zu \"%s\"", m->trace_id, m->nitems,
                    it->title ? it->title : "");
}

void NSMenu_removeAllItems(void *menu) {
    struct mb_nsmenu *m = menu_arg(menu);
    if (m) m->nitems = 0;
}

long NSMenu_numberOfItems(void *menu) {
    struct mb_nsmenu *m = menu_arg(menu);
    return m ? (long)m->nitems : 0;
}

void *NSMenu_itemAtIndex(void *menu, long index) {
    struct mb_nsmenu *m = menu_arg(menu);
    if (!m || index < 0 || (size_t)index >= m->nitems) return NULL;
    return m->items[index];
}

void NSMenuItem_setTitle(void *item, void *title) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    if (!it) return;
    free(it->title);
    it->title = copy_nsstring(title, &it->title_len);
}

void *NSMenuItem_title(void *item) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    if (!it) return mb_appkit_string_from_utf8("", 0);
    return mb_appkit_string_from_utf8(it->title ? it->title : "", it->title_len);
}

void NSMenuItem_setAction(void *item, void *action) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    if (it) it->action = action;
}

void *NSMenuItem_action(void *item) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    return it ? it->action : NULL;
}

void NSMenuItem_setTarget(void *item, void *target) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    if (it) it->target = target;
}

void *NSMenuItem_target(void *item) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    return it ? it->target : NULL;
}

void NSMenuItem_setSubmenu(void *item, void *submenu) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    if (it) it->submenu = (struct mb_nsmenu *)submenu;
}

void *NSMenuItem_submenu(void *item) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    return it ? it->submenu : NULL;
}

void NSMenuItem_setEnabled(void *item, int enabled) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    if (it) it->enabled = enabled ? 1 : 0;
}

int NSMenuItem_isEnabled(void *item) {
    struct mb_nsmenuitem *it = menuitem_arg(item);
    return it ? it->enabled : 0;
}

void NSMenu_performActionForItemAtIndex(void *menu, long index) {
    struct mb_nsmenu *m = menu_arg(menu);
    if (!m || index < 0 || (size_t)index >= m->nitems) {
        mb_appkit_trace("menu action invalid index=%ld", index);
        return;
    }
    struct mb_nsmenuitem *it = m->items[index];
    const char *title = it && it->title ? it->title : "";
    if (!it || !it->enabled || !it->target || !it->action) {
        mb_appkit_trace("menu %lu action index=%ld title=\"%s\" skipped",
                        m->trace_id, index, title);
        return;
    }
    const char *name = sel_getName(it->action);
    mb_appkit_trace("menu %lu action index=%ld title=\"%s\" selector=\"%s\"",
                    m->trace_id, index, title, name ? name : "");
    if (!name || !name[0]) return;
    const mb_appkit_objc_bridge_t *b = mb_appkit_get_objc_bridge();
    if (!b || b->abi_version != MB_APPKIT_OBJC_BRIDGE_ABI || !b->msgSend1) {
        mb_appkit_trace("menu %lu action skipped (no ObjC bridge)",
                        m->trace_id);
        return;
    }
    void *sender = mb_appkit_objc_wrap_new(it, "NSMenuItem");
    b->msgSend1(it->target, name, sender ? sender : (void *)it);
}

/* ------------------------------------------------------- drawRect CG context */

static void *g_current_cg_context;

void mb_appkit_set_current_cg_context(void *ctx) {
    g_current_cg_context = ctx;
}

void *mb_appkit_current_cg_context(void) {
    return g_current_cg_context;
}
#endif /* MB_WAVE3_UNITY */
