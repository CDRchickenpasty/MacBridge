/*
 * ns_appkit_internal.h — private AppKit object layout and cross-file helpers.
 * Agent D only; not part of the public guest contract.
 */
#ifndef MB_APPKIT_INTERNAL_H
#define MB_APPKIT_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "../mb_appkit.h"
#include "../mb_cf.h"

/* mb_cf.h keeps these under MB_CF_IMPL for the CF files; the AppKit files
 * use the error buffer and the borrowed-string helper through this private
 * header instead. */
void mb_cf_set_error(const char *fmt, ...);
const char *mb_cf_string_utf8(CFStringRef s, size_t *len_out);

#define MB_NS_MAGIC 0x4d424e53U /* 'MBNS' */

enum {
    MB_NS_KIND_VIEW = 1,
    MB_NS_KIND_WINDOW,
    MB_NS_KIND_APPLICATION,
    MB_NS_KIND_EVENT,
    MB_NS_KIND_MENU,
    MB_NS_KIND_MENUITEM,
    MB_NS_KIND_ALERT,
    MB_NS_KIND_WINDOWCONTROLLER,
    MB_NS_KIND_TABVIEWITEM
};

typedef struct {
    uint32_t magic;
    uint32_t kind;
} mb_ns_head_t;

struct mb_nscontrol;
struct mb_nsbutton;
struct mb_nsmenu;
struct mb_nsmenuitem;
struct mb_nsalert;
struct mb_nswindowcontroller;
struct mb_nspanel;
struct mb_nsscrollview;
struct mb_nsprogressindicator;
struct mb_nstabview;
struct mb_nstabviewitem;

struct mb_nsview {
    mb_ns_head_t head;
    unsigned long trace_id;
    NSRect frame;
    struct mb_nsview *superview;
    struct mb_nsview **subviews;
    size_t nsubviews, subview_cap;
    struct mb_nswindow *window;
    int needs_display;
    int hidden;
    void *next_responder;
    int is_textfield;
    int editable;
    char *text;
    size_t text_len;
    /* Wave 3 controls (D-owned extension; C-shim TestApp only sees the
     * public constructors and does not depend on this layout). */
    const char *view_class;
    void *delegate;
    void *target;
    void *action;
    int enabled;
    int role;
    int has_vertical_scroller;
    struct mb_nsview *document_view;
    int indeterminate;
    double double_value;
    double min_value;
    double max_value;
    struct mb_nstabviewitem **tab_items;
    size_t ntab_items, tab_item_cap;
    int selected_tab;
    int uses_draw_rect;
};

struct mb_nswindow {
    mb_ns_head_t head;
    unsigned long trace_id;
    NSRect frame;
    unsigned long style_mask;
    unsigned long backing;
    struct mb_nsview *content_view;
    char *title;
    size_t title_len;
    int visible;
    int mapped;
    int has_xwindow;
    unsigned long xwin;
    void *next_responder;
    int is_panel;
    int floating;
    uint8_t *cg_pixels;
    size_t cg_width, cg_height;
    void *cg_context;
    int cg_presented;
};

struct mb_nsapplication {
    mb_ns_head_t head;
    void *delegate;
    int running;
    int terminating;
    int terminate_before_run;
    int waiting_reply;
    int will_terminate_called;
    struct mb_nswindow **windows;
    size_t nwindows, window_cap;
    struct mb_nswindow *key_window;
    void *next_responder;
    void *auto_timer;
    int auto_timer_registered;
    int x11_fd_registered;
    int stop_requested;
};

struct mb_nsevent {
    mb_ns_head_t head;
    NSEventType type;
    unsigned short keycode;
    unsigned long flags;
    char chars[16];
    size_t chars_len;
    NSPoint loc;
};

struct mb_nsmenu {
    mb_ns_head_t head;
    unsigned long trace_id;
    char *title;
    size_t title_len;
    struct mb_nsmenuitem **items;
    size_t nitems, item_cap;
};

struct mb_nsmenuitem {
    mb_ns_head_t head;
    unsigned long trace_id;
    char *title;
    size_t title_len;
    void *action;
    void *target;
    struct mb_nsmenu *submenu;
    int enabled;
};

struct mb_nsalert {
    mb_ns_head_t head;
    unsigned long trace_id;
    char *message;
    size_t message_len;
    char *informative;
    size_t informative_len;
    char **buttons;
    size_t nbuttons, button_cap;
};

struct mb_nswindowcontroller {
    mb_ns_head_t head;
    unsigned long trace_id;
    char *nib_name;
    size_t nib_name_len;
    struct mb_nswindow *window;
    void *delegate;
};

struct mb_nstabviewitem {
    mb_ns_head_t head;
    unsigned long trace_id;
    void *identifier;
    char *label;
    size_t label_len;
    struct mb_nsview *view;
};

/* x11_backend.c */
int mb_x11_init(void);
void mb_x11_shutdown(void);
int mb_x11_is_open(void);
int mb_x11_fd(void);
int mb_x11_create_window(struct mb_nswindow *w);
void mb_x11_destroy_window(struct mb_nswindow *w);
void mb_x11_map_window(struct mb_nswindow *w);
void mb_x11_unmap_window(struct mb_nswindow *w);
void mb_x11_set_title(struct mb_nswindow *w);
void mb_x11_redraw_window(struct mb_nswindow *w);
void mb_x11_pump(void);

/* x11_backend.c: DD3.4 a host-side Xlib queries and event senders used by
 * the guest WM test (registered in the AppKit guest shim table). */
int mb_x11_test_wm_present(void);
int mb_x11_test_find_window(const char *title, unsigned long *xwin_out,
                            int *reparented_out);
int mb_x11_test_window_name(unsigned long xwin, char *buf, unsigned long cap);
int mb_x11_test_window_class(unsigned long xwin, char *name_buf,
                             unsigned long name_cap, char *class_buf,
                             unsigned long class_cap);
int mb_x11_test_normal_hints(unsigned long xwin, long *flags, int *min_w,
                             int *min_h, int *base_w, int *base_h);
int mb_x11_test_has_protocol(unsigned long xwin, const char *proto);
int mb_x11_test_net_wm_name(unsigned long xwin, char *buf,
                            unsigned long cap);
int mb_x11_test_resize(unsigned long xwin, unsigned int width,
                       unsigned int height);
int mb_x11_test_send_delete(unsigned long xwin);
int mb_x11_test_send_cmd_q(unsigned long xwin);

/* ns_application.c */
struct mb_nsapplication *mb_appkit_app_internal(void);
void mb_appkit_set_link_ctx(void *link_ctx);
void *mb_appkit_get_link_ctx(void);
int mb_appkit_call_guest_fn(uint64_t fn, uint64_t x0, uint64_t x1,
                            uint64_t x2, uint64_t x3, uint64_t *ret);
void mb_appkit_app_add_window(struct mb_nswindow *w);
int mb_appkit_app_window_count(void);
struct mb_nswindow *mb_appkit_app_window_at(size_t i);
struct mb_nswindow *mb_appkit_app_key_window(void);
void mb_appkit_set_key_window(struct mb_nswindow *w);
struct mb_nswindow *mb_appkit_window_match_xwin(unsigned long xwin);
void mb_appkit_terminate_internal(void *app, void *sender, const char *source);
void mb_appkit_after_window_closed(struct mb_nswindow *w, const char *source);

/* ns_window.c */
void mb_appkit_window_close_internal(struct mb_nswindow *w, const char *source);
void mb_appkit_window_destroyed_internal(struct mb_nswindow *w, const char *source);

/* ns_view.c */
struct mb_nsview *mb_appkit_view_create(const NSRect *frame, int is_textfield);
void mb_appkit_view_set_window_recursive(struct mb_nsview *v, struct mb_nswindow *w);

/* ns_responder.c */
void mb_appkit_dispatch_event(struct mb_nsevent *ev);

/* ns_object_stub.c */
void mb_appkit_trace(const char *fmt, ...);
unsigned long mb_appkit_next_id(void);
int mb_appkit_string_to_utf8(void *nsstring, char **out, size_t *len);
void *mb_appkit_string_from_utf8(const char *s, size_t len);

/* ns_object_stub.c: minimal fallback NSObject root (C-shim only). */
void *mb_nsobject_alloc(const char *class_name);
const char *mb_nsobject_class_name(const void *obj);

/* Wave 3 D-owned helpers (ns_appkit_classes.c / ns_wave3_controls.c). */
void *mb_appkit_objc_wrap_view(struct mb_nsview *v);
void *mb_appkit_objc_wrap_window(struct mb_nswindow *w);
void *mb_appkit_objc_wrap_new(void *cptr, const char *class_name);
void mb_appkit_set_current_cg_context(void *ctx);

/* ns_nib_loader.c (guarded against H's NSKeyedUnarchiver availability). */
int mb_nib_load_available_internal(void);

#endif /* MB_APPKIT_INTERNAL_H */
