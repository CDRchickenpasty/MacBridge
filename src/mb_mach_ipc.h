/*
 * mb_mach_ipc.h — local Mach IPC substrate for MacBridge (agent A).
 *
 * Scope decision DA2 (option b, local-port bridge):
 *   - A Mach port name is a small non-zero integer allocated from a
 *     process-local port table.  Each port is backed by a host AF_UNIX
 *     SOCK_DGRAM socketpair (the "port as fd/socket" bridge).
 *   - mach_msg send/recv are implemented with sendmsg/recvmsg datagrams.
 *   - Port right types and refcounts are tracked per local name (SEND,
 *     RECEIVE, SEND_ONCE); see mb_mach_port_mod_refs().  msgh_bits message
 *     type names (MAKE_SEND/COPY_SEND/MOVE_SEND/... and reply-port
 *     dispositions) are validated on send and the reply-port disposition is
 *     reported in the received header's bits.  Cross-process (task) ports
 *     are deferred.
 *   - Rights-aware path returns MACH_SEND_NO_BUFFER when the socket queue is
 *     full and the caller asked for a non-blocking send.
 *   - Out-of-line descriptors (the OOL structs below) are published ABI for
 *     this milestone but not implemented; complex messages are not
 *     interpreted (DA-E3 option a: rights/refcounts only).
 *
 * Error codes and the 24-byte message header layout match Darwin arm64
 * (osfmk/mach/message.h).
 */
#ifndef MB_MACH_IPC_H
#define MB_MACH_IPC_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t mb_mach_port_t;
typedef uint32_t mb_mach_msg_bits_t;
typedef uint32_t mb_mach_msg_size_t;
typedef uint32_t mb_mach_msg_id_t;

/* Darwin mach/port.h port right types. */
typedef uint32_t mb_mach_port_right_t;
#define MB_MACH_PORT_RIGHT_SEND       0u
#define MB_MACH_PORT_RIGHT_RECEIVE    1u
#define MB_MACH_PORT_RIGHT_SEND_ONCE  2u

/* Darwin kern_return.h subset returned by port operations. */
#define MB_MACH_KERN_SUCCESS            0u
#define MB_MACH_KERN_INVALID_ARGUMENT   4u
#define MB_MACH_KERN_INVALID_NAME     15u
#define MB_MACH_KERN_INVALID_RIGHT    17u

/* Darwin mach/message.h message type names (msgh_bits remote/local fields). */
#define MB_MACH_MSG_TYPE_NONE              0u
#define MB_MACH_MSG_TYPE_MOVE_RECEIVE     16u
#define MB_MACH_MSG_TYPE_MOVE_SEND        17u
#define MB_MACH_MSG_TYPE_MOVE_SEND_ONCE   18u
#define MB_MACH_MSG_TYPE_COPY_SEND        19u
#define MB_MACH_MSG_TYPE_MAKE_SEND        20u
#define MB_MACH_MSG_TYPE_MAKE_SEND_ONCE   21u
#define MB_MACH_MSG_TYPE_DISPOSE_RECEIVE  24u
#define MB_MACH_MSG_TYPE_DISPOSE_SEND     25u
#define MB_MACH_MSG_TYPE_DISPOSE_SEND_ONCE 26u

#define MB_MACH_MSGH_BITS(remote, local) \
    ((mb_mach_msg_bits_t)(remote) | ((mb_mach_msg_bits_t)(local) << 8))
#define MB_MACH_MSGH_BITS_REMOTE(bits) ((bits) & 0x1fu)
#define MB_MACH_MSGH_BITS_LOCAL(bits)  (((bits) >> 8) & 0x1fu)
#define MB_MACH_MSGH_BITS_COMPLEX      0x80000000u

#define MB_MACH_PORT_NULL   0u
#define MB_MACH_PORT_DEAD   0xffffffffu

/* Darwin mach_msg_header_t (24 bytes on arm64). */
typedef struct mb_mach_msg_header {
    mb_mach_msg_bits_t bits;
    mb_mach_msg_size_t size;
    mb_mach_port_t     remote_port;
    mb_mach_port_t     local_port;
    mb_mach_port_t     voucher_port;
    mb_mach_msg_id_t   id;
} mb_mach_msg_header_t;

/* Darwin mach_msg_option_t values used by the local bridge. */
#define MB_MACH_SEND_MSG       0x00000001u
#define MB_MACH_RCV_MSG        0x00000002u
#define MB_MACH_RCV_LARGE      0x00000004u
#define MB_MACH_SEND_TIMEOUT   0x00000010u
#define MB_MACH_SEND_INTERRUPT 0x00000040u
#define MB_MACH_RCV_TIMEOUT    0x00000100u
#define MB_MACH_RCV_INTERRUPT  0x00000400u

/* Darwin mach_msg_return_t values (subset implemented by this bridge). */
#define MB_MACH_MSG_SUCCESS          0x00000000u
#define MB_MACH_SEND_INVALID_DATA    0x10000002u
#define MB_MACH_SEND_INVALID_DEST    0x10000003u
#define MB_MACH_SEND_TIMED_OUT       0x10000004u
#define MB_MACH_SEND_MSG_TOO_SMALL   0x10000008u
#define MB_MACH_SEND_INVALID_HEADER  0x10000010u
#define MB_MACH_SEND_NO_BUFFER       0x1000000du
#define MB_MACH_SEND_TOO_LARGE       0x1000000eu
#define MB_MACH_SEND_INVALID_RIGHT   0x1000000au
#define MB_MACH_SEND_INVALID_TYPE    0x1000000fu
#define MB_MACH_RCV_INVALID_NAME     0x10004002u
#define MB_MACH_RCV_TIMED_OUT        0x10004003u
#define MB_MACH_RCV_TOO_LARGE        0x10004004u
#define MB_MACH_RCV_INVALID_DATA     0x10004008u

/* Process-local port table. */
#define MB_MACH_MAX_PORTS 64

/* Minimal complex-message / OOL descriptor subset (local bridge limits).
 * Published ABI only: this milestone implements rights/refcounts and
 * msgh_bits validation (DA-E3 option a), not OOL transfers. */
#define MB_MACH_MAX_DESCRIPTORS 4u
#define MB_MACH_MAX_OOL         (16u * 1024u)

typedef struct mb_mach_msg_body {
    uint32_t msgh_descriptor_count;
} mb_mach_msg_body_t;

/* Darwin arm64 mach_msg_ool_descriptor_t (16 bytes): address, bitfield word
 * {deallocate:8, copy:8, pad:8, type:8} in the low-to-high byte order, size. */
typedef struct mb_mach_msg_ool_descriptor {
    uint64_t address;
    uint32_t flags;
    uint32_t size;
} mb_mach_msg_ool_descriptor_t;

#define MB_MACH_MSG_PORT_DESCRIPTOR          0u
#define MB_MACH_MSG_OOL_DESCRIPTOR           1u
#define MB_MACH_MSG_OOL_PORTS_DESCRIPTOR     2u
#define MB_MACH_MSG_OOL_VOLATILE_DESCRIPTOR  3u

#define MB_MACH_MSG_PHYSICAL_COPY 0u
#define MB_MACH_MSG_VIRTUAL_COPY  1u

#define MB_MACH_OOL_DESC_FLAGS(deallocate, copy, type) \
    ((uint32_t)(deallocate) | ((uint32_t)(copy) << 8) | ((uint32_t)(type) << 24))
#define MB_MACH_OOL_DESC_DEALLOCATE(flags) ((flags) & 0xffu)
#define MB_MACH_OOL_DESC_COPY(flags)       (((flags) >> 8) & 0xffu)
#define MB_MACH_OOL_DESC_TYPE(flags)       (((flags) >> 24) & 0xffu)

/* Allocate a local port (one AF_UNIX SOCK_DGRAM socketpair).
 * Returns a non-zero port name, or MB_MACH_PORT_NULL when the table is full
 * or the socketpair could not be created.  The local allocation grants one
 * receive right and one send right on the returned name so existing local
 * callers can use it as both destination and receive port; use
 * mb_mach_port_mod_refs() to adjust individual right counts. */
mb_mach_port_t mb_mach_port_alloc(void);

/* Adjust the right refcount for `right` on `name` by `delta` (positive adds,
 * negative removes).  Only SEND, RECEIVE and SEND_ONCE are supported.  A
 * negative delta that would go below zero returns MB_MACH_KERN_INVALID_RIGHT.
 * When the SEND count is zero, sends to the name return
 * MB_MACH_SEND_INVALID_RIGHT; when the RECEIVE count is zero, receives on
 * the name return MB_MACH_RCV_INVALID_NAME (a zero RECEIVE count with a
 * positive SEND count is a send-only name).  When all right counts reach
 * zero, the name is freed and the socketpair is closed (refcount dealloc).
 * Unknown name returns MB_MACH_KERN_INVALID_NAME; bad right or delta 0 with
 * an unsupported right returns MB_MACH_KERN_INVALID_ARGUMENT. */
uint32_t mb_mach_port_mod_refs(mb_mach_port_t name,
                              mb_mach_port_right_t right, int delta);

/* Destroy a port: drop all its right refs, close the socketpair, and make the
 * name invalid for future sends and receives (local name release). */
void mb_mach_port_destroy(mb_mach_port_t name);

/* Send `header->size` bytes (header + inline payload) to
 * header->remote_port.  If header->local_port names a live port it is carried
 * to the receiver as the reply port (header->remote_port in the received
 * header).  `timeout_ms`: < 0 blocks, 0 is non-blocking, > 0 waits up to the
 * timeout.  Returns MB_MACH_MSG_SUCCESS or one of the MB_MACH_SEND_* codes.
 *
 * msgh_bits (DA-E3 option a):
 *   - bits == 0 is the legacy send: no right checks; a non-null
 *     header->local_port is carried as the reply port.
 *   - bits != 0: the remote field names the destination disposition and
 *     must be COPY_SEND, MOVE_SEND, MAKE_SEND, MAKE_SEND_ONCE or
 *     MOVE_SEND_ONCE; the local field names the reply-port disposition and
 *     must be NONE (no reply port is carried) or one of those five.  Any
 *     other type name returns MB_MACH_SEND_INVALID_RIGHT.
 *   - Required rights: COPY_SEND/MOVE_SEND need a SEND right on the named
 *     port, MOVE_SEND_ONCE a SEND_ONCE right, MAKE_SEND/MAKE_SEND_ONCE a
 *     RECEIVE right.  A missing required right, a dead or unknown reply-port
 *     name, or a local disposition other than NONE with a null
 *     header->local_port returns MB_MACH_SEND_INVALID_RIGHT.  With local
 *     disposition NONE the reply port is not carried and header->local_port
 *     is ignored.
 *   - MOVE_SEND / MOVE_SEND_ONCE on the destination consume one SEND /
 *     SEND_ONCE right; local COPY_SEND / MAKE_SEND add one SEND right on
 *     the reply port and local MAKE_SEND_ONCE adds one SEND_ONCE right;
 *     local MOVE_SEND / MOVE_SEND_ONCE carry the existing right without
 *     changing the count.  A name whose counts reach zero is freed
 *     (refcount dealloc).  The right changes are reserved when the send
 *     starts and restored if the datagram is not accepted, so a failed send
 *     leaves every right count unchanged.
 *   - The reply-port disposition is reported to the receiver in the
 *     received header's bits remote field: MOVE_SEND for a reply send right,
 *     MOVE_SEND_ONCE for a reply send-once right, NONE when no reply port
 *     was carried (received remote_port is then MB_MACH_PORT_NULL). */
uint32_t mb_mach_msg_send(const mb_mach_msg_header_t *header, int timeout_ms);

/* Receive a message from `port` into `header` (capacity `rcv_size` bytes,
 * including the 24-byte header).  A receive needs a live RECEIVE right: an
 * unknown name or a name whose RECEIVE count is zero returns
 * MB_MACH_RCV_INVALID_NAME.  Fills header->size, header->remote_port
 * (the sender's reply port, or MB_MACH_PORT_NULL), header->local_port (the
 * receiving port), voucher_port = 0, header->id, and header->bits: the
 * remote field reports the reply-port disposition (MOVE_SEND,
 * MOVE_SEND_ONCE or NONE; see mb_mach_msg_send) and the local field is
 * NONE.  `timeout_ms` has the same meaning as for send.  Returns
 * MB_MACH_MSG_SUCCESS or one of the MB_MACH_RCV_* codes; on
 * MB_MACH_RCV_TOO_LARGE the message is left in the queue when
 * MB_MACH_RCV_LARGE is passed in `options`. */
uint32_t mb_mach_msg_recv(mb_mach_port_t port, mb_mach_msg_header_t *header,
                          uint32_t rcv_size, uint32_t options,
                          int timeout_ms);

/* Darwin ABI bridges, resolved by src/shims.c for guest ARM64 code. */
uint64_t mb_darwin_mach_msg(uint64_t msg, uint64_t option,
                            uint64_t send_size, uint64_t rcv_size,
                            uint64_t rcv_name, uint64_t timeout,
                            uint64_t notify);
uint64_t mb_darwin_mach_port_allocate(uint64_t task, uint64_t right,
                                     uint64_t name_out);
uint64_t mb_darwin_mach_port_deallocate(uint64_t task, uint64_t name);
uint64_t mb_darwin_mach_port_mod_refs(uint64_t task, uint64_t name,
                                     uint64_t right, uint64_t delta);

/* Symbol lookup for the Mach bridges (called from mb_thread_shim_lookup). */
void *mb_mach_ipc_shim_lookup(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* MB_MACH_IPC_H */
