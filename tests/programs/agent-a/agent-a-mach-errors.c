/*
 * agent-a-mach-errors.c — local Mach IPC error codes: invalid destination,
 * queue full (non-blocking), invalid receive name, too-small send, receive
 * buffer too small, and receive on a destroyed port.
 * Prints "OK agent-a-mach-errors" on success.
 */
#include "agent_a_test.h"

typedef struct {
    aa_u32 bits;
    aa_u32 size;
    aa_u32 remote_port;
    aa_u32 local_port;
    aa_u32 voucher_port;
    aa_i32 id;
} mhdr_t;

typedef struct {
    mhdr_t h;
    aa_u8 payload[512];
} mbuf_t;

static mbuf_t g_send;
static mbuf_t g_recv;

extern int mach_msg(void *msg, int option, aa_u32 send_size, aa_u32 rcv_size,
                    aa_u32 rcv_name, aa_u32 timeout, aa_u32 notify);
extern int mach_port_allocate(aa_u32 task, aa_u32 right, aa_u32 *name);
extern int mach_port_deallocate(aa_u32 task, aa_u32 name);

#define SEND (0x1u | 0x10u)   /* MACH_SEND_MSG | MACH_SEND_TIMEOUT */
#define RCV  (0x2u | 0x100u)  /* MACH_RCV_MSG | MACH_RCV_TIMEOUT */

static void put_hdr(mbuf_t *m, aa_u32 remote, aa_u32 local, int id,
                    aa_u32 paylen) {
    aa_zero(m, sizeof(*m));
    m->h.bits = 0;
    m->h.size = 24u + paylen;
    m->h.remote_port = remote;
    m->h.local_port = local;
    m->h.voucher_port = 0;
    m->h.id = id;
    volatile aa_u8 *pp = m->payload;
    for (aa_u32 i = 0; i < paylen; i++)
        pp[i] = (aa_u8)(0x40u + (i & 0x3fu));
}

int main(void) {
    aa_u32 p = 0, q = 0;
    int rc;

    if (mach_port_allocate(0, 1, &p) != 0 || p == 0)
        aa_fail("agent-a-mach-errors", 11);
    if (mach_port_allocate(0, 1, &q) != 0 || q == 0)
        aa_fail("agent-a-mach-errors", 12);

    /* 1. invalid destination (unknown name and MACH_PORT_NULL) */
    put_hdr(&g_send, 0x7fffffffu, 0, 1, 8);
    rc = mach_msg(&g_send, SEND, g_send.h.size, 0, 0, 0, 0);
    if ((aa_u32)rc != 0x10000003u) aa_fail("agent-a-mach-errors", 13);
    put_hdr(&g_send, 0, 0, 1, 8);
    rc = mach_msg(&g_send, SEND, g_send.h.size, 0, 0, 0, 0);
    if ((aa_u32)rc != 0x10000003u) aa_fail("agent-a-mach-errors", 14);

    /* 2. invalid receive name */
    aa_zero(&g_recv, sizeof(g_recv));
    rc = mach_msg(&g_recv, RCV, 0, sizeof(g_recv), 0x7fffffffu, 0, 0);
    if ((aa_u32)rc != 0x10004002u) aa_fail("agent-a-mach-errors", 15);

    /* 3. send buffer smaller than the 24-byte Mach header */
    put_hdr(&g_send, q, 0, 2, 0);
    rc = mach_msg(&g_send, SEND, 8u, 0, 0, 0, 0);
    if ((aa_u32)rc != 0x10000008u) aa_fail("agent-a-mach-errors", 16);

    /* 4. fill q with non-blocking sends -> MACH_SEND_NO_BUFFER */
    int sent = 0;
    aa_u32 last = 0;
    for (int i = 0; i < 512; i++) {
        put_hdr(&g_send, q, 0, i, 512);
        rc = mach_msg(&g_send, SEND, g_send.h.size, 0, 0, 0, 0);
        if (rc == 0) { sent++; continue; }
        last = (aa_u32)rc;
        break;
    }
    if (last != 0x1000000du) aa_fail("agent-a-mach-errors", 17);
    if (sent < 1) aa_fail("agent-a-mach-errors", 18);

    /* 5. receive buffer too small -> MACH_RCV_TOO_LARGE; message stays queued */
    aa_zero(&g_recv, sizeof(g_recv));
    rc = mach_msg(&g_recv, RCV, 0, 24u + 16u, q, 0, 0);
    if ((aa_u32)rc != 0x10004004u) aa_fail("agent-a-mach-errors", 19);

    /* 6. retry with a sufficient buffer receives the first (id 0) message */
    aa_zero(&g_recv, sizeof(g_recv));
    rc = mach_msg(&g_recv, RCV, 0, sizeof(g_recv), q, 0, 0);
    if (rc != 0) aa_fail("agent-a-mach-errors", 20);
    if (g_recv.h.id != 0) aa_fail("agent-a-mach-errors", 21);
    if (g_recv.h.size != 24u + 512u) aa_fail("agent-a-mach-errors", 22);
    if (g_recv.h.local_port != q) aa_fail("agent-a-mach-errors", 23);
    const volatile aa_u8 *rp = g_recv.payload;
    for (int i = 0; i < 512; i++) {
        aa_u8 expect = (aa_u8)(0x40u + (i & 0x3fu));
        if (rp[i] != expect) aa_fail("agent-a-mach-errors", 24);
    }

    /* 7. receive on a destroyed port -> MACH_RCV_INVALID_NAME */
    if (mach_port_deallocate(0, q) != 0) aa_fail("agent-a-mach-errors", 25);
    rc = mach_msg(&g_recv, RCV, 0, sizeof(g_recv), q, 0, 0);
    if ((aa_u32)rc != 0x10004002u) aa_fail("agent-a-mach-errors", 26);

    if (mach_port_deallocate(0, p) != 0) aa_fail("agent-a-mach-errors", 27);
    return aa_pass("agent-a-mach-errors");
}
