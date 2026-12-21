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
    MB_NS_KIND_EVENT
};

typedef struct {
    uint32_t magic;
    uint32_t kind;
} mb_ns_head_t;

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
};

struct mb_nstextfield {
    struct mb_nsview base;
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

#endif /* MB_APPKIT_INTERNAL_H */
