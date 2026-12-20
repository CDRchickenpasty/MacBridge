/*
 * mach_ipc.c — local Mach IPC substrate for MacBridge (agent A).
 *
 * DA2 option (b): local-port bridge.  Port names are small non-zero ids in a
 * 64-entry process-local table; each port owns an AF_UNIX SOCK_DGRAM
 * socketpair.  mach_msg send/receive are sendmsg/recvmsg datagrams carrying a
 * small envelope (reply port, destination, payload length, msg id) followed
 * by the inline payload.
 *
 * Local ports support: allocation, destruction, send, receive, inline payload
 * and reply ports (the sender's msgh_local_port becomes the received
 * header's msgh_remote_port).  Documented gaps: no port rights/ref counts,
 * no out-of-line descriptors, no cross-process ports, no notification ports.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/types.h>

#include "mb_mach_ipc.h"

#define MB_MACH_ENV_MAGIC 0x4d424950u  /* 'MBIP' */
#define MB_MACH_MAX_MSG   (64u * 1024u)

typedef struct {
    uint32_t magic;
    uint32_t reply_port;
    uint32_t dst_port;
    uint32_t payload_len;
    uint32_t id;
    uint32_t reserved;
} mach_env_t;

typedef struct {
    int in_use;
    int rx_fd;
    int tx_fd;
} mach_port_entry_t;

static pthread_mutex_t g_port_lock = PTHREAD_MUTEX_INITIALIZER;
static mach_port_entry_t g_ports[MB_MACH_MAX_PORTS];

mb_mach_port_t mb_mach_port_alloc(void) {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) != 0) return MB_MACH_PORT_NULL;

    pthread_mutex_lock(&g_port_lock);
    for (int i = 0; i < MB_MACH_MAX_PORTS; i++) {
        if (g_ports[i].in_use) continue;
        g_ports[i].in_use = 1;
        g_ports[i].tx_fd = sv[0];
        g_ports[i].rx_fd = sv[1];
        pthread_mutex_unlock(&g_port_lock);
        return (mb_mach_port_t)(i + 1);
    }
    pthread_mutex_unlock(&g_port_lock);
    close(sv[0]);
    close(sv[1]);
    return MB_MACH_PORT_NULL;
}

void mb_mach_port_destroy(mb_mach_port_t name) {
    if (name == MB_MACH_PORT_NULL || name == MB_MACH_PORT_DEAD) return;
    if (name > MB_MACH_MAX_PORTS) return;
    int rx = -1, tx = -1;
    pthread_mutex_lock(&g_port_lock);
    mach_port_entry_t *e = &g_ports[name - 1];
    if (e->in_use) {
        rx = e->rx_fd;
        tx = e->tx_fd;
        e->in_use = 0;
        e->rx_fd = -1;
        e->tx_fd = -1;
    }
    pthread_mutex_unlock(&g_port_lock);
    if (rx >= 0) close(rx);
    if (tx >= 0) close(tx);
}

/* Return a dup of the requested end of a port; the caller closes it.
 * Duplicating avoids racing a concurrent mb_mach_port_destroy(). */
static int port_dup(mb_mach_port_t name, int want_rx) {
    if (name == MB_MACH_PORT_NULL || name == MB_MACH_PORT_DEAD) return -1;
    if (name > MB_MACH_MAX_PORTS) return -1;
    pthread_mutex_lock(&g_port_lock);
    mach_port_entry_t *e = &g_ports[name - 1];
    int fd = -1;
    if (e->in_use) fd = dup(want_rx ? e->rx_fd : e->tx_fd);
    pthread_mutex_unlock(&g_port_lock);
    return fd;
}

uint32_t mb_mach_msg_send(const mb_mach_msg_header_t *header, int timeout_ms) {
    if (!header) return MB_MACH_SEND_INVALID_DATA;
    if (header->size < sizeof(mb_mach_msg_header_t))
        return MB_MACH_SEND_MSG_TOO_SMALL;
    if (header->size > MB_MACH_MAX_MSG) return MB_MACH_SEND_TOO_LARGE;

    int fd = port_dup(header->remote_port, 0);
    if (fd < 0) return MB_MACH_SEND_INVALID_DEST;

    size_t payload_len = (size_t)header->size - sizeof(mb_mach_msg_header_t);
    size_t total = sizeof(mach_env_t) + payload_len;
    uint8_t *data = (uint8_t *)malloc(total);
    if (!data) {
        close(fd);
        return MB_MACH_SEND_NO_BUFFER;
    }
    mach_env_t env;
    memset(&env, 0, sizeof(env));
    env.magic = MB_MACH_ENV_MAGIC;
    env.reply_port = header->local_port;
    env.dst_port = header->remote_port;
    env.payload_len = (uint32_t)payload_len;
    env.id = (uint32_t)header->id;
    memcpy(data, &env, sizeof(env));
    memcpy(data + sizeof(env), (const uint8_t *)header + sizeof(*header),
           payload_len);

    int flags = MSG_NOSIGNAL;
    uint32_t code = MB_MACH_MSG_SUCCESS;
    ssize_t n = -1;

    if (timeout_ms > 0) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        int pr;
        do { pr = poll(&pfd, 1, timeout_ms); } while (pr < 0 && errno == EINTR);
        if (pr == 0) {
            free(data);
            close(fd);
            return MB_MACH_SEND_TIMED_OUT;
        }
        flags |= MSG_DONTWAIT;
    } else if (timeout_ms == 0) {
        flags |= MSG_DONTWAIT;
    }

    struct iovec iov;
    iov.iov_base = data;
    iov.iov_len = total;
    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    do { n = sendmsg(fd, &msg, flags); } while (n < 0 && errno == EINTR);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            code = (timeout_ms == 0) ? MB_MACH_SEND_NO_BUFFER
                                     : MB_MACH_SEND_TIMED_OUT;
        else if (errno == EMSGSIZE)
            code = MB_MACH_SEND_TOO_LARGE;
        else if (errno == ENOBUFS)
            code = MB_MACH_SEND_NO_BUFFER;
        else
            code = MB_MACH_SEND_INVALID_DEST;
    }
    free(data);
    close(fd);
    return code;
}

uint32_t mb_mach_msg_recv(mb_mach_port_t port, mb_mach_msg_header_t *header,
                          uint32_t rcv_size, uint32_t options,
                          int timeout_ms) {
    (void)options;
    if (!header) return MB_MACH_RCV_INVALID_DATA;
    if (rcv_size < sizeof(mb_mach_msg_header_t)) return MB_MACH_RCV_TOO_LARGE;

    int fd = port_dup(port, 1);
    if (fd < 0) return MB_MACH_RCV_INVALID_NAME;

    size_t cap = sizeof(mach_env_t) + MB_MACH_MAX_MSG;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) {
        close(fd);
        return MB_MACH_RCV_INVALID_DATA;
    }

    if (timeout_ms > 0) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr;
        do { pr = poll(&pfd, 1, timeout_ms); } while (pr < 0 && errno == EINTR);
        if (pr == 0) {
            free(buf);
            close(fd);
            return MB_MACH_RCV_TIMED_OUT;
        }
        if (pr < 0) {
            free(buf);
            close(fd);
            return MB_MACH_RCV_INVALID_DATA;
        }
    }

    struct iovec iov;
    iov.iov_base = buf;
    iov.iov_len = cap;
    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    int peek_flags = MSG_PEEK | ((timeout_ms == 0) ? MSG_DONTWAIT : 0);
    ssize_t n;
    for (;;) {
        memset(&msg, 0, sizeof(msg));
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        iov.iov_len = cap;
        n = recvmsg(fd, &msg, peek_flags);
        if (n < 0 && errno == EINTR) continue;
        break;
    }
    if (n < 0) {
        free(buf);
        close(fd);
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return MB_MACH_RCV_TIMED_OUT;
        return MB_MACH_RCV_INVALID_DATA;
    }
    if ((size_t)n < sizeof(mach_env_t)) {
        free(buf);
        close(fd);
        return MB_MACH_RCV_INVALID_DATA;
    }

    mach_env_t env;
    memcpy(&env, buf, sizeof(env));
    if (env.magic != MB_MACH_ENV_MAGIC || env.payload_len > MB_MACH_MAX_MSG) {
        free(buf);
        close(fd);
        return MB_MACH_RCV_INVALID_DATA;
    }
    size_t total = sizeof(mb_mach_msg_header_t) + (size_t)env.payload_len;
    if (total > rcv_size) {
        /* Leave the message queued so the caller can retry with a larger
         * buffer (documented "always RCV_LARGE" local semantics). */
        free(buf);
        close(fd);
        return MB_MACH_RCV_TOO_LARGE;
    }

    /* Consume the message now that it fits. */
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    iov.iov_len = cap;
    ssize_t m;
    for (;;) {
        memset(&msg, 0, sizeof(msg));
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        iov.iov_len = cap;
        m = recvmsg(fd, &msg, (timeout_ms == 0) ? MSG_DONTWAIT : 0);
        if (m < 0 && errno == EINTR) continue;
        break;
    }
    if (m < 0) {
        free(buf);
        close(fd);
        return MB_MACH_RCV_INVALID_DATA;
    }

    memset(header, 0, sizeof(*header));
    header->bits = 0;
    header->size = (uint32_t)total;
    header->remote_port = env.reply_port;
    header->local_port = port;
    header->voucher_port = 0;
    header->id = (int32_t)env.id;
    memcpy((uint8_t *)header + sizeof(*header), buf + sizeof(mach_env_t),
           (size_t)env.payload_len);
    free(buf);
    close(fd);
    return MB_MACH_MSG_SUCCESS;
}

/* ----------------------------------------------------- Darwin ABI bridges */

uint64_t mb_darwin_mach_msg(uint64_t msg_addr, uint64_t option,
                            uint64_t send_size, uint64_t rcv_size,
                            uint64_t rcv_name, uint64_t timeout,
                            uint64_t notify) {
    (void)notify;
    mb_mach_msg_header_t *h = (mb_mach_msg_header_t *)(uintptr_t)msg_addr;
    if (!h) return MB_MACH_SEND_INVALID_DATA;

    if (option & MB_MACH_SEND_MSG) {
        if (send_size < sizeof(*h)) return MB_MACH_SEND_MSG_TOO_SMALL;
        if (send_size > MB_MACH_MAX_MSG) return MB_MACH_SEND_TOO_LARGE;
        h->size = (mb_mach_msg_size_t)send_size;
        int tmo = (option & MB_MACH_SEND_TIMEOUT) ? (int)timeout : -1;
        uint32_t code = mb_mach_msg_send(h, tmo);
        if (code != MB_MACH_MSG_SUCCESS) return code;
    }
    if (option & MB_MACH_RCV_MSG) {
        int tmo = (option & MB_MACH_RCV_TIMEOUT) ? (int)timeout : -1;
        uint32_t code = mb_mach_msg_recv((mb_mach_port_t)rcv_name, h,
                                         (uint32_t)rcv_size,
                                         (uint32_t)option, tmo);
        if (code != MB_MACH_MSG_SUCCESS) return code;
    }
    return MB_MACH_MSG_SUCCESS;
}

uint64_t mb_darwin_mach_port_allocate(uint64_t task, uint64_t right,
                                      uint64_t name_out) {
    (void)task;
    (void)right;
    if (!name_out) return 4; /* KERN_INVALID_ARGUMENT */
    mb_mach_port_t p = mb_mach_port_alloc();
    if (p == MB_MACH_PORT_NULL) return 3; /* KERN_NO_SPACE */
    *(uint32_t *)(uintptr_t)name_out = p;
    return 0; /* KERN_SUCCESS */
}

uint64_t mb_darwin_mach_port_deallocate(uint64_t task, uint64_t name) {
    (void)task;
    mb_mach_port_destroy((mb_mach_port_t)name);
    return 0; /* KERN_SUCCESS */
}

void *mb_mach_ipc_shim_lookup(const char *name) {
    if (!name) return NULL;
    if (strcmp(name, "_mach_msg") == 0) return (void *)mb_darwin_mach_msg;
    if (strcmp(name, "_mach_port_allocate") == 0)
        return (void *)mb_darwin_mach_port_allocate;
    if (strcmp(name, "_mach_port_deallocate") == 0)
        return (void *)mb_darwin_mach_port_deallocate;
    return NULL;
}
