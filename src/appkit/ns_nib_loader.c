/*
 * ns_nib_loader.c — Wave 3 nib loader (DD3.1 a).
 *
 * Consumes agent H's published keyed-archive C contract when its Wave 3
 * header is available (__has_include("mb_keyed_archiver.h")):
 *
 *   int mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
 *                                  void ***out_keys, void ***out_objects,
 *                                  size_t *out_count, void **errp);
 *   void mb_fio_keyed_free_top(void **keys, void **objects, size_t count);
 *
 * It decodes the bplist00 $top entries into H Foundation objects and
 * returns +1 keys/objects in guest-arena arrays (1 on success, 0 with an
 * NSError * in *errp).  Class dicts for classes without
 * -initWithCoder: (all AppKit classes) decode as NSMutableDictionary
 * with "$classname" plus their keys; H keeps unknown class names
 * (including NSNib*Connector) as such dictionaries.
 *
 * The loader walks that graph without parsing $objects a second time,
 * builds D-owned AppKit objects (NSWindow/NSPanel/NSView and controls,
 * NSMenu/NSMenuItem, NSAlert, NSWindowController, NSTabViewItem) and
 * wires NSNib outlet/control connectors after the object pass.  Shared
 * references resolve through one H object pointer and the existing
 * ns_appkit_classes.c wrapper caches; an NSArray of the top-level objects
 * is returned (connectors are applied and omitted from the result).
 * Unknown "$classname" dictionaries pass through untouched; an unknown
 * connector selector is an explicit load error.
 *
 * Without H's header (main 054dec2 and the raw D branch) the old weak
 * contract stays compiled so availability is 0 and nib tests remain
 * explicitly attributed to H.
 *
 * Compiled by ns_appkit_classes.c through the MB_WAVE3_UNITY include; a
 * standalone wildcard build sees an empty translation unit.
 */
#ifdef MB_WAVE3_UNITY
#define _GNU_SOURCE
#include "ns_appkit_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mb_appkit.h"
#include "../mb_cf.h"

#if defined(__has_include)
#  if __has_include("../mb_keyed_archiver.h")
#    define MB_APPKIT_HAS_H_KEYED_ARCHIVE 1
#    include "../mb_keyed_archiver.h"
#  endif
#endif

#ifdef MB_APPKIT_HAS_H_KEYED_ARCHIVE
#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

int mb_nib_load_available_internal(void) {
    return mb_fio_keyed_archive_available();
}
#else
/* H Wave 3 old weak contract (kept for main 054dec2 without H's header).
 * Weak so D builds and passes its tests before H lands. */
extern void *mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
                                       const char *root_key, char *err,
                                       size_t errlen) __attribute__((weak));

int mb_nib_load_available_internal(void) {
    return mb_fio_keyed_unarchive_top != NULL;
}
#endif

int mb_appkit_nib_available(void) {
    return mb_nib_load_available_internal();
}

static uint8_t *read_nib_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > 64 * 1024 * 1024) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)n ? (size_t)n : 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return NULL; }
    *len_out = got;
    return buf;
}

#ifdef MB_APPKIT_HAS_H_KEYED_ARCHIVE

#define MB_NIB_NAME_MAX 128
#define MB_NIB_MAX_DEPTH 64

typedef struct {
    void *hobj;
    void *wrapper;
    void *cptr;
    char class_name[MB_NIB_NAME_MAX];
    int is_connector;
} nib_entry_t;

typedef struct {
    nib_entry_t **entries;
    size_t count, cap;
    size_t *connectors; /* indices into entries (pointers stay stable) */
    size_t nconn, conn_cap;
    int failed;
    char errmsg[256];
} nib_ctx_t;

static void *nib_fail(nib_ctx_t *ctx, const char *fmt, ...) {
    if (ctx && !ctx->failed) {
        ctx->failed = 1;
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(ctx->errmsg, sizeof(ctx->errmsg),
                  fmt ? fmt : "invalid nib object graph", ap);
        va_end(ap);
    }
    return NULL;
}

static void nib_ctx_free(nib_ctx_t *ctx) {
    if (!ctx) return;
    for (size_t i = 0; i < ctx->count; i++) free(ctx->entries[i]);
    free(ctx->entries);
    free(ctx->connectors);
    ctx->entries = NULL;
    ctx->connectors = NULL;
    ctx->count = ctx->cap = 0;
    ctx->nconn = ctx->conn_cap = 0;
}

static nib_entry_t *nib_ctx_find(nib_ctx_t *ctx, void *hobj) {
    if (!ctx || !hobj) return NULL;
    for (size_t i = 0; i < ctx->count; i++)
        if (ctx->entries[i]->hobj == hobj) return ctx->entries[i];
    return NULL;
}

static int nib_ctx_has_cptr(nib_ctx_t *ctx, void *cptr) {
    if (!ctx || !cptr) return 0;
    for (size_t i = 0; i < ctx->count; i++)
        if (ctx->entries[i]->cptr == cptr) return 1;
    return 0;
}

/* NSWindow_initWithContentRect creates an internal default content view.
 * A nib's setContentView: connector replaces it; drop that unreferenced
 * default view (never wrapped, no subviews/state) so the load does not
 * leak it as a definite loss.  A decoded content view stays owned by
 * its graph entry/cache and is never freed here. */
static void nib_window_set_content(nib_ctx_t *ctx, struct mb_nswindow *w,
                                   struct mb_nsview *v) {
    if (!w) return;
    struct mb_nsview *old = w->content_view;
    NSWindow_setContentView(w, v);
    if (old && old != v && !nib_ctx_has_cptr(ctx, old) &&
        old->head.magic == MB_NS_MAGIC && old->head.kind == MB_NS_KIND_VIEW &&
        old->nsubviews == 0 && old->subviews == NULL && old->text == NULL &&
        old->text_len == 0 && old->delegate == NULL && old->target == NULL &&
        old->action == NULL && old->document_view == NULL &&
        old->tab_items == NULL)
        free(old);
}

static nib_entry_t *nib_ctx_add(nib_ctx_t *ctx, void *hobj) {
    if (!ctx || !hobj) return NULL;
    if (ctx->count == ctx->cap) {
        size_t ncap = ctx->cap ? ctx->cap * 2 : 16;
        nib_entry_t **n = (nib_entry_t **)realloc(
            ctx->entries, ncap * sizeof(*n));
        if (!n) return NULL;
        ctx->entries = n;
        ctx->cap = ncap;
    }
    nib_entry_t *e = (nib_entry_t *)calloc(1, sizeof(*e));
    if (!e) return NULL;
    e->hobj = hobj;
    ctx->entries[ctx->count++] = e;
    return e;
}

static int nib_ctx_add_connector(nib_ctx_t *ctx, size_t index) {
    if (!ctx) return 0;
    if (ctx->nconn == ctx->conn_cap) {
        size_t ncap = ctx->conn_cap ? ctx->conn_cap * 2 : 8;
        size_t *n = (size_t *)realloc(ctx->connectors,
                                      ncap * sizeof(*n));
        if (!n) return 0;
        ctx->connectors = n;
        ctx->conn_cap = ncap;
    }
    ctx->connectors[ctx->nconn++] = index;
    return 1;
}

/* ------------------------------------------------------- H graph access */

static int nib_is_null(void *obj) {
    return !obj || mb_h_io_is_nsnull(obj);
}

static void *nib_dict_get(void *dict, const char *key) {
    void **keys = NULL, **vals = NULL;
    size_t count = 0;
    if (!dict || !key || !mb_h_io_dict_get(dict, &keys, &vals, &count))
        return NULL;
    for (size_t i = 0; i < count; i++) {
        if (!keys || !keys[i]) continue;
        const char *k = mb_h_io_nsstring_cstr(keys[i], NULL);
        if (k && strcmp(k, key) == 0) return vals ? vals[i] : NULL;
    }
    return NULL;
}

static int nib_copy_name(char *out, size_t cap, const char *s) {
    if (!out || cap == 0 || !s || !s[0]) return 0;
    size_t n = strlen(s);
    if (n >= cap) return 0;
    memcpy(out, s, n + 1);
    return 1;
}

static int nib_h_class_name(void *hobj, char *out, size_t cap) {
    if (!hobj || !out || cap == 0) return 0;
    void *cn = nib_dict_get(hobj, "$classname");
    if (!cn || !mb_nsstring_is_obj(cn)) return 0;
    return nib_copy_name(out, cap, mb_h_io_nsstring_cstr(cn, NULL));
}

static int nib_bool_value(void *obj, int def) {
    if (nib_is_null(obj)) return def;
    if (mb_nsnumber_is_obj(obj))
        return (int)(mb_h_io_call_instance(obj, "boolValue", 0, 0, 0, 0) & 0xff);
    if (mb_nsstring_is_obj(obj)) {
        const char *s = mb_h_io_nsstring_cstr(obj, NULL);
        if (!s) return def;
        if (strcmp(s, "YES") == 0 || strcmp(s, "true") == 0 ||
            strcmp(s, "TRUE") == 0 || strcmp(s, "1") == 0)
            return 1;
        if (strcmp(s, "NO") == 0 || strcmp(s, "false") == 0 ||
            strcmp(s, "FALSE") == 0 || strcmp(s, "0") == 0)
            return 0;
    }
    return def;
}

static long long nib_int_value(void *obj, long long def) {
    if (nib_is_null(obj)) return def;
    if (mb_nsnumber_is_obj(obj))
        return (long long)mb_h_io_call_instance(obj, "longLongValue",
                                                0, 0, 0, 0);
    if (mb_nsstring_is_obj(obj)) {
        const char *s = mb_h_io_nsstring_cstr(obj, NULL);
        if (s && s[0]) {
            char *end = NULL;
            long long v = strtoll(s, &end, 0);
            if (end && end != s) return v;
        }
    }
    return def;
}

static double nib_double_value(void *obj, double def) {
    if (nib_is_null(obj)) return def;
    if (mb_nsnumber_is_obj(obj)) return mb_nsnumber_double_value(obj);
    if (mb_nsstring_is_obj(obj)) {
        const char *s = mb_h_io_nsstring_cstr(obj, NULL);
        if (s && s[0]) {
            char *end = NULL;
            double v = strtod(s, &end);
            if (end && end != s) return v;
        }
    }
    return def;
}

static int nib_dict_rect(void *dict, const char *key, NSRect *out) {
    void *v = nib_dict_get(dict, key);
    const uint8_t *bytes = NULL;
    size_t size = 0;
    const char *type = NULL;
    if (!v || !out || !mb_h_io_is_value(v)) return 0;
    if (!mb_h_io_value_get(v, &bytes, &size, &type) || !bytes) return 0;
    if (size < sizeof(NSRect)) return 0;
    if (!type || !strstr(type, "Rect")) return 0;
    memcpy(out, bytes, sizeof(NSRect));
    return 1;
}

static void *nib_selector(void *obj) {
    if (nib_is_null(obj)) return NULL;
    if (mb_nsstring_is_obj(obj)) {
        const char *s = mb_h_io_nsstring_cstr(obj, NULL);
        return (s && s[0]) ? sel_registerName(s) : NULL;
    }
    if (mb_h_io_is_value(obj)) {
        const uint8_t *bytes = NULL;
        size_t size = 0;
        const char *type = NULL;
        if (mb_h_io_value_get(obj, &bytes, &size, &type) && bytes &&
            size >= sizeof(void *)) {
            void *p = NULL;
            memcpy(&p, bytes, sizeof(p));
            return p;
        }
    }
    return NULL;
}

static int nib_is_view_name(const char *n) {
    return n && (strcmp(n, "NSView") == 0 || strcmp(n, "NSControl") == 0 ||
                 strcmp(n, "NSButton") == 0 || strcmp(n, "NSTextField") == 0 ||
                 strcmp(n, "NSTextView") == 0 ||
                 strcmp(n, "NSScrollView") == 0 ||
                 strcmp(n, "NSProgressIndicator") == 0 ||
                 strcmp(n, "NSTabView") == 0);
}

static int nib_is_window_name(const char *n) {
    return n && (strcmp(n, "NSWindow") == 0 || strcmp(n, "NSPanel") == 0);
}

static int nib_is_control_name(const char *n) {
    return n && (strcmp(n, "NSControl") == 0 || strcmp(n, "NSButton") == 0 ||
                 strcmp(n, "NSTextField") == 0);
}

/* ------------------------------------------------------- object builders */

static nib_entry_t *nib_build_value(nib_ctx_t *ctx, void *hobj, int depth);
static nib_entry_t *nib_resolve_entry(nib_ctx_t *ctx, void *hobj, int depth);

static int nib_build_view(nib_ctx_t *ctx, nib_entry_t *e, void *hobj,
                          const char *cname, int depth) {
    NSRect rect = NSZeroRectValue();
    (void)nib_dict_rect(hobj, "NSFrame", &rect);
    struct mb_nsview *v = NULL;
    if (strcmp(cname, "NSButton") == 0)
        v = (struct mb_nsview *)NSButton_alloc_initWithFrame(&rect);
    else if (strcmp(cname, "NSTextView") == 0)
        v = (struct mb_nsview *)NSTextView_alloc_initWithFrame(&rect);
    else if (strcmp(cname, "NSScrollView") == 0)
        v = (struct mb_nsview *)NSScrollView_alloc_initWithFrame(&rect);
    else if (strcmp(cname, "NSProgressIndicator") == 0)
        v = (struct mb_nsview *)NSProgressIndicator_alloc_initWithFrame(&rect);
    else if (strcmp(cname, "NSTabView") == 0)
        v = (struct mb_nsview *)NSTabView_alloc_initWithFrame(&rect);
    else if (strcmp(cname, "NSTextField") == 0)
        v = (struct mb_nsview *)NSTextField_alloc_initWithFrame(&rect);
    else
        v = (struct mb_nsview *)NSView_alloc_initWithFrame(&rect);
    if (!v) {
        nib_fail(ctx, "nib loader: cannot create %s", cname);
        return 0;
    }
    void *wrapper = (strcmp(cname, "NSControl") == 0)
        ? wrap_new_object(v, "NSControl", g_view_cache) : wrap_view(v);
    if (!wrapper) {
        nib_fail(ctx, "nib loader: cannot wrap %s (AppKit ObjC classes "
                 "unavailable)", cname);
        return 0;
    }
    e->cptr = v;
    e->wrapper = wrapper;

    if (strcmp(cname, "NSTextField") == 0) {
        void *s = nib_dict_get(hobj, "NSTextFieldString");
        if (!s) s = nib_dict_get(hobj, "NSString");
        if (s && mb_nsstring_is_obj(s)) NSTextField_setStringValue(v, s);
        void *ed = nib_dict_get(hobj, "NSEditable");
        if (ed) NSTextField_setEditable(v, nib_bool_value(ed, 0));
    } else if (strcmp(cname, "NSButton") == 0) {
        void *title = nib_dict_get(hobj, "NSTitle");
        if (title && mb_nsstring_is_obj(title)) NSButton_setTitle(v, title);
        void *en = nib_dict_get(hobj, "NSEnabled");
        if (en) NSControl_setEnabled(v, nib_bool_value(en, 1));
        void *act = nib_dict_get(hobj, "NSAction");
        if (act) {
            void *sel = nib_selector(act);
            if (sel) NSControl_setAction(v, sel);
        }
        void *tgt = nib_dict_get(hobj, "NSTarget");
        if (tgt && !nib_is_null(tgt)) {
            nib_entry_t *te = nib_resolve_entry(ctx, tgt, depth + 1);
            if (ctx->failed) return 0;
            if (te && te->wrapper) NSControl_setTarget(v, te->wrapper);
        }
    } else if (strcmp(cname, "NSTextView") == 0) {
        void *s = nib_dict_get(hobj, "NSString");
        if (s && mb_nsstring_is_obj(s)) NSTextView_setString(v, s);
        void *ed = nib_dict_get(hobj, "NSEditable");
        if (ed) NSTextView_setEditable(v, nib_bool_value(ed, 1));
    } else if (strcmp(cname, "NSScrollView") == 0) {
        void *doc = nib_dict_get(hobj, "NSDocumentView");
        if (doc && !nib_is_null(doc)) {
            nib_entry_t *de = nib_resolve_entry(ctx, doc, depth + 1);
            if (ctx->failed) return 0;
            if (de && de->cptr && nib_is_view_name(de->class_name))
                NSScrollView_setDocumentView(v, de->cptr);
        }
        void *vs = nib_dict_get(hobj, "NSHasVerticalScroller");
        if (vs) NSScrollView_setHasVerticalScroller(v, nib_bool_value(vs, 0));
    } else if (strcmp(cname, "NSProgressIndicator") == 0) {
        void *ind = nib_dict_get(hobj, "NSIndeterminate");
        if (ind)
            NSProgressIndicator_setIndeterminate(v, nib_bool_value(ind, 0));
        void *mn = nib_dict_get(hobj, "NSMinValue");
        if (mn && mb_nsnumber_is_obj(mn))
            NSProgressIndicator_setMinValue(v, nib_double_value(mn, 0.0));
        void *mx = nib_dict_get(hobj, "NSMaxValue");
        if (mx && mb_nsnumber_is_obj(mx))
            NSProgressIndicator_setMaxValue(v, nib_double_value(mx, 100.0));
        void *dv = nib_dict_get(hobj, "NSDoubleValue");
        if (dv && mb_nsnumber_is_obj(dv))
            NSProgressIndicator_setDoubleValue(v, nib_double_value(dv, 0.0));
    } else if (strcmp(cname, "NSTabView") == 0) {
        void *arr = nib_dict_get(hobj, "NSTabViewItems");
        if (!arr) arr = nib_dict_get(hobj, "NSItems");
        void **items = NULL;
        size_t count = 0;
        if (arr && mb_h_io_array_get(arr, &items, &count)) {
            for (size_t i = 0; i < count; i++) {
                void *it = items ? items[i] : NULL;
                if (!it) continue;
                nib_entry_t *ie = nib_resolve_entry(ctx, it, depth + 1);
                if (ctx->failed) return 0;
                if (ie && ie->cptr &&
                    strcmp(ie->class_name, "NSTabViewItem") == 0)
                    NSTabView_addTabViewItem(v, ie->cptr);
            }
        }
        void *selidx = nib_dict_get(hobj, "NSSelectedIndex");
        if (selidx && mb_nsnumber_is_obj(selidx))
            NSTabView_selectTabViewItemAtIndex(v,
                (long)nib_int_value(selidx, -1));
    }

    void **subs = NULL;
    size_t nsubs = 0;
    void *subarr = nib_dict_get(hobj, "NSSubviews");
    if (subarr && mb_h_io_array_get(subarr, &subs, &nsubs)) {
        for (size_t i = 0; i < nsubs; i++) {
            void *ch = subs ? subs[i] : NULL;
            if (!ch) continue;
            nib_entry_t *ce = nib_resolve_entry(ctx, ch, depth + 1);
            if (ctx->failed) return 0;
            if (ce && ce->cptr && nib_is_view_name(ce->class_name))
                NSView_addSubview(v, ce->cptr);
            else
                mb_appkit_trace("nib loader: subview %zu of %s is not a "
                                "built AppKit view; passed through",
                                i, cname);
        }
    }
    return 1;
}

static int nib_build_window(nib_ctx_t *ctx, nib_entry_t *e, void *hobj,
                            const char *cname, int depth) {
    NSRect rect = NSZeroRectValue();
    int have_rect = nib_dict_rect(hobj, "NSFrame", &rect);
    if (!have_rect) have_rect = nib_dict_rect(hobj, "NSContentRect", &rect);
    unsigned long style = (unsigned long)nib_int_value(
        nib_dict_get(hobj, "NSWindowStyleMask"),
        NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
            NSWindowStyleMaskMiniaturizable);
    unsigned long backing = (unsigned long)nib_int_value(
        nib_dict_get(hobj, "NSBackingStoreType"), NSBackingStoreBuffered);
    struct mb_nswindow *w = NULL;
    if (strcmp(cname, "NSPanel") == 0)
        w = (struct mb_nswindow *)NSPanel_alloc_initWithContentRect(
            have_rect ? &rect : NULL, style, backing, 0);
    else
        w = (struct mb_nswindow *)NSWindow_alloc_initWithContentRect(
            have_rect ? &rect : NULL, style, backing, 0);
    if (!w) {
        nib_fail(ctx, "nib loader: cannot create %s", cname);
        return 0;
    }
    void *wrapper = wrap_window(w);
    if (!wrapper) {
        nib_fail(ctx, "nib loader: cannot wrap %s (AppKit ObjC classes "
                 "unavailable)", cname);
        return 0;
    }
    e->cptr = w;
    e->wrapper = wrapper;

    void *title = nib_dict_get(hobj, "NSTitle");
    if (title && mb_nsstring_is_obj(title)) NSWindow_setTitle(w, title);
    if (strcmp(cname, "NSPanel") == 0) {
        void *floating = nib_dict_get(hobj, "NSFloatingPanel");
        if (floating)
            NSPanel_setFloatingPanel(w, nib_bool_value(floating, 0));
    }
    void *cv = nib_dict_get(hobj, "NSContentView");
    if (!cv) cv = nib_dict_get(hobj, "NSContent");
    if (cv && !nib_is_null(cv)) {
        nib_entry_t *ve = nib_resolve_entry(ctx, cv, depth + 1);
        if (ctx->failed) return 0;
        if (ve && ve->cptr && nib_is_view_name(ve->class_name))
            nib_window_set_content(ctx, w, (struct mb_nsview *)ve->cptr);
    }
    return 1;
}

static int nib_build_generic(nib_ctx_t *ctx, nib_entry_t *e, void *hobj,
                             const char *cname, int depth) {
    if (strcmp(cname, "NSMenu") == 0) {
        struct mb_nsmenu *m = (struct mb_nsmenu *)NSMenu_alloc_initWithTitle(
            nib_dict_get(hobj, "NSTitle"));
        if (!m) {
            nib_fail(ctx, "nib loader: cannot create NSMenu");
            return 0;
        }
        void *wrapper = wrap_new_object(m, "NSMenu", g_generic_cache);
        if (!wrapper) {
            nib_fail(ctx, "nib loader: cannot wrap NSMenu (AppKit ObjC "
                     "classes unavailable)");
            return 0;
        }
        e->cptr = m;
        e->wrapper = wrapper;
        void **items = NULL;
        size_t count = 0;
        void *arr = nib_dict_get(hobj, "NSItems");
        if (arr && mb_h_io_array_get(arr, &items, &count)) {
            for (size_t i = 0; i < count; i++) {
                void *it = items ? items[i] : NULL;
                if (!it) continue;
                nib_entry_t *ie = nib_resolve_entry(ctx, it, depth + 1);
                if (ctx->failed) return 0;
                if (ie && ie->cptr &&
                    strcmp(ie->class_name, "NSMenuItem") == 0)
                    NSMenu_addItem(m, ie->cptr);
                else
                    mb_appkit_trace("nib loader: NSMenu item %zu is not a "
                                    "built NSMenuItem; passed through", i);
            }
        }
        return 1;
    }
    if (strcmp(cname, "NSMenuItem") == 0) {
        void *sel = nib_selector(nib_dict_get(hobj, "NSAction"));
        struct mb_nsmenuitem *it = (struct mb_nsmenuitem *)
            NSMenuItem_alloc_initWithTitle(nib_dict_get(hobj, "NSTitle"),
                                           sel, NULL);
        if (!it) {
            nib_fail(ctx, "nib loader: cannot create NSMenuItem");
            return 0;
        }
        void *wrapper = wrap_new_object(it, "NSMenuItem", g_generic_cache);
        if (!wrapper) {
            nib_fail(ctx, "nib loader: cannot wrap NSMenuItem (AppKit ObjC "
                     "classes unavailable)");
            return 0;
        }
        e->cptr = it;
        e->wrapper = wrapper;
        void *en = nib_dict_get(hobj, "NSEnabled");
        if (en) NSMenuItem_setEnabled(it, nib_bool_value(en, 1));
        void *tgt = nib_dict_get(hobj, "NSTarget");
        if (tgt && !nib_is_null(tgt)) {
            nib_entry_t *te = nib_resolve_entry(ctx, tgt, depth + 1);
            if (ctx->failed) return 0;
            if (te && te->wrapper) NSMenuItem_setTarget(it, te->wrapper);
        }
        void *sub = nib_dict_get(hobj, "NSSubmenu");
        if (sub && !nib_is_null(sub)) {
            nib_entry_t *se = nib_resolve_entry(ctx, sub, depth + 1);
            if (ctx->failed) return 0;
            if (se && se->cptr && strcmp(se->class_name, "NSMenu") == 0)
                NSMenuItem_setSubmenu(it, se->cptr);
        }
        return 1;
    }
    if (strcmp(cname, "NSAlert") == 0) {
        struct mb_nsalert *a = (struct mb_nsalert *)NSAlert_alloc_init();
        if (!a) {
            nib_fail(ctx, "nib loader: cannot create NSAlert");
            return 0;
        }
        void *wrapper = wrap_new_object(a, "NSAlert", g_generic_cache);
        if (!wrapper) {
            nib_fail(ctx, "nib loader: cannot wrap NSAlert (AppKit ObjC "
                     "classes unavailable)");
            return 0;
        }
        e->cptr = a;
        e->wrapper = wrapper;
        void *msg = nib_dict_get(hobj, "NSMessageText");
        if (!msg) msg = nib_dict_get(hobj, "NSAlertMessageText");
        if (msg && mb_nsstring_is_obj(msg)) NSAlert_setMessageText(a, msg);
        void *info = nib_dict_get(hobj, "NSInformativeText");
        if (info && mb_nsstring_is_obj(info))
            NSAlert_setInformativeText(a, info);
        void **btn = NULL;
        size_t nbtn = 0;
        void *barr = nib_dict_get(hobj, "NSButtons");
        if (barr && mb_h_io_array_get(barr, &btn, &nbtn)) {
            for (size_t i = 0; i < nbtn; i++) {
                if (!btn || !btn[i] || !mb_nsstring_is_obj(btn[i])) continue;
                (void)NSAlert_addButtonWithTitle(a, btn[i]);
            }
        }
        return 1;
    }
    if (strcmp(cname, "NSWindowController") == 0) {
        struct mb_nswindowcontroller *c = (struct mb_nswindowcontroller *)
            NSWindowController_alloc_initWithWindowNibName(
                nib_dict_get(hobj, "NSWindowNibName"));
        if (!c) {
            nib_fail(ctx, "nib loader: cannot create NSWindowController");
            return 0;
        }
        void *wrapper = wrap_new_object(c, "NSWindowController",
                                        g_generic_cache);
        if (!wrapper) {
            nib_fail(ctx, "nib loader: cannot wrap NSWindowController "
                     "(AppKit ObjC classes unavailable)");
            return 0;
        }
        e->cptr = c;
        e->wrapper = wrapper;
        void *w = nib_dict_get(hobj, "NSWindow");
        if (w && !nib_is_null(w)) {
            nib_entry_t *we = nib_resolve_entry(ctx, w, depth + 1);
            if (ctx->failed) return 0;
            if (we && we->cptr && nib_is_window_name(we->class_name))
                NSWindowController_initWithWindow(c, we->cptr);
        }
        return 1;
    }
    if (strcmp(cname, "NSTabViewItem") == 0) {
        void *ident = nib_dict_get(hobj, "NSIdentifier");
        void *ident_owned = NULL;
        if (ident && mb_nsstring_is_obj(ident)) {
            size_t ilen = 0;
            const char *is = mb_h_io_nsstring_cstr(ident, &ilen);
            if (is) ident_owned = mb_appkit_string_from_utf8(is, ilen);
        }
        struct mb_nstabviewitem *it = (struct mb_nstabviewitem *)
            NSTabViewItem_alloc_initWithIdentifier(ident_owned);
        if (!it) {
            nib_fail(ctx, "nib loader: cannot create NSTabViewItem");
            return 0;
        }
        void *wrapper = wrap_new_object(it, "NSTabViewItem",
                                        g_generic_cache);
        if (!wrapper) {
            nib_fail(ctx, "nib loader: cannot wrap NSTabViewItem (AppKit "
                     "ObjC classes unavailable)");
            return 0;
        }
        e->cptr = it;
        e->wrapper = wrapper;
        void *label = nib_dict_get(hobj, "NSLabel");
        if (label && mb_nsstring_is_obj(label))
            NSTabViewItem_setLabel(it, label);
        void *view = nib_dict_get(hobj, "NSView");
        if (view && !nib_is_null(view)) {
            nib_entry_t *ve = nib_resolve_entry(ctx, view, depth + 1);
            if (ctx->failed) return 0;
            if (ve && ve->cptr && nib_is_view_name(ve->class_name))
                NSTabViewItem_setView(it, ve->cptr);
        }
        return 1;
    }
    return 0;
}

static int nib_build_connections(nib_ctx_t *ctx, void *hobj, int depth) {
    void *arr = nib_dict_get(hobj, "NSConnections");
    if (!arr) return 1;
    void **items = NULL;
    size_t count = 0;
    if (!mb_h_io_array_get(arr, &items, &count)) return 1;
    for (size_t i = 0; i < count; i++) {
        void *it = items ? items[i] : NULL;
        if (!it) continue;
        (void)nib_build_value(ctx, it, depth + 1);
        if (ctx->failed) return 0;
    }
    return 1;
}

static nib_entry_t *nib_build_value(nib_ctx_t *ctx, void *hobj, int depth) {
    if (!ctx || !hobj || ctx->failed) return NULL;
    if (nib_is_null(hobj)) return NULL;
    nib_entry_t *existing = nib_ctx_find(ctx, hobj);
    if (existing) return existing;
    if (depth > MB_NIB_MAX_DEPTH) {
        nib_fail(ctx, "nib loader: object nesting too deep");
        return NULL;
    }
    char cname[MB_NIB_NAME_MAX];
    if (!nib_h_class_name(hobj, cname, sizeof(cname))) return NULL;
    nib_entry_t *e = nib_ctx_add(ctx, hobj);
    if (!e) {
        nib_fail(ctx, "nib loader: out of memory");
        return NULL;
    }
    memcpy(e->class_name, cname, sizeof(e->class_name));
    if (strstr(cname, "Connector") != NULL) {
        e->is_connector = 1;
        if (!nib_ctx_add_connector(ctx, ctx->count - 1)) {
            nib_fail(ctx, "nib loader: out of memory");
            return NULL;
        }
        return e;
    }
    int built = 0;
    if (nib_is_window_name(cname))
        built = nib_build_window(ctx, e, hobj, cname, depth);
    else if (nib_is_view_name(cname))
        built = nib_build_view(ctx, e, hobj, cname, depth);
    else if (strcmp(cname, "NSMenu") == 0 ||
             strcmp(cname, "NSMenuItem") == 0 ||
             strcmp(cname, "NSAlert") == 0 ||
             strcmp(cname, "NSWindowController") == 0 ||
             strcmp(cname, "NSTabViewItem") == 0)
        built = nib_build_generic(ctx, e, hobj, cname, depth);
    else {
        mb_appkit_trace("nib loader: class \"%s\" is not a built AppKit "
                        "class; dictionary passed through", cname);
        return e;
    }
    if (!built || ctx->failed) return NULL;
    if (!nib_build_connections(ctx, hobj, depth)) return NULL;
    return e;
}

static nib_entry_t *nib_resolve_entry(nib_ctx_t *ctx, void *hobj, int depth) {
    if (!ctx || !hobj || nib_is_null(hobj)) return NULL;
    nib_entry_t *e = nib_ctx_find(ctx, hobj);
    if (e) return e;
    char cname[MB_NIB_NAME_MAX];
    if (!nib_h_class_name(hobj, cname, sizeof(cname))) return NULL;
    return nib_build_value(ctx, hobj, depth);
}

/* ------------------------------------------------------ connector wiring */

static const char *nib_canonical_label(const char *label, char *buf,
                                       size_t cap) {
    static const char *const known[] = {
        "setContentView:", "setDelegate:", "setTarget:", "setAction:",
        "setTitle:", "addItem:", "setWindow:", "setSubmenu:", NULL
    };
    static const struct { const char *prop, *sel; } alias[] = {
        {"contentView", "setContentView:"}, {"delegate", "setDelegate:"},
        {"target", "setTarget:"}, {"action", "setAction:"},
        {"title", "setTitle:"}, {"items", "addItem:"},
        {"item", "addItem:"}, {"window", "setWindow:"},
        {"submenu", "setSubmenu:"}, {NULL, NULL}
    };
    if (!label || !label[0] || !buf || cap == 0) return NULL;
    for (size_t i = 0; known[i]; i++)
        if (strcmp(label, known[i]) == 0) return label;
    for (size_t i = 0; alias[i].prop; i++) {
        if (strcmp(label, alias[i].prop) == 0) {
            if (nib_copy_name(buf, cap, alias[i].sel)) return buf;
            return NULL;
        }
    }
    return NULL;
}

static int nib_apply_outlet(nib_ctx_t *ctx, nib_entry_t *src, void *dst_h,
                            const char *label) {
    char canon[64];
    const char *selname = nib_canonical_label(label, canon, sizeof(canon));
    if (!selname) {
        nib_fail(ctx, "nib loader: unknown connector selector \"%s\"", label);
        return 0;
    }
    nib_entry_t *dst = nib_resolve_entry(ctx, dst_h, 0);
    if (ctx->failed) return 0;
    int have_dst = dst_h && !nib_is_null(dst_h);

    if (strcmp(selname, "setContentView:") == 0) {
        if (!nib_is_window_name(src->class_name)) {
            nib_fail(ctx, "nib loader: \"setContentView:\" source is %s, "
                     "not a window", src->class_name);
            return 0;
        }
        if (have_dst && (!dst || !dst->cptr ||
                         !nib_is_view_name(dst->class_name))) {
            nib_fail(ctx, "nib loader: \"setContentView:\" destination is "
                     "not a view");
            return 0;
        }
        nib_window_set_content(ctx, (struct mb_nswindow *)src->cptr,
                               dst ? (struct mb_nsview *)dst->cptr : NULL);
        return 1;
    }
    if (strcmp(selname, "setDelegate:") == 0) {
        if (strcmp(src->class_name, "NSTextField") != 0) {
            nib_fail(ctx, "nib loader: \"setDelegate:\" source is %s, not "
                     "an NSTextField", src->class_name);
            return 0;
        }
        if (have_dst && (!dst || !dst->wrapper)) {
            nib_fail(ctx, "nib loader: \"setDelegate:\" destination is not "
                     "a built AppKit object");
            return 0;
        }
        NSTextField_setDelegate(src->cptr, dst ? dst->wrapper : NULL);
        return 1;
    }
    if (strcmp(selname, "setTarget:") == 0) {
        if (have_dst && (!dst || !dst->wrapper)) {
            nib_fail(ctx, "nib loader: \"setTarget:\" destination is not a "
                     "built AppKit object");
            return 0;
        }
        void *target = dst ? dst->wrapper : NULL;
        if (strcmp(src->class_name, "NSMenuItem") == 0) {
            NSMenuItem_setTarget(src->cptr, target);
            return 1;
        }
        if (nib_is_control_name(src->class_name)) {
            NSControl_setTarget(src->cptr, target);
            return 1;
        }
        nib_fail(ctx, "nib loader: \"setTarget:\" source is %s, not a "
                 "control or menu item", src->class_name);
        return 0;
    }
    if (strcmp(selname, "setAction:") == 0) {
        void *action = nib_selector(dst_h);
        if (!action) {
            nib_fail(ctx, "nib loader: \"setAction:\" destination is not a "
                     "selector");
            return 0;
        }
        if (strcmp(src->class_name, "NSMenuItem") == 0) {
            NSMenuItem_setAction(src->cptr, action);
            return 1;
        }
        if (nib_is_control_name(src->class_name)) {
            NSControl_setAction(src->cptr, action);
            return 1;
        }
        nib_fail(ctx, "nib loader: \"setAction:\" source is %s, not a "
                 "control or menu item", src->class_name);
        return 0;
    }
    if (strcmp(selname, "setTitle:") == 0) {
        void *title = dst_h;
        if (title && !nib_is_null(title) && !mb_nsstring_is_obj(title)) {
            nib_fail(ctx, "nib loader: \"setTitle:\" destination is not a "
                     "string");
            return 0;
        }
        if (nib_is_window_name(src->class_name)) {
            NSWindow_setTitle(src->cptr, title);
            return 1;
        }
        if (strcmp(src->class_name, "NSButton") == 0) {
            NSButton_setTitle(src->cptr, title);
            return 1;
        }
        if (strcmp(src->class_name, "NSMenu") == 0) {
            NSMenu_setTitle(src->cptr, title);
            return 1;
        }
        if (strcmp(src->class_name, "NSMenuItem") == 0) {
            NSMenuItem_setTitle(src->cptr, title);
            return 1;
        }
        if (strcmp(src->class_name, "NSTextField") == 0) {
            NSTextField_setStringValue(src->cptr, title);
            return 1;
        }
        nib_fail(ctx, "nib loader: \"setTitle:\" source %s has no title "
                 "setter", src->class_name);
        return 0;
    }
    if (strcmp(selname, "addItem:") == 0) {
        if (strcmp(src->class_name, "NSMenu") != 0) {
            nib_fail(ctx, "nib loader: \"addItem:\" source is %s, not an "
                     "NSMenu", src->class_name);
            return 0;
        }
        if (!have_dst || !dst || !dst->cptr ||
            strcmp(dst->class_name, "NSMenuItem") != 0) {
            nib_fail(ctx, "nib loader: \"addItem:\" destination is not an "
                     "NSMenuItem");
            return 0;
        }
        NSMenu_addItem(src->cptr, dst->cptr);
        return 1;
    }
    if (strcmp(selname, "setWindow:") == 0) {
        if (strcmp(src->class_name, "NSWindowController") != 0) {
            nib_fail(ctx, "nib loader: \"setWindow:\" source is %s, not an "
                     "NSWindowController", src->class_name);
            return 0;
        }
        if (have_dst && (!dst || !dst->cptr ||
                         !nib_is_window_name(dst->class_name))) {
            nib_fail(ctx, "nib loader: \"setWindow:\" destination is not a "
                     "window");
            return 0;
        }
        NSWindowController_setWindow(src->cptr, dst ? dst->cptr : NULL);
        return 1;
    }
    if (strcmp(selname, "setSubmenu:") == 0) {
        if (strcmp(src->class_name, "NSMenuItem") != 0) {
            nib_fail(ctx, "nib loader: \"setSubmenu:\" source is %s, not an "
                     "NSMenuItem", src->class_name);
            return 0;
        }
        if (have_dst && (!dst || !dst->cptr ||
                         strcmp(dst->class_name, "NSMenu") != 0)) {
            nib_fail(ctx, "nib loader: \"setSubmenu:\" destination is not "
                     "an NSMenu");
            return 0;
        }
        NSMenuItem_setSubmenu(src->cptr, dst ? dst->cptr : NULL);
        return 1;
    }
    nib_fail(ctx, "nib loader: unknown connector selector \"%s\"", label);
    return 0;
}

static int nib_apply_control(nib_ctx_t *ctx, nib_entry_t *src, void *dst_h,
                             const char *label) {
    if (strcmp(src->class_name, "NSMenuItem") != 0 &&
        !nib_is_control_name(src->class_name)) {
        nib_fail(ctx, "nib loader: control connector source is %s, not a "
                 "control or menu item", src->class_name);
        return 0;
    }
    void *target = NULL;
    void *action = NULL;
    if (dst_h && (mb_nsstring_is_obj(dst_h) || mb_h_io_is_value(dst_h))) {
        action = nib_selector(dst_h);
    } else {
        nib_entry_t *dst = nib_resolve_entry(ctx, dst_h, 0);
        if (ctx->failed) return 0;
        if (dst_h && !nib_is_null(dst_h) && (!dst || !dst->wrapper)) {
            nib_fail(ctx, "nib loader: control connector destination is "
                     "not a built AppKit object");
            return 0;
        }
        target = dst ? dst->wrapper : NULL;
        action = (label && label[0]) ? sel_registerName(label) : NULL;
    }
    if (!action) {
        nib_fail(ctx, "nib loader: control connector \"%s\" has no action "
                 "selector", label ? label : "");
        return 0;
    }
    if (strcmp(src->class_name, "NSMenuItem") == 0) {
        NSMenuItem_setTarget(src->cptr, target);
        NSMenuItem_setAction(src->cptr, action);
    } else {
        NSControl_setTarget(src->cptr, target);
        NSControl_setAction(src->cptr, action);
    }
    return 1;
}

static int nib_apply_connector(nib_ctx_t *ctx, nib_entry_t *conn) {
    if (!ctx || !conn) return 0;
    void *src_h = nib_dict_get(conn->hobj, "NSSource");
    void *dst_h = nib_dict_get(conn->hobj, "NSDestination");
    void *label_h = nib_dict_get(conn->hobj, "NSLabel");
    const char *label = (label_h && mb_nsstring_is_obj(label_h))
                            ? mb_h_io_nsstring_cstr(label_h, NULL) : NULL;
    if (!label || !label[0]) {
        nib_fail(ctx, "nib loader: connector has no NSLabel");
        return 0;
    }
    if (!src_h || nib_is_null(src_h)) {
        nib_fail(ctx, "nib loader: connector \"%s\" has no NSSource", label);
        return 0;
    }
    nib_entry_t *src = nib_ctx_find(ctx, src_h);
    if (!src) src = nib_resolve_entry(ctx, src_h, 0);
    if (ctx->failed) return 0;
    if (!src || !src->cptr || src->is_connector) {
        nib_fail(ctx, "nib loader: connector \"%s\" source is not a built "
                 "AppKit object", label);
        return 0;
    }
    if (strstr(conn->class_name, "ControlConnector") != NULL)
        return nib_apply_control(ctx, src, dst_h, label);
    return nib_apply_outlet(ctx, src, dst_h, label);
}

static void *load_file(const char *path, void *owner, const char *what) {
    (void)owner;
    if (!path || !path[0]) {
        mb_cf_set_error("nib loader: empty %s path", what);
        return NULL;
    }
    if (!mb_appkit_nib_available()) {
        mb_cf_set_error("nib loader: H NSKeyedUnarchiver "
                        "mb_fio_keyed_unarchive_top unavailable");
        mb_appkit_trace("nib %s \"%s\" attributed to H (NSKeyedUnarchiver "
                        "not linked)", what, path);
        return NULL;
    }
    size_t len = 0;
    uint8_t *bytes = read_nib_file(path, &len);
    if (!bytes) {
        mb_cf_set_error("nib loader: cannot read %s \"%s\"", what, path);
        return NULL;
    }
    void **keys = NULL, **objs = NULL;
    size_t count = 0;
    void *err = NULL;
    int ok = mb_fio_keyed_unarchive_top(bytes, len, &keys, &objs, &count,
                                        &err);
    free(bytes);
    if (!ok) {
        char detail[256] = {0};
        if (err) {
            void *desc = (void *)(uintptr_t)mb_h_io_call_instance(
                err, "localizedDescription", 0, 0, 0, 0);
            const char *s = desc ? mb_h_io_nsstring_cstr(desc, NULL) : NULL;
            if (s && s[0]) {
                size_t n = strlen(s);
                if (n >= sizeof(detail)) n = sizeof(detail) - 1;
                memcpy(detail, s, n);
                detail[n] = '\0';
            }
        }
        mb_cf_set_error("nib loader: %s \"%s\": %s", what, path,
                        detail[0] ? detail : "unarchive failed");
        return NULL;
    }

    nib_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    for (size_t i = 0; i < count && !ctx.failed; i++) {
        void *hobj = objs ? objs[i] : NULL;
        char cname[MB_NIB_NAME_MAX];
        if (!hobj || !nib_h_class_name(hobj, cname, sizeof(cname))) continue;
        (void)nib_build_value(&ctx, hobj, 0);
    }
    for (size_t i = 0; i < ctx.nconn && !ctx.failed; i++)
        (void)nib_apply_connector(&ctx, ctx.entries[ctx.connectors[i]]);

    if (ctx.failed) {
        mb_cf_set_error("nib loader: %s \"%s\": %s", what, path,
                        ctx.errmsg[0] ? ctx.errmsg : "invalid nib graph");
        mb_fio_keyed_free_top(keys, objs, count);
        nib_ctx_free(&ctx);
        return NULL;
    }

    const void **items = NULL;
    size_t nitems = 0;
    if (count) {
        items = (const void **)calloc(count, sizeof(void *));
        if (!items) {
            mb_cf_set_error("nib loader: out of memory");
            mb_fio_keyed_free_top(keys, objs, count);
            nib_ctx_free(&ctx);
            return NULL;
        }
    }
    for (size_t i = 0; i < count; i++) {
        void *hobj = objs ? objs[i] : NULL;
        if (!hobj) continue;
        nib_entry_t *e = nib_ctx_find(&ctx, hobj);
        if (e && e->is_connector) continue;
        items[nitems++] = (e && e->wrapper) ? e->wrapper : hobj;
    }
    void *result = mb_h_io_array(items, nitems);
    free(items);
    mb_fio_keyed_free_top(keys, objs, count);
    if (!result) {
        mb_cf_set_error("nib loader: %s \"%s\": cannot create result array",
                        what, path);
        nib_ctx_free(&ctx);
        return NULL;
    }
    mb_appkit_trace("nib %s \"%s\" loaded (%zu top-level objects, "
                    "%zu connectors)", what, path, nitems, ctx.nconn);
    nib_ctx_free(&ctx);
    return result;
}

#else /* !MB_APPKIT_HAS_H_KEYED_ARCHIVE */

/* Old weak H contract: kept for main 054dec2 and the raw D branch.  When
 * H's NSKeyedUnarchiver is not linked the weak symbol is NULL, so
 * availability is 0 and the nib tests stay attributed to H. */
static void *load_file(const char *path, void *owner, const char *what) {
    (void)owner;
    if (!path || !path[0]) {
        mb_cf_set_error("nib loader: empty %s path", what);
        return NULL;
    }
    if (!mb_appkit_nib_available()) {
        mb_cf_set_error("nib loader: H NSKeyedUnarchiver "
                        "mb_fio_keyed_unarchive_top unavailable");
        mb_appkit_trace("nib %s \"%s\" attributed to H (NSKeyedUnarchiver "
                        "not linked)", what, path);
        return NULL;
    }
    size_t len = 0;
    uint8_t *bytes = read_nib_file(path, &len);
    if (!bytes) {
        mb_cf_set_error("nib loader: cannot read %s \"%s\"", what, path);
        return NULL;
    }
    char err[256] = {0};
    void *top = mb_fio_keyed_unarchive_top(bytes, len, NULL, err, sizeof(err));
    free(bytes);
    if (!top) {
        mb_cf_set_error("nib loader: %s \"%s\": %s", what, path,
                        err[0] ? err : "unarchive failed");
        return NULL;
    }
    mb_appkit_trace("nib %s \"%s\" loaded (H keyed archive, top=%p)",
                    what, path, top);
    return top;
}

#endif /* MB_APPKIT_HAS_H_KEYED_ARCHIVE */

void *mb_nib_load_path(const char *path, void *owner) {
    return load_file(path, owner, "path");
}

void *mb_nib_load_named(const char *nib_name, void *owner) {
    if (!nib_name || !nib_name[0]) {
        mb_cf_set_error("nib loader: empty nib name");
        return NULL;
    }
    if (!mb_appkit_nib_available()) {
        mb_cf_set_error("nib loader: H NSKeyedUnarchiver "
                        "mb_fio_keyed_unarchive_top unavailable");
        mb_appkit_trace("nib named \"%s\" attributed to H "
                        "(NSKeyedUnarchiver not linked)", nib_name);
        return NULL;
    }
    char path[1024];
    if (strchr(nib_name, '/')) {
        snprintf(path, sizeof(path), "%s", nib_name);
        return load_file(path, owner, "named");
    }
    snprintf(path, sizeof(path), "%s.nib", nib_name);
    void *top = load_file(path, owner, "named");
    if (top) return top;
    const char *bundle = getenv("MB_BUNDLE_PATH");
    if (bundle && bundle[0]) {
        snprintf(path, sizeof(path), "%s/Contents/Resources/%s.nib",
                 bundle, nib_name);
        top = load_file(path, owner, "named");
        if (top) return top;
    }
    snprintf(path, sizeof(path), "Contents/Resources/%s.nib", nib_name);
    return load_file(path, owner, "named");
}
#endif /* MB_WAVE3_UNITY */
