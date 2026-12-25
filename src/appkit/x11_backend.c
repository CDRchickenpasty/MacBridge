/*
 * x11_backend.c — X11 display, window and event backend for AppKit (agent D).
 *
 * Single-process, single-display, main-thread only. Renders with our own
 * 5x7 bitmap font via XFillRectangle (no CoreGraphics/Quartz/X fonts).
 * The X11 connection fd is polled by CFRunLoop through
 * mb_cf_runloop_add_fd; XPending/XNextEvent never block.
 */
#define _GNU_SOURCE
#include "ns_appkit_internal.h"
#include "x11_backend.h"
#include "ns_objc_bridge_returns.h"
#include "../mb_cg.h"
#include "../objc_internal.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>

static Display *g_dpy;
static int g_screen;
static Window g_root;
static Atom g_wm_delete;
static GC g_gc;
static unsigned long g_black, g_white;
static int g_open;

/* Classic 5x7 column font, ASCII 0x20..0x7E; each glyph is 5 columns, bit 0
 * is the top row. Rendered at 2x (10x14 pixels + 2 pixel spacing). */
static const unsigned char g_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00},
    {0x00,0x07,0x00,0x07,0x00}, {0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00}, {0x00,0x41,0x22,0x1C,0x00},
    {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08},
    {0x00,0x60,0x60,0x00,0x00}, {0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39},
    {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E},
    {0x00,0x36,0x36,0x00,0x00}, {0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E}, {0x7E,0x11,0x11,0x11,0x7E},
    {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41},
    {0x7F,0x09,0x09,0x09,0x01}, {0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40}, {0x7F,0x02,0x0C,0x02,0x7F},
    {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E},
    {0x7F,0x09,0x19,0x29,0x46}, {0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63}, {0x07,0x08,0x70,0x08,0x07},
    {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00},
    {0x04,0x02,0x01,0x02,0x04}, {0x40,0x40,0x40,0x40,0x40},
    {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78},
    {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20},
    {0x38,0x44,0x44,0x48,0x7F}, {0x38,0x54,0x54,0x54,0x18},
    {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00},
    {0x20,0x40,0x44,0x3D,0x00}, {0x7F,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78},
    {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38},
    {0x7C,0x14,0x14,0x14,0x08}, {0x08,0x14,0x14,0x18,0x7C},
    {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C},
    {0x1C,0x20,0x40,0x20,0x1C}, {0x3C,0x40,0x30,0x40,0x3C},
    {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C},
    {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00},
    {0x00,0x00,0x7F,0x00,0x00}, {0x00,0x41,0x36,0x08,0x00},
    {0x08,0x04,0x08,0x10,0x08}
};

_Static_assert(sizeof(g_font5x7) / sizeof(g_font5x7[0]) == 95,
               "g_font5x7 must contain ASCII 0x20..0x7E (95 glyphs)");

static int xerr_ignore(Display *dpy, XErrorEvent *ev) {
    (void)dpy;
    (void)ev;
    return 0;
}

int mb_x11_init(void) {
    if (g_open) return 1;
    const char *disp = getenv("DISPLAY");
    if (!disp || !disp[0]) {
        mb_appkit_trace("X11 unavailable: DISPLAY is not set");
        return 0;
    }
    g_dpy = XOpenDisplay(NULL);
    if (!g_dpy) {
        mb_appkit_trace("X11 unavailable: XOpenDisplay(%s) failed", disp);
        return 0;
    }
    XSetErrorHandler(xerr_ignore);
    g_screen = DefaultScreen(g_dpy);
    g_root = RootWindow(g_dpy, g_screen);
    g_black = BlackPixel(g_dpy, g_screen);
    g_white = WhitePixel(g_dpy, g_screen);
    g_gc = XCreateGC(g_dpy, g_root, 0, NULL);
    if (!g_gc) {
        XCloseDisplay(g_dpy);
        g_dpy = NULL;
        mb_appkit_trace("X11 unavailable: XCreateGC failed");
        return 0;
    }
    g_wm_delete = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
    g_open = 1;
    mb_appkit_trace("X11 display %s connected (%dx%d)", disp,
                    DisplayWidth(g_dpy, g_screen), DisplayHeight(g_dpy, g_screen));
    return 1;
}

int mb_x11_is_open(void) { return g_open; }

int mb_x11_fd(void) {
    if (!g_open || !g_dpy) return -1;
    return ConnectionNumber(g_dpy);
}

void mb_x11_shutdown(void) {
    if (!g_open || !g_dpy) return;
    size_t n = mb_appkit_app_window_count();
    for (size_t i = 0; i < n; i++) {
        struct mb_nswindow *w = mb_appkit_app_window_at(i);
        if (w && w->has_xwindow) mb_x11_destroy_window(w);
    }
    if (g_gc) { XFreeGC(g_dpy, g_gc); g_gc = NULL; }
    XFlush(g_dpy);
    XCloseDisplay(g_dpy);
    g_dpy = NULL;
    g_open = 0;
    mb_appkit_trace("X11 display closed");
}

int mb_x11_create_window(struct mb_nswindow *w) {
    if (!w) return 0;
    if (!g_open && !mb_x11_init()) return 0;
    if (w->has_xwindow) return 1;
    int width = (int)(w->frame.size.width + 0.5);
    int height = (int)(w->frame.size.height + 0.5);
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    int screen_h = DisplayHeight(g_dpy, g_screen);
    int x = (int)(w->frame.origin.x + 0.5);
    int y = screen_h - (int)(w->frame.origin.y + 0.5) - height;
    Window xwin = XCreateSimpleWindow(g_dpy, g_root, x, y, (unsigned)width,
                                      (unsigned)height, 0, g_black, g_white);
    if (!xwin) {
        mb_appkit_trace("X11 window creation failed");
        return 0;
    }
    XSelectInput(g_dpy, xwin,
                 ExposureMask | StructureNotifyMask | KeyPressMask |
                 KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                 PointerMotionMask | FocusChangeMask);
    if (g_wm_delete != None)
        XSetWMProtocols(g_dpy, xwin, &g_wm_delete, 1);
    XStoreName(g_dpy, xwin, w->title ? w->title : "MacBridge");
    {
        /* Real WM decorations/titlebar hints (DD3.4 a); Xvfb has no WM, so
         * these hints are inspected but no decorations are expected there. */
        XClassHint ch;
        ch.res_name = (char *)"MacBridge";
        ch.res_class = (char *)(w->is_panel ? "NSPanel" : "NSWindow");
        XSetClassHint(g_dpy, xwin, &ch);
        XSizeHints sh;
        memset(&sh, 0, sizeof(sh));
        sh.flags = PMinSize | PBaseSize;
        sh.min_width = 1;
        sh.min_height = 1;
        sh.base_width = 1;
        sh.base_height = 1;
        XSetWMNormalHints(g_dpy, xwin, &sh);
        Atom utf8 = XInternAtom(g_dpy, "UTF8_STRING", False);
        Atom net_name = XInternAtom(g_dpy, "_NET_WM_NAME", False);
        const char *title = w->title ? w->title : "MacBridge";
        if (utf8 != None && net_name != None)
            XChangeProperty(g_dpy, xwin, net_name, utf8, 8, PropModeReplace,
                             (const unsigned char *)title,
                             (int)strlen(title));
    }
    w->xwin = (unsigned long)xwin;
    w->has_xwindow = 1;
    XFlush(g_dpy);
    return 1;
}

void mb_x11_destroy_window(struct mb_nswindow *w) {
    if (!w || !w->has_xwindow || !g_open || !g_dpy) return;
    Window xwin = (Window)w->xwin;
    w->has_xwindow = 0;
    w->xwin = 0;
    w->mapped = 0;
    XDestroyWindow(g_dpy, xwin);
    XFlush(g_dpy);
}

void mb_x11_map_window(struct mb_nswindow *w) {
    if (!w) return;
    if (!w->has_xwindow && !mb_x11_create_window(w)) return;
    Window xwin = (Window)w->xwin;
    XStoreName(g_dpy, xwin, w->title ? w->title : "MacBridge");
    XMapWindow(g_dpy, xwin);
    XFlush(g_dpy);
    w->mapped = 1;
    mb_appkit_trace("window %lu mapped title=%s", w->trace_id,
                    w->title ? w->title : "");
}

void mb_x11_unmap_window(struct mb_nswindow *w) {
    if (!w || !w->has_xwindow || !g_open || !g_dpy) return;
    XUnmapWindow(g_dpy, (Window)w->xwin);
    XFlush(g_dpy);
    w->mapped = 0;
}

void mb_x11_set_title(struct mb_nswindow *w) {
    if (!w) return;
    if (w->has_xwindow && g_open && g_dpy) {
        XStoreName(g_dpy, (Window)w->xwin, w->title ? w->title : "MacBridge");
        XFlush(g_dpy);
    }
}

static void draw_text(struct mb_nswindow *w, int win_h, double ax, double ay,
                      const char *text, size_t len) {
    const int scale = 2;
    const int cell_w = 6 * scale;
    const int text_h = 7 * scale;
    int top = win_h - (int)(ay + text_h + 0.5);
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const unsigned char *glyph = g_font5x7[ch - 0x20];
        int gx = (int)(ax + 0.5) + (int)i * cell_w;
        for (int col = 0; col < 5; col++) {
            unsigned char bits = glyph[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (1U << row)) {
                    XFillRectangle(g_dpy, (Window)w->xwin, g_gc,
                                   gx + col * scale, top + row * scale,
                                   (unsigned)scale, (unsigned)scale);
                }
            }
        }
    }
}

static void draw_view(struct mb_nsview *v, struct mb_nswindow *w, int win_h,
                      double ox, double oy) {
    if (!v || v->hidden) return;
    double ax = ox + v->frame.origin.x;
    double ay = oy + v->frame.origin.y;
    if (v->role == 6) {
        int x = (int)(ax + 0.5);
        int y = (int)(ay + 0.5);
        int tw = (int)(v->frame.size.width + 0.5);
        int th = (int)(v->frame.size.height + 0.5);
        if (tw < 2) tw = 2;
        if (th < 2) th = 2;
        int ty = win_h - y - th;
        XSetForeground(g_dpy, g_gc, g_black);
        XDrawRectangle(g_dpy, (Window)w->xwin, g_gc, x, ty,
                       (unsigned)tw, (unsigned)th);
        double span = v->max_value - v->min_value;
        double frac = span > 0.0 ? (v->double_value - v->min_value) / span : 0;
        if (frac < 0.0) frac = 0.0;
        if (frac > 1.0) frac = 1.0;
        int fill = (int)((double)(tw - 4) * frac + 0.5);
        if (fill > 0) XFillRectangle(g_dpy, (Window)w->xwin, g_gc,
                                     x + 2, ty + 2, (unsigned)fill,
                                     (unsigned)(th > 4 ? th - 4 : 1));
        XSetForeground(g_dpy, g_gc, g_black);
    } else if (v->text && v->text_len &&
               (v->is_textfield || v->role == 2 || v->role == 4)) {
        draw_text(w, win_h, ax, ay, v->text, v->text_len);
    }
    for (size_t i = 0; i < v->nsubviews; i++)
        draw_view(v->subviews[i], w, win_h, ax, ay);
}

static void blit_rgba(struct mb_nswindow *w, int width, int height);

/* DD3.7 present hook: F's mb_cg_present(ctx) calls back into the AppKit
 * backend to blit the RGBA8888 buffer into the window. */
static void cg_present_window(void *user, CGContextRef ctx) {
    struct mb_nswindow *w = (struct mb_nswindow *)user;
    if (!w || !ctx || w->cg_width == 0 || w->cg_height == 0) return;
    blit_rgba(w, (int)w->cg_width, (int)w->cg_height);
}

static const mb_cg_present_hook_t g_cg_present_hook = {
    MB_CG_PRESENT_HOOK_ABI, 0, cg_present_window
};

static int guest_draw_rect(struct mb_nswindow *w, int width, int height) {
    if (!w || !w->content_view) return 0;
    const mb_appkit_objc_bridge_t *b = mb_appkit_get_objc_bridge();
    if (!b || b->abi_version != MB_APPKIT_OBJC_BRIDGE_ABI ||
        !b->respondsToSelector)
        return 0;
    void *vw = mb_appkit_objc_wrap_view(w->content_view);
    if (!vw || !b->respondsToSelector(vw, "drawRect:")) return 0;
    size_t stride = (size_t)width * 4;
    size_t bytes = stride * (size_t)height;
    uint8_t *pixels = (uint8_t *)realloc(w->cg_pixels, bytes ? bytes : 1);
    if (!pixels) return 0;
    w->cg_pixels = pixels;
    w->cg_width = (size_t)width;
    w->cg_height = (size_t)height;
    /* White backdrop, matching the X11 clear; the guest drawRect paints
     * over it through F's pointer-form CG context. */
    memset(pixels, 0xFF, bytes);
    /* The guest's -drawRect: takes NSRect in d0-d3; the nested engine call
     * does not load FP registers, so publish the dirty rect in the guest FP
     * snapshot that the host adapters read (DD3.7). */
    mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    if (fp) {
        fp->d[0] = 0.0;
        fp->d[1] = 0.0;
        fp->d[2] = (double)width;
        fp->d[3] = (double)height;
    }
    CGContextRef ctx = CGContextCreateWithBitmap((size_t)width, (size_t)height,
                                                  stride, pixels);
    if (!ctx) return 0;
    w->cg_context = (void *)ctx;
    mb_appkit_set_current_cg_context((void *)ctx);
    mb_cg_set_present_hook(&g_cg_present_hook, w);
    mb_appkit_imp_result_t res;
    memset(&res, 0, sizeof(res));
    (void)mb_appkit_bridge_send_result(vw, "drawRect:", 0, 0,
                                       MB_APPKIT_RET_VOID, &res);
    (void)mb_cg_present(ctx);
    mb_cg_set_present_hook(NULL, NULL);
    mb_appkit_set_current_cg_context(NULL);
    CGContextRelease(ctx);
    w->cg_context = NULL;
    return 1;
}

static void blit_rgba(struct mb_nswindow *w, int width, int height) {
    if (!w || !w->cg_pixels || width < 1 || height < 1) return;
    size_t n = (size_t)width * (size_t)height;
    uint8_t *xbuf = (uint8_t *)calloc(n, 4);
    if (!xbuf) return;
    for (size_t i = 0; i < n; i++) {
        uint8_t r = w->cg_pixels[i * 4 + 0];
        uint8_t g = w->cg_pixels[i * 4 + 1];
        uint8_t b = w->cg_pixels[i * 4 + 2];
        xbuf[i * 4 + 0] = b;
        xbuf[i * 4 + 1] = g;
        xbuf[i * 4 + 2] = r;
        xbuf[i * 4 + 3] = 0;
    }
    XImage *img = XCreateImage(g_dpy, DefaultVisual(g_dpy, g_screen),
                               (unsigned)DefaultDepth(g_dpy, g_screen),
                               ZPixmap, 0, (char *)xbuf, (unsigned)width,
                               (unsigned)height, 32, 0);
    if (!img) { free(xbuf); return; }
    GC gc = XCreateGC(g_dpy, (Window)w->xwin, 0, NULL);
    if (gc) {
        XPutImage(g_dpy, (Window)w->xwin, gc, img, 0, 0, 0, 0,
                  (unsigned)width, (unsigned)height);
        XFreeGC(g_dpy, gc);
    }
    XDestroyImage(img);
    w->cg_presented = 1;
}

void mb_x11_redraw_window(struct mb_nswindow *w) {
    if (!w || !w->has_xwindow || !w->mapped || !g_open || !g_dpy) return;
    XWindowAttributes attr;
    if (!XGetWindowAttributes(g_dpy, (Window)w->xwin, &attr)) return;
    int width = attr.width > 0 ? attr.width : (int)w->frame.size.width;
    int height = attr.height > 0 ? attr.height : (int)w->frame.size.height;
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    XSetForeground(g_dpy, g_gc, g_white);
    XFillRectangle(g_dpy, (Window)w->xwin, g_gc, 0, 0,
                   (unsigned)width, (unsigned)height);
    XSetForeground(g_dpy, g_gc, g_black);
    if (guest_draw_rect(w, width, height)) {
        /* The guest drawRect painted F CG pixels over the white backdrop;
         * guest_draw_rect presented them through F's present hook.  The
         * 5x7 X11 renderer then draws text/control subviews on top so
         * Wave 1/2 TestApp/ObjCApp rendering stays. */
    }
    if (w->content_view)
        draw_view(w->content_view, w, height, 0.0, 0.0);
    XFlush(g_dpy);
}

static struct mb_nswindow *window_for(Window xwin) {
    return mb_appkit_window_match_xwin((unsigned long)xwin);
}

/* ------------------------------------------------ DD3.4 a host-side test hooks
 * The guest WM test cannot dereference Xlib-allocated child/property
 * buffers (they live outside guest image/stack memory), so these hooks run
 * the Xlib queries and event sends on the backend's own display and copy
 * simple values/strings back into guest memory.  They are registered in the
 * AppKit guest shim table (ns_object_stub.c); not part of mb_appkit.h. */
static int test_find_client(Display *dpy, Window win, int depth,
                            const char *title, Window *out) {
    if (!win || depth > 8) return 0;
    XClassHint hint;
    memset(&hint, 0, sizeof(hint));
    if (XGetClassHint(dpy, win, &hint)) {
        int match = hint.res_class && strcmp(hint.res_class, "NSWindow") == 0;
        if (hint.res_name) XFree(hint.res_name);
        if (hint.res_class) XFree(hint.res_class);
        if (match && title) {
            char *name = NULL;
            match = 0;
            if (XFetchName(dpy, win, &name) && name) {
                match = strcmp(name, title) == 0;
                XFree(name);
            }
        }
        if (match) { *out = win; return 1; }
    }
    Window root = 0, parent = 0;
    Window *kids = NULL;
    unsigned int n = 0;
    if (!XQueryTree(dpy, win, &root, &parent, &kids, &n)) return 0;
    int found = 0;
    for (unsigned int i = 0; i < n && !found; i++) {
        if (kids[i] == win) continue;
        found = test_find_client(dpy, kids[i], depth + 1, title, out);
    }
    if (kids) XFree(kids);
    return found;
}

int mb_x11_test_wm_present(void) {
    if (!g_open || !g_dpy) return 0;
    Atom net = XInternAtom(g_dpy, "_NET_SUPPORTING_WM_CHECK", False);
    if (net == None) return 0;
    Atom actual = None;
    int format = 0;
    unsigned long n = 0, after = 0;
    unsigned char *data = NULL;
    int ok = 0;
    Window root = DefaultRootWindow(g_dpy);
    if (XGetWindowProperty(g_dpy, root, net, 0, 1, False, XA_WINDOW,
                           &actual, &format, &n, &after,
                           &data) == Success && data) {
        if (format == 32 && n >= 1) {
            Window wm = *(Window *)data;
            if (wm != 0) {
                Atom actual2 = None;
                int f2 = 0;
                unsigned long n2 = 0, a2 = 0;
                unsigned char *d2 = NULL;
                if (XGetWindowProperty(g_dpy, wm, net, 0, 1, False, XA_WINDOW,
                                       &actual2, &f2, &n2, &a2,
                                       &d2) == Success && d2) {
                    ok = (f2 == 32 && n2 >= 1 && *(Window *)d2 == wm);
                    XFree(d2);
                }
            }
        }
        XFree(data);
    }
    return ok;
}

int mb_x11_test_find_window(const char *title, unsigned long *xwin_out,
                            int *reparented_out) {
    if (xwin_out) *xwin_out = 0;
    if (reparented_out) *reparented_out = 0;
    if (!g_open || !g_dpy || !title || !title[0] || !xwin_out) return 0;
    Window root = DefaultRootWindow(g_dpy);
    Window found = 0;
    if (!test_find_client(g_dpy, root, 0, title, &found) || !found)
        return 0;
    *xwin_out = (unsigned long)found;
    if (reparented_out) {
        Window r = 0, p = 0;
        Window *kids = NULL;
        unsigned int n = 0;
        if (XQueryTree(g_dpy, found, &r, &p, &kids, &n)) {
            if (p != 0 && p != root) *reparented_out = 1;
            if (kids) XFree(kids);
        }
    }
    return 1;
}

int mb_x11_test_window_name(unsigned long xwin, char *buf, unsigned long cap) {
    if (buf && cap) buf[0] = '\0';
    if (!g_open || !g_dpy || !buf || cap == 0) return 0;
    char *name = NULL;
    int ok = 0;
    if (XFetchName(g_dpy, (Window)xwin, &name) && name) {
        size_t n = strlen(name);
        if (n >= cap) n = (size_t)cap - 1;
        memcpy(buf, name, n);
        buf[n] = '\0';
        ok = 1;
        XFree(name);
    }
    return ok;
}

int mb_x11_test_window_class(unsigned long xwin, char *name_buf,
                             unsigned long name_cap, char *class_buf,
                             unsigned long class_cap) {
    if (name_buf && name_cap) name_buf[0] = '\0';
    if (class_buf && class_cap) class_buf[0] = '\0';
    if (!g_open || !g_dpy || !name_buf || !class_buf ||
        name_cap == 0 || class_cap == 0)
        return 0;
    XClassHint hint;
    memset(&hint, 0, sizeof(hint));
    int ok = 0;
    if (XGetClassHint(g_dpy, (Window)xwin, &hint)) {
        if (hint.res_name && hint.res_class) {
            size_t n1 = strlen(hint.res_name);
            if (n1 >= name_cap) n1 = (size_t)name_cap - 1;
            memcpy(name_buf, hint.res_name, n1);
            name_buf[n1] = '\0';
            size_t n2 = strlen(hint.res_class);
            if (n2 >= class_cap) n2 = (size_t)class_cap - 1;
            memcpy(class_buf, hint.res_class, n2);
            class_buf[n2] = '\0';
            ok = 1;
        }
        if (hint.res_name) XFree(hint.res_name);
        if (hint.res_class) XFree(hint.res_class);
    }
    return ok;
}

int mb_x11_test_normal_hints(unsigned long xwin, long *flags, int *min_w,
                             int *min_h, int *base_w, int *base_h) {
    if (!g_open || !g_dpy) return 0;
    XSizeHints sh;
    memset(&sh, 0, sizeof(sh));
    long supplied = 0;
    if (!XGetWMNormalHints(g_dpy, (Window)xwin, &sh, &supplied)) return 0;
    if (flags) *flags = sh.flags;
    if (min_w) *min_w = sh.min_width;
    if (min_h) *min_h = sh.min_height;
    if (base_w) *base_w = sh.base_width;
    if (base_h) *base_h = sh.base_height;
    return 1;
}

int mb_x11_test_has_protocol(unsigned long xwin, const char *proto) {
    if (!g_open || !g_dpy || !proto) return 0;
    Atom want = XInternAtom(g_dpy, proto, False);
    Atom *protos = NULL;
    int nprotos = 0;
    int found = 0;
    if (XGetWMProtocols(g_dpy, (Window)xwin, &protos, &nprotos)) {
        for (int i = 0; i < nprotos; i++)
            if (protos[i] == want) found = 1;
        if (protos) XFree(protos);
    }
    return found;
}

int mb_x11_test_net_wm_name(unsigned long xwin, char *buf,
                            unsigned long cap) {
    if (buf && cap) buf[0] = '\0';
    if (!g_open || !g_dpy || !buf || cap == 0) return 0;
    Atom prop = XInternAtom(g_dpy, "_NET_WM_NAME", False);
    Atom utf8 = XInternAtom(g_dpy, "UTF8_STRING", False);
    XTextProperty tp;
    memset(&tp, 0, sizeof(tp));
    int ok = 0;
    if (XGetTextProperty(g_dpy, (Window)xwin, &tp, prop) && tp.value &&
        tp.encoding == utf8 && tp.format == 8) {
        size_t n = (size_t)tp.nitems;
        if (n >= cap) n = (size_t)cap - 1;
        memcpy(buf, tp.value, n);
        buf[n] = '\0';
        ok = 1;
    }
    if (tp.value) XFree(tp.value);
    return ok;
}

int mb_x11_test_resize(unsigned long xwin, unsigned int width,
                       unsigned int height) {
    if (!g_open || !g_dpy) return 0;
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    XResizeWindow(g_dpy, (Window)xwin, width, height);
    XSync(g_dpy, False);
    return 1;
}

int mb_x11_test_send_delete(unsigned long xwin) {
    if (!g_open || !g_dpy || g_wm_delete == None) return 0;
    Atom wm_protocols = XInternAtom(g_dpy, "WM_PROTOCOLS", False);
    XEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.xclient.type = ClientMessage;
    ev.xclient.window = (Window)xwin;
    ev.xclient.message_type = wm_protocols;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = (long)g_wm_delete;
    ev.xclient.send_event = True;
    int ok = XSendEvent(g_dpy, (Window)xwin, False, NoEventMask, &ev) ? 1 : 0;
    XFlush(g_dpy);
    return ok;
}

int mb_x11_test_send_cmd_q(unsigned long xwin) {
    if (!g_open || !g_dpy) return 0;
    KeyCode kc = XKeysymToKeycode(g_dpy, XK_q);
    if (!kc) return 0;
    XEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.xkey.type = KeyPress;
    ev.xkey.display = g_dpy;
    ev.xkey.window = (Window)xwin;
    ev.xkey.root = DefaultRootWindow(g_dpy);
    ev.xkey.subwindow = None;
    ev.xkey.time = CurrentTime;
    ev.xkey.x = 5;
    ev.xkey.y = 5;
    ev.xkey.x_root = 5;
    ev.xkey.y_root = 5;
    ev.xkey.state = Mod4Mask;
    ev.xkey.keycode = kc;
    ev.xkey.same_screen = True;
    int ok = XSendEvent(g_dpy, (Window)xwin, False, NoEventMask, &ev) ? 1 : 0;
    XFlush(g_dpy);
    return ok;
}

static unsigned long map_modifiers(unsigned int state) {
    unsigned long f = 0;
    if (state & ShiftMask) f |= NSEventModifierFlagShift;
    if (state & LockMask) f |= NSEventModifierFlagCapsLock;
    if (state & ControlMask) f |= NSEventModifierFlagControl;
    if (state & Mod1Mask) f |= NSEventModifierFlagOption;
    if (state & Mod4Mask) f |= NSEventModifierFlagCommand;
    return f;
}

static int is_modifier_keysym(KeySym ks) {
    switch (ks) {
        case XK_Shift_L: case XK_Shift_R:
        case XK_Control_L: case XK_Control_R:
        case XK_Alt_L: case XK_Alt_R:
        case XK_Meta_L: case XK_Meta_R:
        case XK_Super_L: case XK_Super_R:
        case XK_Caps_Lock:
            return 1;
        default:
            return 0;
    }
}

static unsigned short apple_keycode_for_keysym(KeySym ks, unsigned short fallback) {
    switch (ks) {
        case XK_a: case XK_A: return 0;
        case XK_s: case XK_S: return 1;
        case XK_d: case XK_D: return 2;
        case XK_f: case XK_F: return 3;
        case XK_h: case XK_H: return 4;
        case XK_g: case XK_G: return 5;
        case XK_z: case XK_Z: return 6;
        case XK_x: case XK_X: return 7;
        case XK_c: case XK_C: return 8;
        case XK_v: case XK_V: return 9;
        case XK_b: case XK_B: return 11;
        case XK_q: case XK_Q: return MB_KEYCODE_Q;
        case XK_w: case XK_W: return 13;
        case XK_e: case XK_E: return 14;
        case XK_r: case XK_R: return 15;
        case XK_y: case XK_Y: return 16;
        case XK_t: case XK_T: return 17;
        case XK_1: case XK_exclam: return 18;
        case XK_2: case XK_at: return 19;
        case XK_3: case XK_numbersign: return 20;
        case XK_4: case XK_dollar: return 21;
        case XK_6: case XK_asciicircum: return 22;
        case XK_5: case XK_percent: return 23;
        case XK_equal: case XK_plus: return 24;
        case XK_9: case XK_parenleft: return 25;
        case XK_7: case XK_ampersand: return 26;
        case XK_minus: case XK_underscore: return 27;
        case XK_8: case XK_asterisk: return 28;
        case XK_0: case XK_parenright: return 29;
        case XK_bracketright: case XK_braceright: return 30;
        case XK_o: case XK_O: return 31;
        case XK_u: case XK_U: return 32;
        case XK_bracketleft: case XK_braceleft: return 33;
        case XK_i: case XK_I: return 34;
        case XK_p: case XK_P: return 35;
        case XK_Return: case XK_KP_Enter: return 36;
        case XK_l: case XK_L: return 37;
        case XK_j: case XK_J: return 38;
        case XK_apostrophe: case XK_quotedbl: return 39;
        case XK_k: case XK_K: return 40;
        case XK_semicolon: case XK_colon: return 41;
        case XK_backslash: case XK_bar: return 42;
        case XK_comma: case XK_less: return 43;
        case XK_slash: case XK_question: return 44;
        case XK_n: case XK_N: return 45;
        case XK_m: case XK_M: return 46;
        case XK_period: case XK_greater: return 47;
        case XK_Tab: return 48;
        case XK_space: return 49;
        case XK_grave: case XK_asciitilde: return 50;
        case XK_BackSpace: case XK_Delete: return 51;
        case XK_Escape: return 53;
        case XK_Left: return 123;
        case XK_Right: return 124;
        case XK_Down: return 125;
        case XK_Up: return 126;
        default: return fallback;
    }
}

static void handle_key(XKeyEvent *xev, int press) {
    char buf[16] = {0};
    KeySym ks = XkbKeycodeToKeysym(g_dpy, (KeyCode)xev->keycode, 0, 0);
    if (ks == NoSymbol)
        ks = XLookupKeysym(xev, 0);
    int n = XLookupString(xev, buf, (int)sizeof(buf) - 1, &ks, NULL);
    if (n < 0) n = 0;
    unsigned long flags = map_modifiers(xev->state);
    int is_q = (ks == XK_q || ks == XK_Q);
    if (is_q && (xev->state & (Mod4Mask | Mod1Mask)))
        flags |= NSEventModifierFlagCommand;
    struct mb_nsevent ev;
    memset(&ev, 0, sizeof(ev));
    ev.head.magic = MB_NS_MAGIC;
    ev.head.kind = MB_NS_KIND_EVENT;
    ev.flags = flags;
    ev.keycode = apple_keycode_for_keysym(ks, (unsigned short)(xev->keycode & 0xffff));
    if (n > 0) {
        size_t c = (size_t)n;
        if (c > sizeof(ev.chars) - 1) c = sizeof(ev.chars) - 1;
        memcpy(ev.chars, buf, c);
        ev.chars[c] = '\0';
        ev.chars_len = c;
    }
    if (!press && is_modifier_keysym(ks)) {
        ev.type = NSEventTypeFlagsChanged;
    } else {
        ev.type = press ? NSEventTypeKeyDown : NSEventTypeKeyUp;
    }
    mb_appkit_dispatch_event(&ev);
}

static void handle_button(XButtonEvent *bev, int press) {
    struct mb_nswindow *w = window_for(bev->window);
    if (!w) return;
    XWindowAttributes attr;
    int h = (int)w->frame.size.height;
    if (g_open && g_dpy && XGetWindowAttributes(g_dpy, (Window)w->xwin, &attr))
        h = attr.height;
    struct mb_nsevent ev;
    memset(&ev, 0, sizeof(ev));
    ev.head.magic = MB_NS_MAGIC;
    ev.head.kind = MB_NS_KIND_EVENT;
    ev.flags = map_modifiers(bev->state);
    ev.loc = NSMakePoint((double)bev->x, (double)(h - bev->y));
    if (bev->button == Button1)
        ev.type = press ? NSEventTypeLeftMouseDown : NSEventTypeLeftMouseUp;
    else if (bev->button == Button3)
        ev.type = press ? NSEventTypeRightMouseDown : NSEventTypeRightMouseUp;
    else
        return;
    mb_appkit_dispatch_event(&ev);
}

static void handle_motion(XMotionEvent *mev) {
    struct mb_nswindow *w = window_for(mev->window);
    if (!w) return;
    XWindowAttributes attr;
    int h = (int)w->frame.size.height;
    if (g_open && g_dpy && XGetWindowAttributes(g_dpy, (Window)w->xwin, &attr))
        h = attr.height;
    struct mb_nsevent ev;
    memset(&ev, 0, sizeof(ev));
    ev.head.magic = MB_NS_MAGIC;
    ev.head.kind = MB_NS_KIND_EVENT;
    if (mev->state & Button1Mask)
        ev.type = NSEventTypeLeftMouseDragged;
    else if (mev->state & Button3Mask)
        ev.type = NSEventTypeRightMouseDragged;
    else
        ev.type = NSEventTypeMouseMoved;
    ev.flags = map_modifiers(mev->state);
    ev.loc = NSMakePoint((double)mev->x, (double)(h - mev->y));
    mb_appkit_dispatch_event(&ev);
}

void mb_x11_pump(void) {
    if (!g_open || !g_dpy) return;
    while (XPending(g_dpy) > 0) {
        XEvent xev;
        XNextEvent(g_dpy, &xev);
        switch (xev.type) {
            case Expose: {
                struct mb_nswindow *w = window_for(xev.xexpose.window);
                if (w && xev.xexpose.count == 0) mb_x11_redraw_window(w);
                break;
            }
            case ConfigureNotify: {
                struct mb_nswindow *w = window_for(xev.xconfigure.window);
                if (!w) break;
                int width = xev.xconfigure.width > 0 ? xev.xconfigure.width : 1;
                int height = xev.xconfigure.height > 0 ? xev.xconfigure.height : 1;
                w->frame.size.width = (double)width;
                w->frame.size.height = (double)height;
                if (w->content_view) {
                    w->content_view->frame.origin = NSMakePoint(0, 0);
                    w->content_view->frame.size = NSMakeSize((double)width, (double)height);
                    w->content_view->needs_display = 1;
                }
                mb_x11_redraw_window(w);
                break;
            }
            case MapNotify: {
                struct mb_nswindow *w = window_for(xev.xmap.window);
                if (w) {
                    w->mapped = 1;
                    w->visible = 1;
                    mb_x11_redraw_window(w);
                }
                break;
            }
            case UnmapNotify: {
                struct mb_nswindow *w = window_for(xev.xunmap.window);
                if (w) w->mapped = 0;
                break;
            }
            case KeyPress:
                handle_key(&xev.xkey, 1);
                break;
            case KeyRelease:
                handle_key(&xev.xkey, 0);
                break;
            case ButtonPress:
                handle_button(&xev.xbutton, 1);
                break;
            case ButtonRelease:
                handle_button(&xev.xbutton, 0);
                break;
            case MotionNotify:
                handle_motion(&xev.xmotion);
                break;
            case ClientMessage: {
                if ((Atom)xev.xclient.data.l[0] == g_wm_delete) {
                    struct mb_nswindow *w = window_for(xev.xclient.window);
                    if (w) mb_appkit_window_close_internal(w, "close-button");
                }
                break;
            }
            case DestroyNotify: {
                struct mb_nswindow *w = window_for(xev.xdestroywindow.window);
                if (w) mb_appkit_window_destroyed_internal(w, "destroy");
                break;
            }
            case MappingNotify:
                XRefreshKeyboardMapping(&xev.xmapping);
                break;
            case FocusIn: {
                struct mb_nswindow *w = window_for(xev.xfocus.window);
                if (w) mb_appkit_set_key_window(w);
                break;
            }
            case FocusOut:
                break;
            default:
                break;
        }
    }
}
