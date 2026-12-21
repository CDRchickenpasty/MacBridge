/*
 * cf_message_port.c — minimal CFMessagePort over the XPC transport (agent I).
 *
 * DI-E3 scope: CFMessagePortCreateLocal, CFMessagePortCreateRemote,
 * CFMessagePortSendRequest and CFMessagePortInvalidate only.  There is no
 * CFRunLoopSource / dispatch-queue integration in this subset, so a local
 * port accepts connections as soon as it is created.  Invalidate marks the
 * port invalid (subsequent SendRequest returns kCFMessagePortIsInvalid) and
 * lets the accept thread close/unlink the rendezvous socket; the port itself
 * stays allocated until process exit (CFRelease is not in this subset).
 *
 * CFMessagePortSendRequest's signature has two doubles followed by the
 * replyMode/returnData pointers.  The ARM64 engine's generic shim bridge
 * passes only x0..x5 (no d0/d1), so a guest that wants real timeouts calls
 * through the assembly trampoline in tests/programs/agent-i/cfport_stub.S,
 * which forwards all integer and FP argument registers to
 * mb_xpc_cf_send_request7.  A guest calling the symbol directly still gets
 * replyMode (x3) and returnData (x4) but with infinite timeouts.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <pthread.h>

#include "../mb_cf.h"
#include "../mb_xpc.h"

#define MB_CFPORT_MAGIC 0x4d424350u /* 'MBCP' */

struct __CFMessagePort {
    uint32_t magic;
    char name[65];
    int is_local;
    int invalid;
    CFMessagePortCallBack callout;
    void *info;
    mb_xpc_endpoint_t *listen_ep;
    mb_xpc_endpoint_t *ep;
    int thread_started;
    pthread_mutex_t lock;
};

typedef struct {
    struct __CFMessagePort *port;
    mb_xpc_endpoint_t *ep;
} cport_conn_t;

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

static struct __CFMessagePort *cport_of(CFMessagePortRef ms) {
    if (!ms) return NULL;
    struct __CFMessagePort *p = (struct __CFMessagePort *)(uintptr_t)ms;
    if (p->magic != MB_CFPORT_MAGIC) return NULL;
    return p;
}

static int valid_service(const char *s) {
    if (!s || !s[0]) return 0;
    size_t n = strlen(s);
    if (n > 64) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int copy_name(CFStringRef name, char *out, size_t outlen) {
    if (!name || !out || outlen < 2) return -1;
    char tmp[128];
    if (!CFStringGetCString(name, tmp, (CFIndex)sizeof(tmp),
                            kCFStringEncodingUTF8))
        return -1;
    if (!valid_service(tmp)) return -1;
    snprintf(out, outlen, "%s", tmp);
    return 0;
}

static int timeout_ms_from_seconds(CFTimeInterval t) {
    if (t < 0.0) return -1;
    if (t > 3600.0) return 3600 * 1000;
    return (int)(t * 1000.0);
}

static int cf_port_invalid(struct __CFMessagePort *p) {
    pthread_mutex_lock(&p->lock);
    int inv = p->invalid;
    pthread_mutex_unlock(&p->lock);
    return inv;
}

/* Returns 0 on success, -1 when the request/reply could not be completed. */
static int cport_handle_request(struct __CFMessagePort *p,
                                mb_xpc_endpoint_t *ep, const uint8_t *req,
                                size_t rlen) {
    if (rlen < 6 || req[0] != 0x43u) return -1;
    uint32_t msgid = get_be32(req + 1);
    uint8_t flags = req[5];
    const uint8_t *dbytes = req + 6;
    size_t dlen = rlen - 6;

    CFDataRef din = NULL;
    if (dlen > MB_XPC_MAX_MESSAGE) return -1;
    din = CFDataCreate(NULL, dlen ? dbytes : NULL, (CFIndex)dlen);
    if (!din) return -1;

    uint64_t reply_bits = 0;
    char e[160] = {0};
    int called = mb_xpc_call_guest((uint64_t)(uintptr_t)p->callout,
                                   (uint64_t)(uintptr_t)(CFMessagePortRef)p,
                                   (uint32_t)msgid,
                                   (uint64_t)(uintptr_t)din,
                                   (uint64_t)(uintptr_t)p->info,
                                   &reply_bits, e, sizeof(e));
    CFRelease((CFTypeRef)din);
    CFDataRef reply = (CFDataRef)(uintptr_t)reply_bits;
    (void)called;

    int rc = 0;
    if (flags & 1u) {
        const uint8_t *rbytes = NULL;
        size_t rlength = 0;
        if (reply) {
            CFIndex l = CFDataGetLength(reply);
            if (l < 0 || (size_t)l > MB_XPC_MAX_MESSAGE - 6) {
                CFRelease((CFTypeRef)reply);
                return -1;
            }
            rlength = (size_t)l;
            rbytes = CFDataGetBytePtr(reply);
            if (rlength > 0 && !rbytes) {
                CFRelease((CFTypeRef)reply);
                return -1;
            }
        }
        size_t plen = 6 + rlength;
        uint8_t *payload = (uint8_t *)malloc(plen);
        if (!payload) {
            if (reply) CFRelease((CFTypeRef)reply);
            return -1;
        }
        payload[0] = 0x44u;
        put_be32(payload + 1, msgid);
        payload[5] = reply ? 0u : 1u;
        if (rlength) memcpy(payload + 6, rbytes, rlength);
        int s = mb_xpc_transport_send(ep, payload, plen, 2000);
        free(payload);
        if (s != MB_XPC_OK) rc = -1;
    }
    if (reply) CFRelease((CFTypeRef)reply);
    return rc;
}

static void *cport_conn_thread(void *arg) {
    cport_conn_t *cc = (cport_conn_t *)arg;
    struct __CFMessagePort *p = cc->port;
    mb_xpc_endpoint_t *ep = cc->ep;
    free(cc);
    for (;;) {
        if (cf_port_invalid(p)) break;
        void *payload = NULL;
        size_t len = 0;
        char e[160] = {0};
        int rc = mb_xpc_transport_recv(ep, &payload, &len, 100, e, sizeof(e));
        if (rc == MB_XPC_TIMEOUT) continue;
        if (rc != MB_XPC_OK) break;
        int h = cport_handle_request(p, ep, (const uint8_t *)payload, len);
        free(payload);
        if (h != 0) break;
    }
    mb_xpc_transport_close(ep);
    return NULL;
}

static void *cport_accept_thread(void *arg) {
    struct __CFMessagePort *p = (struct __CFMessagePort *)arg;
    mb_xpc_endpoint_t *lep = p->listen_ep;
    for (;;) {
        if (cf_port_invalid(p)) break;
        if (!lep) break;
        mb_xpc_endpoint_t *cep = NULL;
        char e[160] = {0};
        int rc = mb_xpc_transport_accept(lep, 100, &cep, e, sizeof(e));
        if (rc == MB_XPC_TIMEOUT) continue;
        if (rc != MB_XPC_OK) break;
        if (cf_port_invalid(p)) {
            mb_xpc_transport_close(cep);
            break;
        }
        cport_conn_t *cc = (cport_conn_t *)malloc(sizeof(*cc));
        if (!cc) {
            mb_xpc_transport_close(cep);
            continue;
        }
        cc->port = p;
        cc->ep = cep;
        pthread_t t;
        if (pthread_create(&t, NULL, cport_conn_thread, cc) != 0) {
            free(cc);
            mb_xpc_transport_close(cep);
            continue;
        }
        pthread_detach(t);
    }
    pthread_mutex_lock(&p->lock);
    mb_xpc_endpoint_t *lep_close = p->listen_ep;
    p->listen_ep = NULL;
    pthread_mutex_unlock(&p->lock);
    if (lep_close) mb_xpc_transport_close(lep_close);
    return NULL;
}

CFMessagePortRef CFMessagePortCreateLocal(CFAllocatorRef allocator,
                                          CFStringRef name,
                                          CFMessagePortCallBack callout,
                                          CFMessagePortContext *context,
                                          Boolean *shouldFreeInfo) {
    (void)allocator;
    if (shouldFreeInfo) *shouldFreeInfo = 0;
    if (!name || !callout) return NULL;
    char svc[65];
    if (copy_name(name, svc, sizeof(svc)) != 0) return NULL;
    struct __CFMessagePort *p =
        (struct __CFMessagePort *)calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->magic = MB_CFPORT_MAGIC;
    snprintf(p->name, sizeof(p->name), "%s", svc);
    p->is_local = 1;
    p->callout = callout;
    p->info = context ? context->info : NULL;
    pthread_mutex_init(&p->lock, NULL);
    char e[160] = {0};
    if (mb_xpc_transport_listen(svc, &p->listen_ep, e, sizeof(e)) != MB_XPC_OK) {
        pthread_mutex_destroy(&p->lock);
        p->magic = 0;
        free(p);
        return NULL;
    }
    p->thread_started = 1;
    pthread_t t;
    if (pthread_create(&t, NULL, cport_accept_thread, p) != 0) {
        mb_xpc_transport_close(p->listen_ep);
        p->listen_ep = NULL;
        p->thread_started = 0;
        /* The port still exists but is not serving; SendRequest from another
         * process would time out/connect-fail.  Report the failure now. */
        pthread_mutex_destroy(&p->lock);
        p->magic = 0;
        free(p);
        return NULL;
    }
    pthread_detach(t);
    return (CFMessagePortRef)p;
}

CFMessagePortRef CFMessagePortCreateRemote(CFAllocatorRef allocator,
                                           CFStringRef name) {
    (void)allocator;
    if (!name) return NULL;
    char svc[65];
    if (copy_name(name, svc, sizeof(svc)) != 0) return NULL;
    struct __CFMessagePort *p =
        (struct __CFMessagePort *)calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->magic = MB_CFPORT_MAGIC;
    snprintf(p->name, sizeof(p->name), "%s", svc);
    p->is_local = 0;
    pthread_mutex_init(&p->lock, NULL);
    return (CFMessagePortRef)p;
}

static int cport_get_ep(struct __CFMessagePort *p, CFTimeInterval sendTimeout,
                        int *err_rc) {
    pthread_mutex_lock(&p->lock);
    int inv = p->invalid;
    mb_xpc_endpoint_t *ep = p->ep;
    char svc[65];
    snprintf(svc, sizeof(svc), "%s", p->name);
    pthread_mutex_unlock(&p->lock);
    if (inv) { *err_rc = kCFMessagePortIsInvalid; return 0; }
    if (ep) { *err_rc = kCFMessagePortSuccess; return 1; }

    int tms = timeout_ms_from_seconds(sendTimeout);
    char e[160] = {0};
    int r = mb_xpc_transport_connect(svc, tms, &ep, e, sizeof(e));
    if (r == MB_XPC_TIMEOUT) { *err_rc = kCFMessagePortSendTimeout; return 0; }
    if (r != MB_XPC_OK) { *err_rc = kCFMessagePortTransportError; return 0; }

    pthread_mutex_lock(&p->lock);
    if (p->invalid) {
        pthread_mutex_unlock(&p->lock);
        mb_xpc_transport_close(ep);
        *err_rc = kCFMessagePortIsInvalid;
        return 0;
    }
    if (p->ep) {
        pthread_mutex_unlock(&p->lock);
        mb_xpc_transport_close(ep);
        *err_rc = kCFMessagePortSuccess;
        return 1;
    }
    p->ep = ep;
    pthread_mutex_unlock(&p->lock);
    *err_rc = kCFMessagePortSuccess;
    return 1;
}

SInt32 CFMessagePortSendRequest(CFMessagePortRef remote, SInt32 msgid,
                                CFDataRef data, CFTimeInterval sendTimeout,
                                CFTimeInterval rcvTimeout,
                                CFStringRef replyMode,
                                CFDataRef *returnData) {
    if (returnData) *returnData = NULL;
    struct __CFMessagePort *p = cport_of(remote);
    if (!p) return kCFMessagePortIsInvalid;

    const uint8_t *dbytes = NULL;
    size_t dlen = 0;
    if (data) {
        CFIndex l = CFDataGetLength(data);
        if (l < 0 || (size_t)l > MB_XPC_MAX_MESSAGE - 6)
            return kCFMessagePortTransportError;
        dlen = (size_t)l;
        dbytes = CFDataGetBytePtr(data);
        if (dlen > 0 && !dbytes) return kCFMessagePortTransportError;
    }
    int wants_reply = replyMode != NULL;

    size_t plen = 6 + dlen;
    uint8_t *payload = (uint8_t *)malloc(plen);
    if (!payload) return kCFMessagePortTransportError;
    payload[0] = 0x43u;
    put_be32(payload + 1, (uint32_t)msgid);
    payload[5] = wants_reply ? 1u : 0u;
    if (dlen) memcpy(payload + 6, dbytes, dlen);

    int err_rc = kCFMessagePortSuccess;
    if (!cport_get_ep(p, sendTimeout, &err_rc)) {
        free(payload);
        return err_rc;
    }

    pthread_mutex_lock(&p->lock);
    if (p->invalid || !p->ep) {
        pthread_mutex_unlock(&p->lock);
        free(payload);
        return p->invalid ? kCFMessagePortIsInvalid
                          : kCFMessagePortTransportError;
    }
    mb_xpc_endpoint_t *ep = p->ep;
    pthread_mutex_unlock(&p->lock);
    int s = mb_xpc_transport_send(ep, payload, plen,
                                  timeout_ms_from_seconds(sendTimeout));
    free(payload);
    if (s != MB_XPC_OK) {
        return s == MB_XPC_TIMEOUT ? kCFMessagePortSendTimeout
                                   : kCFMessagePortTransportError;
    }
    if (!wants_reply) return kCFMessagePortSuccess;

    void *rpayload = NULL;
    size_t rlen = 0;
    char e[160] = {0};
    int r = mb_xpc_transport_recv(ep, &rpayload, &rlen,
                                  timeout_ms_from_seconds(rcvTimeout),
                                  e, sizeof(e));
    if (r == MB_XPC_TIMEOUT) return kCFMessagePortReceiveTimeout;
    if (r != MB_XPC_OK) return kCFMessagePortTransportError;

    const uint8_t *rb = (const uint8_t *)rpayload;
    if (rlen < 6 || rb[0] != 0x44u || get_be32(rb + 1) != (uint32_t)msgid) {
        free(rpayload);
        return kCFMessagePortTransportError;
    }
    uint8_t status = rb[5];
    size_t rdata_len = rlen - 6;
    if (status == 0u) {
        CFDataRef reply = CFDataCreate(NULL, rdata_len ? rb + 6 : NULL,
                                       (CFIndex)rdata_len);
        if (!reply) {
            free(rpayload);
            return kCFMessagePortTransportError;
        }
        if (returnData) *returnData = reply;
        else CFRelease((CFTypeRef)reply);
    } else if (status != 1u) {
        free(rpayload);
        return kCFMessagePortTransportError;
    }
    free(rpayload);
    return kCFMessagePortSuccess;
}

void CFMessagePortInvalidate(CFMessagePortRef ms) {
    struct __CFMessagePort *p = cport_of(ms);
    if (!p) return;
    pthread_mutex_lock(&p->lock);
    if (p->invalid) {
        pthread_mutex_unlock(&p->lock);
        return;
    }
    p->invalid = 1;
    mb_xpc_endpoint_t *ep = p->ep;
    p->ep = NULL;
    pthread_mutex_unlock(&p->lock);
    if (ep) mb_xpc_transport_close(ep);
    /* Local ports: the accept thread observes `invalid`, closes and unlinks
     * listen_ep within its 100 ms poll interval.  The port structure stays
     * allocated until process exit (CFRelease is outside this subset). */
}

/* Entry point for the guest trampoline: a[0..7] = x0..x7, a[8] = d0 bits,
 * a[9] = d1 bits.  Returns the SInt32 status in x0. */
uint64_t mb_xpc_cf_send_request7(uint64_t args) {
    uint64_t *a = (uint64_t *)(uintptr_t)args;
    if (!a) return (uint64_t)(uint32_t)kCFMessagePortTransportError;
    double send_t = 0.0, rcv_t = 0.0;
    memcpy(&send_t, &a[8], sizeof(send_t));
    memcpy(&rcv_t, &a[9], sizeof(rcv_t));
    CFDataRef reply = NULL;
    SInt32 rc = CFMessagePortSendRequest((CFMessagePortRef)(uintptr_t)a[0],
                                         (SInt32)a[1],
                                         (CFDataRef)(uintptr_t)a[2],
                                         send_t, rcv_t,
                                         (CFStringRef)(uintptr_t)a[3],
                                         &reply);
    if (a[4]) *(CFDataRef *)(uintptr_t)a[4] = reply;
    return (uint64_t)(uint32_t)rc;
}
