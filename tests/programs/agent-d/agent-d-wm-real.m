/*
 * agent-d-wm-real.m — Wave 4 real window-manager test (agent D).
 *
 * Run under Xvfb + openbox (or another EWMH WM). Waits for the client window
 * to be reparented/decorated by the WM, checks title/class/normal-hints/
 * WM_DELETE_WINDOW properties through the host Xlib test hooks, resizes the
 * window and verifies ConfigureNotify redraw at the new CG size, closes one
 * window through WM_DELETE_WINDOW (non-last), then terminates via the X11
 * Q keycode (Apple keycode 12 + Command) through the responder chain.
 *
 * argv[1] == "hold" keeps the mapped window alive for ~1s after reparenting
 * so the test runner can capture xprop/xwininfo evidence for it.
 */
#import "AppKit.h"
#include "../../../src/mb_cg.h"
#include "../arm64_test.h"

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

static int g_hold_mode;
static int g_failed;
static int g_will_finish;
static int g_did_finish;
static int g_reparented;
static int g_hints_ok;
static int g_resize_ok;
static int g_close_ok;
static int g_key_queued;
static int g_draws;
static int g_draws_before_resize;
static int g_cg_w;
static int g_cg_h;
static int g_poll_count;
static int g_phase;
static unsigned long g_xwin1;
static unsigned long g_xwin2;
static NSWindow *g_w1;
static NSWindow *g_w2;
static NSApplication *g_app;
static NSTimer *g_poll;
static NSTimer *g_hold;
static NSTimer *g_wait;
static int g_wait_ticks;

static int wm_streq(const char *a, const char *b) {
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
        !wm_streq(name, "WMReal")) {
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
        if (!wm_streq(cls_name, "MacBridge")) {
            mb_puts("!WM_CLASS res_name\n");
            ok = 0;
        }
        if (!wm_streq(cls_class, "NSWindow")) {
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
        !wm_streq(net, "WMReal")) {
        mb_puts("!_NET_WM_NAME\n");
        ok = 0;
    }
    return ok;
}

@interface DWmRealView : NSView
@end
@implementation DWmRealView
- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    g_draws++;
    CGContextRef ctx = (CGContextRef)mb_appkit_current_cg_context();
    if (ctx) {
        g_cg_w = (int)CGContextGetWidth(ctx);
        g_cg_h = (int)CGContextGetHeight(ctx);
    }
}
@end

@interface DWmRealDelegate : NSObject <NSApplicationDelegate>
- (void)pollWm:(NSTimer *)timer;
- (void)beginChecks;
- (void)failWith:(const char *)tag;
- (void)holdDone:(NSTimer *)timer;
- (void)pollResize:(NSTimer *)timer;
- (void)beginDelete;
- (void)pollDelete:(NSTimer *)timer;
@end

@implementation DWmRealDelegate

- (void)failWith:(const char *)tag {
    if (g_failed) return;
    g_failed = 1;
    if (tag && tag[0]) {
        mb_puts("!");
        mb_puts(tag);
        mb_puts("\n");
    }
    if (g_poll) { [g_poll invalidate]; g_poll = nil; }
    if (g_hold) { [g_hold invalidate]; g_hold = nil; }
    if (g_wait) { [g_wait invalidate]; g_wait = nil; }
    if (g_app) [g_app terminate:nil];
}

- (void)applicationWillFinishLaunching:(NSNotification *)notification {
    (void)notification;
    g_will_finish = 1;
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    g_did_finish = 1;
    g_app = [NSApplication sharedApplication];
    g_w1 = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(60, 60, 320, 220)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable |
                             NSWindowStyleMaskResizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    g_w2 = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(420, 80, 200, 140)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    if (!g_w1 || !g_w2) {
        [self failWith:"windows"];
        return;
    }
    [g_w1 setTitle:@"WMReal"];
    [g_w2 setTitle:@"WMRealOther"];
    DWmRealView *view = [[DWmRealView alloc]
        initWithFrame:NSMakeRect(0, 0, 320, 220)];
    if (view) [g_w1 setContentView:view];
    [g_w1 makeKeyAndOrderFront:nil];
    [g_w2 makeKeyAndOrderFront:nil];
    g_poll_count = 0;
    g_poll = [NSTimer scheduledTimerWithTimeInterval:0.03
                                              target:self
                                            selector:@selector(pollWm:)
                                            userInfo:nil
                                             repeats:YES];
    if (!g_poll) [self failWith:"poll_timer"];
}

- (void)pollWm:(NSTimer *)timer {
    (void)timer;
    if (g_failed) return;
    g_poll_count++;
    if (g_poll_count > 120) {
        [self failWith:"wm_reparent_timeout"];
        return;
    }
    unsigned long xwin = 0;
    int reparented = 0;
    if (!mb_x11_test_find_window("WMReal", &xwin, &reparented)) return;
    if (!reparented && mb_x11_test_wm_present()) return;
    g_xwin1 = xwin;
    g_reparented = reparented;
    if (g_poll) { [g_poll invalidate]; g_poll = nil; }
    g_hints_ok = check_hints(g_xwin1);
    if (!g_hints_ok) {
        [self failWith:"hints"];
        return;
    }
    if (g_hold_mode) {
        g_hold = [NSTimer scheduledTimerWithTimeInterval:1.0
                                                  target:self
                                                selector:@selector(holdDone:)
                                                userInfo:nil
                                                 repeats:NO];
        if (!g_hold) [self failWith:"hold_timer"];
        return;
    }
    [self beginChecks];
}

- (void)holdDone:(NSTimer *)timer {
    (void)timer;
    g_hold = nil;
    [self beginChecks];
}

- (void)beginChecks {
    if (g_failed) return;
    int rep = 0;
    if (!mb_x11_test_find_window("WMRealOther", &g_xwin2, &rep) ||
        !g_xwin2) {
        [self failWith:"find_other"];
        return;
    }
    g_draws_before_resize = g_draws;
    g_phase = 1;
    g_wait_ticks = 0;
    if (!mb_x11_test_resize(g_xwin1, 300, 200)) {
        [self failWith:"resize_send"];
        return;
    }
    g_wait = [NSTimer scheduledTimerWithTimeInterval:0.03
                                              target:self
                                            selector:@selector(pollResize:)
                                            userInfo:nil
                                             repeats:YES];
    if (!g_wait) [self failWith:"resize_timer"];
}

- (void)pollResize:(NSTimer *)timer {
    (void)timer;
    if (g_failed) return;
    g_wait_ticks++;
    if (g_draws > g_draws_before_resize && g_cg_w == 300 && g_cg_h == 200) {
        g_resize_ok = 1;
        if (g_wait) { [g_wait invalidate]; g_wait = nil; }
        [self beginDelete];
        return;
    }
    if (g_wait_ticks > 80) [self failWith:"resize_timeout"];
}

- (void)beginDelete {
    if (g_failed) return;
    g_phase = 2;
    g_wait_ticks = 0;
    if (!mb_x11_test_send_delete(g_xwin1)) {
        [self failWith:"delete_send"];
        return;
    }
    g_wait = [NSTimer scheduledTimerWithTimeInterval:0.03
                                              target:self
                                            selector:@selector(pollDelete:)
                                            userInfo:nil
                                             repeats:YES];
    if (!g_wait) [self failWith:"delete_timer"];
}

- (void)pollDelete:(NSTimer *)timer {
    (void)timer;
    if (g_failed) return;
    g_wait_ticks++;
    int w1_visible = g_w1 ? [g_w1 isVisible] : 1;
    int w2_visible = g_w2 ? [g_w2 isVisible] : 0;
    if (!w1_visible && w2_visible) {
        g_close_ok = 1;
        if (g_wait) { [g_wait invalidate]; g_wait = nil; }
        if (!mb_x11_test_send_cmd_q(g_xwin2)) {
            [self failWith:"cmd_q_send"];
            return;
        }
        g_key_queued = 1;
        return;
    }
    if (g_wait_ticks > 80) [self failWith:"delete_timeout"];
}

- (NSApplicationTerminateReply)applicationShouldTerminate:
    (NSApplication *)sender {
    (void)sender;
    return NSTerminateNow;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:
    (NSApplication *)sender {
    (void)sender;
    return YES;
}

- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification;
    int ok = !g_failed && g_will_finish && g_did_finish && g_reparented &&
             g_hints_ok && g_resize_ok && g_close_ok && g_key_queued;
    if (!ok) {
        mb_puts("FAIL agent-d-wm-real\n");
        mb_fail("agent-d-wm-real", 1);
    }
    mb_puts("OK agent-d-wm-real (reparented=1 hints=ok "
            "resize=300x200 close=wm-delete cmd-q)\n");
}

@end

int main(int argc, char **argv) {
    if (argc > 1 && argv[1] && wm_streq(argv[1], "hold"))
        g_hold_mode = 1;
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        if (!app) mb_fail("agent-d-wm-real", 2);
        DWmRealDelegate *del = [[DWmRealDelegate alloc] init];
        if (!del) mb_fail("agent-d-wm-real", 3);
        [app setDelegate:del];
        [app run];
    }
    return 0;
}
