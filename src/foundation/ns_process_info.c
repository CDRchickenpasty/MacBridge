/*
 * ns_process_info.c — NSProcessInfo minimal (agent H, Wave 3; DH3.6).
 * arguments/processName/processIdentifier come from the loader's
 * _NXArgc/_NXArgv data symbols via mb_shim_lookup(); environment comes
 * from _environ (falling back to the host environ) through the same
 * lookup.  No hostName, activities or OS-version APIs.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"
#include "../shims.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

extern char **environ;

static mb_class_t *g_pi_cls;
static void *g_pi_singleton;

static mb_class_t *pi_cls(void) {
    if (!g_pi_cls) mb_h_io_register_process_info();
    return g_pi_cls;
}

static int pi_argv(int *argc_out, char ***argv_out) {
    void *pa = mb_shim_lookup("_NXArgc");
    void *pv = mb_shim_lookup("_NXArgv");
    if (pa && pv) {
        int argc = *(int *)pa;
        char **argv = *(char ***)pv;
        if (argc > 0 && argc <= 65536 && argv) {
            if (argc_out) *argc_out = argc;
            if (argv_out) *argv_out = argv;
            return 1;
        }
    }
    if (argc_out) *argc_out = 0;
    if (argv_out) *argv_out = NULL;
    return 0;
}

static u64 pi_class_process_info(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_class_t *cls = pi_cls();
    if (!cls) return 0;
    if (!g_pi_singleton) g_pi_singleton = mb_objc_alloc_raw(cls, 0);
    return U(g_pi_singleton);
}

static u64 pi_arguments(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)pi_cls()) return 0;
    int argc = 0;
    char **argv = NULL;
    (void)pi_argv(&argc, &argv);
    if (argc <= 0 || !argv) return U(mb_h_io_array(NULL, 0));
    if (argc > 4096) argc = 4096;
    const void **items = (const void **)calloc((size_t)argc, sizeof(*items));
    if (!items) return 0;
    for (int i = 0; i < argc; i++)
        items[i] = mb_h_io_string(argv[i] ? argv[i] : "");
    void *arr = mb_h_io_array(items, (size_t)argc);
    free((void *)items);
    return U(arr);
}

static u64 pi_environment(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)pi_cls()) return 0;
    char **env = environ;
    void *pe = mb_shim_lookup("_environ");
    if (pe) {
        char **e2 = *(char ***)pe;
        if (e2) env = e2;
    }
    if (!env) return U(mb_h_io_dictionary(NULL, NULL, 0));
    size_t cap = 0;
    while (env[cap] && cap < 4096) cap++;
    if (cap == 0) return U(mb_h_io_dictionary(NULL, NULL, 0));
    const void **keys = (const void **)calloc(cap, sizeof(*keys));
    const void **vals = (const void **)calloc(cap, sizeof(*vals));
    if (!keys || !vals) { free((void *)keys); free((void *)vals); return 0; }
    size_t n = 0;
    for (size_t i = 0; i < cap; i++) {
        const char *s = env[i];
        if (!s) continue;
        const char *eq = strchr(s, '=');
        if (!eq) continue;
        size_t klen = (size_t)(eq - s);
        const char *v = eq + 1;
        size_t vlen = strlen(v);
        void *k = mb_h_io_string_len(s, klen);
        void *val = mb_h_io_string_len(v, vlen);
        if (!k || !val) continue;
        keys[n] = k;
        vals[n] = val;
        n++;
    }
    void *d = mb_h_io_dictionary(keys, vals, n);
    free((void *)keys);
    free((void *)vals);
    return U(d);
}

static u64 pi_process_name(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)pi_cls()) return 0;
    int argc = 0;
    char **argv = NULL;
    const char *name = "mb-loader";
    if (pi_argv(&argc, &argv) && argc > 0 && argv[0] && argv[0][0]) {
        const char *slash = strrchr(argv[0], '/');
        name = slash ? slash + 1 : argv[0];
        if (!*name) name = "mb-loader";
    }
    return U(mb_h_io_string(name));
}

static u64 pi_pid(ARGS6) {
    UNUSED6;
    if (object_getClass(P(self)) != (void *)pi_cls()) return 0;
    return (u64)(int64_t)getpid();
}

static const mb_host_method_t *pi_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"arguments", "@16@0:8", (void *)pi_arguments},
        {"environment", "@16@0:8", (void *)pi_environment},
        {"processName", "@16@0:8", (void *)pi_process_name},
        {"processIdentifier", "i16@0:8", (void *)pi_pid},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *pi_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"processInfo", "@16@0:8", (void *)pi_class_process_info},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_process_info(void) {
    if (g_pi_cls) return g_pi_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_pi_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSProcessInfo", (void *)super, 8, pi_instance_methods(),
        pi_class_methods());
    return g_pi_cls;
}

void *NSProcessInfo_class(void) {
    return (void *)mb_h_io_register_process_info();
}
