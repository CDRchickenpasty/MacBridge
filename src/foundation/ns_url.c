/*
 * ns_url.c — NSURL file URLs (Wave 2) plus URLWithString:, absoluteString,
 * scheme, host, port, query and HTTP/file path access (Wave 3, DH3.3).
 * No percent-decoding, no standardizedURL; the path/query text is stored
 * as written.  Invalid URL strings return nil.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_url_cls;

static int url_strcaseeq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static char *url_dup_guest(const char *s, size_t len) {
    char *g = (char *)mb_objc_guest_alloc(len + 1);
    if (!g) return NULL;
    if (len) memcpy(g, s, len);
    g[len] = 0;
    return g;
}

static void *url_make(u64 self, const char *path, size_t plen,
                      const char *scheme, size_t slen,
                      const char *host, size_t hlen,
                      const char *query, size_t qlen, long port) {
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_url_cls;
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_h_io_url_t *u = (mb_h_io_url_t *)obj;
    u->port = port;
    if (path) u->path = url_dup_guest(path, plen);
    if (scheme) u->scheme = url_dup_guest(scheme, slen);
    if (host) u->host = url_dup_guest(host, hlen);
    if (query) u->query = url_dup_guest(query, qlen);
    if ((path && !u->path) || (scheme && !u->scheme) ||
        (host && !u->host) || (query && !u->query)) {
        objc_release(obj);
        return NULL;
    }
    return obj;
}

static void *url_with_path(u64 self, const char *path, size_t len) {
    return url_make(self, path, len, "file", 4, NULL, 0, NULL, 0, -1);
}

static int url_parse_port(const char *s, size_t len, long *port_out) {
    if (len == 0 || len > 5) return 0;
    long v = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10 + (s[i] - '0');
        if (v > 65535) return 0;
    }
    *port_out = v;
    return 1;
}

static void *url_from_string(u64 self, const char *s, size_t len) {
    if (!s || len == 0 || len > 8192) return NULL;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c <= 0x20 || c == 0x7F) return NULL;
    }
    size_t sep = 0;
    int found = 0;
    for (size_t i = 0; i + 2 < len; i++) {
        if (s[i] == ':' && s[i + 1] == '/' && s[i + 2] == '/') {
            sep = i;
            found = 1;
            break;
        }
    }
    if (!found || sep == 0 || sep > 15) return NULL;
    for (size_t i = 0; i < sep; i++) {
        char c = s[i];
        if (!isalnum((unsigned char)c) && c != '+' && c != '-' && c != '.')
            return NULL;
    }
    const char *scheme = s;
    size_t slen = sep;
    size_t pos = sep + 3;
    size_t astart = pos;
    while (pos < len && s[pos] != '/' && s[pos] != '?' && s[pos] != '#')
        pos++;
    size_t alen = pos - astart;
    const char *auth = s + astart;
    for (size_t i = 0; i < alen; i++) {
        if (auth[i] == '@') {
            auth += i + 1;
            alen -= i + 1;
            break;
        }
    }
    const char *host = auth;
    size_t hlen = alen;
    long port = -1;
    if (alen > 0 && auth[0] == '[') {
        const char *rb = (const char *)memchr(auth, ']', alen);
        if (!rb) return NULL;
        hlen = (size_t)(rb - auth) + 1;
        if (hlen < alen) {
            if (auth[hlen] != ':') return NULL;
            if (!url_parse_port(auth + hlen + 1, alen - hlen - 1, &port))
                return NULL;
        }
    } else {
        const char *colon = (const char *)memchr(auth, ':', alen);
        if (colon) {
            hlen = (size_t)(colon - auth);
            if (!url_parse_port(colon + 1, alen - hlen - 1, &port))
                return NULL;
        }
    }
    int is_file = scheme && slen == 4 &&
                  tolower((unsigned char)scheme[0]) == 'f' &&
                  tolower((unsigned char)scheme[1]) == 'i' &&
                  tolower((unsigned char)scheme[2]) == 'l' &&
                  tolower((unsigned char)scheme[3]) == 'e';
    if (!is_file && hlen == 0) return NULL;
    const char *path = is_file ? "" : "/";
    size_t plen = is_file ? 0 : 1;
    if (pos < len && s[pos] == '/') {
        size_t ps = pos;
        while (pos < len && s[pos] != '?' && s[pos] != '#') pos++;
        path = s + ps;
        plen = pos - ps;
    }
    const char *query = NULL;
    size_t qlen = 0;
    if (pos < len && s[pos] == '?') {
        size_t qs = ++pos;
        while (pos < len && s[pos] != '#') pos++;
        query = s + qs;
        qlen = pos - qs;
    }
    return url_make(self, path, plen, scheme, slen, host, hlen, query, qlen,
                    port);
}

static u64 url_class_URLWithString(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s) return 0;
    void *o = url_from_string(self, s, len);
    return U(o ? objc_autorelease(o) : NULL);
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
    mb_h_io_url_t *u = (mb_h_io_url_t *)P(self);
    if (!u) return 0;
    if (!u->scheme) return 1;
    return url_strcaseeq(u->scheme, "file") ? 1 : 0;
}

static u64 url_scheme(ARGS6) {
    UNUSED6;
    mb_h_io_url_t *u = (mb_h_io_url_t *)P(self);
    if (!u || !u->scheme) return 0;
    return U(mb_h_io_string(u->scheme));
}

static u64 url_host(ARGS6) {
    UNUSED6;
    mb_h_io_url_t *u = (mb_h_io_url_t *)P(self);
    if (!u || !u->host) return 0;
    return U(mb_h_io_string(u->host));
}

static u64 url_port(ARGS6) {
    UNUSED6;
    mb_h_io_url_t *u = (mb_h_io_url_t *)P(self);
    if (!u || u->port < 0) return 0;
    return U(mb_h_io_number_ll((long long)u->port));
}

static u64 url_query(ARGS6) {
    UNUSED6;
    mb_h_io_url_t *u = (mb_h_io_url_t *)P(self);
    if (!u || !u->query) return 0;
    return U(mb_h_io_string(u->query));
}

static u64 url_absolute_string(ARGS6) {
    UNUSED6;
    mb_h_io_url_t *u = (mb_h_io_url_t *)P(self);
    if (!u || !u->scheme) return 0;
    size_t cap = strlen(u->scheme) + 3 + (u->host ? strlen(u->host) : 0) +
                 (u->port >= 0 ? 8 : 0) + (u->path ? strlen(u->path) : 0) +
                 (u->query ? strlen(u->query) + 1 : 0) + 1;
    char *buf = (char *)malloc(cap);
    if (!buf) return 0;
    size_t o = 0;
    size_t n = strlen(u->scheme);
    memcpy(buf + o, u->scheme, n); o += n;
    buf[o++] = ':'; buf[o++] = '/'; buf[o++] = '/';
    if (u->host) {
        n = strlen(u->host);
        memcpy(buf + o, u->host, n); o += n;
    }
    if (u->port >= 0) {
        int k = snprintf(buf + o, cap - o, ":%ld", u->port);
        if (k > 0) o += (size_t)k;
    }
    if (u->path) {
        n = strlen(u->path);
        memcpy(buf + o, u->path, n); o += n;
    }
    if (u->query) {
        buf[o++] = '?';
        n = strlen(u->query);
        memcpy(buf + o, u->query, n); o += n;
    }
    buf[o] = 0;
    void *s = mb_h_io_string_len(buf, o);
    free(buf);
    return U(s);
}

static const mb_host_method_t *url_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"path", "@16@0:8", (void *)url_path},
        {"isFileURL", "c16@0:8", (void *)url_isFileURL},
        {"absoluteString", "@16@0:8", (void *)url_absolute_string},
        {"scheme", "@16@0:8", (void *)url_scheme},
        {"host", "@16@0:8", (void *)url_host},
        {"port", "@16@0:8", (void *)url_port},
        {"query", "@16@0:8", (void *)url_query},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *url_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"fileURLWithPath:", "@24@0:8@16", (void *)url_fileURLWithPath},
        {"fileURLWithPath:isDirectory:", "@32@0:8@16c24",
         (void *)url_fileURLWithPathIsDir},
        {"URLWithString:", "@24@0:8@16", (void *)url_class_URLWithString},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_url(void) {
    if (g_url_cls) return g_url_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_url_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSURL", (void *)super, 48, url_instance_methods(),
        url_class_methods());
    return g_url_cls;
}

void *NSURL_class(void) {
    return (void *)mb_h_io_register_url();
}
