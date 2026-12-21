/*
 * xpc_connection.c — XPC connections and callbacks over the transport.
 *
 * DI-E2 scope: only the minimal xpc_* API exists.  A named connection is a
 * client; xpc_connection_create(NULL, queue) is a listener whose service name
 * comes from $MB_XPC_SERVICE.  A listener event handler receives a new peer
 * connection (an xpc_connection_t); a peer/client handler receives decoded
 * dictionary messages.  NULL is the only failure event in this subset and is
 * delivered synchronously when the connection cannot be established or a
 * send fails; an orderly peer close ends the receive thread without an
 * error callback (full XPC_ERROR_CONNECTION_INVALID is out of scope).
 *
 * Callbacks run guest ARM64 handler functions through the guest-call bridge:
 * a synthetic __MB_STUB trampoline captures the full 64-bit x0 return and a
 * synthetic __MB_STACK keeps nested handler frames valid for mem_ok.  All
 * callbacks are serialized by one recursive mutex and execute interpreter-
 * only (MB_JIT is turned off before the first callback/worker).  Consequently
 * a handler must not block waiting for another callback on the same thread.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/mman.h>

#include "../mb_xpc.h"
#include "../macho.h"
#include "../dyld.h"
#include "../arm64.h"

#define MB_XPC_T_CONNECTION   6           /* must match xpc_message.c */
#define MB_XPC_CALL_STACK     (512u * 1024u)
#define MB_XPC_CALL_FRAME     (128u * 1024u)
#define MB_XPC_CALL_DEPTH_MAX 4u

struct mb_xpc_connection {
    struct mb_xpc_object base;
    char service[65];
    int is_listener;
    int is_peer;
    int resumed;
    int invalid;
    int err_queued;
    int has_handler;
    xpc_handler_t handler;
    int has_listener_handler;
    xpc_handler_t listener_handler;
    mb_xpc_endpoint_t *ep;
    mb_xpc_endpoint_t *listen_ep;
    int rx_started;
    int accept_started;
    pthread_mutex_t lock;
};

static void seterr(char *err, size_t errlen, const char *msg) {
    if (err && errlen) snprintf(err, errlen, "%s", msg);
}

static struct mb_xpc_connection *conn_of(xpc_object_t obj) {
    if (!obj) return NULL;
    struct mb_xpc_object *h = (struct mb_xpc_object *)obj;
    if (h->magic != MB_XPC_OBJ_MAGIC || h->type != MB_XPC_T_CONNECTION)
        return NULL;
    return (struct mb_xpc_connection *)obj;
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

/* ------------------------------------------------------- guest-call bridge */

static void *g_link_ctx;
static uint8_t *g_stub_page;
static uint8_t *g_call_stack;
static size_t g_call_depth;
static int g_call_ok;

static pthread_once_t g_call_once = PTHREAD_ONCE_INIT;
static pthread_once_t g_call_lock_once = PTHREAD_ONCE_INIT;
static pthread_once_t g_jit_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t g_call_lock;

/* Same 10-instruction trampoline as src/thread.c: x16 = guest function,
 * x17 = result slot, x0..x3 forwarded; x0 is saved to [x17] after return. */
static const uint32_t g_stub_code[10] = {
    0xA9BF7BFDu, 0xD10043FFu, 0xF90003F1u, 0x910003FDu, 0xD63F0200u,
    0xF94003F1u, 0x910043FFu, 0xA8C17BFDu, 0xF9000220u, 0xD65F03C0u,
};

static void disable_jit_once(void) {
    const char *j = getenv("MB_JIT");
    if (j && j[0] && j[0] != '0') setenv("MB_JIT", "0", 1);
}

static void call_lock_init(void) {
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_call_lock, &a);
    pthread_mutexattr_destroy(&a);
}

static void call_init(void) {
    void *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return;
    memcpy(p, g_stub_code, sizeof(g_stub_code));
    if (mprotect(p, 4096, PROT_READ | PROT_EXEC) != 0) {
        munmap(p, 4096);
        return;
    }
    void *s = mmap(NULL, MB_XPC_CALL_STACK, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (s == MAP_FAILED) {
        munmap(p, 4096);
        return;
    }
    g_stub_page = (uint8_t *)p;
    g_call_stack = (uint8_t *)s;
    g_call_ok = 1;
}

void mb_xpc_set_link_ctx(void *link_ctx) {
    g_link_ctx = link_ctx;
    mb_xpc_arena_attach(link_ctx);
}

int mb_xpc_call_guest(uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2,
                      uint64_t a3, uint64_t *ret_full, char *err,
                      size_t errlen) {
    if (ret_full) *ret_full = 0;
    if (!fn) return 0;
    if (!g_link_ctx) {
        seterr(err, errlen, "no link context for guest callback");
        return 0;
    }
    pthread_once(&g_call_lock_once, call_lock_init);
    pthread_once(&g_call_once, call_init);
    pthread_once(&g_jit_once, disable_jit_once);
    if (!g_call_ok) {
        seterr(err, errlen, "guest callback resources unavailable");
        return 0;
    }
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)g_link_ctx;
    if (!ctx->img) {
        seterr(err, errlen, "guest callback has no image");
        return 0;
    }

    pthread_mutex_lock(&g_call_lock);
    if (g_call_depth >= MB_XPC_CALL_DEPTH_MAX) {
        pthread_mutex_unlock(&g_call_lock);
        seterr(err, errlen, "guest callback nesting too deep");
        return 0;
    }
    size_t depth = g_call_depth++;
    size_t top_off = MB_XPC_CALL_STACK - depth * MB_XPC_CALL_FRAME;
    uint64_t sp = (uint64_t)(uintptr_t)(g_call_stack + top_off);
    /* Result slot inside the synthetic __MB_STACK segment so the stub's
     * store passes the interpreter's mem_ok() check. */
    uint64_t *slot = (uint64_t *)(g_call_stack + depth * 16u);
    *slot = 0;

    mb_image_t *src = ctx->img;
    size_t nsegs = src->nsegs + 2;
    mb_seg_map_t *segs = (mb_seg_map_t *)calloc(nsegs, sizeof(*segs));
    if (!segs) {
        g_call_depth--;
        pthread_mutex_unlock(&g_call_lock);
        seterr(err, errlen, "out of memory for callback image");
        return 0;
    }
    if (src->nsegs)
        memcpy(segs, src->segs, src->nsegs * sizeof(*segs));

    mb_seg_map_t *ss = &segs[src->nsegs];
    memset(ss, 0, sizeof(*ss));
    memcpy(ss->segname, "__MB_STUB", 9);
    ss->vmaddr = (uint64_t)(uintptr_t)g_stub_page;
    ss->vmsize = 4096;
    ss->maxprot = 7;
    ss->initprot = 5;
    ss->mapped = 1;

    mb_seg_map_t *sk = &segs[src->nsegs + 1];
    memset(sk, 0, sizeof(*sk));
    memcpy(sk->segname, "__MB_STACK", 10);
    sk->vmaddr = (uint64_t)(uintptr_t)g_call_stack;
    sk->vmsize = MB_XPC_CALL_STACK;
    sk->maxprot = 3;
    sk->initprot = 3;
    sk->mapped = 1;

    uint64_t ret_local = 0;
    mb_image_t fake = *src;
    fake.segs = segs;
    fake.nsegs = nsegs;
    fake.entry_kind = MB_ENTRY_UNIXTHREAD;
    memset(&fake.thread, 0, sizeof(fake.thread));
    fake.thread.x[0] = a0;
    fake.thread.x[1] = a1;
    fake.thread.x[2] = a2;
    fake.thread.x[3] = a3;
    fake.thread.x[16] = fn;
    fake.thread.x[17] = (uint64_t)(uintptr_t)slot;
    fake.thread.x[30] = MB_SHIM_RETURN_PC;
    fake.thread.sp = sp;
    fake.thread.pc = (uint64_t)(uintptr_t)g_stub_page;
    fake.thread.cpsr = 0;
    fake.entry = fake.thread.pc;

    mb_link_ctx_t fctx = *ctx;
    fctx.img = &fake;
    int exit_code = 0;
    char e[256] = {0};
    int rc = mb_a64_run(&fctx, 0, NULL, NULL, 0, &exit_code, e, sizeof(e));
    ret_local = *slot;
    g_call_depth--;
    pthread_mutex_unlock(&g_call_lock);
    free(segs);
    if (rc != MB_OK) {
        if (err && errlen)
            snprintf(err, errlen, "guest callback 0x%llx failed: %s",
                     (unsigned long long)fn, e[0] ? e : "engine error");
        return 0;
    }
    if (ret_full) *ret_full = ret_local;
    return 1;
}

static pthread_once_t g_spawn_jit_once = PTHREAD_ONCE_INIT;
static int spawn_thread(pthread_t *tid, void *(*fn)(void *), void *arg) {
    pthread_once(&g_spawn_jit_once, disable_jit_once);
    if (pthread_create(tid, NULL, fn, arg) != 0) return -1;
    pthread_detach(*tid);
    return 0;
}

/* ------------------------------------------------------------- lifecycle */

static void maybe_deliver_error(struct mb_xpc_connection *c) {
    xpc_handler_t h = NULL;
    int deliver = 0;
    pthread_mutex_lock(&c->lock);
    int has = c->is_listener ? c->has_listener_handler : c->has_handler;
    if (c->resumed && c->invalid && !c->err_queued && has) {
        c->err_queued = 1;
        h = c->is_listener ? c->listener_handler : c->handler;
        deliver = 1;
    }
    pthread_mutex_unlock(&c->lock);
    if (deliver) {
        uint64_t ret = 0;
        char e[160] = {0};
        (void)mb_xpc_call_guest((uint64_t)(uintptr_t)h, 0, 0, 0, 0,
                                &ret, e, sizeof(e));
    }
}

void mb_xpc_connection_destroy(xpc_object_t object) {
    struct mb_xpc_connection *c = conn_of(object);
    if (!c) {
        free(object);
        return;
    }
    if (c->ep) mb_xpc_transport_close(c->ep);
    if (c->listen_ep) mb_xpc_transport_close(c->listen_ep);
    pthread_mutex_destroy(&c->lock);
    c->base.magic = 0;
    free(c);
}

__attribute__((constructor))
static void xpc_connection_ctor(void) {
    mb_xpc_set_release_hook(mb_xpc_connection_destroy);
}

xpc_connection_t xpc_connection_create(const char *name, void *targetq) {
    (void)targetq; /* target queue is accepted and ignored (DI-E2) */
    struct mb_xpc_connection *c =
        (struct mb_xpc_connection *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->base.magic = MB_XPC_OBJ_MAGIC;
    c->base.type = MB_XPC_T_CONNECTION;
    c->base.refcount = 1;
    pthread_mutex_init(&c->lock, NULL);
    if (name) {
        c->is_listener = 0;
        if (!valid_service(name)) {
            c->invalid = 1;
            snprintf(c->service, sizeof(c->service), "%s", name);
        } else {
            snprintf(c->service, sizeof(c->service), "%s", name);
        }
    } else {
        c->is_listener = 1;
        const char *svc = getenv("MB_XPC_SERVICE");
        if (!valid_service(svc)) {
            c->invalid = 1;
            if (svc) snprintf(c->service, sizeof(c->service), "%s", svc);
        } else {
            snprintf(c->service, sizeof(c->service), "%s", svc);
        }
    }
    return (xpc_connection_t)c;
}

void xpc_connection_set_event_handler(xpc_connection_t connection,
                                      xpc_handler_t handler) {
    struct mb_xpc_connection *c = conn_of(connection);
    if (!c) return;
    pthread_mutex_lock(&c->lock);
    if (c->is_listener) {
        c->listener_handler = handler;
        c->has_listener_handler = handler != NULL;
    } else {
        c->handler = handler;
        c->has_handler = handler != NULL;
    }
    pthread_mutex_unlock(&c->lock);
    maybe_deliver_error(c);
}

static void *rx_thread_main(void *arg) {
    struct mb_xpc_connection *c = (struct mb_xpc_connection *)arg;
    for (;;) {
        pthread_mutex_lock(&c->lock);
        int stop = c->invalid;
        mb_xpc_endpoint_t *ep = c->ep;
        pthread_mutex_unlock(&c->lock);
        if (stop || !ep) break;

        void *payload = NULL;
        size_t len = 0;
        char e[160] = {0};
        int rc = mb_xpc_transport_recv(ep, &payload, &len, 100, e, sizeof(e));
        if (rc == MB_XPC_TIMEOUT) continue;
        if (rc != MB_XPC_OK) break;

        int bad = 0;
        xpc_object_t msg = NULL;
        if (len < 1 || ((const uint8_t *)payload)[0] != 0x01u) {
            bad = 1;
        } else {
            char derr[160] = {0};
            msg = mb_xpc_object_decode((const uint8_t *)payload + 1, len - 1,
                                       derr, sizeof(derr));
            if (!msg) bad = 1;
        }
        free(payload);
        if (bad) break;

        pthread_mutex_lock(&c->lock);
        xpc_handler_t h = c->has_handler ? c->handler : NULL;
        int stop2 = c->invalid;
        pthread_mutex_unlock(&c->lock);
        if (!stop2 && h) {
            uint64_t ret = 0;
            char ce[160] = {0};
            (void)mb_xpc_call_guest((uint64_t)(uintptr_t)h,
                                    (uint64_t)(uintptr_t)msg, 0, 0, 0,
                                    &ret, ce, sizeof(ce));
        }
        xpc_release(msg);
        if (stop2) break;
    }

    pthread_mutex_lock(&c->lock);
    c->invalid = 1;
    mb_xpc_endpoint_t *ep = c->ep;
    c->ep = NULL;
    pthread_mutex_unlock(&c->lock);
    if (ep) mb_xpc_transport_close(ep);
    xpc_release((xpc_object_t)c); /* thread's reference */
    return NULL;
}

static void *accept_thread_main(void *arg) {
    struct mb_xpc_connection *c = (struct mb_xpc_connection *)arg;
    for (;;) {
        pthread_mutex_lock(&c->lock);
        int invalid = c->invalid;
        mb_xpc_endpoint_t *lep = c->listen_ep;
        pthread_mutex_unlock(&c->lock);
        if (invalid || !lep) break;

        mb_xpc_endpoint_t *cep = NULL;
        char e[160] = {0};
        int rc = mb_xpc_transport_accept(lep, 100, &cep, e, sizeof(e));
        if (rc == MB_XPC_TIMEOUT) continue;
        if (rc != MB_XPC_OK) {
            pthread_mutex_lock(&c->lock);
            c->invalid = 1;
            pthread_mutex_unlock(&c->lock);
            break;
        }

        struct mb_xpc_connection *peer =
            (struct mb_xpc_connection *)calloc(1, sizeof(*peer));
        if (!peer) {
            mb_xpc_transport_close(cep);
            continue;
        }
        peer->base.magic = MB_XPC_OBJ_MAGIC;
        peer->base.type = MB_XPC_T_CONNECTION;
        peer->base.refcount = 1;
        pthread_mutex_init(&peer->lock, NULL);
        peer->is_peer = 1;
        peer->ep = cep;
        snprintf(peer->service, sizeof(peer->service), "%s", c->service);

        pthread_mutex_lock(&c->lock);
        xpc_handler_t lh = c->has_listener_handler ? c->listener_handler : NULL;
        int stop = c->invalid;
        pthread_mutex_unlock(&c->lock);
        if (!stop && lh) {
            uint64_t ret = 0;
            char ce[160] = {0};
            (void)mb_xpc_call_guest((uint64_t)(uintptr_t)lh,
                                    (uint64_t)(uintptr_t)peer, 0, 0, 0,
                                    &ret, ce, sizeof(ce));
        }
        xpc_release((xpc_object_t)peer);
    }
    xpc_release((xpc_object_t)c); /* thread's reference */
    return NULL;
}

void xpc_connection_resume(xpc_connection_t connection) {
    struct mb_xpc_connection *c = conn_of(connection);
    if (!c) return;
    pthread_mutex_lock(&c->lock);
    if (c->resumed) {
        pthread_mutex_unlock(&c->lock);
        return;
    }
    c->resumed = 1;
    int invalid = c->invalid;
    int is_listener = c->is_listener;
    char service[65];
    snprintf(service, sizeof(service), "%s", c->service);
    pthread_mutex_unlock(&c->lock);
    if (invalid) {
        maybe_deliver_error(c);
        return;
    }

    if (is_listener) {
        mb_xpc_endpoint_t *lep = NULL;
        char e[160] = {0};
        if (mb_xpc_transport_listen(service, &lep, e, sizeof(e)) != MB_XPC_OK) {
            pthread_mutex_lock(&c->lock);
            c->invalid = 1;
            pthread_mutex_unlock(&c->lock);
            maybe_deliver_error(c);
            return;
        }
        pthread_mutex_lock(&c->lock);
        c->listen_ep = lep;
        int start = !c->accept_started;
        if (start) {
            c->accept_started = 1;
            xpc_retain((xpc_object_t)c);
        }
        pthread_mutex_unlock(&c->lock);
        if (start) {
            pthread_t t;
            if (spawn_thread(&t, accept_thread_main, c) != 0) {
                pthread_mutex_lock(&c->lock);
                c->invalid = 1;
                c->accept_started = 0;
                pthread_mutex_unlock(&c->lock);
                xpc_release((xpc_object_t)c);
                maybe_deliver_error(c);
            }
        }
        return;
    }

    /* Peer connections already have their accepted endpoint. */
    pthread_mutex_lock(&c->lock);
    int have_ep = c->ep != NULL;
    int already_rx = c->rx_started;
    if (have_ep && !already_rx) {
        c->rx_started = 1;
        xpc_retain((xpc_object_t)c);
    }
    pthread_mutex_unlock(&c->lock);
    if (have_ep) {
        if (!already_rx) {
            pthread_t t;
            if (spawn_thread(&t, rx_thread_main, c) != 0) {
                pthread_mutex_lock(&c->lock);
                c->rx_started = 0;
                c->invalid = 1;
                pthread_mutex_unlock(&c->lock);
                xpc_release((xpc_object_t)c);
                maybe_deliver_error(c);
            }
        }
        return;
    }

    mb_xpc_endpoint_t *ep = NULL;
    char e[160] = {0};
    if (mb_xpc_transport_connect(service, -1, &ep, e, sizeof(e)) != MB_XPC_OK) {
        pthread_mutex_lock(&c->lock);
        c->invalid = 1;
        pthread_mutex_unlock(&c->lock);
        maybe_deliver_error(c);
        return;
    }
    pthread_mutex_lock(&c->lock);
    if (c->invalid) {
        pthread_mutex_unlock(&c->lock);
        mb_xpc_transport_close(ep);
        maybe_deliver_error(c);
        return;
    }
    c->ep = ep;
    int start = !c->rx_started;
    if (start) {
        c->rx_started = 1;
        xpc_retain((xpc_object_t)c);
    }
    pthread_mutex_unlock(&c->lock);
    if (start) {
        pthread_t t;
        if (spawn_thread(&t, rx_thread_main, c) != 0) {
            pthread_mutex_lock(&c->lock);
            c->rx_started = 0;
            c->invalid = 1;
            pthread_mutex_unlock(&c->lock);
            xpc_release((xpc_object_t)c);
            maybe_deliver_error(c);
        }
    }
}

void xpc_connection_send_message(xpc_connection_t connection,
                                 xpc_object_t message) {
    struct mb_xpc_connection *c = conn_of(connection);
    if (!c) return;
    struct mb_xpc_object *mh = (struct mb_xpc_object *)message;
    if (!message || mh->magic != MB_XPC_OBJ_MAGIC || mh->type != 5) {
        pthread_mutex_lock(&c->lock);
        c->invalid = 1;
        pthread_mutex_unlock(&c->lock);
        maybe_deliver_error(c);
        return;
    }

    mb_xpc_buf_t b = {0, 0, 0};
    char e[160] = {0};
    if (mb_xpc_object_encode(message, &b, e, sizeof(e)) != MB_XPC_OK ||
        b.len + 1 > MB_XPC_MAX_MESSAGE) {
        mb_xpc_buf_free(&b);
        pthread_mutex_lock(&c->lock);
        c->invalid = 1;
        pthread_mutex_unlock(&c->lock);
        maybe_deliver_error(c);
        return;
    }
    uint8_t *payload = (uint8_t *)malloc(b.len + 1);
    if (!payload) {
        mb_xpc_buf_free(&b);
        pthread_mutex_lock(&c->lock);
        c->invalid = 1;
        pthread_mutex_unlock(&c->lock);
        maybe_deliver_error(c);
        return;
    }
    payload[0] = 0x01u;
    memcpy(payload + 1, b.data, b.len);
    size_t plen = b.len + 1;
    mb_xpc_buf_free(&b);

    pthread_mutex_lock(&c->lock);
    int bad = c->invalid || !c->resumed || c->is_listener || !c->ep;
    mb_xpc_endpoint_t *ep = c->ep;
    int rc = MB_XPC_ERR;
    if (!bad && ep) rc = mb_xpc_transport_send(ep, payload, plen, -1);
    if (rc != MB_XPC_OK) c->invalid = 1;
    pthread_mutex_unlock(&c->lock);
    free(payload);
    if (rc != MB_XPC_OK) maybe_deliver_error(c);
}

/* ------------------------------------------------------- shim dispatch */

static uint64_t cf_send_request_direct(uint64_t port, uint64_t msgid,
                                       uint64_t data, uint64_t reply_mode,
                                       uint64_t return_data, uint64_t x5) {
    (void)x5;
    CFDataRef reply = NULL;
    SInt32 rc = CFMessagePortSendRequest((CFMessagePortRef)(uintptr_t)port,
                                         (SInt32)msgid,
                                         (CFDataRef)(uintptr_t)data,
                                         -1.0, -1.0,
                                         (CFStringRef)(uintptr_t)reply_mode,
                                         &reply);
    if (return_data) *(CFDataRef *)(uintptr_t)return_data = reply;
    return (uint64_t)(uint32_t)rc;
}

typedef struct {
    const char *name;
    void *fn;
} xpc_shim_t;

#define XF(n) { "_" #n, (void *)(uintptr_t)&n }

static const xpc_shim_t g_xpc_shims[] = {
    XF(xpc_connection_create),
    XF(xpc_connection_set_event_handler),
    XF(xpc_connection_resume),
    XF(xpc_connection_send_message),
    XF(xpc_string_create),
    XF(xpc_int64_create),
    XF(xpc_data_create),
    XF(xpc_array_create),
    XF(xpc_array_append),
    XF(xpc_array_append_value),
    XF(xpc_array_get_count),
    XF(xpc_array_get_string),
    XF(xpc_array_get_value),
    XF(xpc_dictionary_create),
    XF(xpc_dictionary_set_string),
    XF(xpc_dictionary_set_int64),
    XF(xpc_dictionary_set_data),
    XF(xpc_dictionary_set_array),
    XF(xpc_dictionary_get_string),
    XF(xpc_dictionary_get_int64),
    XF(xpc_dictionary_get_data),
    XF(xpc_dictionary_get_array),
    XF(xpc_object_release),
    XF(xpc_release),
    XF(xpc_retain),
    XF(CFMessagePortCreateLocal),
    XF(CFMessagePortCreateRemote),
    { "_CFMessagePortSendRequest",
      (void *)(uintptr_t)&cf_send_request_direct },
    XF(CFMessagePortInvalidate),
    { "_mb_xpc_cf_send_request7",
      (void *)(uintptr_t)&mb_xpc_cf_send_request7 },
};

void *mb_xpc_shim_lookup(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(g_xpc_shims) / sizeof(g_xpc_shims[0]); i++)
        if (strcmp(g_xpc_shims[i].name, name) == 0) return g_xpc_shims[i].fn;
    return NULL;
}

int mb_xpc_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    for (size_t i = 0; i < sizeof(g_xpc_shims) / sizeof(g_xpc_shims[0]); i++) {
        if (g_xpc_shims[i].fn == fn) {
            typedef uint64_t (*generic_fn)(uint64_t, uint64_t, uint64_t,
                                           uint64_t, uint64_t, uint64_t);
            generic_fn f;
            memcpy(&f, &g_xpc_shims[i].fn, sizeof(f));
            *ret = f(args[0], args[1], args[2], args[3], args[4], args[5]);
            return 1;
        }
    }
    return 0;
}
