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

static size_t pi_str_block_len(size_t len) {
    return (24 + len + 1 + 7) & ~(size_t)7;
}

/* Build an immortal NSString inside the guest-arena block (layout
 * matches agent C's mb_string_t: isa, utf8, length).  Packing the
 * environment strings into one block keeps the arena bump far below
 * the live guest stack frames when the host environment is large. */
static void *pi_pack_string(unsigned char *blk, size_t *used, size_t total,
                            mb_class_t *cls, const char *s, size_t len) {
    size_t need = pi_str_block_len(len);
    if (!blk || !cls || *used + need > total) return NULL;
    unsigned char *p = blk + *used;
    char *u = (char *)(p + 24);
    *(mb_class_t **)p = cls;
    *(char **)(p + 8) = u;
    if (len) memcpy(u, s, len);
    u[len] = '\0';
    *(uint32_t *)(p + 16) = (uint32_t)len;
    *(uint32_t *)(p + 20) = 0;
    *used += need;
    return (void *)p;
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
    size_t total = 0;
    for (size_t i = 0; i < cap; i++) {
        const char *s = env[i];
        if (!s) continue;
        const char *eq = strchr(s, '=');
        if (!eq) continue;
        total += pi_str_block_len((size_t)(eq - s));
        total += pi_str_block_len(strlen(eq + 1));
    }
    const void **keys = (const void **)calloc(cap, sizeof(*keys));
    const void **vals = (const void **)calloc(cap, sizeof(*vals));
    if (!keys || !vals) {
        free((void *)keys);
        free((void *)vals);
        return 0;
    }
    unsigned char *blk =
        (unsigned char *)mb_objc_guest_alloc(total ? total : 1);
    mb_class_t *strcls = mb_foundation_nsstring_class();
    if (!blk || !strcls) {
        free((void *)keys);
        free((void *)vals);
        return 0;
    }
    size_t used = 0, n = 0;
    for (size_t i = 0; i < cap; i++) {
        const char *s = env[i];
        if (!s) continue;
        const char *eq = strchr(s, '=');
        if (!eq) continue;
        size_t klen = (size_t)(eq - s);
        const char *v = eq + 1;
        size_t vlen = strlen(v);
        void *k = pi_pack_string(blk, &used, total, strcls, s, klen);
        void *val = pi_pack_string(blk, &used, total, strcls, v, vlen);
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
