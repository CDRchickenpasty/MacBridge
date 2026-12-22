/*
 * ns_file_manager.c — NSFileManager, NSData file operations, the shared
 * agent H runtime bridge helpers and the top-level mb_foundation_io_init /
 * lookup entry points.  No existing Foundation or CF file is edited.
 *
 * New classes are host-created through the objc_internal.h host-class path
 * available on main 045fc0d (there is no public class_addMethod there).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"
#include "../mb_keyed_archiver.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define MB_FIO_MAX_FILE (64u * 1024u * 1024u)

/* ------------------------------------------------------------ runtime bridge */

uint64_t mb_h_io_invoke(void *imp, void *self, void *sel,
                        uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5) {
    if (!imp) return 0;
    typedef uint64_t (*fn6_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                              uint64_t, uint64_t);
    fn6_t fn;
    memcpy(&fn, &imp, sizeof(fn));
    return fn(U(self), U(sel), a2, a3, a4, a5);
}

uint64_t mb_h_io_call_class(void *cls, const char *selname,
                            uint64_t a2, uint64_t a3, uint64_t a4,
                            uint64_t a5) {
    if (!cls || !selname) return 0;
    void *sel = sel_registerName(selname);
    if (!sel) return 0;
    void *m = class_getClassMethod(cls, sel);
    if (!m) return 0;
    void *imp = method_getImplementation(m);
    return mb_h_io_invoke(imp, cls, sel, a2, a3, a4, a5);
}

uint64_t mb_h_io_call_instance(void *obj, const char *selname,
                               uint64_t a2, uint64_t a3, uint64_t a4,
                               uint64_t a5) {
    if (!obj || !selname) return 0;
    void *sel = sel_registerName(selname);
    if (!sel) return 0;
    void *m = class_getInstanceMethod(object_getClass(obj), sel);
    if (!m) return 0;
    void *imp = method_getImplementation(m);
    return mb_h_io_invoke(imp, obj, sel, a2, a3, a4, a5);
}

int mb_h_io_responds(void *obj, const char *selname) {
    if (!obj || !selname) return 0;
    void *sel = sel_registerName(selname);
    return sel && object_respondsToSelector(obj, sel) ? 1 : 0;
}

/* Private agent C runtime class-registration path isolated to this file.
 * These two symbols live in objc_internal.h on main 045fc0d; they are not
 * part of the public mb_objc.h surface yet (coordination request filed). */
void *mb_h_io_new_host_class(const char *name, void *super,
                             uint32_t instance_size,
                             const void *instance_methods,
                             const void *class_methods) {
    mb_class_t *cls = mb_objc_host_class_create(
        name, (mb_class_t *)super, instance_size,
        (const mb_host_method_t *)instance_methods);
    if (cls && class_methods)
        mb_objc_host_add_methods(cls, 1,
                                 (const mb_host_method_t *)class_methods);
    return (void *)cls;
}

void *mb_h_io_string(const char *s) {
    return mb_nsstring_from_cstr(s ? s : "");
}

void *mb_h_io_string_len(const char *s, size_t len) {
    return mb_nsstring_from_bytes(s ? s : "", len);
}

const char *mb_h_io_nsstring_cstr(void *obj, size_t *len) {
    if (!obj || !mb_nsstring_is_obj(obj)) {
        if (len) *len = 0;
        return NULL;
    }
    return mb_nsstring_cstr(obj, len);
}

const char *mb_h_io_cstr_obj(void *obj, size_t *len) {
    if (!obj) {
        if (len) *len = 0;
        return NULL;
    }
    if (mb_nsstring_is_obj(obj)) return mb_nsstring_cstr(obj, len);
    if (mb_h_io_responds(obj, "path")) {
        void *path = (void *)(uintptr_t)mb_h_io_call_instance(
            obj, "path", 0, 0, 0, 0);
        if (path && mb_nsstring_is_obj(path))
            return mb_nsstring_cstr(path, len);
    }
    if (len) *len = 0;
    return NULL;
}

void *mb_h_io_array(const void **items, size_t count) {
    mb_class_t *cls = mb_foundation_nsarray_class();
    if (!cls) return NULL;
    if (count == 0) {
        return (void *)(uintptr_t)mb_h_io_call_class(cls, "array", 0, 0,
                                                     0, 0);
    }
    if (count <= 4096 && items) {
        void *o = (void *)(uintptr_t)mb_h_io_call_class(
            cls, "arrayWithObjects:count:", U(items), count, 0, 0);
        if (o) return o;
    }
    void *ma = mb_h_io_mutable_array_new();
    if (!ma) return NULL;
    for (size_t i = 0; i < count; i++) {
        uint64_t r = mb_h_io_call_instance(ma, "addObject:",
                                           U(items ? items[i] : NULL),
                                           0, 0, 0);
        (void)r;
    }
    return objc_autorelease(ma);
}

void *mb_h_io_dictionary(const void **keys, const void **values,
                         size_t count) {
    mb_class_t *cls = mb_foundation_nsdictionary_class();
    if (!cls) return NULL;
    if (count == 0) {
        return (void *)(uintptr_t)mb_h_io_call_class(cls, "dictionary",
                                                     0, 0, 0, 0);
    }
    if (count <= 4096 && keys && values) {
        void *o = (void *)(uintptr_t)mb_h_io_call_class(
            cls, "dictionaryWithObjects:forKeys:count:", U(values), U(keys),
            count, 0);
        if (o) return o;
    }
    void *md = mb_h_io_mutable_dict_new();
    if (!md) return NULL;
    for (size_t i = 0; i < count; i++) {
        if (!keys || !values || !keys[i] || !values[i]) continue;
        mb_h_io_dict_set(md, (void *)keys[i], (void *)values[i]);
    }
    return objc_autorelease(md);
}

void *mb_h_io_number_ll(long long v) {
    mb_class_t *cls = mb_foundation_nsnumber_class();
    return (void *)(uintptr_t)mb_h_io_call_class(
        cls, "numberWithLongLong:", (uint64_t)(int64_t)v, 0, 0, 0);
}

void *mb_h_io_number_bool(int v) {
    mb_class_t *cls = mb_foundation_nsnumber_class();
    return (void *)(uintptr_t)mb_h_io_call_class(
        cls, "numberWithBool:", v ? 1 : 0, 0, 0, 0);
}

void *mb_h_io_number_double(double v) {
    mb_class_t *cls = mb_foundation_nsnumber_class();
    mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    double old = 0.0;
    if (fp) {
        old = fp->d[0];
        fp->d[0] = v;
    }
    void *o = (void *)(uintptr_t)mb_h_io_call_class(
        cls, "numberWithDouble:", 0, 0, 0, 0);
    if (fp) fp->d[0] = old;
    return o;
}

void *mb_h_io_data(const uint8_t *bytes, size_t len) {
    mb_class_t *cls = mb_foundation_nsdata_class();
    return (void *)(uintptr_t)mb_h_io_call_class(
        cls, "dataWithBytes:length:", U(bytes), len, 0, 0);
}

int mb_h_io_data_get(void *obj, const uint8_t **bytes, size_t *len) {
    if (!obj || !mb_nsdata_is_obj(obj)) return 0;
    mb_h_io_data_t *d = (mb_h_io_data_t *)obj;
    if (bytes) *bytes = d->bytes;
    if (len) *len = (size_t)d->length;
    return 1;
}

int mb_h_io_array_get(void *obj, void ***items, size_t *count) {
    if (!obj || !mb_nsarray_is_obj(obj)) return 0;
    mb_h_io_array_t *a = (mb_h_io_array_t *)obj;
    if (items) *items = a->items;
    if (count) *count = (size_t)a->count;
    return 1;
}

int mb_h_io_dict_get(void *obj, void ***keys, void ***values, size_t *count) {
    if (!obj || !mb_nsdictionary_is_obj(obj)) return 0;
    mb_h_io_dict_t *d = (mb_h_io_dict_t *)obj;
    if (keys) *keys = d->keys;
    if (values) *values = d->objects;
    if (count) *count = (size_t)d->count;
    return 1;
}

void *mb_h_io_dict_lookup(void *dict, void *key) {
    return (void *)(uintptr_t)mb_h_io_call_instance(
        dict, "objectForKey:", U(key), 0, 0, 0);
}

void mb_h_io_dict_set(void *dict, void *key, void *val) {
    (void)mb_h_io_call_instance(dict, "setObject:forKey:", U(val), U(key),
                                0, 0);
}

void mb_h_io_dict_remove(void *dict, void *key) {
    (void)mb_h_io_call_instance(dict, "removeObjectForKey:", U(key),
                                0, 0, 0);
}

void *mb_h_io_mutable_dict_new(void) {
    mb_class_t *cls = mb_foundation_nsmutabledictionary_class();
    if (!cls) return NULL;
    void *o = (void *)(uintptr_t)mb_h_io_call_class(cls, "dictionary",
                                                    0, 0, 0, 0);
    return o ? objc_retain(o) : NULL;
}

void *mb_h_io_mutable_array_new(void) {
    mb_class_t *cls = mb_foundation_nsmutablearray_class();
    if (!cls) return NULL;
    void *o = (void *)(uintptr_t)mb_h_io_call_class(cls, "array",
                                                    0, 0, 0, 0);
    return o ? objc_retain(o) : NULL;
}

/* ------------------------------------------------------------ errors */

void *mb_h_io_make_error(const char *domain, long code, const char *msg) {
    void *dom = mb_h_io_string(domain ? domain : "NSCocoaErrorDomain");
    void *ui = NULL;
    if (msg && *msg) {
        const void *keys[1];
        const void *vals[1];
        keys[0] = mb_h_io_string("NSLocalizedDescription");
        vals[0] = mb_h_io_string(msg);
        if (keys[0] && vals[0])
            ui = mb_h_io_dictionary(keys, vals, 1);
    }
    mb_class_t *cls = mb_foundation_nserror_class();
    return (void *)(uintptr_t)mb_h_io_call_class(
        cls, "errorWithDomain:code:userInfo:", U(dom), (uint64_t)(int64_t)code,
        U(ui), 0);
}

void mb_h_io_clear_error(void *errp_addr) {
    if (!errp_addr) return;
    void **errp = (void **)errp_addr;
    *errp = NULL;
}

void mb_h_io_set_error(void *errp_addr, long code, const char *fmt, ...) {
    if (!errp_addr) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt ? fmt : "error", ap);
    va_end(ap);
    void **errp = (void **)errp_addr;
    *errp = mb_h_io_make_error("NSCocoaErrorDomain", code, buf);
}

/* ------------------------------------------------------------ UTF-8 helpers */

static int io_utf8_next(const uint8_t *b, size_t len, size_t *pos,
                        uint32_t *cp_out) {
    if (!b || !pos || *pos >= len) return -1;
    uint8_t c = b[*pos];
    size_t p = *pos;
    uint32_t cp = 0;
    if (c < 0x80) {
        cp = c;
        p += 1;
    } else if (c >= 0xC2 && c <= 0xDF) {
        if (p + 1 >= len) return -1;
        uint8_t c1 = b[p + 1];
        if ((c1 & 0xC0) != 0x80) return -1;
        cp = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(c1 & 0x3F);
        p += 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
        if (p + 2 >= len) return -1;
        uint8_t c1 = b[p + 1], c2 = b[p + 2];
        if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return -1;
        if (c == 0xE0 && c1 < 0xA0) return -1;
        if (c == 0xED && c1 >= 0xA0) return -1;
        cp = ((uint32_t)(c & 0x0F) << 12) |
             ((uint32_t)(c1 & 0x3F) << 6) | (uint32_t)(c2 & 0x3F);
        p += 3;
    } else if (c >= 0xF0 && c <= 0xF4) {
        if (p + 3 >= len) return -1;
        uint8_t c1 = b[p + 1], c2 = b[p + 2], c3 = b[p + 3];
        if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 ||
            (c3 & 0xC0) != 0x80) return -1;
        if (c == 0xF0 && c1 < 0x90) return -1;
        if (c == 0xF4 && c1 >= 0x90) return -1;
        cp = ((uint32_t)(c & 0x07) << 18) |
             ((uint32_t)(c1 & 0x3F) << 12) |
             ((uint32_t)(c2 & 0x3F) << 6) | (uint32_t)(c3 & 0x3F);
        p += 4;
    } else {
        return -1;
    }
    *pos = p;
    if (cp_out) *cp_out = cp;
    return 0;
}

int mb_h_io_utf8_validate(const uint8_t *bytes, size_t len) {
    if (!bytes && len) return 0;
    size_t pos = 0;
    while (pos < len) {
        uint32_t cp = 0;
        if (io_utf8_next(bytes, len, &pos, &cp) != 0) return 0;
        (void)cp;
    }
    return 1;
}

int mb_h_io_utf8_to_utf16(const uint8_t *bytes, size_t len,
                          uint16_t **units_out, size_t *units_count) {
    if (!bytes && len) return -1;
    if (units_out) *units_out = NULL;
    if (units_count) *units_count = 0;
    size_t cap = len ? len : 1;
    uint16_t *u = (uint16_t *)malloc(cap * sizeof(uint16_t));
    if (!u) return -1;
    size_t n = 0, pos = 0;
    while (pos < len) {
        uint32_t cp = 0;
        if (io_utf8_next(bytes, len, &pos, &cp) != 0) {
            free(u);
            return -1;
        }
        if (cp <= 0xFFFF) {
            if (n >= cap) {
                cap *= 2;
                uint16_t *nu = (uint16_t *)realloc(u, cap * sizeof(uint16_t));
                if (!nu) { free(u); return -1; }
                u = nu;
            }
            u[n++] = (uint16_t)cp;
        } else {
            if (n + 2 > cap) {
                cap *= 2;
                uint16_t *nu = (uint16_t *)realloc(u, cap * sizeof(uint16_t));
                if (!nu) { free(u); return -1; }
                u = nu;
            }
            uint32_t v = cp - 0x10000;
            u[n++] = (uint16_t)(0xD800 | (v >> 10));
            u[n++] = (uint16_t)(0xDC00 | (v & 0x3FF));
        }
    }
    if (units_out) *units_out = u; else free(u);
    if (units_count) *units_count = n;
    return 0;
}

/* ------------------------------------------------------------ POSIX helpers */

static void io_file_err(char *err, size_t errlen, const char *fmt, ...) {
    if (!err || !errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

int mb_fio_file_exists(const char *path) {
    if (!path || !*path) return 0;
    struct stat st;
    return stat(path, &st) == 0 ? 1 : 0;
}

static int io_mkdir_p(const char *path, char *err, size_t errlen) {
    size_t n = strlen(path);
    if (n == 0) {
        io_file_err(err, errlen, "empty directory path");
        return 0;
    }
    char *buf = (char *)malloc(n + 1);
    if (!buf) {
        io_file_err(err, errlen, "out of memory");
        return 0;
    }
    memcpy(buf, path, n + 1);
    while (n > 1 && buf[n - 1] == '/') buf[--n] = '\0';
    if (n == 0) { free(buf); return 1; }
    for (size_t i = 0; i < n; i++) {
        if (buf[i] != '/') continue;
        if (i == 0) continue;
        if (buf[i - 1] == '/') continue;
        buf[i] = '\0';
        if (buf[0] && mkdir(buf, 0777) != 0 && errno != EEXIST) {
            int e = errno;
            io_file_err(err, errlen, "mkdir %s: %s", buf, strerror(e));
            free(buf);
            return 0;
        }
        buf[i] = '/';
    }
    if (mkdir(buf, 0777) != 0) {
        int e = errno;
        if (e == EEXIST) {
            struct stat st;
            if (stat(buf, &st) == 0 && S_ISDIR(st.st_mode)) {
                free(buf);
                return 1;
            }
            io_file_err(err, errlen, "%s exists and is not a directory", buf);
        } else {
            io_file_err(err, errlen, "mkdir %s: %s", buf, strerror(e));
        }
        free(buf);
        return 0;
    }
    free(buf);
    return 1;
}

int mb_fio_create_directory(const char *path, int with_intermediates,
                            char *err, size_t errlen) {
    if (err && errlen) err[0] = '\0';
    if (!path || !*path) {
        io_file_err(err, errlen, "empty directory path");
        return 0;
    }
    struct stat st;
    if (stat(path, &st) == 0) {
        if (S_ISDIR(st.st_mode)) return 1;
        io_file_err(err, errlen, "%s exists and is not a directory", path);
        return 0;
    }
    if (with_intermediates) return io_mkdir_p(path, err, errlen);
    if (mkdir(path, 0777) == 0) return 1;
    int e = errno;
    if (e == EEXIST && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) return 1;
    io_file_err(err, errlen, "mkdir %s: %s", path, strerror(e));
    return 0;
}

static int io_remove_tree(const char *path, int depth, char *err, size_t errlen) {
    if (depth > 128) {
        io_file_err(err, errlen, "directory nesting too deep at %s", path);
        return 0;
    }
    struct stat st;
    if (lstat(path, &st) != 0) {
        io_file_err(err, errlen, "lstat %s: %s", path, strerror(errno));
        return 0;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (unlink(path) != 0) {
            io_file_err(err, errlen, "unlink %s: %s", path, strerror(errno));
            return 0;
        }
        return 1;
    }
    DIR *d = opendir(path);
    if (!d) {
        io_file_err(err, errlen, "opendir %s: %s", path, strerror(errno));
        return 0;
    }
    size_t plen = strlen(path);
    int ok = 1;
    errno = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        size_t nlen = strlen(de->d_name);
        char *child = (char *)malloc(plen + nlen + 2);
        if (!child) {
            io_file_err(err, errlen, "out of memory");
            ok = 0;
            break;
        }
        memcpy(child, path, plen);
        size_t at = plen;
        if (at > 0 && child[at - 1] != '/') child[at++] = '/';
        memcpy(child + at, de->d_name, nlen + 1);
        if (!io_remove_tree(child, depth + 1, err, errlen)) ok = 0;
        free(child);
        if (!ok) break;
    }
    int read_err = errno;
    closedir(d);
    if (!ok) return 0;
    if (read_err != 0) {
        io_file_err(err, errlen, "readdir %s: %s", path, strerror(read_err));
        return 0;
    }
    if (rmdir(path) != 0) {
        io_file_err(err, errlen, "rmdir %s: %s", path, strerror(errno));
        return 0;
    }
    return 1;
}

int mb_fio_remove_item(const char *path, char *err, size_t errlen) {
    if (err && errlen) err[0] = '\0';
    if (!path || !*path) {
        io_file_err(err, errlen, "empty path");
        return 0;
    }
    return io_remove_tree(path, 0, err, errlen);
}

int mb_fio_read_file(const char *path, uint8_t **out_bytes,
                     size_t *out_len, char *err, size_t errlen) {
    if (err && errlen) err[0] = '\0';
    if (out_bytes) *out_bytes = NULL;
    if (out_len) *out_len = 0;
    if (!path || !*path || !out_bytes || !out_len) {
        io_file_err(err, errlen, "invalid read arguments");
        return 0;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        io_file_err(err, errlen, "open %s: %s", path, strerror(errno));
        return 0;
    }
    size_t cap = 4096, len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) {
        close(fd);
        io_file_err(err, errlen, "out of memory");
        return 0;
    }
    for (;;) {
        if (len == cap) {
            if (cap >= MB_FIO_MAX_FILE) {
                free(buf);
                close(fd);
                io_file_err(err, errlen, "%s exceeds %u bytes", path,
                            (unsigned)MB_FIO_MAX_FILE);
                return 0;
            }
            size_t ncap = cap * 2;
            if (ncap > MB_FIO_MAX_FILE) ncap = MB_FIO_MAX_FILE;
            uint8_t *nb = (uint8_t *)realloc(buf, ncap);
            if (!nb) {
                free(buf);
                close(fd);
                io_file_err(err, errlen, "out of memory");
                return 0;
            }
            buf = nb;
            cap = ncap;
        }
        ssize_t r = read(fd, buf + len, cap - len);
        if (r < 0) {
            if (errno == EINTR) continue;
            int e = errno;
            free(buf);
            close(fd);
            io_file_err(err, errlen, "read %s: %s", path, strerror(e));
            return 0;
        }
        if (r == 0) break;
        len += (size_t)r;
    }
    close(fd);
    *out_bytes = buf;
    *out_len = len;
    return 1;
}

static int io_write_all(int fd, const uint8_t *bytes, size_t len) {
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, bytes + done, len - done);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (w == 0) { errno = EIO; return -1; }
        done += (size_t)w;
    }
    return 0;
}

static char *io_temp_template(const char *path, size_t *out_dir_len) {
    const char *slash = strrchr(path, '/');
    size_t dir_len = 0;
    if (!slash) {
        dir_len = 1; /* "." */
    } else if (slash == path) {
        dir_len = 1; /* "/" */
    } else {
        dir_len = (size_t)(slash - path);
    }
    const char suffix[] = "/.mbwrite.XXXXXX";
    char *t = (char *)malloc(dir_len + sizeof(suffix) + 2);
    if (!t) return NULL;
    if (!slash) {
        t[0] = '.';
        memcpy(t + 1, suffix + 1, sizeof(suffix) - 1);
    } else if (slash == path) {
        memcpy(t, "/.mbwrite.XXXXXX", sizeof("/.mbwrite.XXXXXX"));
    } else {
        memcpy(t, path, dir_len);
        memcpy(t + dir_len, suffix, sizeof(suffix));
    }
    if (out_dir_len) *out_dir_len = dir_len;
    return t;
}

int mb_fio_write_file(const char *path, const uint8_t *bytes, size_t len,
                      int atomically, char *err, size_t errlen) {
    if (err && errlen) err[0] = '\0';
    if (!path || !*path || (!bytes && len)) {
        io_file_err(err, errlen, "invalid write arguments");
        return 0;
    }
    if (!atomically) {
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd < 0) {
            io_file_err(err, errlen, "open %s: %s", path, strerror(errno));
            return 0;
        }
        if (io_write_all(fd, bytes, len) != 0) {
            int e = errno;
            close(fd);
            io_file_err(err, errlen, "write %s: %s", path, strerror(e));
            return 0;
        }
        if (close(fd) != 0) {
            io_file_err(err, errlen, "close %s: %s", path, strerror(errno));
            return 0;
        }
        return 1;
    }
    char *t = io_temp_template(path, NULL);
    if (!t) {
        io_file_err(err, errlen, "out of memory");
        return 0;
    }
    int fd = mkstemp(t);
    if (fd < 0) {
        int e = errno;
        io_file_err(err, errlen, "mkstemp for %s: %s", path, strerror(e));
        free(t);
        return 0;
    }
    if (io_write_all(fd, bytes, len) != 0) {
        int e = errno;
        close(fd);
        unlink(t);
        io_file_err(err, errlen, "write %s: %s", path, strerror(e));
        free(t);
        return 0;
    }
    if (close(fd) != 0) {
        int e = errno;
        unlink(t);
        io_file_err(err, errlen, "close %s: %s", path, strerror(e));
        free(t);
        return 0;
    }
    if (rename(t, path) != 0) {
        int e = errno;
        unlink(t);
        io_file_err(err, errlen, "rename %s: %s", path, strerror(e));
        free(t);
        return 0;
    }
    free(t);
    return 1;
}

static int io_name_cmp(const void *a, const void *b) {
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

int mb_fio_list_directory(const char *path, char ***out_names,
                          size_t *out_count, char *err, size_t errlen) {
    if (err && errlen) err[0] = '\0';
    if (out_names) *out_names = NULL;
    if (out_count) *out_count = 0;
    if (!path || !*path || !out_names || !out_count) {
        io_file_err(err, errlen, "invalid list arguments");
        return 0;
    }
    DIR *d = opendir(path);
    if (!d) {
        io_file_err(err, errlen, "opendir %s: %s", path, strerror(errno));
        return 0;
    }
    size_t cap = 8, count = 0;
    char **names = (char **)calloc(cap, sizeof(char *));
    if (!names) {
        closedir(d);
        io_file_err(err, errlen, "out of memory");
        return 0;
    }
    errno = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        if (count == cap) {
            size_t ncap = cap * 2;
            char **nn = (char **)realloc(names, ncap * sizeof(char *));
            if (!nn) {
                for (size_t i = 0; i < count; i++) free(names[i]);
                free(names);
                closedir(d);
                io_file_err(err, errlen, "out of memory");
                return 0;
            }
            names = nn;
            cap = ncap;
        }
        names[count] = strdup(de->d_name);
        if (!names[count]) {
            for (size_t i = 0; i < count; i++) free(names[i]);
            free(names);
            closedir(d);
            io_file_err(err, errlen, "out of memory");
            return 0;
        }
        count++;
    }
    int read_err = errno;
    closedir(d);
    if (read_err != 0) {
        for (size_t i = 0; i < count; i++) free(names[i]);
        free(names);
        io_file_err(err, errlen, "readdir %s: %s", path, strerror(read_err));
        return 0;
    }
    if (count > 1) qsort(names, count, sizeof(char *), io_name_cmp);
    *out_names = names;
    *out_count = count;
    return 1;
}

void mb_fio_free_list(char **names, size_t count) {
    if (!names) return;
    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);
}

/* ------------------------------------------------------------ NSFileManager */

static mb_class_t *g_file_manager_cls;
static void *g_file_manager;

static u64 fm_defaultManager(ARGS6) {
    UNUSED6;
    if (!g_file_manager) {
        mb_class_t *cls = (mb_class_t *)P(self);
        if (!cls) cls = g_file_manager_cls;
        g_file_manager = mb_objc_alloc_raw(cls, 0);
    }
    return U(g_file_manager);
}

static u64 fm_fileExists(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    size_t len = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &len);
    if (!path || len == 0) return 0;
    return (u64)mb_fio_file_exists(path);
}

static u64 fm_createDir(ARGS6) {
    (void)sel;
    char msg[256] = {0};
    mb_h_io_clear_error((void *)(uintptr_t)a5);
    size_t len = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &len);
    if (!path || len == 0) {
        mb_h_io_set_error((void *)(uintptr_t)a5, 512,
                          "createDirectoryAtPath: nil path");
        return 0;
    }
    if (!mb_fio_create_directory(path, a3 != 0, msg, sizeof(msg))) {
        mb_h_io_set_error((void *)(uintptr_t)a5, 512, "%s",
                          msg[0] ? msg : "cannot create directory");
        return 0;
    }
    return 1;
}

static u64 fm_createDirAttrs(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    char msg[256] = {0};
    size_t len = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &len);
    if (!path || len == 0) return 0;
    return (u64)mb_fio_create_directory(path, 0, msg, sizeof(msg));
}

static u64 fm_removeItem(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    char msg[256] = {0};
    mb_h_io_clear_error((void *)(uintptr_t)a3);
    size_t len = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &len);
    if (!path || len == 0) {
        mb_h_io_set_error((void *)(uintptr_t)a3, 512,
                          "removeItemAtPath: nil path");
        return 0;
    }
    if (!mb_fio_remove_item(path, msg, sizeof(msg))) {
        mb_h_io_set_error((void *)(uintptr_t)a3, 512, "%s",
                          msg[0] ? msg : "cannot remove item");
        return 0;
    }
    return 1;
}

static u64 fm_contents(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    char msg[256] = {0};
    mb_h_io_clear_error((void *)(uintptr_t)a3);
    size_t len = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &len);
    if (!path || len == 0) {
        mb_h_io_set_error((void *)(uintptr_t)a3, 256,
                          "contentsOfDirectoryAtPath: nil path");
        return 0;
    }
    char **names = NULL;
    size_t count = 0;
    if (!mb_fio_list_directory(path, &names, &count, msg, sizeof(msg))) {
        mb_h_io_set_error((void *)(uintptr_t)a3, 256, "%s",
                          msg[0] ? msg : "cannot list directory");
        return 0;
    }
    const void **items = NULL;
    if (count) {
        items = (const void **)calloc(count, sizeof(void *));
        if (!items) {
            mb_fio_free_list(names, count);
            mb_h_io_set_error((void *)(uintptr_t)a3, 256, "out of memory");
            return 0;
        }
        for (size_t i = 0; i < count; i++)
            items[i] = mb_h_io_string(names[i]);
    }
    void *arr = mb_h_io_array(items, count);
    free(items);
    mb_fio_free_list(names, count);
    if (!arr)
        mb_h_io_set_error((void *)(uintptr_t)a3, 256,
                          "cannot create result array");
    return U(arr);
}

static const mb_host_method_t *fm_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"fileExistsAtPath:", "c24@0:8@16", (void *)fm_fileExists},
        {"createDirectoryAtPath:withIntermediateDirectories:attributes:error:",
         "c48@0:8@16c24@32^@40", (void *)fm_createDir},
        {"createDirectoryAtPath:attributes:", "c32@0:8@16@24",
         (void *)fm_createDirAttrs},
        {"removeItemAtPath:error:", "c32@0:8@16^@24", (void *)fm_removeItem},
        {"contentsOfDirectoryAtPath:error:", "@32@0:8@16^@24",
         (void *)fm_contents},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *fm_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"defaultManager", "@16@0:8", (void *)fm_defaultManager},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_file_manager(void) {
    if (g_file_manager_cls) return g_file_manager_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_file_manager_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSFileManager", (void *)super, 8, fm_instance_methods(),
        fm_class_methods());
    return g_file_manager_cls;
}

void *NSFileManager_class(void) {
    return (void *)mb_h_io_register_file_manager();
}

/* ------------------------------------------------------------ NSData file ops */

static u64 nd_io_dataWithContentsOfFile(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    size_t plen = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &plen);
    if (!path || plen == 0) return 0;
    uint8_t *bytes = NULL;
    size_t len = 0;
    char msg[256] = {0};
    if (!mb_fio_read_file(path, &bytes, &len, msg, sizeof(msg))) return 0;
    void *data = mb_h_io_data(bytes, len);
    free(bytes);
    return U(data);
}

static u64 nd_io_writeToFileAtomically(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    const uint8_t *bytes = NULL;
    size_t len = 0;
    if (!mb_h_io_data_get(P(self), &bytes, &len)) return 0;
    size_t plen = 0;
    const char *path = mb_h_io_cstr_obj(P(a2), &plen);
    if (!path || plen == 0) return 0;
    char msg[256] = {0};
    return (u64)mb_fio_write_file(path, bytes, len, a3 != 0, msg,
                                  sizeof(msg));
}

static const mb_host_method_t *nsdata_io_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"writeToFile:atomically:", "c32@0:8@16c24",
         (void *)nd_io_writeToFileAtomically},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *nsdata_io_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"dataWithContentsOfFile:", "@24@0:8@16",
         (void *)nd_io_dataWithContentsOfFile},
        {NULL, NULL, NULL}
    };
    return m;
}

void mb_h_io_register_nsdata_methods(void) {
    static int added;
    if (added) return;
    mb_objc_runtime_init();
    mb_class_t *cls = mb_foundation_nsdata_class();
    if (!cls) return;
    added = 1;
    mb_objc_host_add_methods(cls, 0, nsdata_io_instance_methods());
    mb_objc_host_add_methods(cls, 1, nsdata_io_class_methods());
}

/* ------------------------------------------------------------ init / lookup */

void mb_foundation_io_init(void) {
    static int started;
    if (started) return;
    started = 1;
    mb_objc_runtime_init();
    mb_foundation_init();
    mb_h_io_register_file_manager();
    mb_h_io_register_nsdata_methods();
    (void)mb_h_io_register_url();
    (void)mb_h_io_register_plist();
    (void)mb_h_io_register_nsnull();
    (void)mb_h_io_register_json();
    (void)mb_h_io_register_user_defaults();
    (void)mb_h_io_register_bundle();
    (void)mb_h_io_register_date();
    (void)mb_h_io_register_regex();
    /* Wave 3 classes (DH3.1..DH3.7). */
    (void)mb_h_io_keyed_register_archiver();
    (void)mb_h_io_keyed_register_unarchiver();
    (void)mb_h_io_register_value();
    (void)mb_h_io_register_index_set();
    (void)mb_h_io_register_locale();
    (void)mb_h_io_register_timezone();
    (void)mb_h_io_register_date_components();
    (void)mb_h_io_register_calendar();
    (void)mb_h_io_register_date_formatter();
    (void)mb_h_io_register_number_formatter();
    (void)mb_h_io_register_process_info();
    (void)mb_h_io_register_file_handle();
    (void)mb_h_io_register_timer();
    mb_h_io_register_nsrunloop_additions();
    (void)mb_h_io_register_url_request();
    (void)mb_h_io_register_mutable_url_request();
    (void)mb_h_io_register_url_response();
    (void)mb_h_io_register_http_url_response();
    (void)mb_h_io_register_url_session_task();
    (void)mb_h_io_register_url_session();
}

void mb_h_io_add_methods(void *cls, int is_meta, const void *methods) {
    if (!cls || !methods) return;
    mb_objc_runtime_init();
    mb_objc_host_add_methods((mb_class_t *)cls, is_meta,
                             (const mb_host_method_t *)methods);
}

void *mb_foundation_io_class_named(const char *name) {
    if (!name) return NULL;
    mb_foundation_io_init();
    if (strcmp(name, "NSFileManager") == 0) return NSFileManager_class();
    if (strcmp(name, "NSURL") == 0) return NSURL_class();
    if (strcmp(name, "NSPropertyListSerialization") == 0)
        return NSPropertyListSerialization_class();
    if (strcmp(name, "NSJSONSerialization") == 0)
        return NSJSONSerialization_class();
    if (strcmp(name, "NSUserDefaults") == 0) return NSUserDefaults_class();
    if (strcmp(name, "NSBundle") == 0) return NSBundle_class();
    if (strcmp(name, "NSDate") == 0) return NSDate_class();
    if (strcmp(name, "NSRegularExpression") == 0)
        return NSRegularExpression_class();
    if (strcmp(name, "NSNull") == 0) return NSNull_class();
    /* Wave 3 classes. */
    if (strcmp(name, "NSKeyedArchiver") == 0) return NSKeyedArchiver_class();
    if (strcmp(name, "NSKeyedUnarchiver") == 0) return NSKeyedUnarchiver_class();
    if (strcmp(name, "NSValue") == 0) return NSValue_class();
    if (strcmp(name, "NSIndexSet") == 0) return NSIndexSet_class();
    if (strcmp(name, "NSDateFormatter") == 0) return NSDateFormatter_class();
    if (strcmp(name, "NSNumberFormatter") == 0) return NSNumberFormatter_class();
    if (strcmp(name, "NSLocale") == 0) return NSLocale_class();
    if (strcmp(name, "NSTimeZone") == 0) return NSTimeZone_class();
    if (strcmp(name, "NSCalendar") == 0) return NSCalendar_class();
    if (strcmp(name, "NSDateComponents") == 0) return NSDateComponents_class();
    if (strcmp(name, "NSProcessInfo") == 0) return NSProcessInfo_class();
    if (strcmp(name, "NSFileHandle") == 0) return NSFileHandle_class();
    if (strcmp(name, "NSTimer") == 0) return NSTimer_class();
    if (strcmp(name, "NSURLRequest") == 0) return NSURLRequest_class();
    if (strcmp(name, "NSMutableURLRequest") == 0)
        return NSMutableURLRequest_class();
    if (strcmp(name, "NSURLResponse") == 0) return NSURLResponse_class();
    if (strcmp(name, "NSHTTPURLResponse") == 0)
        return NSHTTPURLResponse_class();
    if (strcmp(name, "NSURLSession") == 0) return NSURLSession_class();
    if (strcmp(name, "NSURLSessionTask") == 0) return NSURLSessionTask_class();
    return NULL;
}

typedef struct {
    const char *name;
    void *addr;
} mb_io_sym_t;

#define IO_SYM(n, f) { n, (void *)(f) }

void *mb_foundation_io_lookup_symbol(const char *name) {
    if (!name) return NULL;
    mb_foundation_io_init();
    static const char class_pfx[] = "_OBJC_CLASS_$_";
    static const char meta_pfx[] = "_OBJC_METACLASS_$_";
    if (strncmp(name, class_pfx, sizeof(class_pfx) - 1) == 0)
        return mb_foundation_io_class_named(name + sizeof(class_pfx) - 1);
    if (strncmp(name, meta_pfx, sizeof(meta_pfx) - 1) == 0) {
        mb_class_t *c = (mb_class_t *)mb_foundation_io_class_named(
            name + sizeof(meta_pfx) - 1);
        return c ? (void *)c->isa : NULL;
    }
    static const mb_io_sym_t tab[] = {
        IO_SYM("_mb_fio_file_exists", mb_fio_file_exists),
        IO_SYM("_mb_fio_create_directory", mb_fio_create_directory),
        IO_SYM("_mb_fio_remove_item", mb_fio_remove_item),
        IO_SYM("_mb_fio_read_file", mb_fio_read_file),
        IO_SYM("_mb_fio_write_file", mb_fio_write_file),
        IO_SYM("_mb_fio_list_directory", mb_fio_list_directory),
        IO_SYM("_mb_fio_free_list", mb_fio_free_list),
        IO_SYM("_mb_fio_date_now", mb_fio_date_now),
        IO_SYM("_mb_fio_format_date_utc", mb_fio_format_date_utc),
        IO_SYM("_mb_fio_parse_date_iso8601", mb_fio_parse_date_iso8601),
        IO_SYM("_mb_fio_regex_count", mb_fio_regex_count),
        IO_SYM("_mb_fio_keyed_archive_available",
               mb_fio_keyed_archive_available),
        IO_SYM("_mb_fio_keyed_unarchive_top", mb_fio_keyed_unarchive_top),
        IO_SYM("_mb_fio_keyed_free_top", mb_fio_keyed_free_top),
        IO_SYM("_mb_foundation_io_class_named", mb_foundation_io_class_named),
        IO_SYM("_mb_foundation_io_init", mb_foundation_io_init),
        {NULL, NULL}
    };
    for (size_t i = 0; tab[i].name; i++)
        if (strcmp(name, tab[i].name) == 0) return tab[i].addr;
    return NULL;
}
