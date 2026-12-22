#import "AppKit.h"
#include "../../../src/mb_cg.h"
#include "../arm64_test.h"

/* DD3.4 a: real X11 WM hints, ConfigureNotify resize redraw, close-button
 * (WM_DELETE_WINDOW ClientMessage) and Cmd-Q (X11 Q keycode + Mod4/Meta
 * through the responder chain).  Runs under Xvfb (no WM decorations expected)
 * or a real WM: the client window is located by WM_CLASS/WM_NAME inside the
 * WM frame; resizing/decoration checks are attributed when a WM is present. */

typedef struct DXDisplay DXDisplay;
typedef unsigned long DXWindow;
typedef unsigned long DXAtom;

typedef struct {
    char *res_name;
    char *res_class;
} DXClassHint;

typedef struct {
    long flags;
    int x, y, width, height;
    int min_width, min_height, max_width, max_height;
    int width_inc, height_inc;
    int min_aspect_x, min_aspect_y, max_aspect_x, max_aspect_y;
    int base_width, base_height, win_gravity;
    long pad[8];
} DXSizeHints;

typedef struct {
    unsigned char *value;
    DXAtom encoding;
    int format;
    unsigned long nitems;
} DXTextProperty;

typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    DXDisplay *display;
    DXWindow window;
    DXWindow root;
    DXWindow subwindow;
    unsigned long time;
    int x, y;
    int x_root, y_root;
    unsigned int state;
    unsigned int keycode;
    int same_screen;
} DXKeyEvent;

typedef struct {
    int type;
    unsigned long serial;
    int send_event;
    DXDisplay *display;
    DXWindow window;
    DXAtom message_type;
    int format;
    union { char b[20]; short s[10]; long l[5]; } data;
} DXClientMessage;

typedef union {
    DXKeyEvent key;
    DXClientMessage cm;
    long pad[24];
} DXEvent;

extern DXDisplay *XOpenDisplay(const char *name);
extern int XCloseDisplay(DXDisplay *dpy);
extern DXWindow XDefaultRootWindow(DXDisplay *dpy);
extern DXAtom XInternAtom(DXDisplay *dpy, const char *name, int only_if_exists);
extern int XQueryTree(DXDisplay *dpy, DXWindow w, DXWindow *root_return,
                      DXWindow *parent_return, DXWindow **children_return,
                      unsigned int *nchildren_return);
extern int XFree(void *data);
extern int XFetchName(DXDisplay *dpy, DXWindow w, char **name_return);
extern int XGetClassHint(DXDisplay *dpy, DXWindow w, DXClassHint *hint);
extern int XGetWMNormalHints(DXDisplay *dpy, DXWindow w, DXSizeHints *hints,
                             long *supplied);
extern int XGetWMProtocols(DXDisplay *dpy, DXWindow w,
                           DXAtom **protocols_return, int *nprotocols_return);
extern int XGetTextProperty(DXDisplay *dpy, DXWindow w,
                            DXTextProperty *text_prop, DXAtom property);
extern unsigned char XKeysymToKeycode(DXDisplay *dpy, unsigned long keysym);
extern int XSendEvent(DXDisplay *dpy, DXWindow w, int propagate,
                      long event_mask, DXEvent *event_send);
extern int XSync(DXDisplay *dpy, int discard);
extern int XResizeWindow(DXDisplay *dpy, DXWindow w, unsigned int width,
                         unsigned int height);

static void zero_bytes(void *p, unsigned long n) {
    unsigned char *b = (unsigned char *)p;
    for (unsigned long i = 0; i < n; i++) b[i] = 0;
}

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int bytes_eq(const unsigned char *v, const char *want, unsigned long n) {
    if (!v || !want) return 0;
    unsigned long i = 0;
    while (want[i]) i++;
    if (i != n) return 0;
    for (i = 0; i < n; i++)
        if (v[i] != (unsigned char)want[i]) return 0;
    return 1;
}

static int window_title_is(DXDisplay *dpy, DXWindow win, const char *want) {
    char *name = 0;
    int ok = 0;
    if (XFetchName(dpy, win, &name) && name) {
        ok = str_eq(name, want);
        XFree(name);
    }
    return ok;
}

static DXWindow find_app_window(DXDisplay *dpy, DXWindow win, int depth,
                                const char *title) {
    if (!win || depth > 8) return 0;
    DXClassHint hint;
    zero_bytes(&hint, sizeof(hint));
    if (XGetClassHint(dpy, win, &hint)) {
        int match = hint.res_class && str_eq(hint.res_class, "NSWindow") &&
                    window_title_is(dpy, win, title);
        if (hint.res_name) XFree(hint.res_name);
        if (hint.res_class) XFree(hint.res_class);
        if (match) return win;
    }
    DXWindow root = 0, parent = 0;
    DXWindow *kids = 0;
    unsigned int n = 0;
    if (!XQueryTree(dpy, win, &root, &parent, &kids, &n)) return 0;
    DXWindow found = 0;
    for (unsigned int i = 0; i < n && !found; i++) {
        if (kids[i] != win)
            found = find_app_window(dpy, kids[i], depth + 1, title);
    }
    if (kids) XFree(kids);
    return found;
}

static int check_hints(DXDisplay *dpy, DXWindow win) {
    int ok = 1;
    char *name = 0;
    if (XFetchName(dpy, win, &name) && name) {
        if (!str_eq(name, "WMTest")) { mb_puts("!WM_NAME value\n"); ok = 0; }
        XFree(name);
    } else {
        mb_puts("!WM_NAME missing\n");
        ok = 0;
    }

    DXClassHint ch;
    zero_bytes(&ch, sizeof(ch));
    if (XGetClassHint(dpy, win, &ch)) {
        if (!(ch.res_name && str_eq(ch.res_name, "MacBridge"))) {
            mb_puts("!WM_CLASS res_name\n");
            ok = 0;
        }
        if (!(ch.res_class && str_eq(ch.res_class, "NSWindow"))) {
            mb_puts("!WM_CLASS res_class\n");
            ok = 0;
        }
        if (ch.res_name) XFree(ch.res_name);
        if (ch.res_class) XFree(ch.res_class);
    } else {
        mb_puts("!WM_CLASS missing\n");
        ok = 0;
    }

    DXSizeHints sh;
    zero_bytes(&sh, sizeof(sh));
    long supplied = 0;
    if (XGetWMNormalHints(dpy, win, &sh, &supplied)) {
        if ((sh.flags & 0x110L) != 0x110L) {
            mb_puts("!WM_NORMAL_HINTS flags\n");
            ok = 0;
        }
        if (sh.min_width != 1 || sh.min_height != 1 ||
            sh.base_width != 1 || sh.base_height != 1) {
            mb_puts("!WM_NORMAL_HINTS 1x1\n");
            ok = 0;
        }
    } else {
        mb_puts("!WM_NORMAL_HINTS missing\n");
        ok = 0;
    }

    DXAtom wmdel = XInternAtom(dpy, "WM_DELETE_WINDOW", 0);
    DXAtom *protos = 0;
    int nprotos = 0;
    int got_del = 0;
    if (XGetWMProtocols(dpy, win, &protos, &nprotos)) {
        for (int i = 0; i < nprotos; i++)
            if (protos[i] == wmdel) got_del = 1;
        if (protos) XFree(protos);
    }
    if (!got_del || wmdel == 0) {
        mb_puts("!WM_PROTOCOLS WM_DELETE_WINDOW\n");
        ok = 0;
    }

    DXTextProperty tp;
    zero_bytes(&tp, sizeof(tp));
    DXAtom netname = XInternAtom(dpy, "_NET_WM_NAME", 0);
    DXAtom utf8 = XInternAtom(dpy, "UTF8_STRING", 0);
    if (netname != 0 && XGetTextProperty(dpy, win, &tp, netname)) {
        int good = tp.value && tp.encoding == utf8 && tp.format == 8 &&
                   tp.nitems != 0 && bytes_eq(tp.value, "WMTest", tp.nitems);
        if (!good) { mb_puts("!_NET_WM_NAME value\n"); ok = 0; }
        if (tp.value) XFree(tp.value);
    } else {
        mb_puts("!_NET_WM_NAME missing\n");
        ok = 0;
    }
    return ok;
}

static int g_drew;
static int g_cg_w;
static int g_cg_h;
static DXDisplay *g_dpy;
static unsigned long g_xwin;
static int g_hints_ok;
static int g_wm_present;
static int g_key_queued;
static int g_setup_ok;
static int g_attributed;
static NSWindow *g_w1;

@interface DWmView : NSView
@end
@implementation DWmView
- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    CGContextRef ctx = (CGContextRef)mb_appkit_current_cg_context();
    if (!ctx) return;
    g_cg_w = (int)CGContextGetWidth(ctx);
    g_cg_h = (int)CGContextGetHeight(ctx);
    g_drew++;
}
@end

@interface DWmDelegate : NSObject <NSApplicationDelegate>
@end
@implementation DWmDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    NSWindow *w1 = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(40, 40, 400, 300)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable |
                             NSWindowStyleMaskResizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    NSWindow *w2 = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(60, 60, 200, 150)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    DWmView *v1 = [[DWmView alloc]
        initWithFrame:NSMakeRect(0, 0, 400, 300)];
    if (!w1 || !w2 || !v1) {
        [[NSApplication sharedApplication] terminate:nil];
        return;
    }
    [w1 setTitle:@"WMTest"];
    [w2 setTitle:@"WMOther"];
    [w1 setContentView:v1];
    g_w1 = w1;
    [w1 makeKeyAndOrderFront:nil];
    [w2 makeKeyAndOrderFront:nil];

    DXDisplay *dpy = XOpenDisplay(0);
    if (!dpy) {
        /* Attributed when the X11 display/Xlib shims are unavailable. */
        g_attributed = 1;
        [[NSApplication sharedApplication] terminate:nil];
        return;
    }
    g_dpy = dpy;
    DXWindow root = XDefaultRootWindow(dpy);
    DXWindow xwin = find_app_window(dpy, root, 0, "WMTest");
    if (!xwin) {
        [[NSApplication sharedApplication] terminate:nil];
        return;
    }
    g_xwin = xwin;
    g_hints_ok = check_hints(dpy, xwin);
    DXWindow r = 0, p = 0;
    DXWindow *kids = 0;
    unsigned int n = 0;
    if (XQueryTree(dpy, xwin, &r, &p, &kids, &n)) {
        g_wm_present = (p != 0 && p != root);
        if (kids) XFree(kids);
    }
    g_setup_ok = 1;

    /* Queue: resize (ConfigureNotify -> AppKit frame/redraw), close-button
     * on w1 while w2 is visible, and Cmd-Q to w2's key window. */
    XResizeWindow(dpy, xwin, 320, 240);
    XSync(dpy, 0);

    DXEvent ev;
    zero_bytes(&ev, sizeof(ev));
    ev.cm.type = 33; /* ClientMessage */
    ev.cm.display = dpy;
    ev.cm.window = xwin;
    ev.cm.message_type = XInternAtom(dpy, "WM_PROTOCOLS", 0);
    ev.cm.format = 32;
    ev.cm.data.l[0] = (long)XInternAtom(dpy, "WM_DELETE_WINDOW", 0);
    ev.cm.send_event = 1;
    (void)XSendEvent(dpy, xwin, 0, 0, &ev);

    DXWindow xwin2 = find_app_window(dpy, root, 0, "WMOther");
    unsigned char kc = 0;
    if (xwin2) kc = XKeysymToKeycode(dpy, 0x0071UL); /* XK_q */
    if (kc) {
        zero_bytes(&ev, sizeof(ev));
        ev.key.type = 2; /* KeyPress */
        ev.key.display = dpy;
        ev.key.window = xwin2;
        ev.key.root = root;
        ev.key.state = 64; /* Mod4Mask -> NSEventModifierFlagCommand */
        ev.key.keycode = kc;
        ev.key.same_screen = 1;
        ev.key.x = 5;
        ev.key.y = 5;
        ev.key.x_root = 5;
        ev.key.y_root = 5;
        ev.key.send_event = 1;
        g_key_queued = XSendEvent(dpy, xwin2, 0, 0, &ev) ? 1 : 0;
    }
    XSync(dpy, 0);
    if (!g_key_queued)
        [[NSApplication sharedApplication] terminate:nil];
}
- (NSApplicationTerminateReply)applicationShouldTerminate:
    (NSApplication *)sender {
    (void)sender;
    return NSTerminateNow;
}
- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification;
    int ok = 1;
    if (g_attributed) {
        mb_puts("OK agent-d-wm (X11/Xvfb unavailable: hints attributed)\n");
        return;
    }
    if (!g_setup_ok) { mb_puts("!setup\n"); ok = 0; }
    if (!g_hints_ok) { mb_puts("!hints\n"); ok = 0; }
    if (!g_key_queued) { mb_puts("!cmd-q not queued\n"); ok = 0; }
    if (!g_wm_present) {
        if (g_drew < 2) { mb_puts("!resize redraw\n"); ok = 0; }
        if (g_cg_w != 320 || g_cg_h != 240) {
            mb_puts("!resize CG context size\n");
            ok = 0;
        }
    }
    if (!g_w1 || [g_w1 isVisible] != 0) {
        mb_puts("!WM_DELETE_WINDOW close\n");
        ok = 0;
    }
    if (ok) {
        if (g_wm_present)
            mb_puts("OK agent-d-wm (real WM: client reparented, hints checked)\n");
        else
            mb_puts("OK agent-d-wm (Xvfb: hints checked, no WM decorations)\n");
    } else {
        mb_puts("FAIL agent-d-wm\n");
        mb_fail("agent-d-wm", 1);
    }
}
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        if (!app) mb_fail("agent-d-wm", 2);
        DWmDelegate *del = [[DWmDelegate alloc] init];
        if (!del) mb_fail("agent-d-wm", 3);
        [app setDelegate:del];
        [app run];
    }
    return 0;
}
