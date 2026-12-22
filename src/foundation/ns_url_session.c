/*
 * ns_url_session.c — NSURLRequest/NSMutableURLRequest, NSURLResponse/
 * NSHTTPURLResponse, NSURLSession and NSURLSessionTask with a plain
 * HTTP/1.1 client over Linux host sockets (agent H, Wave 3; DH3.3).
 *
 * Only http:// is supported; https:// and other schemes complete with
 * NSURLErrorUnsupportedURL (no TLS/OpenSSL).  The exchange runs
 * synchronously in -resume on the calling thread and the completion
 * block is invoked once before -resume returns (no worker thread, no
 * delegate).  Content-Length or EOF-delimited bodies; a chunked
 * response is an explicit NSError.  No redirects, cookies or cache.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <strings.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define HTTP_MAX_BODY (64u * 1024u * 1024u)
#define HTTP_TIMEOUT_MS 10000
#define HTTP_ERR_DOMAIN "NSURLErrorDomain"
#define HTTP_ERR_BAD_URL (-1000)
#define HTTP_ERR_TIMED_OUT (-1001)
#define HTTP_ERR_UNSUPPORTED_URL (-1002)
#define HTTP_ERR_CANNOT_FIND_HOST (-1003)
#define HTTP_ERR_CANNOT_CONNECT (-1004)
#define HTTP_ERR_CONNECTION_LOST (-1005)
#define HTTP_ERR_BAD_SERVER (-1015)
#define HTTP_ERR_CANNOT_PARSE (-1017)

typedef struct {
    mb_class_t *isa;
    void *url;
    char *method;
    void *body;
    void *headers;
} req_obj_t;

typedef struct {
    mb_class_t *isa;
    void *url;
    void *mime;
    int64_t expected_length;
    void *encoding;
} resp_obj_t;

typedef struct {
    mb_class_t *isa;
    void *url;
    void *mime;
    int64_t expected_length;
    void *encoding;
    int64_t status;
    void *headers;
} http_resp_obj_t;

typedef struct {
    mb_class_t *isa;
    void *request;
    void *response;
    void *error;
    void *completion;
    int64_t state;
    int64_t cancelled;
    int64_t done;
} task_obj_t;

static mb_class_t *g_req_cls;
static mb_class_t *g_mreq_cls;
static mb_class_t *g_resp_cls;
static mb_class_t *g_http_resp_cls;
static mb_class_t *g_task_cls;
static mb_class_t *g_session_cls;
static void *g_session_singleton;

static char *http_dup_guest(const char *s, size_t len) {
    char *g = (char *)mb_objc_guest_alloc(len + 1);
    if (!g) return NULL;
    if (len) memcpy(g, s, len);
    g[len] = 0;
    return g;
}

static int http_streq_ci(const char *a, const char *b) {
    if (!a || !b) return 0;
    return strcasecmp(a, b) == 0;
}

static void *req_make(mb_class_t *cls, void *url) {
    if (!cls) return NULL;
    if (!url || object_getClass(url) != NSURL_class()) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    req_obj_t *r = (req_obj_t *)obj;
    r->url = objc_retain(url);
    r->method = http_dup_guest("GET", 3);
    if (!r->method) { objc_release(obj); return NULL; }
    return objc_autorelease(obj);
}

static void *req_make_default(void *self, void *url) {
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_req_cls;
    return req_make(cls, url);
}

static u64 req_class_with_url(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *o = req_make_default(self, P(a2));
    return o ? U(o) : 0;
}

static u64 req_get_url(ARGS6) {
    UNUSED6;
    if (!P(self)) return 0;
    req_obj_t *r = (req_obj_t *)P(self);
    return U(r->url);
}

static u64 req_get_method(ARGS6) {
    UNUSED6;
    req_obj_t *r = (req_obj_t *)P(self);
    if (!r || !r->method) return 0;
    return U(mb_h_io_string(r->method));
}

static u64 req_get_body(ARGS6) {
    UNUSED6;
    req_obj_t *r = (req_obj_t *)P(self);
    return r ? U(r->body) : 0;
}

static u64 req_get_headers(ARGS6) {
    UNUSED6;
    req_obj_t *r = (req_obj_t *)P(self);
    return r ? U(r->headers) : 0;
}

static void *http_header_lookup(void *dict, void *key_obj) {
    if (!dict || !key_obj || !mb_nsstring_is_obj(key_obj)) return NULL;
    size_t klen = 0;
    const char *k = mb_h_io_nsstring_cstr(key_obj, &klen);
    if (!k) return NULL;
    void **keys = NULL, **vals = NULL;
    size_t count = 0;
    if (!mb_h_io_dict_get(dict, &keys, &vals, &count)) return NULL;
    for (size_t i = 0; i < count; i++) {
        void *hk = keys ? keys[i] : NULL;
        if (!hk || !mb_nsstring_is_obj(hk)) continue;
        size_t hlen = 0;
        const char *hs = mb_h_io_nsstring_cstr(hk, &hlen);
        if (!hs || hlen != klen) continue;
        if (strncasecmp(hs, k, klen) == 0) return vals ? vals[i] : NULL;
    }
    return NULL;
}

static u64 req_value_for_header(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    req_obj_t *r = (req_obj_t *)P(self);
    if (!r || !r->headers) return 0;
    return U(http_header_lookup(r->headers, P(a2)));
}

static u64 mreq_set_url(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    req_obj_t *r = (req_obj_t *)P(self);
    void *url = P(a2);
    if (!r || !url || object_getClass(url) != NSURL_class()) return 0;
    objc_retain(url);
    if (r->url) objc_release(r->url);
    r->url = url;
    return 0;
}

static u64 mreq_set_method(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    req_obj_t *r = (req_obj_t *)P(self);
    if (!r || !a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *s = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!s || len == 0 || len > 31) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c <= 0x20 || c >= 0x7F) return 0;
    }
    char *g = http_dup_guest(s, len);
    if (!g) return 0;
    r->method = g;
    return 0;
}

static u64 mreq_set_body(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    req_obj_t *r = (req_obj_t *)P(self);
    if (!r) return 0;
    void *body = P(a2);
    if (body) {
        if (!mb_nsdata_is_obj(body)) return 0;
        objc_retain(body);
    }
    if (r->body) objc_release(r->body);
    r->body = body;
    return 0;
}

static u64 mreq_set_header(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    req_obj_t *r = (req_obj_t *)P(self);
    if (!r || !a2 || !a3) return 0;
    if (!mb_nsstring_is_obj(P(a2)) || !mb_nsstring_is_obj(P(a3))) return 0;
    if (!r->headers) {
        void *d = mb_h_io_mutable_dict_new();
        if (!d) return 0;
        r->headers = d;
    }
    mb_h_io_dict_set(r->headers, P(a3), P(a2));
    return 0;
}

/* -------------------------------------------------------------- responses */

static void *resp_make_base(mb_class_t *cls, void *url, void *mime,
                            int64_t expected, void *encoding,
                            int64_t status, void *headers) {
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    resp_obj_t *r = (resp_obj_t *)obj;
    r->url = url ? objc_retain(url) : NULL;
    r->mime = mime ? objc_retain(mime) : NULL;
    r->expected_length = expected;
    r->encoding = encoding ? objc_retain(encoding) : NULL;
    if (cls == g_http_resp_cls) {
        http_resp_obj_t *h = (http_resp_obj_t *)obj;
        h->status = status;
        h->headers = headers ? objc_retain(headers) : NULL;
    }
    return objc_autorelease(obj);
}

static void *resp_make_http(void *url, void *mime, int64_t expected,
                            void *encoding, int64_t status, void *headers) {
    if (!g_http_resp_cls) mb_h_io_register_http_url_response();
    return resp_make_base(g_http_resp_cls, url, mime, expected, encoding,
                          status, headers);
}

static u64 resp_get_url(ARGS6) {
    UNUSED6;
    resp_obj_t *r = (resp_obj_t *)P(self);
    return r ? U(r->url) : 0;
}

static u64 resp_get_mime(ARGS6) {
    UNUSED6;
    resp_obj_t *r = (resp_obj_t *)P(self);
    return r ? U(r->mime) : 0;
}

static u64 resp_get_expected(ARGS6) {
    UNUSED6;
    resp_obj_t *r = (resp_obj_t *)P(self);
    return r ? (u64)r->expected_length : (u64)(int64_t)-1;
}

static u64 resp_get_encoding(ARGS6) {
    UNUSED6;
    resp_obj_t *r = (resp_obj_t *)P(self);
    return r ? U(r->encoding) : 0;
}

static u64 http_resp_get_status(ARGS6) {
    UNUSED6;
    http_resp_obj_t *h = (http_resp_obj_t *)P(self);
    return h ? (u64)h->status : 0;
}

static u64 http_resp_get_headers(ARGS6) {
    UNUSED6;
    http_resp_obj_t *h = (http_resp_obj_t *)P(self);
    return h ? U(h->headers) : 0;
}

static u64 http_resp_value_for_header(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    http_resp_obj_t *h = (http_resp_obj_t *)P(self);
    if (!h || !h->headers) return 0;
    return U(http_header_lookup(h->headers, P(a2)));
}

/* --------------------------------------------------------- HTTP transport */

typedef struct {
    uint8_t *data;
    size_t len, cap;
    int failed;
} hdata_t;

static int hdata_append(hdata_t *d, const void *p, size_t n) {
    if (d->failed) return 0;
    if (n > HTTP_MAX_BODY || d->len > HTTP_MAX_BODY - n) {
        d->failed = 1;
        return 0;
    }
    if (d->len + n > d->cap) {
        size_t cap = d->cap ? d->cap : 1024;
        while (cap < d->len + n) cap *= 2;
        if (cap > HTTP_MAX_BODY) cap = HTTP_MAX_BODY;
        uint8_t *nb = (uint8_t *)realloc(d->data, cap);
        if (!nb) { d->failed = 1; return 0; }
        d->data = nb;
        d->cap = cap;
    }
    if (n) memcpy(d->data + d->len, p, n);
    d->len += n;
    return 1;
}

static int http_wait_fd(int fd, short events, char *err, size_t errlen) {
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = events;
    pfd.revents = 0;
    for (;;) {
        int r = poll(&pfd, 1, HTTP_TIMEOUT_MS);
        if (r < 0) {
            if (errno == EINTR) continue;
            snprintf(err, errlen, "poll failed: %s", strerror(errno));
            return 0;
        }
        if (r == 0) {
            snprintf(err, errlen, "request timed out");
            return -2;
        }
        if (pfd.revents & (POLLERR | POLLNVAL)) {
            snprintf(err, errlen, "socket error");
            return 0;
        }
        return 1;
    }
}

static int http_connect(const char *host, long port, int *fd_out, int *errcode,
                        char *err, size_t errlen) {
    *fd_out = -1;
    *errcode = HTTP_ERR_CANNOT_CONNECT;
    char portstr[16];
    snprintf(portstr, sizeof(portstr), "%ld", port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    int gai = getaddrinfo(host, portstr, &hints, &res);
    if (gai != 0 || !res) {
        *errcode = (gai == EAI_NONAME)
                       ? HTTP_ERR_CANNOT_FIND_HOST
                       : HTTP_ERR_CANNOT_CONNECT;
        snprintf(err, errlen, "cannot resolve host: %s", gai_strerror(gai));
        return 0;
    }
    int last_err = 0;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) { last_err = errno; continue; }
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int cr = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (cr != 0 && errno != EINPROGRESS) {
            last_err = errno;
            close(fd);
            continue;
        }
        if (cr != 0) {
            char werr[128] = {0};
            int w = http_wait_fd(fd, POLLOUT, werr, sizeof(werr));
            if (w <= 0) {
                snprintf(err, errlen, "%s", werr[0] ? werr : "connect failed");
                if (w == -2) *errcode = HTTP_ERR_TIMED_OUT;
                close(fd);
                continue;
            }
            int so = 0;
            socklen_t so_len = sizeof(so);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so, &so_len) != 0 ||
                so != 0) {
                last_err = so ? so : errno;
                close(fd);
                continue;
            }
        }
        if (flags >= 0) (void)fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
        struct timeval tv;
        tv.tv_sec = HTTP_TIMEOUT_MS / 1000;
        tv.tv_usec = (HTTP_TIMEOUT_MS % 1000) * 1000;
        (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        freeaddrinfo(res);
        *fd_out = fd;
        *errcode = 0;
        return 1;
    }
    freeaddrinfo(res);
    snprintf(err, errlen, "cannot connect: %s",
             last_err ? strerror(last_err) : "no address");
    return 0;
}

static int http_send_all(int fd, const uint8_t *data, size_t len, char *err,
                         size_t errlen) {
    size_t done = 0;
    while (done < len) {
        ssize_t w = send(fd, data + done, len - done, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                snprintf(err, errlen, "send timed out");
                return -2;
            }
            snprintf(err, errlen, "send failed: %s", strerror(errno));
            return 0;
        }
        if (w == 0) { snprintf(err, errlen, "connection closed on send"); return 0; }
        done += (size_t)w;
    }
    return 1;
}

static int http_read_all(int fd, hdata_t *out, char *err, size_t errlen) {
    uint8_t buf[8192];
    for (;;) {
        ssize_t r = recv(fd, buf, sizeof(buf), 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                snprintf(err, errlen, "read timed out");
                return -2;
            }
            snprintf(err, errlen, "read failed: %s", strerror(errno));
            return 0;
        }
        if (r == 0) return 1;
        if (!hdata_append(out, buf, (size_t)r)) {
            snprintf(err, errlen, "response too large");
            return 0;
        }
    }
}

static char *http_trim_dup(const char *s, size_t len) {
    while (len && (s[0] == ' ' || s[0] == '\t')) { s++; len--; }
    while (len && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                   s[len - 1] == '\r' || s[len - 1] == '\n'))
        len--;
    return http_dup_guest(s, len);
}

static int http_parse_response(const uint8_t *raw, size_t len, void *url,
                               void **out_resp, uint8_t **out_body,
                               size_t *out_body_len, int *errcode, char *err,
                               size_t errlen) {
    *out_resp = NULL;
    *out_body = NULL;
    *out_body_len = 0;
    *errcode = HTTP_ERR_BAD_SERVER;
    size_t pos = 0;
    if (len < 12 || memcmp(raw, "HTTP/", 5) != 0) {
        snprintf(err, errlen, "invalid HTTP status line");
        return 0;
    }
    while (pos < len && raw[pos] != ' ') pos++;
    while (pos < len && raw[pos] == ' ') pos++;
    if (pos + 3 > len || raw[pos] < '1' || raw[pos] > '5' ||
        raw[pos + 1] < '0' || raw[pos + 1] > '9' ||
        raw[pos + 2] < '0' || raw[pos + 2] > '9') {
        snprintf(err, errlen, "invalid HTTP status code");
        return 0;
    }
    int status = (raw[pos] - '0') * 100 + (raw[pos + 1] - '0') * 10 +
                 (raw[pos + 2] - '0');
    while (pos < len && raw[pos] != '\n') pos++;
    if (pos >= len) { snprintf(err, errlen, "truncated status line"); return 0; }
    pos++;
    size_t hend = 0;
    int have_end = 0;
    for (size_t i = pos; i + 3 < len; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' &&
            raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            hend = i;
            have_end = 1;
            break;
        }
    }
    if (!have_end) { snprintf(err, errlen, "truncated HTTP headers"); return 0; }
    void *headers = mb_h_io_mutable_dict_new();
    char *mime = NULL;
    int64_t expected = -1;
    int chunked = 0;
    size_t hp = pos;
    while (hp < hend) {
        size_t ls = hp;
        while (hp < hend && raw[hp] != '\n') hp++;
        size_t le = hp;
        if (le > ls && raw[le - 1] == '\r') le--;
        hp++;
        size_t colon = ls;
        while (colon < le && raw[colon] != ':') colon++;
        if (colon == ls || colon >= le) continue;
        size_t nlen = colon - ls;
        char *name = http_dup_guest((const char *)raw + ls, nlen);
        char *value = http_trim_dup((const char *)raw + colon + 1,
                                    le - colon - 1);
        if (!name || !value) continue;
        if (headers) {
            void *k = mb_h_io_string(name);
            void *v = mb_h_io_string(value);
            if (k && v) mb_h_io_dict_set(headers, k, v);
        }
        if (http_streq_ci(name, "Content-Type")) {
            size_t mlen = strlen(value);
            for (size_t i = 0; i < mlen; i++) {
                if (value[i] == ';') { mlen = i; break; }
            }
            char *m = http_trim_dup(value, mlen);
            if (m) {
                void *ms = mb_h_io_string(m);
                if (ms) mime = ms;
            }
        } else if (http_streq_ci(name, "Content-Length")) {
            char *end = NULL;
            long long v = strtoll(value, &end, 10);
            if (end && *end == 0 && v >= 0) expected = (int64_t)v;
        } else if (http_streq_ci(name, "Transfer-Encoding")) {
            if (strcasestr(value, "chunked")) chunked = 1;
        }
    }
    if (chunked) {
        snprintf(err, errlen, "chunked transfer encoding is not supported");
        *errcode = HTTP_ERR_CANNOT_PARSE;
        return 0;
    }
    size_t body_start = hend + 4;
    size_t body_len = len - body_start;
    if (expected >= 0 && (uint64_t)expected < body_len)
        body_len = (size_t)expected;
    uint8_t *body = NULL;
    if (body_len) {
        body = (uint8_t *)malloc(body_len);
        if (!body) { snprintf(err, errlen, "out of memory"); return 0; }
        memcpy(body, raw + body_start, body_len);
    }
    void *resp = resp_make_http(url, mime, expected, NULL, status, headers);
    if (!resp) {
        free(body);
        snprintf(err, errlen, "out of memory");
        return 0;
    }
    *out_resp = resp;
    *out_body = body;
    *out_body_len = body_len;
    *errcode = 0;
    return 1;
}

static void task_complete(task_obj_t *t, void *data, void *response,
                          void *error) {
    t->state = NSURLSessionTaskStateCompleted;
    t->done = 1;
    if (response) t->response = objc_retain(response);
    if (error) t->error = objc_retain(error);
    void *block = t->completion;
    if (block) {
        void *invoke = NULL;
        memcpy(&invoke, (const unsigned char *)block + 16, sizeof(invoke));
        if (invoke)
            (void)mb_foundation_io_call_guest((uint64_t)(uintptr_t)invoke,
                                             U(block), U(data), U(response),
                                             U(error), NULL);
    }
}

static void *http_error(long code, const char *msg) {
    return mb_h_io_make_error(HTTP_ERR_DOMAIN, code, msg ? msg : "HTTP error");
}

static void task_resume_run(task_obj_t *t) {
    if (!t || t->done) return;
    t->state = NSURLSessionTaskStateRunning;
    if (t->cancelled) {
        task_complete(t, NULL, NULL,
                      http_error(NSURLErrorCancelled, "cancelled"));
        return;
    }
    void *req = t->request;
    if (!req) {
        task_complete(t, NULL, NULL, http_error(HTTP_ERR_BAD_URL, "no request"));
        return;
    }
    void *url = (void *)(uintptr_t)mb_h_io_call_instance(req, "URL", 0, 0, 0, 0);
    if (!url) {
        task_complete(t, NULL, NULL, http_error(HTTP_ERR_BAD_URL, "no URL"));
        return;
    }
    void *scheme_obj = (void *)(uintptr_t)mb_h_io_call_instance(
        url, "scheme", 0, 0, 0, 0);
    size_t slen = 0;
    const char *scheme = mb_h_io_cstr_obj(scheme_obj, &slen);
    if (!scheme || !http_streq_ci(scheme, "http")) {
        task_complete(t, NULL, NULL,
                      http_error(HTTP_ERR_UNSUPPORTED_URL,
                                 scheme && http_streq_ci(scheme, "https")
                                     ? "HTTPS/TLS is not supported"
                                     : "unsupported URL scheme"));
        return;
    }
    void *host_obj = (void *)(uintptr_t)mb_h_io_call_instance(
        url, "host", 0, 0, 0, 0);
    size_t hlen = 0;
    const char *host = mb_h_io_cstr_obj(host_obj, &hlen);
    (void)hlen;
    if (!host || !*host) {
        task_complete(t, NULL, NULL,
                      http_error(HTTP_ERR_BAD_URL, "missing URL host"));
        return;
    }
    long port = 80;
    void *port_obj = (void *)(uintptr_t)mb_h_io_call_instance(
        url, "port", 0, 0, 0, 0);
    if (port_obj && mb_nsnumber_is_obj(port_obj)) {
        long long pv = (long long)mb_h_io_call_instance(
            port_obj, "longLongValue", 0, 0, 0, 0);
        if (pv < 1 || pv > 65535) {
            task_complete(t, NULL, NULL,
                          http_error(HTTP_ERR_BAD_URL, "invalid URL port"));
            return;
        }
        port = (long)pv;
    }
    void *path_obj = (void *)(uintptr_t)mb_h_io_call_instance(
        url, "path", 0, 0, 0, 0);
    size_t plen = 0;
    const char *path = mb_h_io_cstr_obj(path_obj, &plen);
    if (!path || plen == 0) { path = "/"; plen = 1; }
    void *query_obj = (void *)(uintptr_t)mb_h_io_call_instance(
        url, "query", 0, 0, 0, 0);
    size_t qlen = 0;
    const char *query = mb_h_io_cstr_obj(query_obj, &qlen);
    for (size_t i = 0; i < plen; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c <= 0x20 || c == 0x7F) {
            task_complete(t, NULL, NULL,
                          http_error(HTTP_ERR_BAD_URL, "invalid URL path"));
            return;
        }
    }
    for (size_t i = 0; i < qlen; i++) {
        unsigned char c = (unsigned char)query[i];
        if (c <= 0x20 || c == 0x7F) {
            task_complete(t, NULL, NULL,
                          http_error(HTTP_ERR_BAD_URL, "invalid URL query"));
            return;
        }
    }
    void *method_obj = (void *)(uintptr_t)mb_h_io_call_instance(
        req, "HTTPMethod", 0, 0, 0, 0);
    size_t mlen = 0;
    const char *method = mb_h_io_cstr_obj(method_obj, &mlen);
    if (!method || mlen == 0) { method = "GET"; mlen = 3; }
    void *body_obj = (void *)(uintptr_t)mb_h_io_call_instance(
        req, "HTTPBody", 0, 0, 0, 0);
    const uint8_t *body_bytes = NULL;
    size_t body_len = 0;
    if (body_obj && !mb_h_io_data_get(body_obj, &body_bytes, &body_len)) {
        body_obj = NULL;
        body_len = 0;
    }
    void *headers = (void *)(uintptr_t)mb_h_io_call_instance(
        req, "allHTTPHeaderFields", 0, 0, 0, 0);

    hdata_t out;
    memset(&out, 0, sizeof(out));
    hdata_t raw;
    memset(&raw, 0, sizeof(raw));
    char err[256] = {0};
    char *target = (char *)malloc(plen + (qlen ? qlen + 2 : 0) + 1);
    char *hosthdr = (char *)malloc(hlen + 16);
    if (!target || !hosthdr) {
        free(target); free(hosthdr);
        task_complete(t, NULL, NULL, http_error(-1, "out of memory"));
        return;
    }
    memcpy(target, path, plen);
    if (query && qlen) {
        target[plen] = '?';
        memcpy(target + plen + 1, query, qlen);
        target[plen + 1 + qlen] = 0;
    } else {
        target[plen] = 0;
    }
    if (port == 80) snprintf(hosthdr, hlen + 16, "%s", host);
    else snprintf(hosthdr, hlen + 16, "%s:%ld", host, port);

    char hbuf[256];
    int hn = snprintf(hbuf, sizeof(hbuf), "%s %s HTTP/1.1\r\n", method,
                      target);
    if (hn > 0) hdata_append(&out, hbuf, (size_t)hn < sizeof(hbuf)
                                              ? (size_t)hn : sizeof(hbuf) - 1);
    hn = snprintf(hbuf, sizeof(hbuf), "Host: %s\r\n", hosthdr);
    if (hn > 0) hdata_append(&out, hbuf, (size_t)hn < sizeof(hbuf)
                                              ? (size_t)hn : sizeof(hbuf) - 1);
    hdata_append(&out, "Connection: close\r\n", 19);
    int send_cl = body_obj != NULL || http_streq_ci(method, "POST");
    if (send_cl) {
        hn = snprintf(hbuf, sizeof(hbuf), "Content-Length: %lu\r\n",
                      (unsigned long)body_len);
        if (hn > 0) hdata_append(&out, hbuf, (size_t)hn < sizeof(hbuf)
                                                  ? (size_t)hn
                                                  : sizeof(hbuf) - 1);
    }
    if (headers) {
        void **keys = NULL, **vals = NULL;
        size_t count = 0;
        if (mb_h_io_dict_get(headers, &keys, &vals, &count)) {
            for (size_t i = 0; i < count; i++) {
                void *k = keys ? keys[i] : NULL;
                void *v = vals ? vals[i] : NULL;
                size_t kl = 0, vl = 0;
                const char *ks = mb_h_io_cstr_obj(k, &kl);
                const char *vs = mb_h_io_cstr_obj(v, &vl);
                if (!ks || !vs || kl == 0) continue;
                if (http_streq_ci(ks, "Host") ||
                    http_streq_ci(ks, "Connection") ||
                    http_streq_ci(ks, "Content-Length"))
                    continue;
                hdata_append(&out, ks, kl);
                hdata_append(&out, ": ", 2);
                hdata_append(&out, vs, vl);
                hdata_append(&out, "\r\n", 2);
            }
        }
    }
    hdata_append(&out, "\r\n", 2);
    if (body_obj && body_len) hdata_append(&out, body_bytes, body_len);
    free(target);
    free(hosthdr);
    if (out.failed) {
        free(out.data);
        task_complete(t, NULL, NULL, http_error(-1, "request too large"));
        return;
    }

    int fd = -1, ecode = 0;
    if (!http_connect(host, port, &fd, &ecode, err, sizeof(err))) {
        free(out.data);
        task_complete(t, NULL, NULL, http_error(ecode, err));
        return;
    }
    int sr = http_send_all(fd, out.data, out.len, err, sizeof(err));
    free(out.data);
    if (sr <= 0) {
        close(fd);
        task_complete(t, NULL, NULL,
                      http_error(sr == -2 ? HTTP_ERR_TIMED_OUT
                                          : HTTP_ERR_CONNECTION_LOST, err));
        return;
    }
    int rr = http_read_all(fd, &raw, err, sizeof(err));
    close(fd);
    if (rr <= 0) {
        free(raw.data);
        task_complete(t, NULL, NULL,
                      http_error(rr == -2 ? HTTP_ERR_TIMED_OUT
                                          : HTTP_ERR_CONNECTION_LOST, err));
        return;
    }
    void *response = NULL;
    uint8_t *rbody = NULL;
    size_t rlen = 0;
    if (!http_parse_response(raw.data, raw.len, url, &response, &rbody, &rlen,
                             &ecode, err, sizeof(err))) {
        free(raw.data);
        task_complete(t, NULL, NULL, http_error(ecode, err));
        return;
    }
    free(raw.data);
    void *data = rbody ? mb_h_io_data(rbody, rlen) : mb_h_io_data(NULL, 0);
    free(rbody);
    task_complete(t, data, response, NULL);
}

static u64 task_resume(ARGS6) {
    UNUSED6;
    if (!P(self)) return 0;
    task_resume_run((task_obj_t *)P(self));
    return 0;
}

static u64 task_cancel(ARGS6) {
    UNUSED6;
    if (!P(self)) return 0;
    task_obj_t *t = (task_obj_t *)P(self);
    if (!t->done) t->cancelled = 1;
    return 0;
}

static u64 task_state(ARGS6) {
    UNUSED6;
    if (!P(self)) return 0;
    return (u64)((task_obj_t *)P(self))->state;
}

static u64 task_response(ARGS6) {
    UNUSED6;
    if (!P(self)) return 0;
    return U(((task_obj_t *)P(self))->response);
}

static u64 task_error(ARGS6) {
    UNUSED6;
    if (!P(self)) return 0;
    return U(((task_obj_t *)P(self))->error);
}

static void *session_make_task(void *request, void *block) {
    if (!g_task_cls) mb_h_io_register_url_session_task();
    if (!g_task_cls || !request) return NULL;
    void *obj = mb_objc_alloc_raw(g_task_cls, 0);
    if (!obj) return NULL;
    task_obj_t *t = (task_obj_t *)obj;
    t->request = objc_retain(request);
    t->completion = block;
    t->state = NSURLSessionTaskStateSuspended;
    return objc_autorelease(obj);
}

static u64 session_data_task_url(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *url = P(a2);
    if (!url || object_getClass(url) != NSURL_class()) return 0;
    void *req = req_make(g_req_cls, url);
    if (!req) return 0;
    void *task = session_make_task(req, P(a3));
    return task ? U(task) : 0;
}

static u64 session_data_task_req(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *req = P(a2);
    if (!req) return 0;
    void *cls = object_getClass(req);
    if (cls != (void *)g_req_cls && cls != (void *)g_mreq_cls) return 0;
    void *task = session_make_task(req, P(a3));
    return task ? U(task) : 0;
}

static u64 session_shared(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    if (!g_session_cls) mb_h_io_register_url_session();
    if (!g_session_cls) return 0;
    if (!g_session_singleton)
        g_session_singleton = mb_objc_alloc_raw(g_session_cls, 0);
    return U(g_session_singleton);
}

/* ----------------------------------------------------------- registration */

static const mb_host_method_t *req_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"URL", "@16@0:8", (void *)req_get_url},
        {"HTTPMethod", "@16@0:8", (void *)req_get_method},
        {"HTTPBody", "@16@0:8", (void *)req_get_body},
        {"allHTTPHeaderFields", "@16@0:8", (void *)req_get_headers},
        {"valueForHTTPHeaderField:", "@24@0:8@16",
         (void *)req_value_for_header},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *req_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"requestWithURL:", "@24@0:8@16", (void *)req_class_with_url},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_url_request(void) {
    if (g_req_cls) return g_req_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_req_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSURLRequest", (void *)super, 40, req_instance_methods(),
        req_class_methods());
    return g_req_cls;
}

void *NSURLRequest_class(void) {
    return (void *)mb_h_io_register_url_request();
}

static const mb_host_method_t *mreq_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"setURL:", "v24@0:8@16", (void *)mreq_set_url},
        {"setHTTPMethod:", "v24@0:8@16", (void *)mreq_set_method},
        {"setHTTPBody:", "v24@0:8@16", (void *)mreq_set_body},
        {"setValue:forHTTPHeaderField:", "v32@0:8@16@24",
         (void *)mreq_set_header},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_mutable_url_request(void) {
    if (g_mreq_cls) return g_mreq_cls;
    mb_objc_runtime_init();
    void *super = mb_h_io_register_url_request();
    if (!super) return NULL;
    g_mreq_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSMutableURLRequest", super, 40, mreq_instance_methods(), NULL);
    return g_mreq_cls;
}

void *NSMutableURLRequest_class(void) {
    return (void *)mb_h_io_register_mutable_url_request();
}

static const mb_host_method_t *resp_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"URL", "@16@0:8", (void *)resp_get_url},
        {"MIMEType", "@16@0:8", (void *)resp_get_mime},
        {"expectedContentLength", "q16@0:8", (void *)resp_get_expected},
        {"textEncodingName", "@16@0:8", (void *)resp_get_encoding},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_url_response(void) {
    if (g_resp_cls) return g_resp_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_resp_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSURLResponse", (void *)super, 40, resp_instance_methods(), NULL);
    return g_resp_cls;
}

void *NSURLResponse_class(void) {
    return (void *)mb_h_io_register_url_response();
}

static const mb_host_method_t *http_resp_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"statusCode", "q16@0:8", (void *)http_resp_get_status},
        {"allHeaderFields", "@16@0:8", (void *)http_resp_get_headers},
        {"valueForHTTPHeaderField:", "@24@0:8@16",
         (void *)http_resp_value_for_header},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_http_url_response(void) {
    if (g_http_resp_cls) return g_http_resp_cls;
    mb_objc_runtime_init();
    void *super = mb_h_io_register_url_response();
    if (!super) return NULL;
    g_http_resp_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSHTTPURLResponse", super, 56, http_resp_instance_methods(), NULL);
    return g_http_resp_cls;
}

void *NSHTTPURLResponse_class(void) {
    return (void *)mb_h_io_register_http_url_response();
}

static const mb_host_method_t *task_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"resume", "v16@0:8", (void *)task_resume},
        {"cancel", "v16@0:8", (void *)task_cancel},
        {"state", "q16@0:8", (void *)task_state},
        {"response", "@16@0:8", (void *)task_response},
        {"error", "@16@0:8", (void *)task_error},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_url_session_task(void) {
    if (g_task_cls) return g_task_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_task_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSURLSessionTask", (void *)super, 64, task_instance_methods(),
        NULL);
    return g_task_cls;
}

void *NSURLSessionTask_class(void) {
    return (void *)mb_h_io_register_url_session_task();
}

static const mb_host_method_t *session_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"dataTaskWithURL:completionHandler:", "@48@0:8@16@?24",
         (void *)session_data_task_url},
        {"dataTaskWithRequest:completionHandler:", "@48@0:8@16@?24",
         (void *)session_data_task_req},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *session_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"sharedSession", "@16@0:8", (void *)session_shared},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_url_session(void) {
    if (g_session_cls) return g_session_cls;
    mb_objc_runtime_init();
    (void)mb_h_io_register_url_request();
    (void)mb_h_io_register_mutable_url_request();
    (void)mb_h_io_register_url_session_task();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_session_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSURLSession", (void *)super, 8, session_instance_methods(),
        session_class_methods());
    return g_session_cls;
}

void *NSURLSession_class(void) {
    return (void *)mb_h_io_register_url_session();
}
