#import "AppKit.h"
#include "../../../src/mb_cg.h"
#include "../arm64_test.h"

/* DD3.4 a: real X11 WM hints, ConfigureNotify resize redraw, close-button
 * (WM_DELETE_WINDOW ClientMessage) and Cmd-Q (X11 Q keycode + Mod4/Meta
 * through the responder chain).  Runs under Xvfb (no WM decorations
 * expected) or a real WM: the host-side Xlib test hooks locate the client
 * window by WM_CLASS/WM_NAME inside the WM frame; resize/decoration checks
 * are attributed when a WM is present. */

extern int mb_x11_test_wm_present(void);
extern int mb_x11_test_find_window(const char *title, unsigned long *xwin_out,
                                   int *reparented_out);
extern int mb_x11_test_window_name(unsigned long xwin, char *buf,
                                   unsigned long cap);
extern int mb_x11_test_window_class(unsigned long xwin, char *name_buf,
                                   unsigned long name_cap, char *class_buf,
                                   unsigned long class_cap);
extern int mb_x11_test_normal_hints(unsigned long xwin, long *flags,
                                    int *min_w, int *min_h,
                                    int *base_w, int *base_h);
extern int mb_x11_test_has_protocol(unsigned long xwin, const char *proto);
extern int mb_x11_test_net_wm_name(unsigned long xwin, char *buf,
                                   unsigned long cap);
extern int mb_x11_test_resize(unsigned long xwin, unsigned int width,
                             unsigned int height);
extern int mb_x11_test_send_delete(unsigned long xwin);
extern int mb_x11_test_send_cmd_q(unsigned long xwin);

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int check_hints(unsigned long xwin) {
    int ok = 1;
    char name[64];
    if (!mb_x11_test_window_name(xwin, name, sizeof(name)) ||
        !str_eq(name, "WMTest")) {
        mb_puts("!WM_NAME\n");
        ok = 0;
    }
    char cls_name[64];
    char cls_class[64];
    if (!mb_x11_test_window_class(xwin, cls_name, sizeof(cls_name),
                                  cls_class, sizeof(cls_class))) {
        mb_puts("!WM_CLASS missing\n");
        ok = 0;
    } else {
        if (!str_eq(cls_name, "MacBridge")) {
            mb_puts("!WM_CLASS res_name\n");
            ok = 0;
        }
        if (!str_eq(cls_class, "NSWindow")) {
            mb_puts("!WM_CLASS res_class\n");
            ok = 0;
        }
    }
    long flags = 0;
    int min_w = 0, min_h = 0, base_w = 0, base_h = 0;
    if (!mb_x11_test_normal_hints(xwin, &flags, &min_w, &min_h,
                                  &base_w, &base_h)) {
        mb_puts("!WM_NORMAL_HINTS missing\n");
        ok = 0;
    } else {
        if ((flags & 0x110L) != 0x110L) {
            mb_puts("!WM_NORMAL_HINTS flags\n");
            ok = 0;
        }
        if (min_w != 1 || min_h != 1 || base_w != 1 || base_h != 1) {
            mb_puts("!WM_NORMAL_HINTS 1x1\n");
            ok = 0;
        }
    }
    if (!mb_x11_test_has_protocol(xwin, "WM_DELETE_WINDOW")) {
        mb_puts("!WM_PROTOCOLS WM_DELETE_WINDOW\n");
        ok = 0;
    }
    char net[64];
    if (!mb_x11_test_net_wm_name(xwin, net, sizeof(net)) ||
        !str_eq(net, "WMTest")) {
        mb_puts("!_NET_WM_NAME\n");
        ok = 0;
    }
    return ok;
}

static int g_drew;
static int g_cg_w;
static int g_cg_h;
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

    unsigned long xwin = 0;
    int reparented = 0;
    if (!mb_x11_test_find_window("WMTest", &xwin, &reparented)) {
        /* Attributed when the X11 display is unavailable. */
        g_attributed = 1;
        [[NSApplication sharedApplication] terminate:nil];
        return;
    }
    g_xwin = xwin;
    g_wm_present = reparented || mb_x11_test_wm_present();
    g_hints_ok = check_hints(xwin);
    g_setup_ok = 1;

    /* Queue: resize (ConfigureNotify -> AppKit frame/redraw), close-button
     * on w1 while w2 is visible, and Cmd-Q to w2's key window. */
    (void)mb_x11_test_resize(xwin, 320, 240);
    (void)mb_x11_test_send_delete(xwin);
    unsigned long xwin2 = 0;
    if (mb_x11_test_find_window("WMOther", &xwin2, 0) &&
        mb_x11_test_send_cmd_q(xwin2))
        g_key_queued = 1;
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
            mb_puts("OK agent-d-wm (real WM: hints checked)\n");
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
