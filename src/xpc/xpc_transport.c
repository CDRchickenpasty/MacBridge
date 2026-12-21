/*
 * xpc_transport.c — AF_UNIX stream transport for XPC and CFMessagePort.
 *
 * See the transport contract at the top of src/mb_xpc.h: rendezvous directory
 * ($MB_XPC_DIR or /tmp/mb-xpc-<uid>), <service>.sock filesystem sockets,
 * 16-byte handshake, 4-byte big-endian length-prefixed frames, 1 MiB limit.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "../mb_xpc.h"

#define MB_XPC_MAGIC "MBXPC001"
#define MB_XPC_HANDSHAKE_BYTES 16
#define MB_XPC_HANDSHAKE_TIMEOUT_MS 5000

struct mb_xpc_endpoint {
    int fd;
    int is_listener;
    char service[65];
    char sock_path[256];
};

static void seterr(char *err, size_t errlen, const char *fmt, ...) {
    if (!err || !errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* Service names are reduced to a single path component: [A-Za-z0-9._-],
 * 1..64 bytes.  Anything else fails loudly instead of touching another path. */
static int valid_service(const char *service, char *err, size_t errlen) {
    if (!service || !service[0]) {
        seterr(err, errlen, "empty service name");
        return 0;
    }
    size_t n = strlen(service);
    if (n > 64) {
        seterr(err, errlen, "service name too long (%zu > 64): %s", n, service);
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)service[i];
        if (!(isalnum(c) || c == '.' || c == '_' || c == '-')) {
            seterr(err, errlen, "invalid character in service name: %s", service);
            return 0;
        }
    }
    return 1;
}

static int rendezvous_dir(char *out, size_t outlen, char *err, size_t errlen) {
    const char *d = getenv("MB_XPC_DIR");
    int n;
    if (d && d[0]) n = snprintf(out, outlen, "%s", d);
    else n = snprintf(out, outlen, "/tmp/mb-xpc-%u", (unsigned)getuid());
    if (n < 0 || (size_t)n >= outlen) {
        seterr(err, errlen, "rendezvous directory path too long");
        return -1;
    }
    return 0;
}

static int build_sock_path(const char *service, char *out, size_t outlen,
                           char *err, size_t errlen) {
    if (!valid_service(service, err, errlen)) return -1;
    char dir[160];
    if (rendezvous_dir(dir, sizeof(dir), err, errlen) != 0) return -1;
    int n = snprintf(out, outlen, "%s/%s.sock", dir, service);
    if (n < 0 || (size_t)n >= outlen) {
        seterr(err, errlen, "socket path too long");
        return -1;
    }
    if (sizeof(((struct sockaddr_un *)0)->sun_path) <= (size_t)n) {
        seterr(err, errlen, "socket path exceeds sockaddr_un: %s", out);
        return -1;
    }
    return 0;
}

static int ensure_dir(const char *dir, char *err, size_t errlen) {
    if (mkdir(dir, 0700) == 0) return 0;
    if (errno == EEXIST) {
        struct stat st;
        if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) return 0;
        seterr(err, errlen, "%s exists but is not a directory", dir);
        return -1;
    }
    seterr(err, errlen, "mkdir %s: %s", dir, strerror(errno));
    return -1;
}

/* Returns 1 when ready, 0 on timeout, -1 on error.  deadline < 0 waits
 * forever; a deadline equal to now_ms() is a non-blocking check. */
static int poll_deadline(int fd, short events, int64_t deadline) {
    for (;;) {
        int timeout = -1;
        if (deadline >= 0) {
            int64_t left = deadline - now_ms();
            if (left < 0) left = 0;
            timeout = left > 1000000 ? 1000000 : (int)left;
        }
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        int rc = poll(&pfd, 1, timeout);
        if (rc > 0) return 1;
        if (rc == 0) {
            if (deadline >= 0 && now_ms() >= deadline) return 0;
            continue;
        }
        if (errno == EINTR) continue;
        return -1;
    }
}

static int64_t deadline_after(int timeout_ms) {
    if (timeout_ms < 0) return -1;
    return now_ms() + (int64_t)timeout_ms;
}

/* Returns 0 on success, -1 on error/EOF, -2 on timeout. */
static int read_full(int fd, uint8_t *buf, size_t n, int64_t deadline) {
    size_t got = 0;
    while (got < n) {
        ssize_t r = recv(fd, buf + got, n - got, MSG_DONTWAIT);
        if (r > 0) {
            got += (size_t)r;
            continue;
        }
        if (r == 0) return -1;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        int pr = poll_deadline(fd, POLLIN, deadline);
        if (pr == 0) return got == 0 ? -2 : -1;
        if (pr < 0) return -1;
    }
    return 0;
}

/* Returns 0 on success, -1 on error, -2 on timeout. */
static int write_full(int fd, const uint8_t *buf, size_t n, int64_t deadline) {
    size_t sent = 0;
    while (sent < n) {
        ssize_t r = send(fd, buf + sent, n - sent,
                         MSG_DONTWAIT | MSG_NOSIGNAL);
        if (r > 0) {
            sent += (size_t)r;
            continue;
        }
        if (r < 0 && errno == EINTR) continue;
        if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) return -1;
        int pr = poll_deadline(fd, POLLOUT, deadline);
        if (pr == 0) return sent == 0 ? -2 : -1;
        if (pr < 0) return -1;
    }
    return 0;
}

static int make_nonblock(int fd) {
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

static int client_handshake(int fd, char *err, size_t errlen) {
    int64_t deadline = deadline_after(MB_XPC_HANDSHAKE_TIMEOUT_MS);
    uint8_t hello[MB_XPC_HANDSHAKE_BYTES];
    memset(hello, 0, sizeof(hello));
    memcpy(hello, MB_XPC_MAGIC, 8);
    put_be32(hello + 8, MB_XPC_PROTOCOL_VERSION);
    put_be32(hello + 12, 0);
    if (write_full(fd, hello, sizeof(hello), deadline) != 0) {
        seterr(err, errlen, "handshake send failed");
        return -1;
    }
    uint8_t ack[MB_XPC_HANDSHAKE_BYTES];
    int r = read_full(fd, ack, sizeof(ack), deadline);
    if (r == -2) {
        seterr(err, errlen, "handshake response timeout");
        return -1;
    }
    if (r != 0) {
        seterr(err, errlen, "handshake response missing");
        return -1;
    }
    if (memcmp(ack, MB_XPC_MAGIC, 8) != 0) {
        seterr(err, errlen, "handshake magic mismatch");
        return -1;
    }
    if (get_be32(ack + 8) != MB_XPC_PROTOCOL_VERSION) {
        seterr(err, errlen, "handshake protocol version mismatch");
        return -1;
    }
    if (get_be32(ack + 12) != 0) {
        seterr(err, errlen, "server rejected the handshake");
        return -1;
    }
    return 0;
}

static int server_handshake(int fd, char *err, size_t errlen) {
    int64_t deadline = deadline_after(MB_XPC_HANDSHAKE_TIMEOUT_MS);
    uint8_t hello[MB_XPC_HANDSHAKE_BYTES];
    int r = read_full(fd, hello, sizeof(hello), deadline);
    if (r != 0) {
        seterr(err, errlen, r == -2 ? "handshake timeout"
                                    : "handshake missing");
        return -1;
    }
    uint32_t status = 0;
    if (memcmp(hello, MB_XPC_MAGIC, 8) != 0) status = 2u;
    else if (get_be32(hello + 8) != MB_XPC_PROTOCOL_VERSION) status = 1u;
    else if (get_be32(hello + 12) != 0) status = 1u;
    uint8_t ack[MB_XPC_HANDSHAKE_BYTES];
    memset(ack, 0, sizeof(ack));
    memcpy(ack, MB_XPC_MAGIC, 8);
    put_be32(ack + 8, MB_XPC_PROTOCOL_VERSION);
    put_be32(ack + 12, status);
    (void)write_full(fd, ack, sizeof(ack), deadline);
    if (status != 0) {
        seterr(err, errlen, "unsupported handshake magic/version");
        return -1;
    }
    return 0;
}

int mb_xpc_transport_listen(const char *service, mb_xpc_endpoint_t **out,
                            char *err, size_t errlen) {
    if (out) *out = NULL;
    if (!out) {
        seterr(err, errlen, "listen: NULL out");
        return MB_XPC_ERR;
    }
    char path[256];
    if (build_sock_path(service, path, sizeof(path), err, errlen) != 0)
        return MB_XPC_ERR;
    char dir[160];
    if (rendezvous_dir(dir, sizeof(dir), err, errlen) != 0) return MB_XPC_ERR;
    if (ensure_dir(dir, err, errlen) != 0) return MB_XPC_ERR;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        seterr(err, errlen, "socket: %s", strerror(errno));
        return MB_XPC_ERR;
    }
    if (make_nonblock(fd) != 0) {
        seterr(err, errlen, "fcntl nonblock: %s", strerror(errno));
        close(fd);
        return MB_XPC_ERR;
    }
    (void)unlink(path);
    struct sockaddr_un sun;
    memset(&sun, 0, sizeof(sun));
    sun.sun_family = AF_UNIX;
    size_t plen = strlen(path);
    if (plen >= sizeof(sun.sun_path)) plen = sizeof(sun.sun_path) - 1;
    memcpy(sun.sun_path, path, plen);
    sun.sun_path[plen] = '\0';
    if (bind(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0) {
        seterr(err, errlen, "bind %s: %s", path, strerror(errno));
        close(fd);
        return MB_XPC_ERR;
    }
    (void)chmod(path, 0600);
    if (listen(fd, 16) != 0) {
        seterr(err, errlen, "listen %s: %s", path, strerror(errno));
        close(fd);
        unlink(path);
        return MB_XPC_ERR;
    }
    mb_xpc_endpoint_t *ep = (mb_xpc_endpoint_t *)calloc(1, sizeof(*ep));
    if (!ep) {
        seterr(err, errlen, "out of memory");
        close(fd);
        unlink(path);
        return MB_XPC_ERR;
    }
    ep->fd = fd;
    ep->is_listener = 1;
    snprintf(ep->service, sizeof(ep->service), "%s", service);
    snprintf(ep->sock_path, sizeof(ep->sock_path), "%s", path);
    *out = ep;
    return MB_XPC_OK;
}

int mb_xpc_transport_accept(mb_xpc_endpoint_t *listener, int timeout_ms,
                            mb_xpc_endpoint_t **out, char *err, size_t errlen) {
    if (out) *out = NULL;
    if (!listener || !out || listener->fd < 0 || !listener->is_listener) {
        seterr(err, errlen, "accept: invalid listener");
        return MB_XPC_ERR;
    }
    int64_t deadline = deadline_after(timeout_ms);
    for (;;) {
        int pr = poll_deadline(listener->fd, POLLIN, deadline);
        if (pr == 0) return MB_XPC_TIMEOUT;
        if (pr < 0) {
            seterr(err, errlen, "poll listener: %s", strerror(errno));
            return MB_XPC_ERR;
        }
        int fd = accept4(listener->fd, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            if (errno == EBADF) {
                seterr(err, errlen, "listener closed");
                return MB_XPC_ERR;
            }
            seterr(err, errlen, "accept: %s", strerror(errno));
            return MB_XPC_ERR;
        }
        if (make_nonblock(fd) != 0) {
            seterr(err, errlen, "fcntl nonblock: %s", strerror(errno));
            close(fd);
            return MB_XPC_ERR;
        }
        char herr[160] = {0};
        if (server_handshake(fd, herr, sizeof(herr)) != 0) {
            seterr(err, errlen, "handshake from client failed: %s", herr);
            close(fd);
            continue; /* a bad client does not kill the listener */
        }
        mb_xpc_endpoint_t *ep = (mb_xpc_endpoint_t *)calloc(1, sizeof(*ep));
        if (!ep) {
            seterr(err, errlen, "out of memory");
            close(fd);
            return MB_XPC_ERR;
        }
        ep->fd = fd;
        ep->is_listener = 0;
        snprintf(ep->service, sizeof(ep->service), "%s", listener->service);
        snprintf(ep->sock_path, sizeof(ep->sock_path), "%s",
                 listener->sock_path);
        *out = ep;
        return MB_XPC_OK;
    }
}

int mb_xpc_transport_connect(const char *service, int timeout_ms,
                             mb_xpc_endpoint_t **out, char *err, size_t errlen) {
    if (out) *out = NULL;
    if (!out) {
        seterr(err, errlen, "connect: NULL out");
        return MB_XPC_ERR;
    }
    char path[256];
    if (build_sock_path(service, path, sizeof(path), err, errlen) != 0)
        return MB_XPC_ERR;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        seterr(err, errlen, "socket: %s", strerror(errno));
        return MB_XPC_ERR;
    }
    if (make_nonblock(fd) != 0) {
        seterr(err, errlen, "fcntl nonblock: %s", strerror(errno));
        close(fd);
        return MB_XPC_ERR;
    }
    struct sockaddr_un sun;
    memset(&sun, 0, sizeof(sun));
    sun.sun_family = AF_UNIX;
    size_t plen = strlen(path);
    if (plen >= sizeof(sun.sun_path)) plen = sizeof(sun.sun_path) - 1;
    memcpy(sun.sun_path, path, plen);
    sun.sun_path[plen] = '\0';
    int rc = connect(fd, (struct sockaddr *)&sun, sizeof(sun));
    if (rc != 0 && errno != EINPROGRESS) {
        seterr(err, errlen, "connect %s: %s", path, strerror(errno));
        close(fd);
        return MB_XPC_ERR;
    }
    if (rc != 0) {
        int64_t deadline = deadline_after(timeout_ms);
        int pr = poll_deadline(fd, POLLOUT, deadline);
        if (pr == 0) {
            seterr(err, errlen, "connect %s: timed out", path);
            close(fd);
            return MB_XPC_TIMEOUT;
        }
        if (pr < 0) {
            seterr(err, errlen, "connect poll: %s", strerror(errno));
            close(fd);
            return MB_XPC_ERR;
        }
        int soerr = 0;
        socklen_t sl = sizeof(soerr);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) != 0) {
            seterr(err, errlen, "connect getsockopt: %s", strerror(errno));
            close(fd);
            return MB_XPC_ERR;
        }
        if (soerr != 0) {
            seterr(err, errlen, "connect %s: %s", path, strerror(soerr));
            close(fd);
            return MB_XPC_ERR;
        }
    }
    char herr[160] = {0};
    if (client_handshake(fd, herr, sizeof(herr)) != 0) {
        seterr(err, errlen, "%s", herr);
        close(fd);
        return MB_XPC_ERR;
    }
    mb_xpc_endpoint_t *ep = (mb_xpc_endpoint_t *)calloc(1, sizeof(*ep));
    if (!ep) {
        seterr(err, errlen, "out of memory");
        close(fd);
        return MB_XPC_ERR;
    }
    ep->fd = fd;
    ep->is_listener = 0;
    snprintf(ep->service, sizeof(ep->service), "%s", service);
    snprintf(ep->sock_path, sizeof(ep->sock_path), "%s", path);
    *out = ep;
    return MB_XPC_OK;
}

int mb_xpc_transport_send(mb_xpc_endpoint_t *ep, const void *payload,
                          size_t len, int timeout_ms) {
    if (!ep || ep->fd < 0 || !payload || len == 0 ||
        len > MB_XPC_MAX_MESSAGE)
        return MB_XPC_ERR;
    int64_t deadline = deadline_after(timeout_ms);
    uint8_t hdr[4];
    put_be32(hdr, (uint32_t)len);
    int rc = write_full(ep->fd, hdr, sizeof(hdr), deadline);
    if (rc == -2) return MB_XPC_TIMEOUT;
    if (rc != 0) return MB_XPC_ERR;
    rc = write_full(ep->fd, (const uint8_t *)payload, len, deadline);
    if (rc == -2) return MB_XPC_TIMEOUT;
    if (rc != 0) return MB_XPC_ERR;
    return MB_XPC_OK;
}

int mb_xpc_transport_recv(mb_xpc_endpoint_t *ep, void **payload, size_t *len,
                          int timeout_ms, char *err, size_t errlen) {
    if (payload) *payload = NULL;
    if (len) *len = 0;
    if (!ep || ep->fd < 0 || !payload || !len) {
        seterr(err, errlen, "recv: invalid arguments");
        return MB_XPC_ERR;
    }
    int64_t deadline = deadline_after(timeout_ms);
    uint8_t hdr[4];
    int r = read_full(ep->fd, hdr, sizeof(hdr), deadline);
    if (r == -2) return MB_XPC_TIMEOUT;
    if (r != 0) {
        seterr(err, errlen, "connection closed");
        return MB_XPC_ERR;
    }
    uint32_t n = get_be32(hdr);
    if (n == 0 || n > MB_XPC_MAX_MESSAGE) {
        seterr(err, errlen, "invalid frame length %u", (unsigned)n);
        return MB_XPC_ERR;
    }
    uint8_t *buf = (uint8_t *)malloc(n);
    if (!buf) {
        seterr(err, errlen, "out of memory");
        return MB_XPC_ERR;
    }
    r = read_full(ep->fd, buf, n, deadline);
    if (r != 0) {
        seterr(err, errlen, r == -2 ? "frame body timeout"
                                    : "connection closed mid-frame");
        free(buf);
        return MB_XPC_ERR;
    }
    *payload = buf;
    *len = n;
    return MB_XPC_OK;
}

void mb_xpc_transport_close(mb_xpc_endpoint_t *ep) {
    if (!ep) return;
    if (ep->fd >= 0) close(ep->fd);
    if (ep->is_listener && ep->sock_path[0]) unlink(ep->sock_path);
    free(ep);
}

int mb_xpc_transport_fd(const mb_xpc_endpoint_t *ep) {
    return ep ? ep->fd : -1;
}
