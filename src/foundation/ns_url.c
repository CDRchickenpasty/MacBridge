/*
 * ns_url.c — minimal NSURL file URL (fileURLWithPath:, path, isFileURL).
 * Agent H, T4.  No percent-encoding, no non-file URL schemes, no networking.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_url_cls;

static void *url_with_path(u64 self, const char *path, size_t len) {
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_url_cls;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    char *g = (char *)mb_objc_guest_alloc(len + 1);
    if (!g) { objc_release(obj); return NULL; }
    if (len) memcpy(g, path, len);
    g[len] = '\0';
    mb_h_io_url_t *u = (mb_h_io_url_t *)obj;
    u->path = g;
    return obj;
}

static u64 url_fileURLWithPath(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    size_t len = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &len);
    if (!path) return 0;
    void *o = url_with_path(self, path, len);
    return U(o ? objc_autorelease(o) : NULL);
}

static u64 url_fileURLWithPathIsDir(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    /* isDirectory is accepted for source compatibility and not stored:
     * this minimal NSURL is path-only (documented). */
    size_t len = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &len);
    if (!path) return 0;
    void *o = url_with_path(self, path, len);
    return U(o ? objc_autorelease(o) : NULL);
}

static u64 url_path(ARGS6) {
    UNUSED6;
    mb_h_io_url_t *u = (mb_h_io_url_t *)P(self);
    if (!u || !u->path) return 0;
    return U(mb_h_io_string(u->path));
}

static u64 url_isFileURL(ARGS6) {
    UNUSED6;
    return 1;
}

static const mb_host_method_t *url_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"path", "@16@0:8", (void *)url_path},
        {"isFileURL", "c16@0:8", (void *)url_isFileURL},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *url_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"fileURLWithPath:", "@24@0:8@16", (void *)url_fileURLWithPath},
        {"fileURLWithPath:isDirectory:", "@32@0:8@16c24",
         (void *)url_fileURLWithPathIsDir},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_url(void) {
    if (g_url_cls) return g_url_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_url_cls = mb_objc_host_class_create("NSURL", super, 16,
                                          url_instance_methods());
    if (g_url_cls)
        mb_objc_host_add_methods(g_url_cls, 1, url_class_methods());
    return g_url_cls;
}

void *NSURL_class(void) {
    return (void *)mb_h_io_register_url();
}
