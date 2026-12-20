/*
 * ns_application.c — NSApplication, the CFRunLoop event loop wiring, the
 * X11 fd source, delegate dispatch (C-shim guest re-entry or ObjC bridge),
 * termination path and NSApplicationMain for MacBridge (agent D, T6/T9).
 *
 * C-shim delegate re-entry: AppKit runs in mb-loader while the guest runs in
 * the ARM64 engine. A C-shim delegate lives in guest memory, so its callback
 * addresses are guest ARM64 code. mb_appkit_call_guest() re-enters mb_a64_run
 * with a copy of the current image whose entry is the callback and whose
 * thread state is x0=delegate, x1=argument, LR=the exit sentinel. The ARM64
 * engine returns the low byte of x0 as the exit code, which is the callback's
 * integer result. The inner mb_a64_run installs a new guest stack, so the
 * outer guest must exit when NSApplication_run returns (the guest cannot
 * resume on its old stack after g_stack_lo/hi moved); NSApplication_run
 * therefore requests guest exit 0 at the end. No src/arm64.c change is needed.
 * With the ObjC bridge installed, delegate callbacks use objc_msgSend instead.
 */
#define _GNU_SOURCE
#include "ns_appkit_internal.h"
#include "x11_backend.h"

#include "../shims.h"
#include "../arm64.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *NSApp;

static struct mb_nsapplication *g_app;
static void *g_link_ctx;

void mb_appkit_set_link_ctx(void *link_ctx) {
    g_link_ctx = link_ctx;
}

struct mb_nsapplication *mb_appkit_app_internal(void) {
    if (g_app) return g_app;
    struct mb_nsapplication *a =
        (struct mb_nsapplication *)calloc(1, sizeof(*a));
    if (!a) { mb_cf_set_error("out of memory"); return NULL; }
    a->head.magic = MB_NS_MAGIC;
    a->head.kind = MB_NS_KIND_APPLICATION;
    g_app = a;
    NSApp = a;
    return a;
}

static struct mb_nsapplication *app_of(void *application) {
    struct mb_nsapplication *a = (struct mb_nsapplication *)application;
    if (!a || a->head.magic != MB_NS_MAGIC || a->head.kind != MB_NS_KIND_APPLICATION)
        return mb_appkit_app_internal();
    return a;
}

void *NSApplication_sharedApplication(void) {
    return mb_appkit_app_internal();
}

void NSApplication_setDelegate(void *application, void *delegate) {
    struct mb_nsapplication *a = app_of(application);
    if (!a) return;
    a->delegate = delegate;
}

void *NSApplication_delegate(void *application) {
    struct mb_nsapplication *a = app_of(application);
    return a ? a->delegate : NULL;
}

void mb_appkit_app_add_window(struct mb_nswindow *w) {
    struct mb_nsapplication *a = mb_appkit_app_internal();
    if (!a || !w) return;
    for (size_t i = 0; i < a->nwindows; i++)
        if (a->windows[i] == w) return;
    if (a->nwindows == a->window_cap) {
        size_t ncap = a->window_cap ? a->window_cap * 2 : 4;
        struct mb_nswindow **n = (struct mb_nswindow **)realloc(
            a->windows, ncap * sizeof(struct mb_nswindow *));
        if (!n) { mb_cf_set_error("out of memory"); return; }
        a->windows = n;
        a->window_cap = ncap;
    }
    a->windows[a->nwindows++] = w;
}

int mb_appkit_app_window_count(void) {
    return g_app ? (int)g_app->nwindows : 0;
}

struct mb_nswindow *mb_appkit_app_window_at(size_t i) {
    if (!g_app || i >= g_app->nwindows) return NULL;
    return g_app->windows[i];
}

void mb_appkit_set_key_window(struct mb_nswindow *w) {
    if (!g_app) return;
    g_app->key_window = w;
}

struct mb_nswindow *mb_appkit_app_key_window(void) {
    return g_app ? g_app->key_window : NULL;
}

struct mb_nswindow *mb_appkit_window_match_xwin(unsigned long xwin) {
    if (!g_app) return NULL;
    for (size_t i = 0; i < g_app->nwindows; i++) {
        struct mb_nswindow *w = g_app->windows[i];
        if (w && w->has_xwindow && w->xwin == xwin) return w;
    }
    return NULL;
}

/* ---------------------------------------------------------------- delegate */

/* MB-STUB: agent-c objc_msgSend */
/* C-shim guest re-entry fallback: used while no ObjC bridge is installed.
 * When the bridge is present, call_delegate_void/int above dispatch delegate
 * callbacks through agent C's objc_msgSend instead. */
static const mb_appkit_delegate_shim_t *delegate_shim(struct mb_nsapplication *a) {
    const mb_appkit_objc_bridge_t *b = mb_appkit_get_objc_bridge();
    if (b && b->abi_version == MB_APPKIT_OBJC_BRIDGE_ABI) return NULL;
    if (!a || !a->delegate) return NULL;
    const mb_appkit_delegate_shim_t *d =
        (const mb_appkit_delegate_shim_t *)a->delegate;
    if (d->magic != MB_APPKIT_DELEGATE_MAGIC ||
        d->version != MB_APPKIT_DELEGATE_VERSION)
        return NULL;
    return d;
}

/* Run a guest ARM64 function pointer with x0/x1 and capture x0's low byte.
 * Returns 1 when executed, 0 when no link context/function is available. */
static int call_guest(uint64_t fn, uint64_t x0, uint64_t x1, uint64_t *ret) {
    if (!fn || !g_link_ctx) return 0;
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)g_link_ctx;
    if (!ctx->img) return 0;
    mb_image_t fake = *ctx->img;
    fake.entry_kind = MB_ENTRY_UNIXTHREAD;
    fake.entry = fn;
    memset(&fake.thread, 0, sizeof(fake.thread));
    fake.thread.x[0] = x0;
    fake.thread.x[1] = x1;
    fake.thread.x[30] = MB_SHIM_RETURN_PC;
    fake.thread.pc = fn;
    fake.thread.sp = 0;
    fake.thread.cpsr = 0;
    mb_link_ctx_t fctx = *ctx;
    fctx.img = &fake;
    int exit_code = 0;
    char err[256] = {0};
    int rc = mb_a64_run(&fctx, 0, NULL, NULL, 0, &exit_code, err, sizeof(err));
    if (rc != MB_OK) {
        mb_appkit_trace("guest callback 0x%llx failed: %s",
                        (unsigned long long)fn, err[0] ? err : "engine error");
        return 0;
    }
    if (ret) *ret = (uint64_t)(unsigned char)exit_code;
    if (mb_guest_exit_requested) CFRunLoopStop(CFRunLoopGetCurrent());
    return 1;
}

static void *delegate_fn(const mb_appkit_delegate_shim_t *d, const char *sel) {
    if (!d) return NULL;
    if (strcmp(sel, "applicationWillFinishLaunching:") == 0)
        return (void *)(uintptr_t)d->applicationWillFinishLaunching;
    if (strcmp(sel, "applicationDidFinishLaunching:") == 0)
        return (void *)(uintptr_t)d->applicationDidFinishLaunching;
    if (strcmp(sel, "applicationShouldTerminate:") == 0)
        return (void *)(uintptr_t)d->applicationShouldTerminate;
    if (strcmp(sel, "applicationWillTerminate:") == 0)
        return (void *)(uintptr_t)d->applicationWillTerminate;
    if (strcmp(sel, "applicationShouldTerminateAfterLastWindowClosed:") == 0)
        return (void *)(uintptr_t)d->applicationShouldTerminateAfterLastWindowClosed;
    return NULL;
}

static int bridge_usable(const mb_appkit_objc_bridge_t *b) {
    return b && b->abi_version == MB_APPKIT_OBJC_BRIDGE_ABI;
}

static int call_delegate_void(struct mb_nsapplication *a, const char *sel) {
    if (!a || !a->delegate) return 0;
    const mb_appkit_objc_bridge_t *b = mb_appkit_get_objc_bridge();
    if (bridge_usable(b)) {
        if (b->respondsToSelector && b->msgSend1 &&
            b->respondsToSelector(a->delegate, sel)) {
            b->msgSend1(a->delegate, sel, NULL);
            return 1;
        }
        return 0;
    }
    const mb_appkit_delegate_shim_t *d = delegate_shim(a);
    void *fn = delegate_fn(d, sel);
    if (!fn) return 0;
    return call_guest((uint64_t)(uintptr_t)fn,
                      (uint64_t)(uintptr_t)a->delegate, 0, NULL);
}

static int call_delegate_int(struct mb_nsapplication *a, const char *sel,
                             uint64_t arg, int *out) {
    if (!a || !a->delegate) return 0;
    const mb_appkit_objc_bridge_t *b = mb_appkit_get_objc_bridge();
    if (bridge_usable(b)) {
        if (b->respondsToSelector && b->msgSend1 &&
            b->respondsToSelector(a->delegate, sel)) {
            void *r = b->msgSend1(a->delegate, sel, (void *)(uintptr_t)arg);
            if (out) *out = (int)(intptr_t)r;
            return 1;
        }
        return 0;
    }
    const mb_appkit_delegate_shim_t *d = delegate_shim(a);
    void *fn = delegate_fn(d, sel);
    if (!fn) return 0;
    uint64_t ret = 0;
    if (!call_guest((uint64_t)(uintptr_t)fn,
                    (uint64_t)(uintptr_t)a->delegate, arg, &ret))
        return 0;
    if (out) *out = (int)(ret & 0xff);
    return 1;
}

static int delegate_should_terminate(struct mb_nsapplication *a) {
    int reply = NSTerminateNow;
    if (call_delegate_int(a, "applicationShouldTerminate:",
                          (uint64_t)(uintptr_t)a, &reply))
        return reply;
    return NSTerminateNow;
}

static int delegate_terminate_after_last_window(struct mb_nsapplication *a) {
    int reply = 1; /* milestone convention: close button terminates (T7) */
    if (call_delegate_int(a, "applicationShouldTerminateAfterLastWindowClosed:",
                          (uint64_t)(uintptr_t)a, &reply))
        return reply ? 1 : 0;
    return 1;
}

static void finish_terminate(struct mb_nsapplication *a, const char *source) {
    if (!a) return;
    if (!a->will_terminate_called) {
        a->will_terminate_called = 1;
        call_delegate_void(a, "applicationWillTerminate:");
    }
    for (size_t i = 0; i < a->nwindows; i++) {
        struct mb_nswindow *w = a->windows[i];
        if (w && w->visible)
            mb_appkit_window_close_internal(w, source ? source : "api");
    }
    CFRunLoopStop(CFRunLoopGetCurrent());
}

void mb_appkit_terminate_internal(void *application, void *sender,
                                  const char *source) {
    (void)sender;
    struct mb_nsapplication *a = app_of(application);
    if (!a) return;
    if (a->terminating) return;
    if (!a->running) {
        a->terminate_before_run = 1;
        mb_appkit_trace("terminate source=%s (before run)", source ? source : "api");
        return;
    }
    a->terminating = 1;
    mb_appkit_trace("terminate source=%s", source ? source : "api");
    int reply = delegate_should_terminate(a);
    if (reply == NSTerminateCancel) {
        a->terminating = 0;
        mb_appkit_trace("terminate cancelled source=%s", source ? source : "api");
        return;
    }
    if (reply == NSTerminateLater) {
        a->terminating = 0;
        a->waiting_reply = 1;
        mb_appkit_trace("terminate later source=%s", source ? source : "api");
        return;
    }
    finish_terminate(a, source);
}

void NSApplication_terminate(void *application, void *sender) {
    mb_appkit_terminate_internal(application, sender, "api");
}

void NSApplication_stop(void *application) {
    (void)application;
    CFRunLoopStop(CFRunLoopGetCurrent());
}

void NSApplication_replyToApplicationShouldTerminate(void *application,
                                                     int shouldTerminate) {
    struct mb_nsapplication *a = app_of(application);
    if (!a || !a->waiting_reply) return;
    a->waiting_reply = 0;
    if (shouldTerminate) {
        a->terminating = 1;
        finish_terminate(a, "reply");
    } else {
        mb_appkit_trace("terminate cancelled source=reply");
    }
}

void NSApplication_keyDown(void *application, void *event) {
    struct mb_nsapplication *a = app_of(application);
    struct mb_nsevent *ev = (struct mb_nsevent *)event;
    if (!a || !ev) return;
    if (ev->head.magic != MB_NS_MAGIC || ev->head.kind != MB_NS_KIND_EVENT) return;
    if (ev->type == NSEventTypeKeyDown &&
        ev->keycode == MB_KEYCODE_Q &&
        (ev->flags & NSEventModifierFlagCommand)) {
        mb_appkit_terminate_internal(a, event, "cmd-q");
    }
}

void mb_appkit_after_window_closed(struct mb_nswindow *w, const char *source) {
    (void)w;
    struct mb_nsapplication *a = g_app;
    if (!a || a->terminating || !a->running) return;
    for (size_t i = 0; i < a->nwindows; i++)
        if (a->windows[i] && a->windows[i]->visible) return;
    if (delegate_terminate_after_last_window(a))
        mb_appkit_terminate_internal(a, NULL, source ? source : "close-button");
}

/* ---------------------------------------------------------------- run loop */

static void x11_fd_cb(int fd, short revents, void *info) {
    (void)fd;
    (void)revents;
    (void)info;
    mb_x11_pump();
}

static void auto_term_cb(CFRunLoopTimerRef timer, void *info) {
    (void)timer;
    mb_appkit_terminate_internal(info, NULL, "timer");
}

void NSApplication_run(void) {
    struct mb_nsapplication *a = app_of(NULL);
    if (!a) return;
    if (a->running) return;
    a->running = 1;
    a->terminating = 0;
    a->waiting_reply = 0;
    a->will_terminate_called = 0;

    int have_x11 = mb_x11_init();
    if (!have_x11) {
        const char *req = getenv("MB_APPKIT_REQUIRE_X11");
        if (req && req[0] && req[0] != '0') {
            const char *disp = getenv("DISPLAY");
            mb_appkit_trace("X11 required but unavailable (DISPLAY=%s)",
                            disp ? disp : "");
            mb_guest_exit_requested = 1;
            mb_guest_exit_code = 126;
            a->running = 0;
            return;
        }
        mb_appkit_trace("running headless (X11 unavailable)");
    } else {
        int fd = mb_x11_fd();
        if (fd >= 0 &&
            mb_cf_runloop_add_fd(CFRunLoopGetCurrent(), fd, POLLIN,
                                 x11_fd_cb, a) == 0)
            a->x11_fd_registered = 1;
    }

    if (!a->terminate_before_run) {
        call_delegate_void(a, "applicationWillFinishLaunching:");
        call_delegate_void(a, "applicationDidFinishLaunching:");
        const char *msenv = getenv("MB_APPKIT_AUTOTERMINATE_MS");
        if (msenv && msenv[0]) {
            long ms = strtol(msenv, NULL, 10);
            if (ms > 0) {
                CFRunLoopTimerContext tctx;
                memset(&tctx, 0, sizeof(tctx));
                tctx.info = a;
                CFRunLoopTimerRef t = CFRunLoopTimerCreate(
                    NULL, CFAbsoluteTimeGetCurrent() + (double)ms / 1000.0,
                    0.0, 0, 0, auto_term_cb, &tctx);
                if (t) {
                    CFRunLoopAddTimer(CFRunLoopGetCurrent(), t,
                                      kCFRunLoopDefaultMode);
                    a->auto_timer = (void *)t;
                    a->auto_timer_registered = 1;
                } else {
                    mb_appkit_trace("auto-terminate timer creation failed");
                }
            }
        }
    }

    if (!a->terminate_before_run) {
        CFRunLoopRun();
    } else {
        a->terminating = 1;
        finish_terminate(a, "api");
    }

    if (a->auto_timer_registered && a->auto_timer) {
        CFRunLoopTimerInvalidate((CFRunLoopTimerRef)a->auto_timer);
        CFRelease((CFRunLoopTimerRef)a->auto_timer);
        a->auto_timer = NULL;
        a->auto_timer_registered = 0;
    }
    if (a->x11_fd_registered) {
        int fd = mb_x11_fd();
        if (fd >= 0) mb_cf_runloop_remove_fd(CFRunLoopGetCurrent(), fd);
        a->x11_fd_registered = 0;
    }
    if (mb_x11_is_open()) mb_x11_shutdown();
    a->running = 0;
    a->terminating = 1;
    if (!mb_guest_exit_requested) {
        mb_guest_exit_requested = 1;
        mb_guest_exit_code = 0;
    }
}

int NSApplicationMain(int argc, const char **argv) {
    (void)argc;
    (void)argv;
    CFBundleRef bundle = CFBundleGetMainBundle();
    if (bundle) {
        CFStringRef key = CFStringCreateWithCString(NULL, "NSPrincipalClass",
                                                     kCFStringEncodingUTF8);
        if (key) {
            CFStringRef pc = CFBundleGetValueForInfoDictionaryKey(bundle, key);
            CFRelease(key);
            if (pc && CFGetTypeID(pc) == CFStringGetTypeID()) {
                char name[128] = {0};
                if (CFStringGetCString(pc, name, (CFIndex)sizeof(name),
                                       kCFStringEncodingUTF8) &&
                    name[0] && strcmp(name, "NSApplication") != 0) {
                    /* MB-STUB: agent-c mb_foundation_* */
                    mb_appkit_trace("NSApplicationMain: principal class %s "
                                    "requires agent C class instantiation", name);
                    return 1;
                }
            }
        }
    }
    NSApplication_sharedApplication();
    NSApplication_run();
    return 0;
}
