/*
 * mb_xpc.h — XPC subset, CFMessagePort subset and the cross-process transport
 * for MacBridge (agent I).  This header is the public contract for the guest
 * imports (Mach-O names in the comments) and the host-side helpers used by the
 * other modules and the unit tests.
 *
 * ============================ Transport contract ============================
 * Rendezvous directory:
 *   - $MB_XPC_DIR when set and non-empty, otherwise /tmp/mb-xpc-<uid>.
 *   - Created (mkdir 0700) by the listener side; clients require it to exist.
 * Rendezvous socket:
 *   - <dir>/<service>.sock, AF_UNIX SOCK_STREAM, mode 0600.
 *   - <service> must be 1..64 bytes from [A-Za-z0-9._-] (no '/'); anything
 *     else is rejected with an explicit error (never a silent fallback).
 * Connection handshake (16 bytes each way, before any frame):
 *   - Client -> server: "MBXPC001" (8 bytes), u32be version (0x00010000),
 *     u32be flags (0).
 *   - Server -> client: "MBXPC001", u32be version, u32be status (0 = ok,
 *     1 = unsupported version).  A mismatch closes the connection.
 * Framing:
 *   - 4-byte big-endian payload length N (1 <= N <= MB_XPC_MAX_MESSAGE),
 *     followed by N payload bytes.
 *   - A length of 0, > MB_XPC_MAX_MESSAGE, or a short read is a protocol
 *     error and closes the connection.
 * Message payloads:
 *   - XPC (both directions on a connection): byte 0x01 (XPC_MESSAGE) followed
 *     by one encoded object (normally a dictionary).
 *   - CFMessagePort request: 0x43 ('C'), u32be msgid, u8 wants_reply, data[].
 *   - CFMessagePort reply:   0x44 ('R'), u32be msgid, u8 status (0 = data
 *     follows, 1 = null reply), data[].
 * Object encoding (tags in parentheses):
 *   - int64 (0x01): 8-byte big-endian two's complement.
 *   - string (0x02): u32be length + UTF-8 bytes.
 *   - data (0x03): u32be length + bytes.
 *   - array (0x04): u32be count + count encoded values.
 *   - dictionary (0x05): u32be count + count * (encoded string key,
 *     encoded value).
 *   - Limits: MB_XPC_MAX_MESSAGE (1 MiB) payload, MB_XPC_MAX_DEPTH (16)
 *     nesting levels, MB_XPC_MAX_ELEMENTS (4096) elements/entries per
 *     container.  Violations are rejected.
 *
 * ============================ Scope decisions =============================
 * DI-E1 (a): AF_UNIX SOCK_STREAM per service behind a filesystem rendezvous
 *   socket.  Independent of agent A's local-port table (no A edits); can be
 *   adapted to A-E cross-process rights later without changing the framing.
 * DI-E2: exactly the minimal xpc_* API is required (symbols below).  Only
 *   string/int64/data/array/dictionary objects exist; dictionary values are
 *   string/int64/data/array (arrays of strings are the tested case).  There
 *   are no XPC_TYPE_* objects, no xpc_null_create/xpc_get_type, and no error
 *   objects: a connection event handler receives NULL when the connection
 *   could not be established or a send failed (delivered synchronously).
 *   An orderly peer close ends the receive thread without a callback; full
 *   XPC_ERROR_CONNECTION_INVALID semantics are out of scope.  A
 *   listener's event handler receives a new xpc_connection_t directly (there
 *   is no way to inspect the event type in this subset).  The target queue
 *   argument of xpc_connection_create is accepted and ignored: events are
 *   delivered on a per-connection host receive thread, serialized by the
 *   guest-call bridge.  xpc_connection_create(NULL, targetq) creates a
 *   listener whose service name comes from $MB_XPC_SERVICE (MacBridge
 *   convention; Apple uses xpc_connection_create_mach_service, which is out
 *   of scope).  Messages sent on a server-side peer connection go back to
 *   its connected client (no xpc_dictionary_create_reply).  xpc_connection_
 *   suspend/cancel are out of scope; release closes a connection.
 * DI-E3: CFMessagePortCreateLocal/Remote, CFMessagePortSendRequest,
 *   CFMessagePortInvalidate are implemented over the same transport.  There
 *   is no run-loop source or invalidation callback in this subset; a local
 *   port starts accepting as soon as it is created.  Invalidate marks the
 *   port invalid (subsequent SendRequest returns kCFMessagePortIsInvalid)
 *   and closes/unlinks its rendezvous socket; the port structure itself is
 *   kept until process exit because CFRelease is not part of this subset.
 *   SendRequest's 7th argument (returnData) is in x6; the ARM64 engine's
 *   shim bridge passes only x0..x5 today, so guest code must call the
 *   provided assembly trampoline (tests/programs/agent-i/cfport_stub.S) or
 *   accept NULL for returnData.  This is an engine limitation, not a no-op.
 * DI-E4: no authentication or access control; the rendezvous directory is
 *   0700 and sockets are 0600.  Any process with access to the directory
 *   and service name can connect.  No entitlements, code signing or Mach
 *   bootstrap registration checks.
 * DI-E5: NSXPCConnection, NSXPCInterface and the Objective-C XPC wrappers
 *   are deferred; only the C xpc_* API and CFMessagePort subset exist.
 * DI-E6: two-process tests are orchestrated by
 *   tests/programs/agent-i/run-xpc-test.sh, which launches two mb-loader
 *   invocations with MB_XPC_DIR and MB_XPC_SERVICE set and bounded timeouts.
 *
 * Guest Mach-O import names (all resolved by mb_xpc_shim_lookup):
 *   _xpc_connection_create, _xpc_connection_resume,
 *   _xpc_connection_send_message, _xpc_connection_set_event_handler,
 *   _xpc_dictionary_create, _xpc_dictionary_set_string,
 *   _xpc_dictionary_set_int64, _xpc_dictionary_set_data,
 *   _xpc_dictionary_set_array, _xpc_dictionary_get_string,
 *   _xpc_dictionary_get_int64, _xpc_dictionary_get_data,
 *   _xpc_dictionary_get_array, _xpc_string_create, _xpc_int64_create,
 *   _xpc_data_create, _xpc_array_create, _xpc_array_append,
 *   _xpc_array_get_count, _xpc_array_get_string, _xpc_array_get_value,
 *   _xpc_object_release, _xpc_release, _xpc_retain,
 *   _CFMessagePortCreateLocal, _CFMessagePortCreateRemote,
 *   _CFMessagePortSendRequest, _CFMessagePortInvalidate,
 *   _mb_xpc_cf_send_request7 (MacBridge-private trampoline target).
 */
#ifndef MB_XPC_H
#define MB_XPC_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------- constants */

#define MB_XPC_MAX_MESSAGE  (1024u * 1024u)
#define MB_XPC_MAX_DEPTH            16u
#define MB_XPC_MAX_ELEMENTS       4096u
#define MB_XPC_PROTOCOL_VERSION 0x00010000u

#define MB_XPC_OK        0
#define MB_XPC_ERR      (-1)
#define MB_XPC_TIMEOUT  (-2)

/* ---------------------------------------------------------- transport API */

typedef struct mb_xpc_endpoint mb_xpc_endpoint_t;

/* Create the rendezvous socket and listen on it (listener endpoint). */
int mb_xpc_transport_listen(const char *service, mb_xpc_endpoint_t **out,
                            char *err, size_t errlen);
/* Accept one client (timeout_ms: <0 blocks, 0 non-blocking, >0 bounded).
 * Returns MB_XPC_OK, MB_XPC_TIMEOUT, or MB_XPC_ERR. */
int mb_xpc_transport_accept(mb_xpc_endpoint_t *listener, int timeout_ms,
                            mb_xpc_endpoint_t **out, char *err, size_t errlen);
/* Connect to a service and complete the client handshake. */
int mb_xpc_transport_connect(const char *service, int timeout_ms,
                             mb_xpc_endpoint_t **out, char *err, size_t errlen);
/* Send one framed payload.  Returns MB_XPC_OK, MB_XPC_TIMEOUT or MB_XPC_ERR. */
int mb_xpc_transport_send(mb_xpc_endpoint_t *ep, const void *payload,
                          size_t len, int timeout_ms);
/* Receive one framed payload (malloc'd; caller frees).  Returns MB_XPC_OK,
 * MB_XPC_TIMEOUT or MB_XPC_ERR (including EOF/protocol error). */
int mb_xpc_transport_recv(mb_xpc_endpoint_t *ep, void **payload, size_t *len,
                          int timeout_ms, char *err, size_t errlen);
void mb_xpc_transport_close(mb_xpc_endpoint_t *ep);
int  mb_xpc_transport_fd(const mb_xpc_endpoint_t *ep);

/* ------------------------------------------------------- XPC object model */

/* Opaque to callers; the 12-byte header is shared by xpc_message.c and
 * xpc_connection.c (connection objects embed it as their first member). */
#define MB_XPC_OBJ_MAGIC 0x4d42584fu /* 'MBXO' */
struct mb_xpc_object {
    uint32_t magic;
    uint32_t type;
    int refcount;
};
typedef struct mb_xpc_object *xpc_object_t;
typedef xpc_object_t xpc_connection_t;
typedef void (*xpc_handler_t)(xpc_object_t object);

xpc_connection_t xpc_connection_create(const char *name, void *targetq);
void xpc_connection_set_event_handler(xpc_connection_t connection,
                                      xpc_handler_t handler);
void xpc_connection_resume(xpc_connection_t connection);
void xpc_connection_send_message(xpc_connection_t connection,
                                 xpc_object_t message);

xpc_object_t xpc_string_create(const char *string);
xpc_object_t xpc_int64_create(int64_t value);
xpc_object_t xpc_data_create(const void *bytes, size_t length);
xpc_object_t xpc_array_create(const xpc_object_t *objects, size_t count);
void xpc_array_append(xpc_object_t array, xpc_object_t value);
xpc_object_t xpc_dictionary_create(const char * const *keys,
                                   const xpc_object_t *values, size_t count);

void xpc_dictionary_set_string(xpc_object_t dictionary, const char *key,
                               const char *string);
void xpc_dictionary_set_int64(xpc_object_t dictionary, const char *key,
                              int64_t value);
void xpc_dictionary_set_data(xpc_object_t dictionary, const char *key,
                             const void *bytes, size_t length);
void xpc_dictionary_set_array(xpc_object_t dictionary, const char *key,
                              xpc_object_t array);
const char *xpc_dictionary_get_string(xpc_object_t dictionary, const char *key);
int64_t xpc_dictionary_get_int64(xpc_object_t dictionary, const char *key);
const void *xpc_dictionary_get_data(xpc_object_t dictionary, const char *key,
                                    size_t *length);
xpc_object_t xpc_dictionary_get_array(xpc_object_t dictionary, const char *key);

void xpc_object_release(xpc_object_t object);
void xpc_release(xpc_object_t object);
xpc_object_t xpc_retain(xpc_object_t object);

/* T5 extras beyond the DI-E2 minimal list, required to inspect the
 * array-of-strings dictionary test (Apple read-only accessors). */
size_t xpc_array_get_count(xpc_object_t array);
const char *xpc_array_get_string(xpc_object_t array, size_t index);
xpc_object_t xpc_array_get_value(xpc_object_t array, size_t index);
void xpc_array_append_value(xpc_object_t array, xpc_object_t value);

/* ---------------------------------------------- serialization (internal) */

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
} mb_xpc_buf_t;

/* Encode one object into `out` (appends; out must be zero-initialised).
 * Returns MB_XPC_OK or MB_XPC_ERR with err filled. */
int mb_xpc_object_encode(xpc_object_t object, mb_xpc_buf_t *out,
                         char *err, size_t errlen);
/* Decode one object from exactly `len` bytes.  Returns a +1 object or NULL. */
xpc_object_t mb_xpc_object_decode(const uint8_t *data, size_t len,
                                  char *err, size_t errlen);
void mb_xpc_buf_free(mb_xpc_buf_t *buf);

/* Internal hooks between xpc_message.c and xpc_connection.c. */
void mb_xpc_set_release_hook(void (*hook)(xpc_object_t));
void mb_xpc_connection_destroy(xpc_object_t object);
/* Map the guest-visible arena and append it as a segment of the main
 * image so strings/data returned to guest code pass the interpreter's
 * mem_ok() check (caller: mb_xpc_set_link_ctx in xpc_connection.c). */
void mb_xpc_arena_attach(void *link_ctx);

/* ---------------------------------------------- CFMessagePort subset */

#if defined(__has_include)
# if __has_include("mb_cf.h")
#  include "mb_cf.h"
#  define MB_XPC_HAVE_CF 1
# endif
#endif
#ifndef MB_XPC_HAVE_CF
typedef const void *CFAllocatorRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFData *CFDataRef;
typedef long CFIndex;
typedef unsigned char Boolean;
typedef double CFTimeInterval;
#endif
typedef int32_t SInt32;

typedef const struct __CFMessagePort *CFMessagePortRef;

typedef const void *(*CFMessagePortRetainCallBack)(const void *info);
typedef void (*CFMessagePortReleaseCallBack)(const void *info);
typedef CFStringRef (*CFMessagePortCopyDescriptionCallBack)(const void *info);

typedef struct {
    CFIndex version;
    void *info;
    CFMessagePortRetainCallBack retain;
    CFMessagePortReleaseCallBack release;
    CFMessagePortCopyDescriptionCallBack copyDescription;
} CFMessagePortContext;

typedef CFDataRef (*CFMessagePortCallBack)(CFMessagePortRef local, SInt32 msgid,
                                           CFDataRef data, void *info);
typedef void (*CFMessagePortInvalidationCallBack)(CFMessagePortRef ms,
                                                  void *info);

#define kCFMessagePortSuccess              0
#define kCFMessagePortSendTimeout         -1
#define kCFMessagePortReceiveTimeout      -2
#define kCFMessagePortIsInvalid           -3
#define kCFMessagePortTransportError      -4
#define kCFMessagePortBecameInvalidError  -5

CFMessagePortRef CFMessagePortCreateLocal(CFAllocatorRef allocator,
                                          CFStringRef name,
                                          CFMessagePortCallBack callout,
                                          CFMessagePortContext *context,
                                          Boolean *shouldFreeInfo);
CFMessagePortRef CFMessagePortCreateRemote(CFAllocatorRef allocator,
                                           CFStringRef name);
SInt32 CFMessagePortSendRequest(CFMessagePortRef remote, SInt32 msgid,
                                CFDataRef data, CFTimeInterval sendTimeout,
                                CFTimeInterval rcvTimeout,
                                CFStringRef replyMode,
                                CFDataRef *returnData);
void CFMessagePortInvalidate(CFMessagePortRef ms);

/* Host helper called by the guest trampoline: `args` points to 7 uint64_t
 * slots (x0..x6).  MacBridge-private extension. */
uint64_t mb_xpc_cf_send_request7(uint64_t args);

/* ------------------------------------------- guest-call bridge / wiring */

/* Called from src/main.c with the running mb_link_ctx_t before the guest
 * starts; enables cross-thread guest callbacks (event handlers/callouts). */
void mb_xpc_set_link_ctx(void *link_ctx);
/* Run a guest ARM64 function pointer with x0..x3 and capture the full x0
 * return in *ret_full.  Returns 1 when executed, 0 when no link context or
 * function is available. */
int mb_xpc_call_guest(uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2,
                      uint64_t a3, uint64_t *ret_full, char *err,
                      size_t errlen);

/* Symbol lookup/dispatch hooks registered in src/shims.c. */
void *mb_xpc_shim_lookup(const char *name);
int   mb_xpc_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

#ifdef __cplusplus
}
#endif

#endif /* MB_XPC_H */
