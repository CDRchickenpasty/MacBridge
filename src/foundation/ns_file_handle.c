/*
 * ns_file_handle.c — NSFileHandle over a host file descriptor (agent H,
 * Wave 3; DH3.6).  No exceptions: read/seek/close errors return
 * nil/0/empty data; writeData: has the void signature and ignores a
 * write error (documented).  fileHandleForWritingAtPath: creates or
 * truncates the file (documented deviation).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define FH_MAX_READ (64u * 1024u * 1024u)

typedef struct {
    mb_class_t *isa;
    int64_t fd;
    int64_t closed;
} fh_obj_t;

static mb_class_t *g_fh_cls;

static mb_class_t *fh_cls(void) {
    if (!g_fh_cls) mb_h_io_register_file_handle();
    return g_fh_cls;
}

static void *fh_make(int fd) {
    mb_class_t *cls = fh_cls();
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    fh_obj_t *h = (fh_obj_t *)obj;
    h->fd = fd;
    h->closed = 0;
    return objc_autorelease(obj);
}

static void *fh_path_cstr(void *obj, size_t *len_out) {
    if (!obj || !mb_nsstring_is_obj(obj)) return NULL;
    const char *s = mb_h_io_nsstring_cstr(obj, len_out);
    if (!s || strchr(s, '\0') == NULL) return (void *)s;
    return (void *)s;
}

static u64 fh_class_reading(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    size_t len = 0;
    const char *path = fh_path_cstr(P(a2), &len);
    if (!path || len == 0) return 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    void *h = fh_make(fd);
    if (!h) { close(fd); return 0; }
    return U(h);
}

static u64 fh_class_writing(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    size_t len = 0;
    const char *path = fh_path_cstr(P(a2), &len);
    if (!path || len == 0) return 0;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return 0;
    void *h = fh_make(fd);
    if (!h) { close(fd); return 0; }
    return U(h);
}

static int fh_valid(void *self) {
    if (!self || object_getClass(self) != (void *)fh_cls()) return 0;
    fh_obj_t *h = (fh_obj_t *)self;
    return !h->closed && h->fd >= 0;
}

static u64 fh_fd(ARGS6) {
    UNUSED6;
    if (!fh_valid(P(self))) return (u64)(int64_t)-1;
    return (u64)(int64_t)((fh_obj_t *)P(self))->fd;
}

static void *fh_read_n(void *self, size_t want, size_t *got_out) {
    *got_out = 0;
    if (!fh_valid(self) || want > FH_MAX_READ) return NULL;
    fh_obj_t *h = (fh_obj_t *)self;
    uint8_t *buf = (uint8_t *)malloc(want ? want : 1);
    if (!buf) return NULL;
    size_t got = 0;
    while (got < want) {
        ssize_t r = read((int)h->fd, buf + got, want - got);
        if (r < 0) {
            if (errno == EINTR) continue;
            free(buf);
            return NULL;
        }
        if (r == 0) break;
        got += (size_t)r;
    }
    void *data = mb_h_io_data(buf, got);
    free(buf);
    if (!data) return NULL;
    *got_out = got;
    return data;
}

static u64 fh_read_length(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    size_t got = 0;
    void *data = fh_read_n(P(self), (size_t)a2, &got);
    return data ? U(data) : 0;
}

static u64 fh_read_to_eof(ARGS6) {
    UNUSED6;
    if (!fh_valid(P(self))) return 0;
    fh_obj_t *h = (fh_obj_t *)P(self);
    size_t cap = 4096, len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) return 0;
    for (;;) {
        if (len == cap) {
            if (cap >= FH_MAX_READ) { free(buf); return 0; }
            size_t ncap = cap * 2;
            if (ncap > FH_MAX_READ) ncap = FH_MAX_READ;
            uint8_t *nb = (uint8_t *)realloc(buf, ncap);
            if (!nb) { free(buf); return 0; }
            buf = nb;
            cap = ncap;
        }
        ssize_t r = read((int)h->fd, buf + len, cap - len);
        if (r < 0) {
            if (errno == EINTR) continue;
            free(buf);
            return 0;
        }
        if (r == 0) break;
        len += (size_t)r;
    }
    void *data = mb_h_io_data(buf, len);
    free(buf);
    return data ? U(data) : 0;
}

static u64 fh_write_data(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!fh_valid(P(self))) return 0;
    const uint8_t *bytes = NULL;
    size_t len = 0;
    if (!mb_h_io_data_get(P(a2), &bytes, &len)) return 0;
    fh_obj_t *h = (fh_obj_t *)P(self);
    size_t done = 0;
    while (done < len) {
        ssize_t w = write((int)h->fd, bytes + done, len - done);
        if (w < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        done += (size_t)w;
    }
    return 0;
}

static u64 fh_seek(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!fh_valid(P(self))) return 0;
    fh_obj_t *h = (fh_obj_t *)P(self);
    (void)lseek((int)h->fd, (off_t)(int64_t)a2, SEEK_SET);
    return 0;
}

static u64 fh_offset(ARGS6) {
    UNUSED6;
    if (!fh_valid(P(self))) return 0;
    fh_obj_t *h = (fh_obj_t *)P(self);
    off_t off = lseek((int)h->fd, 0, SEEK_CUR);
    return off < 0 ? 0 : (u64)off;
}

static u64 fh_close(ARGS6) {
    UNUSED6;
    if (!P(self) || object_getClass(P(self)) != (void *)fh_cls()) return 0;
    fh_obj_t *h = (fh_obj_t *)P(self);
    if (!h->closed && h->fd >= 0) {
        close((int)h->fd);
        h->fd = -1;
        h->closed = 1;
    }
    return 0;
}

static const mb_host_method_t *fh_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"fileDescriptor", "i16@0:8", (void *)fh_fd},
        {"readDataOfLength:", "@24@0:8Q16", (void *)fh_read_length},
        {"readDataToEndOfFile", "@16@0:8", (void *)fh_read_to_eof},
        {"writeData:", "v24@0:8@16", (void *)fh_write_data},
        {"seekToFileOffset:", "v24@0:8Q16", (void *)fh_seek},
        {"offsetInFile", "Q16@0:8", (void *)fh_offset},
        {"closeFile", "v16@0:8", (void *)fh_close},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *fh_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"fileHandleForReadingAtPath:", "@24@0:8@16",
         (void *)fh_class_reading},
        {"fileHandleForWritingAtPath:", "@24@0:8@16",
         (void *)fh_class_writing},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_file_handle(void) {
    if (g_fh_cls) return g_fh_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_fh_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSFileHandle", (void *)super, 24, fh_instance_methods(),
        fh_class_methods());
    return g_fh_cls;
}

void *NSFileHandle_class(void) {
    return (void *)mb_h_io_register_file_handle();
}
