/*
 * ns_bundle.c — minimal NSBundle (mainBundle, bundlePath,
 * pathForResource:ofType:).  No nib/storyboard loading, no localized
 * resources and no Info.plist dictionary exposure.
 *
 * bundlePath is derived from MB_BUNDLE_PATH (documented test hook) or the
 * mb-loader launch command line in /proc/self/cmdline: an .app argument is
 * the bundle, otherwise the directory of the guest executable.  No agent D
 * CFBundle internals are read; mb_app_bundle_is_app() is the public helper.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "../objc_internal.h"
#include "../mb_app_bundle.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_bundle_cls;
static void *g_main_bundle;

static char *bundle_normalize(const char *path) {
    if (!path || !*path) return NULL;
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    if (n == 0) return NULL;
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, path, n);
    out[n] = '\0';
    return out;
}

char *mb_h_io_bundle_path_cstr(void) {
    const char *env = getenv("MB_BUNDLE_PATH");
    if (env && *env) return bundle_normalize(env);

    char buf[65536];
    FILE *f = fopen("/proc/self/cmdline", "rb");
    if (!f) return NULL;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    if (n == 0) return NULL;
    buf[n] = '\0';

    size_t pos = 0;
    int arg_index = 0;
    int after_ddash = 0;
    const char *candidate = NULL;
    while (pos < n) {
        const char *arg = buf + pos;
        size_t alen = strlen(arg);
        pos += alen + 1;
        if (arg_index++ == 0) continue; /* loader path */
        if (!after_ddash && arg[0] == '-' && arg[1] != '\0') {
            if (strcmp(arg, "--") == 0) after_ddash = 1;
            continue;
        }
        if (!*arg) continue;
        if (access(arg, F_OK) == 0) {
            candidate = arg;
            break;
        }
    }
    if (!candidate) return NULL;
    if (mb_app_bundle_is_app(candidate)) return bundle_normalize(candidate);
    struct stat st;
    if (stat(candidate, &st) == 0 && S_ISDIR(st.st_mode))
        return bundle_normalize(candidate);
    const char *slash = strrchr(candidate, '/');
    if (!slash) {
        char *dot = (char *)malloc(2);
        if (dot) { dot[0] = '.'; dot[1] = '\0'; }
        return dot;
    }
    if (slash == candidate) {
        char *root = (char *)malloc(2);
        if (root) { root[0] = '/'; root[1] = '\0'; }
        return root;
    }
    size_t dlen = (size_t)(slash - candidate);
    char *dir = (char *)malloc(dlen + 1);
    if (!dir) return NULL;
    memcpy(dir, candidate, dlen);
    dir[dlen] = '\0';
    return bundle_normalize(dir);
}

static int io_path_exists(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0;
}

static u64 bundle_mainBundle(ARGS6) {
    UNUSED6;
    if (!g_main_bundle) {
        mb_class_t *cls = (mb_class_t *)P(self);
        if (!cls) cls = g_bundle_cls;
        g_main_bundle = mb_objc_alloc_raw(cls, 0);
    }
    return U(g_main_bundle);
}

static u64 bundle_bundlePath(ARGS6) {
    UNUSED6;
    char *path = mb_h_io_bundle_path_cstr();
    if (!path) return 0;
    void *s = mb_h_io_string(path);
    free(path);
    return U(s);
}

static int bundle_dir_valid(const char *d, size_t len) {
    if (len == 0) return 1;
    if (d[0] == '/') return 0;
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || d[i] == '/') {
            size_t seg = i - start;
            if (seg == 0) return 0;
            if (seg == 2 && d[start] == '.' && d[start + 1] == '.') return 0;
            if (seg == 1 && d[start] == '.') return 0;
            start = i + 1;
        }
    }
    return 1;
}

static char *bundle_cat3(const char *a, const char *b, const char *c) {
    size_t la = a ? strlen(a) : 0, lb = b ? strlen(b) : 0;
    size_t lc = c ? strlen(c) : 0;
    char *out = (char *)malloc(la + lb + lc + 1);
    if (!out) return NULL;
    size_t o = 0;
    if (la) { memcpy(out + o, a, la); o += la; }
    if (lb) { memcpy(out + o, b, lb); o += lb; }
    if (lc) { memcpy(out + o, c, lc); o += lc; }
    out[o] = 0;
    return out;
}

static char *bundle_find_resource(const char *bundle, size_t blen,
                                  const char *fname, size_t fnlen,
                                  const char *dir, size_t dlen) {
    static const char *const roots[] = {
        "/Contents/Resources", "/Resources", ""
    };
    (void)blen;
    (void)fnlen;
    for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
        char *base = bundle_cat3(bundle, roots[i], "/");
        if (!base) return NULL;
        char *prefix = base;
        if (dlen) {
            char *withdir = bundle_cat3(prefix, dir, "/");
            free(prefix);
            if (!withdir) return NULL;
            prefix = withdir;
        }
        char *loc = bundle_cat3(prefix, "en.lproj/", fname);
        if (!loc) { free(prefix); return NULL; }
        if (io_path_exists(loc)) { free(prefix); return loc; }
        free(loc);
        char *plain = bundle_cat3(prefix, fname, NULL);
        free(prefix);
        if (!plain) return NULL;
        if (io_path_exists(plain)) return plain;
        free(plain);
    }
    return NULL;
}

static char *bundle_resource_name(const char *name, size_t nlen,
                                  const char *type, size_t tlen) {
    size_t fnlen = nlen + (tlen ? 1 + tlen : 0);
    char *fname = (char *)malloc(fnlen + 1);
    if (!fname) return NULL;
    memcpy(fname, name, nlen);
    if (tlen) {
        fname[nlen] = '.';
        memcpy(fname + nlen + 1, type, tlen);
    }
    fname[fnlen] = 0;
    return fname;
}

static u64 bundle_pathForResource(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    size_t nlen = 0, tlen = 0;
    const char *name = mb_h_io_cstr_obj(P(a2), &nlen);
    const char *type = mb_h_io_cstr_obj(P(a3), &tlen);
    if (!name || nlen == 0) return 0;
    if (!type) tlen = 0;
    char *bundle = mb_h_io_bundle_path_cstr();
    if (!bundle) return 0;
    char *fname = bundle_resource_name(name, nlen, type, tlen);
    if (!fname) { free(bundle); return 0; }
    char *found = bundle_find_resource(bundle, strlen(bundle), fname,
                                       strlen(fname), NULL, 0);
    free(fname);
    free(bundle);
    if (!found) return 0;
    void *result = mb_h_io_string(found);
    free(found);
    return U(result);
}

static u64 bundle_pathForResourceInDir(ARGS6) {
    (void)sel; (void)a5;
    size_t nlen = 0, tlen = 0, dlen = 0;
    const char *name = mb_h_io_cstr_obj(P(a2), &nlen);
    const char *type = mb_h_io_cstr_obj(P(a3), &tlen);
    const char *dir = NULL;
    if (a4 != 0) {
        if (!mb_nsstring_is_obj(P(a4))) return 0;
        dir = mb_h_io_cstr_obj(P(a4), &dlen);
        if (!dir) return 0;
    }
    if (!name || nlen == 0) return 0;
    if (!type) tlen = 0;
    if (dir && !bundle_dir_valid(dir, dlen)) return 0;
    char *bundle = mb_h_io_bundle_path_cstr();
    if (!bundle) return 0;
    char *fname = bundle_resource_name(name, nlen, type, tlen);
    if (!fname) { free(bundle); return 0; }
    char *found = bundle_find_resource(bundle, strlen(bundle), fname,
                                       strlen(fname), dir, dlen);
    free(fname);
    free(bundle);
    if (!found) return 0;
    void *result = mb_h_io_string(found);
    free(found);
    return U(result);
}

static const mb_host_method_t *bundle_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"bundlePath", "@16@0:8", (void *)bundle_bundlePath},
        {"pathForResource:ofType:", "@32@0:8@16@24",
         (void *)bundle_pathForResource},
        {"pathForResource:ofType:inDirectory:", "@40@0:8@16@24@32",
         (void *)bundle_pathForResourceInDir},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *bundle_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"mainBundle", "@16@0:8", (void *)bundle_mainBundle},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_bundle(void) {
    if (g_bundle_cls) return g_bundle_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_bundle_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSBundle", (void *)super, 8, bundle_instance_methods(),
        bundle_class_methods());
    return g_bundle_cls;
}

void *NSBundle_class(void) {
    return (void *)mb_h_io_register_bundle();
}
