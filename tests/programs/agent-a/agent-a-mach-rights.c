/*
 * agent-a-mach-rights.c — local Mach port rights and msgh_bits dispositions:
 * mod_refs (SEND/RECEIVE/SEND_ONCE), COPY_SEND/MOVE_SEND/MAKE_SEND and
 * MAKE_SEND_ONCE/MOVE_SEND_ONCE sends, reply-port disposition reporting,
 * invalid type names, missing rights, failed-send restore and refcount
 * dealloc.  Prints "OK agent-a-mach-rights" on success.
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
    aa_u8 payload[64];
} mbuf_t;

static mbuf_t g_send;
static mbuf_t g_recv;

extern int mach_msg(void *msg, int option, aa_u32 send_size, aa_u32 rcv_size,
                    aa_u32 rcv_name, aa_u32 timeout, aa_u32 notify);
extern int mach_port_allocate(aa_u32 task, aa_u32 right, aa_u32 *name);
extern int mach_port_deallocate(aa_u32 task, aa_u32 name);
extern int mach_port_mod_refs(aa_u32 task, aa_u32 name, aa_u32 right,
                              int delta);

#define SEND (0x1u | 0x10u)   /* MACH_SEND_MSG | MACH_SEND_TIMEOUT */
#define RCV  (0x2u | 0x100u)  /* MACH_RCV_MSG | MACH_RCV_TIMEOUT */

#define RIGHT_SEND      0u
#define RIGHT_RECEIVE   1u
#define RIGHT_SEND_ONCE 2u

#define KERN_SUCCESS          0u
#define KERN_INVALID_ARGUMENT 4u
#define KERN_INVALID_NAME     15u
#define KERN_INVALID_RIGHT    17u

#define TYPE_NONE            0u
#define TYPE_MOVE_SEND       17u
#define TYPE_MOVE_SEND_ONCE  18u
#define TYPE_COPY_SEND       19u
#define TYPE_MAKE_SEND       20u
#define TYPE_MAKE_SEND_ONCE  21u
#define TYPE_DISPOSE_RECEIVE 24u

#define BITS(remote, local) ((aa_u32)(remote) | ((aa_u32)(local) << 8))

#define E_SEND_INVALID_DEST  0x10000003u
#define E_SEND_INVALID_RIGHT 0x1000000au
#define E_SEND_NO_BUFFER     0x1000000du
#define E_RCV_INVALID_NAME   0x10004002u
#define E_RCV_TIMED_OUT      0x10004003u

static void put_msg(mbuf_t *m, aa_u32 bits, aa_u32 remote, aa_u32 local,
                    int id) {
    aa_zero(m, sizeof(*m));
    m->h.bits = bits;
    m->h.size = 24u;
    m->h.remote_port = remote;
    m->h.local_port = local;
    m->h.voucher_port = 0;
    m->h.id = id;
}

static aa_u32 do_send(aa_u32 bits, aa_u32 remote, aa_u32 local, int id) {
    put_msg(&g_send, bits, remote, local, id);
    return (aa_u32)mach_msg(&g_send, SEND, g_send.h.size, 0, 0, 0, 0);
}

static aa_u32 do_recv(aa_u32 port, aa_u32 tmo) {
    aa_zero(&g_recv, sizeof(g_recv));
    return (aa_u32)mach_msg(&g_recv, RCV, 0, sizeof(g_recv), port, tmo, 0);
}

int main(void) {
    aa_u32 p = 0, q = 0, r = 0;
    aa_u32 rc;

    /* 1. mod_refs argument checks: unknown name, bad right, delta 0,
     *    underflow on SEND and SEND_ONCE. */
    rc = (aa_u32)mach_port_mod_refs(0, 0x7fffffffu, RIGHT_SEND, -1);
    if (rc != KERN_INVALID_NAME) aa_fail("agent-a-mach-rights", 11);
    if (mach_port_allocate(0, RIGHT_RECEIVE, &p) != 0 || p == 0)
        aa_fail("agent-a-mach-rights", 12);
    rc = (aa_u32)mach_port_mod_refs(0, p, 7u, 1);
    if (rc != KERN_INVALID_ARGUMENT) aa_fail("agent-a-mach-rights", 13);
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND, 0);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 14);
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND, -2);
    if (rc != KERN_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 15);
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND_ONCE, -1);
    if (rc != KERN_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 16);

    /* 2. SEND count 0: COPY_SEND and MOVE_SEND fail with INVALID_RIGHT;
     *    MAKE_SEND still works (RECEIVE is held); adding a SEND right
     *    restores COPY_SEND. */
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND, -1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 17);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), p, 0, 0x101);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 18);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), p, 0, 0x102);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 19);
    rc = do_send(BITS(TYPE_MAKE_SEND, TYPE_NONE), p, 0, 0x103);
    if (rc != 0) aa_fail("agent-a-mach-rights", 20);
    rc = do_recv(p, 0);
    if (rc != 0 || g_recv.h.id != 0x103) aa_fail("agent-a-mach-rights", 21);
    if (g_recv.h.bits != 0 || g_recv.h.remote_port != 0)
        aa_fail("agent-a-mach-rights", 22);
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND, 1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 23);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), p, 0, 0x104);
    if (rc != 0) aa_fail("agent-a-mach-rights", 24);
    rc = do_recv(p, 0);
    if (rc != 0 || g_recv.h.id != 0x104) aa_fail("agent-a-mach-rights", 25);

    /* 3. RECEIVE count 0: receive returns RCV_INVALID_NAME; a send-only
     *    name still accepts COPY_SEND; dropping the last right frees the
     *    name (mod_refs and receive then report an unknown name). */
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_RECEIVE, -1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 26);
    rc = do_recv(p, 0);
    if (rc != E_RCV_INVALID_NAME) aa_fail("agent-a-mach-rights", 27);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), p, 0, 0x105);
    if (rc != 0) aa_fail("agent-a-mach-rights", 28);
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND, -1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 29);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), p, 0, 0x106);
    if (rc != E_SEND_INVALID_DEST) aa_fail("agent-a-mach-rights", 30);
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND, 1);
    if (rc != KERN_INVALID_NAME) aa_fail("agent-a-mach-rights", 31);
    rc = do_recv(p, 0);
    if (rc != E_RCV_INVALID_NAME) aa_fail("agent-a-mach-rights", 32);

    /* 4. MOVE_SEND on the destination consumes one SEND right per
     *    successful send; the name survives on its RECEIVE right. */
    if (mach_port_allocate(0, RIGHT_RECEIVE, &q) != 0 || q == 0)
        aa_fail("agent-a-mach-rights", 33);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), q, 0, 0x201);
    if (rc != 0) aa_fail("agent-a-mach-rights", 34);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), q, 0, 0x202);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 35);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), q, 0, 0x203);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 36);
    rc = do_send(BITS(TYPE_MAKE_SEND, TYPE_NONE), q, 0, 0x204);
    if (rc != 0) aa_fail("agent-a-mach-rights", 37);
    rc = do_recv(q, 0);
    if (rc != 0 || g_recv.h.id != 0x201) aa_fail("agent-a-mach-rights", 38);
    rc = do_recv(q, 0);
    if (rc != 0 || g_recv.h.id != 0x204) aa_fail("agent-a-mach-rights", 39);
    /* grant a fresh SEND right on q for the tests below */
    rc = (aa_u32)mach_port_mod_refs(0, q, RIGHT_SEND, 1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 49);

    /* 5. a failed send (queue full, non-blocking) does not consume the
     *    moved SEND right. */
    if (mach_port_allocate(0, RIGHT_RECEIVE, &r) != 0 || r == 0)
        aa_fail("agent-a-mach-rights", 40);
    int queued = 0;
    aa_u32 last = 0;
    for (int i = 0; i < 2048; i++) {
        rc = do_send(0, r, 0, i);
        if (rc == 0) { queued++; continue; }
        last = rc;
        break;
    }
    if (last != E_SEND_NO_BUFFER || queued < 1)
        aa_fail("agent-a-mach-rights", 41);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), r, 0, 0x300);
    if (rc != E_SEND_NO_BUFFER) aa_fail("agent-a-mach-rights", 42);
    for (int i = 0; i < queued; i++) {
        rc = do_recv(r, 0);
        if (rc != 0) aa_fail("agent-a-mach-rights", 43);
    }
    rc = do_recv(r, 0);
    if (rc != E_RCV_TIMED_OUT) aa_fail("agent-a-mach-rights", 44);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), r, 0, 0x301);
    if (rc != 0) aa_fail("agent-a-mach-rights", 45);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), r, 0, 0x302);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 46);
    if (do_recv(r, 0) != 0 || g_recv.h.id != 0x301)
        aa_fail("agent-a-mach-rights", 47);
    if (mach_port_deallocate(0, r) != 0) aa_fail("agent-a-mach-rights", 48);

    /* 6. reply-port disposition: local MOVE_SEND carries a reply send
     *    right reported as MOVE_SEND; the receiver's MOVE_SEND reply
     *    consumes it. */
    if (mach_port_allocate(0, RIGHT_RECEIVE, &p) != 0 || p == 0)
        aa_fail("agent-a-mach-rights", 50);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_MOVE_SEND), q, p, 0x401);
    if (rc != 0) aa_fail("agent-a-mach-rights", 52);
    rc = do_recv(q, 0);
    if (rc != 0 || g_recv.h.id != 0x401) aa_fail("agent-a-mach-rights", 53);
    if (g_recv.h.remote_port != p) aa_fail("agent-a-mach-rights", 54);
    if (g_recv.h.bits != BITS(TYPE_MOVE_SEND, TYPE_NONE))
        aa_fail("agent-a-mach-rights", 55);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), p, 0, 0x402);
    if (rc != 0) aa_fail("agent-a-mach-rights", 56);
    rc = do_recv(p, 0);
    if (rc != 0 || g_recv.h.id != 0x402) aa_fail("agent-a-mach-rights", 57);
    if (g_recv.h.remote_port != 0 || g_recv.h.bits != 0)
        aa_fail("agent-a-mach-rights", 58);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), p, 0, 0x403);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 59);
    rc = do_send(BITS(TYPE_MAKE_SEND, TYPE_NONE), p, 0, 0x404);
    if (rc != 0) aa_fail("agent-a-mach-rights", 60);
    rc = do_recv(p, 0);
    if (rc != 0 || g_recv.h.id != 0x404) aa_fail("agent-a-mach-rights", 61);

    /* 7. local COPY_SEND adds a reply SEND right (the sender keeps its
     *    own right after the receiver's MOVE_SEND reply). */
    rc = (aa_u32)mach_port_mod_refs(0, p, RIGHT_SEND, 1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 62);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_COPY_SEND), q, p, 0x405);
    if (rc != 0) aa_fail("agent-a-mach-rights", 63);
    rc = do_recv(q, 0);
    if (rc != 0 || g_recv.h.id != 0x405) aa_fail("agent-a-mach-rights", 64);
    if (g_recv.h.remote_port != p ||
        g_recv.h.bits != BITS(TYPE_MOVE_SEND, TYPE_NONE))
        aa_fail("agent-a-mach-rights", 65);
    rc = do_send(BITS(TYPE_MOVE_SEND, TYPE_NONE), p, 0, 0x406);
    if (rc != 0) aa_fail("agent-a-mach-rights", 66);
    if (do_recv(p, 0) != 0 || g_recv.h.id != 0x406)
        aa_fail("agent-a-mach-rights", 67);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), p, 0, 0x407);
    if (rc != 0) aa_fail("agent-a-mach-rights", 68);
    if (do_recv(p, 0) != 0 || g_recv.h.id != 0x407)
        aa_fail("agent-a-mach-rights", 69);

    /* 8. MAKE_SEND_ONCE grants a reply SEND_ONCE right reported as
     *    MOVE_SEND_ONCE; the receiver's MOVE_SEND_ONCE consumes it. */
    if (mach_port_allocate(0, RIGHT_RECEIVE, &r) != 0 || r == 0)
        aa_fail("agent-a-mach-rights", 70);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_MAKE_SEND_ONCE), q, r, 0x501);
    if (rc != 0) aa_fail("agent-a-mach-rights", 71);
    rc = do_recv(q, 0);
    if (rc != 0 || g_recv.h.id != 0x501) aa_fail("agent-a-mach-rights", 72);
    if (g_recv.h.remote_port != r ||
        g_recv.h.bits != BITS(TYPE_MOVE_SEND_ONCE, TYPE_NONE))
        aa_fail("agent-a-mach-rights", 73);
    rc = do_send(BITS(TYPE_MOVE_SEND_ONCE, TYPE_NONE), r, 0, 0x502);
    if (rc != 0) aa_fail("agent-a-mach-rights", 74);
    if (do_recv(r, 0) != 0 || g_recv.h.id != 0x502)
        aa_fail("agent-a-mach-rights", 75);
    rc = do_send(BITS(TYPE_MOVE_SEND_ONCE, TYPE_NONE), r, 0, 0x503);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 76);
    if (mach_port_deallocate(0, r) != 0) aa_fail("agent-a-mach-rights", 77);

    /* 9. local MOVE_SEND_ONCE carries an existing SEND_ONCE right without
     *    adding one; the receiver's MOVE_SEND_ONCE consumes it. */
    if (mach_port_allocate(0, RIGHT_RECEIVE, &r) != 0 || r == 0)
        aa_fail("agent-a-mach-rights", 80);
    rc = (aa_u32)mach_port_mod_refs(0, r, RIGHT_SEND_ONCE, 1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 81);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_MOVE_SEND_ONCE), q, r, 0x504);
    if (rc != 0) aa_fail("agent-a-mach-rights", 82);
    rc = do_recv(q, 0);
    if (rc != 0 || g_recv.h.id != 0x504) aa_fail("agent-a-mach-rights", 83);
    if (g_recv.h.remote_port != r ||
        g_recv.h.bits != BITS(TYPE_MOVE_SEND_ONCE, TYPE_NONE))
        aa_fail("agent-a-mach-rights", 84);
    rc = do_send(BITS(TYPE_MOVE_SEND_ONCE, TYPE_NONE), r, 0, 0x505);
    if (rc != 0) aa_fail("agent-a-mach-rights", 85);
    if (do_recv(r, 0) != 0 || g_recv.h.id != 0x505)
        aa_fail("agent-a-mach-rights", 86);
    rc = do_send(BITS(TYPE_MOVE_SEND_ONCE, TYPE_NONE), r, 0, 0x506);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 87);
    if (mach_port_deallocate(0, r) != 0) aa_fail("agent-a-mach-rights", 88);

    /* 10. invalid msgh_bits type names, remote NONE with bits != 0 and
     *     missing reply-port rights; no message is delivered. */
    rc = do_send(BITS(5u, TYPE_NONE), q, 0, 0x601);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 90);
    rc = do_send(BITS(TYPE_DISPOSE_RECEIVE, TYPE_NONE), q, 0, 0x602);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 91);
    rc = do_send(BITS(TYPE_NONE, TYPE_MOVE_SEND), q, p, 0x603);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 92);
    rc = do_send(BITS(TYPE_COPY_SEND, 7u), q, p, 0x604);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 93);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_COPY_SEND), q, 0, 0x605);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 94);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_MAKE_SEND), q, 0x7fffffffu, 0x606);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 95);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), 0x7fffffffu, 0, 0x607);
    if (rc != E_SEND_INVALID_DEST) aa_fail("agent-a-mach-rights", 96);
    rc = do_recv(q, 0);
    if (rc != E_RCV_TIMED_OUT) aa_fail("agent-a-mach-rights", 97);

    /* 11. reply port with no RECEIVE right rejects MAKE_SEND but accepts
     *     MOVE_SEND; a reply port with no SEND_ONCE right rejects
     *     MOVE_SEND_ONCE. */
    if (mach_port_allocate(0, RIGHT_RECEIVE, &r) != 0 || r == 0)
        aa_fail("agent-a-mach-rights", 100);
    rc = (aa_u32)mach_port_mod_refs(0, r, RIGHT_RECEIVE, -1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 101);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_MAKE_SEND), q, r, 0x611);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 102);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_MOVE_SEND_ONCE), q, r, 0x612);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 103);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_MOVE_SEND), q, r, 0x613);
    if (rc != 0) aa_fail("agent-a-mach-rights", 104);
    rc = do_recv(q, 0);
    if (rc != 0 || g_recv.h.id != 0x613) aa_fail("agent-a-mach-rights", 105);
    if (g_recv.h.remote_port != r ||
        g_recv.h.bits != BITS(TYPE_MOVE_SEND, TYPE_NONE))
        aa_fail("agent-a-mach-rights", 106);
    if (mach_port_deallocate(0, r) != 0) aa_fail("agent-a-mach-rights", 107);

    /* 12. destination with no RECEIVE right rejects MAKE_SEND but accepts
     *     COPY_SEND (SEND right held). */
    if (mach_port_allocate(0, RIGHT_RECEIVE, &r) != 0 || r == 0)
        aa_fail("agent-a-mach-rights", 110);
    rc = (aa_u32)mach_port_mod_refs(0, r, RIGHT_RECEIVE, -1);
    if (rc != KERN_SUCCESS) aa_fail("agent-a-mach-rights", 111);
    rc = do_send(BITS(TYPE_MAKE_SEND, TYPE_NONE), r, 0, 0x621);
    if (rc != E_SEND_INVALID_RIGHT) aa_fail("agent-a-mach-rights", 112);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), r, 0, 0x622);
    if (rc != 0) aa_fail("agent-a-mach-rights", 113);
    if (mach_port_deallocate(0, r) != 0) aa_fail("agent-a-mach-rights", 114);

    /* 13. destroying q: sends report INVALID_DEST (not INVALID_RIGHT) and
     *     mod_refs reports an unknown name. */
    if (mach_port_deallocate(0, q) != 0) aa_fail("agent-a-mach-rights", 120);
    rc = do_send(BITS(TYPE_COPY_SEND, TYPE_NONE), q, 0, 0x700);
    if (rc != E_SEND_INVALID_DEST) aa_fail("agent-a-mach-rights", 121);
    rc = (aa_u32)mach_port_mod_refs(0, q, RIGHT_SEND, 1);
    if (rc != KERN_INVALID_NAME) aa_fail("agent-a-mach-rights", 122);
    if (mach_port_deallocate(0, p) != 0) aa_fail("agent-a-mach-rights", 123);
    return aa_pass("agent-a-mach-rights");
}
