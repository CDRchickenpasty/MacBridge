/*
 * mb_mach_ipc.h — local Mach IPC substrate for MacBridge (agent A).
 *
 * Scope decision DA2 (option b, local-port bridge):
 *   - A Mach port name is a small non-zero integer allocated from a
 *     process-local port table.  Each port is backed by a host AF_UNIX
 *     SOCK_DGRAM socketpair (the "port as fd/socket" bridge).
 *   - mach_msg send/recv are implemented with sendmsg/recvmsg datagrams.
 *   - Port rights are not tracked; cross-process (task) ports are deferred.
 *   - Rights-aware path returns MACH_SEND_NO_BUFFER when the socket queue is
 *     full and the caller asked for a non-blocking send.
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
#define MB_MACH_RCV_INVALID_NAME     0x10004002u
#define MB_MACH_RCV_TIMED_OUT        0x10004003u
#define MB_MACH_RCV_TOO_LARGE        0x10004004u
#define MB_MACH_RCV_INVALID_DATA     0x10004008u

/* Process-local port table. */
#define MB_MACH_MAX_PORTS 64

/* Allocate a local port (one AF_UNIX SOCK_DGRAM socketpair).
 * Returns a non-zero port name, or MB_MACH_PORT_NULL when the table is full
 * or the socketpair could not be created. */
mb_mach_port_t mb_mach_port_alloc(void);

/* Destroy a port: drop queued messages, close the socketpair, and make the
 * name invalid for future sends and receives. */
void mb_mach_port_destroy(mb_mach_port_t name);

/* Send `header->size` bytes (header + inline payload) to
 * header->remote_port.  If header->local_port names a live port it is carried
 * to the receiver as the reply port (header->remote_port in the received
 * header).  `timeout_ms`: < 0 blocks, 0 is non-blocking, > 0 waits up to the
 * timeout.  Returns MB_MACH_MSG_SUCCESS or one of the MB_MACH_SEND_* codes. */
uint32_t mb_mach_msg_send(const mb_mach_msg_header_t *header, int timeout_ms);

/* Receive a message from `port` into `header` (capacity `rcv_size` bytes,
 * including the 24-byte header).  Fills header->size, header->remote_port
 * (the sender's reply port, or MB_MACH_PORT_NULL), header->local_port (the
 * receiving port), voucher_port = 0 and header->id.  `timeout_ms` has the
 * same meaning as for send.  Returns MB_MACH_MSG_SUCCESS or one of the
 * MB_MACH_RCV_* codes; on MB_MACH_RCV_TOO_LARGE the message is left in the
 * queue when MB_MACH_RCV_LARGE is passed in `options`. */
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

/* Symbol lookup for the Mach bridges (called from mb_thread_shim_lookup). */
void *mb_mach_ipc_shim_lookup(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* MB_MACH_IPC_H */
