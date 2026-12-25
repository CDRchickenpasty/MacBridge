/*
 * SampleApp.m — Wave 4 two-window AppKit sample app (agent D).
 *
 * Exercises in one app: two windows, an in-app NSMenu with action dispatch,
 * an NSButton target/action, an editable NSTextField delegate callback, an
 * NSAlert modal, an NSTimer, a dispatch main-queue block, a CFRunLoop
 * source, an X11 resize redraw, and the Cmd-Q / close-button termination
 * paths.  The termination path is selected by MBSampleExitMode in the
 * bundle Info.plist ("close" for the close-button variant, otherwise
 * Cmd-Q), because guest code avoids dereferencing host getenv pointers.
 *
 * Output is deterministic: synchronous interactions happen in
 * -applicationDidFinishLaunching:; asynchronous callbacks only update
 * counters; a finish timer checks them and requests the termination event;
 * -applicationWillTerminate: prints the summary and OK/FAIL.
 */
#import "AppKit.h"
#include "../../../src/mb_cf.h"
#include "../arm64_test.h"

extern unsigned long dispatch_get_main_queue(void);
extern unsigned long dispatch_async_f(unsigned long q, unsigned long ctx,
                                      unsigned long fn);
extern int mb_cf_runloop_test_source_arm(void);
extern int mb_cf_runloop_test_source_fires(void);
extern int mb_x11_test_find_window(const char *title, unsigned long *xwin_out,
                                   int *reparented_out);
extern int mb_x11_test_resize(unsigned long xwin, unsigned int width,
                              unsigned int height);
extern int mb_x11_test_send_cmd_q(unsigned long xwin);
extern int mb_x11_test_send_delete(unsigned long xwin);

static int g_menu_actions;
static int g_button_actions;
static int g_field_changes;
static int g_alert_result;
static int g_dispatch_ran;
static int g_timer_fired;
static int g_draws;
static int g_draws_before_resize;
static int g_resize_redraw_ok;
static int g_precheck_failures;
static int g_failed;
static int g_mode_close;
static int g_will_finish;
static int g_did_finish;
static int g_will_terminate;
static unsigned long g_xwin1;
static unsigned long g_xwin2;
static NSWindow *g_w1;
static NSWindow *g_w2;
static NSButton *g_button;
static NSTextField *g_field;
static NSMenu *g_menu;
static NSTimer *g_timer;
static NSTimer *g_finish_timer;
static NSApplication *g_app;

static int sample_streq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int sample_exit_mode_is_close(void) {
    CFBundleRef bundle = CFBundleGetMainBundle();
    if (!bundle) return 0;
    CFStringRef key = CFStringCreateWithCString(NULL, "MBSampleExitMode",
                                                 kCFStringEncodingUTF8);
    if (!key) return 0;
    CFStringRef val = CFBundleGetValueForInfoDictionaryKey(bundle, key);
    CFRelease(key);
    char buf[32];
    if (!val || CFGetTypeID(val) != CFStringGetTypeID() ||
        !CFStringGetCString(val, buf, (CFIndex)sizeof(buf),
                            kCFStringEncodingUTF8))
        return 0;
    return sample_streq(buf, "close");
}

static void put_flag(const char *label, int value) {
    mb_puts(label);
    mb_puts(value ? "1" : "0");
}

@interface SampleView : NSView
@end

@implementation SampleView
- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    g_draws++;
}
@end

static void sample_dispatch_job(void *ctx) {
    (void)ctx;
    g_dispatch_ran++;
}

@interface SampleDelegate : NSObject <NSApplicationDelegate,
                                     NSTextFieldDelegate>
- (void)menuChosen:(id)sender;
- (void)buttonClicked:(id)sender;
- (void)sampleTimerFired:(NSTimer *)timer;
- (void)sampleFinishTimer:(NSTimer *)timer;
@end

@implementation SampleDelegate

- (void)menuChosen:(id)sender {
    (void)sender;
    g_menu_actions++;
}

- (void)buttonClicked:(id)sender {
    (void)sender;
    g_button_actions++;
}

- (void)controlTextDidChange:(NSNotification *)notification {
    (void)notification;
    g_field_changes++;
}

- (void)sampleTimerFired:(NSTimer *)timer {
    (void)timer;
    g_timer_fired++;
}

- (void)sampleFinishTimer:(NSTimer *)timer {
    (void)timer;
    int source_fires = mb_cf_runloop_test_source_fires();
    g_resize_redraw_ok = (g_draws > g_draws_before_resize) ? 1 : 0;
    if (g_menu_actions != 1) { mb_puts("!menu\n"); g_precheck_failures++; }
    if (g_button_actions != 1) { mb_puts("!button\n"); g_precheck_failures++; }
    if (g_field_changes != 1) { mb_puts("!field\n"); g_precheck_failures++; }
    if (g_alert_result != 1) { mb_puts("!alert\n"); g_precheck_failures++; }
    if (g_dispatch_ran != 1) { mb_puts("!dispatch\n"); g_precheck_failures++; }
    if (g_timer_fired != 1) { mb_puts("!timer\n"); g_precheck_failures++; }
    if (source_fires != 1) { mb_puts("!source\n"); g_precheck_failures++; }
    if (!g_resize_redraw_ok) { mb_puts("!resize\n"); g_precheck_failures++; }
    mb_puts("sample async ");
    put_flag("menu=", g_menu_actions == 1);
    mb_puts(" ");
    put_flag("button=", g_button_actions == 1);
    mb_puts(" ");
    put_flag("field=", g_field_changes == 1);
    mb_puts(" ");
    put_flag("alert=", g_alert_result == 1);
    mb_puts(" ");
    put_flag("dispatch=", g_dispatch_ran == 1);
    mb_puts(" ");
    put_flag("timer=", g_timer_fired == 1);
    mb_puts(" ");
    put_flag("source=", source_fires == 1);
    mb_puts(" ");
    put_flag("resize=", g_resize_redraw_ok);
    mb_puts("\n");
    if (g_mode_close) {
        int ok1 = g_xwin1 && mb_x11_test_send_delete(g_xwin1);
        int ok2 = g_xwin2 && mb_x11_test_send_delete(g_xwin2);
        if (!ok1 || !ok2) {
            mb_puts("!send_delete\n");
            g_precheck_failures++;
            if (g_app) [g_app terminate:nil];
        }
    } else {
        if (!g_xwin2 || !mb_x11_test_send_cmd_q(g_xwin2)) {
            mb_puts("!send_cmd_q\n");
            g_precheck_failures++;
            if (g_app) [g_app terminate:nil];
        }
    }
}

- (void)applicationWillFinishLaunching:(NSNotification *)notification {
    (void)notification;
    g_will_finish = 1;
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    g_did_finish = 1;
    g_app = [NSApplication sharedApplication];
    g_mode_close = sample_exit_mode_is_close();

    g_w1 = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(60, 60, 360, 220)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable |
                             NSWindowStyleMaskResizable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    g_w2 = [[NSWindow alloc]
        initWithContentRect:NSMakeRect(440, 80, 240, 160)
                  styleMask:(NSWindowStyleMaskTitled |
                             NSWindowStyleMaskClosable)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    if (!g_w1 || !g_w2) {
        mb_puts("!windows\n");
        g_precheck_failures++;
        if (g_app) [g_app terminate:nil];
        return;
    }
    [g_w1 setTitle:@"SampleMain"];
    [g_w2 setTitle:@"SampleOther"];

    SampleView *view = [[SampleView alloc]
        initWithFrame:NSMakeRect(0, 0, 360, 220)];
    if (view) [g_w1 setContentView:view];
    NSView *w2content = [g_w2 contentView];
    if (w2content) {
        NSTextField *label = [[NSTextField alloc]
            initWithFrame:NSMakeRect(16, 16, 200, 24)];
        if (label) {
            [label setStringValue:@"Sample Other"];
            [w2content addSubview:label];
        }
    }

    g_menu = [[NSMenu alloc] initWithTitle:@"SampleMenu"];
    if (g_menu) {
        NSMenuItem *item = [g_menu addItemWithTitle:@"Choose"
                                             action:@selector(menuChosen:)
                                      keyEquivalent:@"m"];
        if (item) [item setTarget:self];
        if ([g_menu numberOfItems] == 1)
            [g_menu performActionForItemAtIndex:0];
    }

    g_button = [NSButton buttonWithTitle:@"Click"
                                   target:self
                                   action:@selector(buttonClicked:)];
    if (g_button) {
        [g_button setFrame:NSMakeRect(16, 60, 120, 28)];
        NSView *cv = [g_w1 contentView];
        if (cv) [cv addSubview:g_button];
        [g_button performClick:nil];
    }

    g_field = [[NSTextField alloc]
        initWithFrame:NSMakeRect(16, 110, 200, 24)];
    if (g_field) {
        [g_field setEditable:YES];
        [g_field setDelegate:self];
        [g_field setStringValue:@"Sample edit"];
        NSView *cv = [g_w1 contentView];
        if (cv) [cv addSubview:g_field];
    }

    [g_w1 makeKeyAndOrderFront:nil];
    [g_w2 makeKeyAndOrderFront:nil];

    NSAlert *alert = [[NSAlert alloc] init];
    if (alert) {
        [alert setMessageText:@"Sample Alert"];
        [alert setInformativeText:@"Sample informative text"];
        [alert addButtonWithTitle:@"OK"];
        g_alert_result = (int)[alert runModal];
    }

    mb_puts("sample sync ");
    put_flag("menu=", g_menu_actions == 1);
    mb_puts(" ");
    put_flag("button=", g_button_actions == 1);
    mb_puts(" ");
    put_flag("field=", g_field_changes == 1);
    mb_puts(" ");
    put_flag("alert=", g_alert_result == 1);
    mb_puts("\n");

    int rep1 = 0;
    if (!mb_x11_test_find_window("SampleMain", &g_xwin1, &rep1)) {
        mb_puts("!find_main\n");
        g_precheck_failures++;
    }
    if (!mb_x11_test_find_window("SampleOther", &g_xwin2, &rep1)) {
        mb_puts("!find_other\n");
        g_precheck_failures++;
    }
    g_draws_before_resize = g_draws;
    if (!g_xwin1 || !mb_x11_test_resize(g_xwin1, 300, 180)) {
        mb_puts("!resize_send\n");
        g_precheck_failures++;
    }

    unsigned long q = dispatch_get_main_queue();
    if (!q) {
        mb_puts("!queue\n");
        g_precheck_failures++;
    } else {
        (void)dispatch_async_f(q, 0,
            (unsigned long)(uintptr_t)&sample_dispatch_job);
    }
    if (!mb_cf_runloop_test_source_arm()) {
        mb_puts("!source_arm\n");
        g_precheck_failures++;
    }
    g_timer = [NSTimer scheduledTimerWithTimeInterval:0.05
                                               target:self
                                             selector:@selector(sampleTimerFired:)
                                             userInfo:nil
                                              repeats:NO];
    if (!g_timer) {
        mb_puts("!timer_create\n");
        g_precheck_failures++;
    }
    g_finish_timer = [NSTimer scheduledTimerWithTimeInterval:0.25
                                                      target:self
                                                    selector:@selector(sampleFinishTimer:)
                                                    userInfo:nil
                                                     repeats:NO];
    if (!g_finish_timer) {
        mb_puts("!finish_timer_create\n");
        g_precheck_failures++;
        if (g_app) [g_app terminate:nil];
    }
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
    g_will_terminate = 1;
    int source_fires = mb_cf_runloop_test_source_fires();
    int ok = g_will_finish && g_did_finish && g_will_terminate &&
             g_menu_actions == 1 && g_button_actions == 1 &&
             g_field_changes == 1 && g_alert_result == 1 &&
             g_dispatch_ran == 1 && g_timer_fired == 1 &&
             source_fires == 1 && g_resize_redraw_ok &&
             g_precheck_failures == 0;
    mb_puts("sample terminate mode=");
    mb_puts(g_mode_close ? "close" : "cmd-q");
    mb_puts("\n");
    if (!ok) {
        g_failed = 1;
        mb_puts("FAIL agent-d-sample\n");
        if (g_app) [g_app stop:nil];
        return;
    }
    mb_puts("sample summary windows=2 menu=1 button=1 field=1 alert=1 "
            "dispatch=1 timer=1 source=1 resize=1 mode=");
    mb_puts(g_mode_close ? "close" : "cmd-q");
    mb_puts("\n");
    mb_puts("OK agent-d-sample\n");
}

@end

int main(int argc, const char **argv) {
    int rc = NSApplicationMain(argc, argv);
    if (rc != 0) return rc;
    return g_failed ? 1 : 0;
}
