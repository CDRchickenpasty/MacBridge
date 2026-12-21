/*
 * mach_ipc.c — local Mach IPC substrate for MacBridge (agent A).
 *
 * DA2 option (b): local-port bridge.  Port names are small non-zero ids in a
 * 64-entry process-local table; each port owns an AF_UNIX SOCK_DGRAM
 * socketpair.  mach_msg send/receive are sendmsg/recvmsg datagrams carrying a
 * small envelope (reply port, destination, payload length, msg id, reply-port
 * disposition) followed by the inline payload.
 *
 * DA-E3 option (a): local ports support allocation, destruction, send,
 * receive, inline payload, reply ports and right tracking.  Every local name
 * carries SEND, RECEIVE and SEND_ONCE refcounts: allocation grants one SEND
 * and one RECEIVE right; mb_mach_port_mod_refs() adds or releases rights;
 * the MOVE_* / COPY_* / MAKE_* msgh_bits dispositions adjust counts on
 * send.  msgh_bits type names are validated on send and the reply-port
 * disposition is reported in the received header's bits.  A name whose right
 * counts reach zero is freed (refcount dealloc).  Documented gaps: no
 * out-of-line descriptors (the OOL structs in the header are published ABI
 * only), no complex messages, no cross-process (task) ports, no notification
 * ports.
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
    uint32_t reply_type;    /* disposition reported in received bits */
} mach_env_t;

typedef struct {
    int in_use;
    int rx_fd;
    int tx_fd;
    uint32_t send_refs;
    uint32_t recv_refs;
    uint32_t send_once_refs;
    uint64_t gen;           /* bumped on allocation; detects slot reuse */
} mach_port_entry_t;

static pthread_mutex_t g_port_lock = PTHREAD_MUTEX_INITIALIZER;
static mach_port_entry_t g_ports[MB_MACH_MAX_PORTS];

static int port_index_ok(mb_mach_port_t name) {
    return name != MB_MACH_PORT_NULL && name != MB_MACH_PORT_DEAD &&
           name <= MB_MACH_MAX_PORTS;
}

mb_mach_port_t mb_mach_port_alloc(void) {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) != 0) return MB_MACH_PORT_NULL;

    pthread_mutex_lock(&g_port_lock);
    for (int i = 0; i < MB_MACH_MAX_PORTS; i++) {
        if (g_ports[i].in_use) continue;
        mach_port_entry_t *e = &g_ports[i];
        e->in_use = 1;
        e->tx_fd = sv[0];
        e->rx_fd = sv[1];
        e->send_refs = 1;      /* local allocation: one send right ... */
        e->recv_refs = 1;      /* ... and one receive right */
        e->send_once_refs = 0;
        e->gen++;
        pthread_mutex_unlock(&g_port_lock);
        return (mb_mach_port_t)(i + 1);
    }
    pthread_mutex_unlock(&g_port_lock);
    close(sv[0]);
    close(sv[1]);
    return MB_MACH_PORT_NULL;
}

/* Full local name release: drop every right, close the socketpair and make
 * the name invalid for future sends and receives. */
void mb_mach_port_destroy(mb_mach_port_t name) {
    if (!port_index_ok(name)) return;
    int rx = -1, tx = -1;
    pthread_mutex_lock(&g_port_lock);
    mach_port_entry_t *e = &g_ports[name - 1];
    if (e->in_use) {
        rx = e->rx_fd;
        tx = e->tx_fd;
        e->in_use = 0;
        e->rx_fd = -1;
        e->tx_fd = -1;
        e->send_refs = 0;
        e->recv_refs = 0;
        e->send_once_refs = 0;
    }
    pthread_mutex_unlock(&g_port_lock);
    if (rx >= 0) close(rx);
    if (tx >= 0) close(tx);
}

uint32_t mb_mach_port_mod_refs(mb_mach_port_t name,
                               mb_mach_port_right_t right, int delta) {
    if (!port_index_ok(name)) return MB_MACH_KERN_INVALID_NAME;
    uint32_t code = MB_MACH_KERN_SUCCESS;
    int rx = -1, tx = -1;

    pthread_mutex_lock(&g_port_lock);
    mach_port_entry_t *e = &g_ports[name - 1];
    if (!e->in_use) {
        code = MB_MACH_KERN_INVALID_NAME;
    } else if (right != MB_MACH_PORT_RIGHT_SEND &&
               right != MB_MACH_PORT_RIGHT_RECEIVE &&
               right != MB_MACH_PORT_RIGHT_SEND_ONCE) {
        code = MB_MACH_KERN_INVALID_ARGUMENT;
    } else {
        uint32_t *count = right == MB_MACH_PORT_RIGHT_SEND ? &e->send_refs
                         : right == MB_MACH_PORT_RIGHT_RECEIVE ? &e->recv_refs
                                                               : &e->send_once_refs;
        int64_t next = (int64_t)*count + (int64_t)delta;
        if (next < 0) {
            code = MB_MACH_KERN_INVALID_RIGHT;
        } else {
            *count = (uint32_t)next;
            if (e->send_refs == 0 && e->recv_refs == 0 &&
                e->send_once_refs == 0) {
                rx = e->rx_fd;
                tx = e->tx_fd;
                e->in_use = 0;
                e->rx_fd = -1;
                e->tx_fd = -1;
            }
        }
    }
    pthread_mutex_unlock(&g_port_lock);
    if (rx >= 0) close(rx);
    if (tx >= 0) close(tx);
    return code;
}

/* ------------------------------------------------- msgh_bits dispositions */

static int disposition_valid(uint32_t type) {
    switch (type) {
        case MB_MACH_MSG_TYPE_NONE:
        case MB_MACH_MSG_TYPE_COPY_SEND:
        case MB_MACH_MSG_TYPE_MOVE_SEND:
        case MB_MACH_MSG_TYPE_MAKE_SEND:
        case MB_MACH_MSG_TYPE_MOVE_SEND_ONCE:
        case MB_MACH_MSG_TYPE_MAKE_SEND_ONCE:
            return 1;
        default:
            return 0;
    }
}

/* Does `e` hold the right required by `type`? */
static int disposition_right_ok(const mach_port_entry_t *e, uint32_t type) {
    switch (type) {
        case MB_MACH_MSG_TYPE_COPY_SEND:
        case MB_MACH_MSG_TYPE_MOVE_SEND:
            return e->send_refs > 0;
        case MB_MACH_MSG_TYPE_MOVE_SEND_ONCE:
            return e->send_once_refs > 0;
        case MB_MACH_MSG_TYPE_MAKE_SEND:
        case MB_MACH_MSG_TYPE_MAKE_SEND_ONCE:
            return e->recv_refs > 0;
        default:
            return 0;
    }
}

/* One reserved right-count change on a port entry, applied under the table
 * lock and undone if the datagram is not accepted. */
typedef struct {
    int idx;            /* table index (name - 1) */
    uint64_t gen;
    int send_once;      /* 0: SEND count, 1: SEND_ONCE count */
    int delta;
} mach_ref_change_t;

static void ref_change_locked(const mach_ref_change_t *ch, int undo) {
    mach_port_entry_t *e = &g_ports[ch->idx];
    if (!e->in_use || e->gen != ch->gen) return;
    uint32_t *count = ch->send_once ? &e->send_once_refs : &e->send_refs;
    int d = undo ? -ch->delta : ch->delta;
    *count = (uint32_t)((int64_t)*count + (int64_t)d);
}

uint32_t mb_mach_msg_send(const mb_mach_msg_header_t *header, int timeout_ms) {
    if (!header) return MB_MACH_SEND_INVALID_DATA;
    if (header->size < sizeof(mb_mach_msg_header_t))
        return MB_MACH_SEND_MSG_TOO_SMALL;
    if (header->size > MB_MACH_MAX_MSG) return MB_MACH_SEND_TOO_LARGE;

    int fd = -1;
    uint32_t reply_port = MB_MACH_PORT_NULL;
    uint32_t reply_type = MB_MACH_MSG_TYPE_NONE;
    mach_ref_change_t changes[2];
    int nchanges = 0;
    uint32_t code = MB_MACH_MSG_SUCCESS;

    pthread_mutex_lock(&g_port_lock);
    mach_port_entry_t *dest = NULL;
    if (port_index_ok(header->remote_port)) {
        mach_port_entry_t *e = &g_ports[header->remote_port - 1];
        if (e->in_use) dest = e;
    }
    if (!dest) {
        pthread_mutex_unlock(&g_port_lock);
        return MB_MACH_SEND_INVALID_DEST;
    }
    if (header->bits == 0) {
        /* Legacy (bits = 0) send: no right checks; a non-null local_port is
         * carried as the reply port. */
        if (header->local_port != MB_MACH_PORT_NULL) {
            reply_port = header->local_port;
            reply_type = MB_MACH_MSG_TYPE_MOVE_SEND;
        }
        fd = dup(dest->tx_fd);
        pthread_mutex_unlock(&g_port_lock);
        if (fd < 0) return MB_MACH_SEND_INVALID_DEST;
    } else {
        uint32_t rtype = MB_MACH_MSGH_BITS_REMOTE(header->bits);
        uint32_t ltype = MB_MACH_MSGH_BITS_LOCAL(header->bits);
        if (rtype == MB_MACH_MSG_TYPE_NONE || !disposition_valid(rtype) ||
            !disposition_right_ok(dest, rtype)) {
            pthread_mutex_unlock(&g_port_lock);
            return MB_MACH_SEND_INVALID_RIGHT;
        }
        mach_port_entry_t *reply = NULL;
        if (ltype != MB_MACH_MSG_TYPE_NONE) {
            if (!disposition_valid(ltype) ||
                !port_index_ok(header->local_port)) {
                pthread_mutex_unlock(&g_port_lock);
                return MB_MACH_SEND_INVALID_RIGHT;
            }
            reply = &g_ports[header->local_port - 1];
            if (!reply->in_use || !disposition_right_ok(reply, ltype)) {
                pthread_mutex_unlock(&g_port_lock);
                return MB_MACH_SEND_INVALID_RIGHT;
            }
            reply_port = header->local_port;
            reply_type = (ltype == MB_MACH_MSG_TYPE_MAKE_SEND_ONCE ||
                          ltype == MB_MACH_MSG_TYPE_MOVE_SEND_ONCE)
                             ? MB_MACH_MSG_TYPE_MOVE_SEND_ONCE
                             : MB_MACH_MSG_TYPE_MOVE_SEND;
        }
        /* Reserve the MOVE_* / COPY_* / MAKE_* count changes while the table
         * lock is held; they are undone if the datagram is not accepted. */
        if (rtype == MB_MACH_MSG_TYPE_MOVE_SEND ||
            rtype == MB_MACH_MSG_TYPE_MOVE_SEND_ONCE) {
            changes[nchanges].idx = (int)(dest - g_ports);
            changes[nchanges].gen = dest->gen;
            changes[nchanges].send_once =
                (rtype == MB_MACH_MSG_TYPE_MOVE_SEND_ONCE);
            changes[nchanges].delta = -1;
            nchanges++;
        }
        if (ltype == MB_MACH_MSG_TYPE_COPY_SEND ||
            ltype == MB_MACH_MSG_TYPE_MAKE_SEND) {
            changes[nchanges].idx = (int)(reply - g_ports);
            changes[nchanges].gen = reply->gen;
            changes[nchanges].send_once = 0;
            changes[nchanges].delta = 1;
            nchanges++;
        } else if (ltype == MB_MACH_MSG_TYPE_MAKE_SEND_ONCE) {
            changes[nchanges].idx = (int)(reply - g_ports);
            changes[nchanges].gen = reply->gen;
            changes[nchanges].send_once = 1;
            changes[nchanges].delta = 1;
            nchanges++;
        }
        for (int i = 0; i < nchanges; i++) ref_change_locked(&changes[i], 0);
        fd = dup(dest->tx_fd);
        pthread_mutex_unlock(&g_port_lock);
        if (fd < 0) {
            code = MB_MACH_SEND_INVALID_DEST;
            goto send_done;
        }
    }

    size_t payload_len = (size_t)header->size - sizeof(mb_mach_msg_header_t);
    size_t total = sizeof(mach_env_t) + payload_len;
    uint8_t *data = (uint8_t *)malloc(total);
    if (!data) {
        code = MB_MACH_SEND_NO_BUFFER;
        goto send_done;
    }
    mach_env_t env;
    memset(&env, 0, sizeof(env));
    env.magic = MB_MACH_ENV_MAGIC;
    env.reply_port = reply_port;
    env.dst_port = header->remote_port;
    env.payload_len = (uint32_t)payload_len;
    env.id = (uint32_t)header->id;
    env.reply_type = reply_type;
    memcpy(data, &env, sizeof(env));
    memcpy(data + sizeof(env), (const uint8_t *)header + sizeof(*header),
           payload_len);

    int flags = MSG_NOSIGNAL;

    if (timeout_ms > 0) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        int pr;
        do { pr = poll(&pfd, 1, timeout_ms); } while (pr < 0 && errno == EINTR);
        if (pr == 0) {
            code = MB_MACH_SEND_TIMED_OUT;
            goto send_data_done;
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

    ssize_t n;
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

send_data_done:
    free(data);
send_done:
    close(fd);
    if (code != MB_MACH_MSG_SUCCESS) {
        /* Failed send: restore the reserved right changes. */
        if (nchanges > 0) {
            pthread_mutex_lock(&g_port_lock);
            for (int i = nchanges - 1; i >= 0; i--)
                ref_change_locked(&changes[i], 1);
            pthread_mutex_unlock(&g_port_lock);
        }
        return code;
    }
    if (nchanges > 0) {
        /* The send completed: free any touched name whose right counts are
         * now all zero (refcount dealloc). */
        int rx = -1, tx = -1;
        pthread_mutex_lock(&g_port_lock);
        for (int i = 0; i < nchanges; i++) {
            mach_port_entry_t *e = &g_ports[changes[i].idx];
            if (!e->in_use || e->gen != changes[i].gen) continue;
            if (e->send_refs == 0 && e->recv_refs == 0 &&
                e->send_once_refs == 0) {
                rx = e->rx_fd;
                tx = e->tx_fd;
                e->in_use = 0;
                e->rx_fd = -1;
                e->tx_fd = -1;
            }
        }
        pthread_mutex_unlock(&g_port_lock);
        if (rx >= 0) close(rx);
        if (tx >= 0) close(tx);
    }
    return MB_MACH_MSG_SUCCESS;
}

uint32_t mb_mach_msg_recv(mb_mach_port_t port, mb_mach_msg_header_t *header,
                          uint32_t rcv_size, uint32_t options,
                          int timeout_ms) {
    (void)options;
    if (!header) return MB_MACH_RCV_INVALID_DATA;
    if (rcv_size < sizeof(mb_mach_msg_header_t)) return MB_MACH_RCV_TOO_LARGE;

    /* A receive needs a live RECEIVE right on the name. */
    int fd = -1;
    if (port_index_ok(port)) {
        pthread_mutex_lock(&g_port_lock);
        mach_port_entry_t *e = &g_ports[port - 1];
        if (e->in_use && e->recv_refs > 0) fd = dup(e->rx_fd);
        pthread_mutex_unlock(&g_port_lock);
    }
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
    header->bits = MB_MACH_MSGH_BITS(env.reply_type, MB_MACH_MSG_TYPE_NONE);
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

uint64_t mb_darwin_mach_port_mod_refs(uint64_t task, uint64_t name,
                                      uint64_t right, uint64_t delta) {
    (void)task;
    return (uint64_t)mb_mach_port_mod_refs((mb_mach_port_t)name,
                                           (mb_mach_port_right_t)right,
                                           (int)(int32_t)delta);
}

void *mb_mach_ipc_shim_lookup(const char *name) {
    if (!name) return NULL;
    if (strcmp(name, "_mach_msg") == 0) return (void *)mb_darwin_mach_msg;
    if (strcmp(name, "_mach_port_allocate") == 0)
        return (void *)mb_darwin_mach_port_allocate;
    if (strcmp(name, "_mach_port_deallocate") == 0)
        return (void *)mb_darwin_mach_port_deallocate;
    if (strcmp(name, "_mach_port_mod_refs") == 0)
        return (void *)mb_darwin_mach_port_mod_refs;
    return NULL;
}
