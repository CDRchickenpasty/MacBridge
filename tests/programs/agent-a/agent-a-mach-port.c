/*
 * agent-a-mach-port.c — local Mach port round trip: allocate, send, receive,
 * payload + reply port, timeout, destroy.  Prints "OK agent-a-mach-port".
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

static void put_hdr(mbuf_t *m, aa_u32 remote, aa_u32 local, int id,
                    const char *payload, aa_u32 paylen) {
    aa_zero(m, sizeof(*m));
    m->h.bits = 0;
    m->h.size = 24u + paylen;
    m->h.remote_port = remote;
    m->h.local_port = local;
    m->h.voucher_port = 0;
    m->h.id = id;
    volatile aa_u8 *pp = m->payload;
    for (aa_u32 i = 0; i < paylen; i++) pp[i] = (aa_u8)payload[i];
}

static int payload_is(const mbuf_t *m, const char *s, aa_u32 n) {
    const volatile aa_u8 *pp = m->payload;
    for (aa_u32 i = 0; i < n; i++)
        if (pp[i] != (aa_u8)s[i]) return 0;
    return 1;
}

#define SEND (0x1u | 0x10u)   /* MACH_SEND_MSG | MACH_SEND_TIMEOUT */
#define RCV  (0x2u | 0x100u)  /* MACH_RCV_MSG | MACH_RCV_TIMEOUT */

int main(void) {
    aa_u32 p = 0, q = 0;
    int rc;

    if (mach_port_allocate(0, 1, &p) != 0 || p == 0 || p == 0xffffffffu)
        aa_fail("agent-a-mach-port", 11);
    if (mach_port_allocate(0, 1, &q) != 0 || q == 0 || q == p)
        aa_fail("agent-a-mach-port", 12);

    /* request: p = reply port, q = destination */
    put_hdr(&g_send, q, p, 0x1234, "hello", 5);
    rc = mach_msg(&g_send, SEND, g_send.h.size, 0, 0, 0, 0);
    if (rc != 0) aa_fail("agent-a-mach-port", 13);

    aa_zero(&g_recv, sizeof(g_recv));
    rc = mach_msg(&g_recv, RCV, 0, sizeof(g_recv), q, 0, 0);
    if (rc != 0) aa_fail("agent-a-mach-port", 14);
    if (g_recv.h.id != 0x1234) aa_fail("agent-a-mach-port", 15);
    if (g_recv.h.remote_port != p) aa_fail("agent-a-mach-port", 16);
    if (g_recv.h.local_port != q) aa_fail("agent-a-mach-port", 17);
    if (g_recv.h.size != 29u) aa_fail("agent-a-mach-port", 18);
    if (!payload_is(&g_recv, "hello", 5)) aa_fail("agent-a-mach-port", 19);

    /* reply to the carried reply port (p), no further reply port */
    put_hdr(&g_send, p, 0, 0x5678, "ok!", 3);
    rc = mach_msg(&g_send, SEND, g_send.h.size, 0, 0, 0, 0);
    if (rc != 0) aa_fail("agent-a-mach-port", 20);

    aa_zero(&g_recv, sizeof(g_recv));
    rc = mach_msg(&g_recv, RCV, 0, sizeof(g_recv), p, 0, 0);
    if (rc != 0) aa_fail("agent-a-mach-port", 21);
    if (g_recv.h.id != 0x5678) aa_fail("agent-a-mach-port", 22);
    if (g_recv.h.remote_port != 0) aa_fail("agent-a-mach-port", 23);
    if (g_recv.h.local_port != p) aa_fail("agent-a-mach-port", 24);
    if (g_recv.h.size != 27u) aa_fail("agent-a-mach-port", 25);
    if (!payload_is(&g_recv, "ok!", 3)) aa_fail("agent-a-mach-port", 26);

    /* empty receive with timeout 0 -> MACH_RCV_TIMED_OUT */
    rc = mach_msg(&g_recv, RCV, 0, sizeof(g_recv), p, 0, 0);
    if ((aa_u32)rc != 0x10004003u) aa_fail("agent-a-mach-port", 27);

    /* destroy q: sending to it now fails with MACH_SEND_INVALID_DEST */
    if (mach_port_deallocate(0, q) != 0) aa_fail("agent-a-mach-port", 28);
    put_hdr(&g_send, q, 0, 7, "x", 1);
    rc = mach_msg(&g_send, SEND, g_send.h.size, 0, 0, 0, 0);
    if ((aa_u32)rc != 0x10000003u) aa_fail("agent-a-mach-port", 29);

    if (mach_port_deallocate(0, p) != 0) aa_fail("agent-a-mach-port", 30);
    return aa_pass("agent-a-mach-port");
}
