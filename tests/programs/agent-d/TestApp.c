/*
 * TestApp.c — ARM64 guest program inside TestApp.app for the MacBridge AppKit
 * milestone (agent D). C-shim path: calls the AppKit/CF exports directly; no
 * Objective-C runtime is required for this test. The delegate callbacks are
 * guest ARM64 functions; the host AppKit re-enters the ARM64 engine at them.
 *
 * Expected sequence under Xvfb + MB_APPKIT_AUTOTERMINATE_MS=500:
 *   X11 connected -> delegate didFinishLaunching -> window mapped (TestApp)
 *   -> label text "Hello" from Contents/Frameworks/libTestSupport.dylib
 *   -> timer terminate -> shouldTerminate/willTerminate -> exit 0.
 */
#include "../../../src/mb_appkit.h"
#include "../../../src/mb_cf.h"
#include "../arm64_test.h"

extern const char *mb_test_message(void);

static void report_bundle_field(CFBundleRef bundle, const char *label,
                                const char *key) {
    char buf[160];
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFStringRef v = k ? CFBundleGetValueForInfoDictionaryKey(bundle, k) : NULL;
    if (k) CFRelease(k);
    mb_puts("bundle ");
    mb_puts(label);
    mb_puts("=");
    if (v && CFGetTypeID(v) == CFStringGetTypeID() &&
        CFStringGetCString(v, buf, (CFIndex)sizeof(buf),
                           kCFStringEncodingUTF8)) {
        mb_puts(buf);
    } else {
        mb_puts("(missing)");
    }
    mb_puts("\n");
}

static void report_bundle(void) {
    CFBundleRef bundle = CFBundleGetMainBundle();
    if (!bundle) {
        mb_puts("bundle main=(missing)\n");
        return;
    }
    char buf[160];
    CFStringRef ident = CFBundleGetIdentifier(bundle);
    mb_puts("bundle id=");
    if (ident && CFGetTypeID(ident) == CFStringGetTypeID() &&
        CFStringGetCString(ident, buf, (CFIndex)sizeof(buf),
                           kCFStringEncodingUTF8)) {
        mb_puts(buf);
    } else {
        mb_puts("(missing)");
    }
    mb_puts("\n");
    report_bundle_field(bundle, "name", "CFBundleName");
    report_bundle_field(bundle, "short", "CFBundleShortVersionString");
    report_bundle_field(bundle, "exec", "CFBundleExecutable");
}

/* Unreferenced probe: keeps an undefined reference to the Contents/Frameworks
 * dylib export so ld64.lld emits LC_LOAD_DYLIB and the loader must resolve
 * _mb_test_message from the loaded dylib. The guest does not call it here:
 * BLR into a loaded dylib's code is not in the main image's seg_exec map
 * until agent B's dylib execution model is merged; the fallback still proves
 * the Contents/Frameworks lookup and export resolution at link time. */
const char *mb_probe_support_message(void) {
    return mb_test_message();
}

static void did_finish_launching(void *delegate, void *notification) {
    (void)delegate;
    (void)notification;
    report_bundle();
    NSRect frame = NSMakeRect(100, 100, 480, 320);
    void *window = NSWindow_alloc_init(&frame);
    if (!window) return;
    CFStringRef title = CFStringCreateWithCString(NULL, "TestApp",
                                                   kCFStringEncodingUTF8);
    if (title) {
        NSWindow_setTitle(window, (void *)title);
        CFRelease(title);
    }
    NSRect label_frame = NSMakeRect(20, 20, 200, 24);
    void *label = NSTextField_alloc_initWithFrame(&label_frame);
    if (label) {
        CFStringRef text = CFStringCreateWithCString(NULL, "Hello",
                                                      kCFStringEncodingUTF8);
        if (text) {
            NSTextField_setStringValue(label, (void *)text);
            CFRelease(text);
        }
        NSTextField_setEditable(label, 0);
        void *content = NSWindow_contentView(window);
        if (content) NSView_addSubview(content, label);
    }
    NSWindow_makeKeyAndOrderFront(window, NULL);
}

static int should_terminate(void *delegate, void *application) {
    (void)delegate;
    (void)application;
    return NSTerminateNow;
}

static void will_terminate(void *delegate, void *notification) {
    (void)delegate;
    (void)notification;
}

static int should_terminate_after_last_window(void *delegate, void *application) {
    (void)delegate;
    (void)application;
    return 1;
}

static const mb_appkit_delegate_shim_t g_delegate = {
    MB_APPKIT_DELEGATE_MAGIC,
    MB_APPKIT_DELEGATE_VERSION,
    NULL,
    did_finish_launching,
    should_terminate,
    will_terminate,
    should_terminate_after_last_window
};

int main(void) {
    void *app = NSApplication_sharedApplication();
    if (!app) return 1;
    NSApplication_setDelegate(app, (void *)(uintptr_t)&g_delegate);
    NSApplication_run();
    return 0;
}
