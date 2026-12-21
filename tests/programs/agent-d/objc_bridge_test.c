/*
 * objc_bridge_test.c — host-side proof of the AppKit <-> ObjC bridge.
 *
 * Creates a real ObjC delegate class in agent C's runtime, allocates it with
 * the runtime's allocator, installs the bridge, runs NSApplication's delegate
 * callbacks through the bridge's objc_msgSend lookup, and round-trips a real
 * Foundation NSString through AppKit's NSWindow title path.
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include "../../../src/mb_appkit.h"
#include "../../../src/mb_objc.h"
#include "../../../src/appkit/ns_appkit_internal.h"
#include "../../../src/objc_internal.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static int did_finish;
static int should_terminate;
static int will_terminate;

#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); failures++; } \
} while (0)

static uint64_t b_did_finish(uint64_t self, uint64_t sel, uint64_t note,
                             uint64_t a3, uint64_t a4, uint64_t a5) {
    (void)self; (void)sel; (void)note; (void)a3; (void)a4; (void)a5;
    did_finish++;
    return 0;
}

static uint64_t b_should_terminate(uint64_t self, uint64_t sel, uint64_t app,
                                   uint64_t a3, uint64_t a4, uint64_t a5) {
    (void)self; (void)sel; (void)app; (void)a3; (void)a4; (void)a5;
    should_terminate++;
    return NSTerminateNow;
}

static uint64_t b_will_terminate(uint64_t self, uint64_t sel, uint64_t note,
                                 uint64_t a3, uint64_t a4, uint64_t a5) {
    (void)self; (void)sel; (void)note; (void)a3; (void)a4; (void)a5;
    will_terminate++;
    return 0;
}

static uint64_t b_should_terminate_after(uint64_t self, uint64_t sel,
                                         uint64_t app, uint64_t a3,
                                         uint64_t a4, uint64_t a5) {
    (void)self; (void)sel; (void)app; (void)a3; (void)a4; (void)a5;
    return 1;
}

static const mb_host_method_t g_delegate_methods[] = {
    { "applicationDidFinishLaunching:", "v24@0:8@16",
      (void *)b_did_finish },
    { "applicationShouldTerminate:", "q24@0:8@16",
      (void *)b_should_terminate },
    { "applicationWillTerminate:", "v24@0:8@16",
      (void *)b_will_terminate },
    { "applicationShouldTerminateAfterLastWindowClosed:", "c24@0:8@16",
      (void *)b_should_terminate_after },
    { NULL, NULL, NULL }
};

int main(void) {
    mb_appkit_objc_bridge_install();
    CHECK(mb_appkit_get_objc_bridge() != NULL,
          "bridge installed for AppKit");

    void *delegate_cls = (void *)mb_objc_host_class_create(
        "MBTestBridgeDelegate", (mb_class_t *)NSObject_class(), 16,
        g_delegate_methods);
    CHECK(delegate_cls != NULL, "create host ObjC delegate class");
    if (!delegate_cls) return 1;
    void *delegate = objc_alloc_init(delegate_cls);
    CHECK(delegate != NULL, "allocate ObjC delegate");
    if (!delegate) return 1;
    CHECK(object_getClass(delegate) == delegate_cls, "delegate isa");

    /* NSString through AppKit: the bridge creates a real Foundation NSString,
     * NSWindow_setTitle copies it through the bridge's UTF8String IMP, and
     * NSWindow_title returns another real NSString created by the bridge. */
    const char *want = "MacBridge bridge";
    size_t want_len = strlen(want);
    void *title = mb_appkit_string_from_utf8(want, want_len);
    CHECK(title != NULL && mb_nsstring_is_obj(title),
          "bridge creates a Foundation NSString");
    void *window = NSWindow_alloc_init(NULL);
    CHECK(window != NULL, "window create");
    if (window && title) {
        NSWindow_setTitle(window, title);
        void *back = NSWindow_title(window);
        char *utf8 = NULL;
        size_t len = 0;
        CHECK(mb_appkit_string_to_utf8(back, &utf8, &len) == 0 &&
              len == want_len && memcmp(utf8, want, want_len) == 0,
              "NSString round-trips through AppKit");
        free(utf8);
        CHECK(back != NULL && mb_nsstring_is_obj(back),
              "title returns a Foundation NSString");
        if (back) objc_release(back);
    }
    if (title) objc_release(title);

    /* Delegate callbacks through the bridge's real objc_msgSend path. */
    void *app = NSApplication_sharedApplication();
    CHECK(app != NULL, "shared application");
    NSApplication_setDelegate(app, delegate);
    setenv("MB_APPKIT_AUTOTERMINATE_MS", "10", 1);
    NSApplication_run();
    CHECK(did_finish == 1,
          "applicationDidFinishLaunching via objc_msgSend");
    CHECK(should_terminate == 1,
          "applicationShouldTerminate via objc_msgSend");
    CHECK(will_terminate == 1,
          "applicationWillTerminate via objc_msgSend");

    objc_release(delegate);
    if (failures == 0) {
        printf("OK objc-bridge\n");
        return 0;
    }
    return 1;
}
