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

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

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
    if (v->is_textfield && v->text && v->text_len)
        draw_text(w, win_h, ax, ay, v->text, v->text_len);
    for (size_t i = 0; i < v->nsubviews; i++)
        draw_view(v->subviews[i], w, win_h, ax, ay);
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
    if (w->content_view) draw_view(w->content_view, w, height, 0.0, 0.0);
    XFlush(g_dpy);
}

static struct mb_nswindow *window_for(Window xwin) {
    return mb_appkit_window_match_xwin((unsigned long)xwin);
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

static void handle_key(XKeyEvent *xev, int press) {
    char buf[16] = {0};
    KeySym ks = NoSymbol;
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
    ev.keycode = is_q ? MB_KEYCODE_Q : (unsigned short)(xev->keycode & 0xffff);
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
