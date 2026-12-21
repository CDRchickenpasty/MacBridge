/*
 * ns_user_defaults.c — minimal NSUserDefaults.
 *
 * Storage: in-memory NSMutableDictionary plus a persistent XML plist file
 * under MB_USERDEFAULTS_DIR (when set) or TMPDIR or /tmp, named
 * NSUserDefaults.plist.  -synchronize writes the values dictionary
 * atomically; a file present at first use is loaded through agent H's
 * property-list parser (malformed files start an empty store; no silent
 * partial read).  No command-line domain, suites, argument domain or
 * notifications are claimed.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_defaults_cls;
static void *g_defaults;

static char *defaults_file_path(void) {
    const char *dir = getenv("MB_USERDEFAULTS_DIR");
    if (!dir || !*dir) dir = getenv("TMPDIR");
    if (!dir || !*dir) dir = "/tmp";
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') n--;
    const char suffix[] = "/NSUserDefaults.plist";
    char *path = (char *)malloc(n + sizeof(suffix) + 1);
    if (!path) return NULL;
    memcpy(path, dir, n);
    memcpy(path + n, suffix, sizeof(suffix));
    return path;
}

static void *defaults_load_values(void) {
    void *values = mb_h_io_mutable_dict_new();
    if (!values) return NULL;
    char *path = defaults_file_path();
    if (!path) return values;
    if (!mb_fio_file_exists(path)) { free(path); return values; }
    uint8_t *bytes = NULL;
    size_t len = 0;
    char msg[256] = {0};
    if (!mb_fio_read_file(path, &bytes, &len, msg, sizeof(msg))) {
        free(path);
        return values;
    }
    free(path);
    uint64_t fmt = 0;
    void *err = NULL;
    void *loaded = mb_h_io_plist_parse_bytes(bytes, len, &fmt, &err);
    free(bytes);
    if (!loaded || !mb_nsdictionary_is_obj(loaded)) return values;
    void **keys = NULL, **objs = NULL;
    size_t count = 0;
    if (mb_h_io_dict_get(loaded, &keys, &objs, &count)) {
        for (size_t i = 0; i < count; i++) {
            if (!keys || !objs || !keys[i] || !objs[i]) continue;
            mb_h_io_dict_set(values, keys[i], objs[i]);
        }
    }
    return values;
}

static void defaults_ensure_singleton(u64 self) {
    if (g_defaults) return;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_defaults_cls;
    if (!cls) return;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return;
    mb_h_io_defaults_t *d = (mb_h_io_defaults_t *)obj;
    d->values = defaults_load_values();
    d->registered = NULL;
    if (!d->values) {
        objc_release(obj);
        return;
    }
    g_defaults = obj;
}

static u64 ud_standard(ARGS6) {
    UNUSED6;
    defaults_ensure_singleton(self);
    return U(g_defaults);
}

static u64 ud_objectForKey(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    mb_h_io_defaults_t *d = (mb_h_io_defaults_t *)g_defaults;
    if (!d->values) return 0;
    void *v = mb_h_io_dict_lookup(d->values, P(a2));
    if (v) return U(v);
    if (d->registered) {
        v = mb_h_io_dict_lookup(d->registered, P(a2));
        if (v) return U(v);
    }
    return 0;
}

static u64 ud_setObjectForKey(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    mb_h_io_defaults_t *d = (mb_h_io_defaults_t *)g_defaults;
    if (!d->values || !a2 || !a3) return 0;
    mb_h_io_dict_set(d->values, P(a3), P(a2));
    return 0;
}

static u64 ud_removeObjectForKey(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    mb_h_io_defaults_t *d = (mb_h_io_defaults_t *)g_defaults;
    if (!d->values || !a2) return 0;
    mb_h_io_dict_remove(d->values, P(a2));
    return 0;
}

static u64 ud_stringForKey(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    void *v = (void *)(uintptr_t)ud_objectForKey(self, sel, a2, 0, 0, 0);
    if (!v || !mb_nsstring_is_obj(v)) return 0;
    return U(v);
}

static u64 ud_boolForKey(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    void *v = (void *)(uintptr_t)ud_objectForKey(self, sel, a2, 0, 0, 0);
    if (!v) return 0;
    if (mb_nsnumber_is_obj(v))
        return mb_h_io_call_instance(v, "boolValue", 0, 0, 0, 0) ? 1 : 0;
    if (mb_nsstring_is_obj(v)) {
        const char *s = mb_nsstring_cstr(v, NULL);
        if (!s) return 0;
        if (strcmp(s, "YES") == 0 || strcmp(s, "true") == 0 ||
            strcmp(s, "TRUE") == 0 || strcmp(s, "1") == 0)
            return 1;
    }
    return 0;
}

static u64 ud_integerForKey(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    void *v = (void *)(uintptr_t)ud_objectForKey(self, sel, a2, 0, 0, 0);
    if (!v) return 0;
    if (mb_nsnumber_is_obj(v))
        return mb_h_io_call_instance(v, "longLongValue", 0, 0, 0, 0);
    if (mb_nsstring_is_obj(v)) {
        const char *s = mb_nsstring_cstr(v, NULL);
        if (!s) return 0;
        char *end = NULL;
        errno = 0;
        long long n = strtoll(s, &end, 10);
        if (end != s && errno == 0) return (u64)n;
    }
    return 0;
}

static u64 ud_doubleForKey(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    void *v = (void *)(uintptr_t)ud_objectForKey(self, sel, a2, 0, 0, 0);
    double d = 0.0;
    if (!v) {
        uint64_t bits = 0;
        memcpy(&bits, &d, sizeof(bits));
        return bits;
    }
    if (mb_nsnumber_is_obj(v)) {
        d = mb_nsnumber_double_value(v);
    } else if (mb_nsstring_is_obj(v)) {
        const char *s = mb_nsstring_cstr(v, NULL);
        if (s) d = strtod(s, NULL);
    }
    uint64_t bits = 0;
    memcpy(&bits, &d, sizeof(bits));
    return bits;
}

static u64 ud_registerDefaults(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!g_defaults) return 0;
    mb_h_io_defaults_t *d = (mb_h_io_defaults_t *)g_defaults;
    void *dict = P(a2);
    if (!dict || !mb_nsdictionary_is_obj(dict)) return 0;
    if (d->registered == dict) return 0;
    if (d->registered) objc_release(d->registered);
    d->registered = objc_retain(dict);
    return 0;
}

static u64 ud_synchronize(ARGS6) {
    UNUSED6;
    if (!g_defaults) return 0;
    mb_h_io_defaults_t *d = (mb_h_io_defaults_t *)g_defaults;
    if (!d->values) return 0;
    char *path = defaults_file_path();
    if (!path) return 0;
    const char *slash = strrchr(path, '/');
    if (slash && slash != path) {
        size_t dlen = (size_t)(slash - path);
        char *dir = (char *)malloc(dlen + 1);
        if (dir) {
            memcpy(dir, path, dlen);
            dir[dlen] = '\0';
            char msg[256] = {0};
            (void)mb_fio_create_directory(dir, 1, msg, sizeof(msg));
            free(dir);
        }
    }
    uint8_t *bytes = NULL;
    size_t len = 0;
    void *err = NULL;
    int emitted = mb_h_io_plist_emit_bytes(d->values,
                                           NSPropertyListXMLFormat_v1_0, 0,
                                           &bytes, &len, &err);
    if (!emitted) { free(path); return 0; }
    char msg[256] = {0};
    int ok = mb_fio_write_file(path, bytes, len, 1, msg, sizeof(msg));
    free(bytes);
    free(path);
    return ok ? 1 : 0;
}

static const mb_host_method_t *ud_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"objectForKey:", "@24@0:8@16", (void *)ud_objectForKey},
        {"setObject:forKey:", "v32@0:8@16@24", (void *)ud_setObjectForKey},
        {"removeObjectForKey:", "v24@0:8@16", (void *)ud_removeObjectForKey},
        {"stringForKey:", "@24@0:8@16", (void *)ud_stringForKey},
        {"integerForKey:", "q24@0:8@16", (void *)ud_integerForKey},
        {"boolForKey:", "c24@0:8@16", (void *)ud_boolForKey},
        {"doubleForKey:", "d24@0:8@16", (void *)ud_doubleForKey},
        {"registerDefaults:", "v24@0:8@16", (void *)ud_registerDefaults},
        {"synchronize", "c16@0:8", (void *)ud_synchronize},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *ud_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"standardUserDefaults", "@16@0:8", (void *)ud_standard},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_user_defaults(void) {
    if (g_defaults_cls) return g_defaults_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_defaults_cls = mb_objc_host_class_create("NSUserDefaults", super, 24,
                                               ud_instance_methods());
    if (g_defaults_cls)
        mb_objc_host_add_methods(g_defaults_cls, 1, ud_class_methods());
    return g_defaults_cls;
}

void *NSUserDefaults_class(void) {
    return (void *)mb_h_io_register_user_defaults();
}
