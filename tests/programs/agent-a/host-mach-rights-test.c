/*
 * host-mach-rights-test.c — host-side checks for the local Mach IPC rights
 * and msgh_bits contract declared in src/mb_mach_ipc.h (agent A).
 *
 * Exercises the C API directly: mb_mach_port_alloc,
 * mb_mach_port_mod_refs, mb_mach_port_destroy, mb_mach_msg_send and
 * mb_mach_msg_recv.  Prints "OK host-mach-rights-test" and exits 0 on
 * success, "FAIL host-mach-rights-test <code>" and exits 1 otherwise.
 */
#include <stdio.h>
#include <string.h>

#include "../../../src/mb_mach_ipc.h"

static int g_failed;
static mb_mach_msg_header_t g_send;
static mb_mach_msg_header_t g_recv;

static void fail(int code) {
    fprintf(stderr, "FAIL host-mach-rights-test %d\n", code);
    g_failed = 1;
}

#define REQ(cond, code) do { \
    if (!(cond)) { fail(code); goto done; } \
} while (0)

static uint32_t send_bits(mb_mach_port_t dst, mb_mach_port_t reply,
                           uint32_t bits, int id) {
    memset(&g_send, 0, sizeof(g_send));
    g_send.bits = bits;
    g_send.size = sizeof(g_send);
    g_send.remote_port = dst;
    g_send.local_port = reply;
    g_send.id = id;
    return mb_mach_msg_send(&g_send, 0);
}

static uint32_t recv_port(mb_mach_port_t port) {
    memset(&g_recv, 0, sizeof(g_recv));
    return mb_mach_msg_recv(port, &g_recv, sizeof(g_recv), 0, 0);
}

int main(void) {
    mb_mach_port_t p = 0, q = 0, r = 0;
    uint32_t rc;
    int queued;

    /* 1. mod_refs argument checks. */
    REQ(mb_mach_port_mod_refs(MB_MACH_PORT_NULL, MB_MACH_PORT_RIGHT_SEND, -1)
            == MB_MACH_KERN_INVALID_NAME, 11);
    REQ(mb_mach_port_mod_refs(MB_MACH_PORT_DEAD, MB_MACH_PORT_RIGHT_SEND, -1)
            == MB_MACH_KERN_INVALID_NAME, 12);
    REQ(mb_mach_port_mod_refs(1000, MB_MACH_PORT_RIGHT_SEND, -1)
            == MB_MACH_KERN_INVALID_NAME, 13);
    p = mb_mach_port_alloc();
    REQ(p != MB_MACH_PORT_NULL, 14);
    REQ(mb_mach_port_mod_refs(p, 7, 1) == MB_MACH_KERN_INVALID_ARGUMENT, 15);
    REQ(mb_mach_port_mod_refs(p, MB_MACH_PORT_RIGHT_SEND, 0)
            == MB_MACH_KERN_SUCCESS, 16);
    REQ(mb_mach_port_mod_refs(p, MB_MACH_PORT_RIGHT_SEND, -2)
            == MB_MACH_KERN_INVALID_RIGHT, 17);
    REQ(mb_mach_port_mod_refs(p, MB_MACH_PORT_RIGHT_SEND_ONCE, -1)
            == MB_MACH_KERN_INVALID_RIGHT, 18);

    /* 2. allocation grants SEND + RECEIVE; releasing RECEIVE leaves a
     *    send-only name; releasing the last right frees the name. */
    REQ(mb_mach_port_mod_refs(p, MB_MACH_PORT_RIGHT_RECEIVE, -1)
            == MB_MACH_KERN_SUCCESS, 20);
    REQ(recv_port(p) == MB_MACH_RCV_INVALID_NAME, 21);
    REQ(send_bits(p, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x101) == 0,
        22);
    REQ(mb_mach_port_mod_refs(p, MB_MACH_PORT_RIGHT_SEND, -1)
            == MB_MACH_KERN_SUCCESS, 23);
    REQ(send_bits(p, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x102)
            == MB_MACH_SEND_INVALID_DEST, 24);
    REQ(mb_mach_port_mod_refs(p, MB_MACH_PORT_RIGHT_SEND, 1)
            == MB_MACH_KERN_INVALID_NAME, 25);
    REQ(recv_port(p) == MB_MACH_RCV_INVALID_NAME, 26);

    /* 3. legacy bits == 0 send: reply port carried and reported as
     *    MOVE_SEND; received reply has no reply port. */
    q = mb_mach_port_alloc();
    r = mb_mach_port_alloc();
    REQ(q != MB_MACH_PORT_NULL && r != MB_MACH_PORT_NULL, 30);
    REQ(send_bits(q, r, 0, 0x201) == 0, 31);
    REQ(recv_port(q) == 0, 32);
    REQ(g_recv.id == 0x201, 33);
    REQ(g_recv.local_port == q, 34);
    REQ(g_recv.remote_port == r, 35);
    REQ(g_recv.bits == MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                         MB_MACH_MSG_TYPE_NONE), 36);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x202) == 0,
        37);
    REQ(recv_port(r) == 0, 38);
    REQ(g_recv.id == 0x202 && g_recv.remote_port == 0 &&
        g_recv.bits == 0, 39);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x203)
            == MB_MACH_SEND_INVALID_RIGHT, 40);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MAKE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x204) == 0,
        41);
    REQ(recv_port(r) == 0, 42);
    REQ(g_recv.id == 0x204 && g_recv.bits == 0 && g_recv.remote_port == 0,
        43);

    /* 4. destination MOVE_SEND consumes one SEND right; a failed send
     *    restores it. */
    REQ(mb_mach_port_mod_refs(q, MB_MACH_PORT_RIGHT_SEND, -1)
            == MB_MACH_KERN_SUCCESS, 50);
    REQ(send_bits(q, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x301)
            == MB_MACH_SEND_INVALID_RIGHT, 51);
    REQ(mb_mach_port_mod_refs(q, MB_MACH_PORT_RIGHT_SEND, 1)
            == MB_MACH_KERN_SUCCESS, 52);
    REQ(send_bits(q, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x302) == 0,
        53);
    REQ(send_bits(q, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x303)
            == MB_MACH_SEND_INVALID_RIGHT, 54);
    REQ(send_bits(q, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MAKE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x304) == 0,
        55);
    REQ(recv_port(q) == 0 && g_recv.id == 0x302, 56);
    REQ(recv_port(q) == 0 && g_recv.id == 0x304, 57);

    /* failed send (queue full) does not consume the moved SEND right */
    r = mb_mach_port_alloc();
    REQ(r != MB_MACH_PORT_NULL, 60);
    queued = 0;
    for (int i = 0; i < 4096; i++) {
        rc = send_bits(r, 0, 0, i);
        if (rc == 0) { queued++; continue; }
        break;
    }
    REQ(queued > 0 && rc == MB_MACH_SEND_NO_BUFFER, 61);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x305)
            == MB_MACH_SEND_NO_BUFFER, 62);
    for (int i = 0; i < queued; i++) REQ(recv_port(r) == 0, 63);
    REQ(recv_port(r) == MB_MACH_RCV_TIMED_OUT, 64);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x306) == 0,
        65);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x307)
            == MB_MACH_SEND_INVALID_RIGHT, 66);
    REQ(recv_port(r) == 0 && g_recv.id == 0x306, 67);
    mb_mach_port_destroy(r);

    /* 5. reply-port dispositions: COPY_SEND/MAKE_SEND keep or create a
     *    reply SEND right; MAKE_SEND_ONCE creates a SEND_ONCE right;
     *    MOVE_SEND_ONCE moves the existing one. */
    r = mb_mach_port_alloc();
    REQ(r != MB_MACH_PORT_NULL, 70);
    REQ(mb_mach_port_mod_refs(q, MB_MACH_PORT_RIGHT_SEND, 1)
            == MB_MACH_KERN_SUCCESS, 71);
    REQ(send_bits(q, r, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_MAKE_SEND), 0x401)
            == 0, 72);
    REQ(recv_port(q) == 0 && g_recv.id == 0x401, 73);
    REQ(g_recv.remote_port == r &&
        g_recv.bits == MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                         MB_MACH_MSG_TYPE_NONE), 74);
    /* server replies with MOVE_SEND: consumes the made right */
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x402) == 0,
        75);
    REQ(recv_port(r) == 0 && g_recv.id == 0x402, 76);
    /* the local allocation's own SEND right is consumed by a second reply */
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x403) == 0,
        77);
    REQ(recv_port(r) == 0 && g_recv.id == 0x403, 78);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x404)
            == MB_MACH_SEND_INVALID_RIGHT, 79);
    mb_mach_port_destroy(r);

    r = mb_mach_port_alloc();
    REQ(r != MB_MACH_PORT_NULL, 80);
    REQ(send_bits(q, r, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_MAKE_SEND_ONCE),
                  0x411) == 0, 81);
    REQ(recv_port(q) == 0 && g_recv.id == 0x411, 82);
    REQ(g_recv.remote_port == r &&
        g_recv.bits == MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND_ONCE,
                                         MB_MACH_MSG_TYPE_NONE), 83);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND_ONCE,
                                          MB_MACH_MSG_TYPE_NONE), 0x412) == 0,
        84);
    REQ(recv_port(r) == 0 && g_recv.id == 0x412, 85);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND_ONCE,
                                          MB_MACH_MSG_TYPE_NONE), 0x413)
            == MB_MACH_SEND_INVALID_RIGHT, 86);
    mb_mach_port_destroy(r);

    r = mb_mach_port_alloc();
    REQ(r != MB_MACH_PORT_NULL, 90);
    REQ(mb_mach_port_mod_refs(r, MB_MACH_PORT_RIGHT_SEND_ONCE, 1)
            == MB_MACH_KERN_SUCCESS, 91);
    REQ(send_bits(q, r, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_MOVE_SEND_ONCE),
                  0x421) == 0, 92);
    REQ(recv_port(q) == 0 && g_recv.id == 0x421, 93);
    REQ(g_recv.bits == MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND_ONCE,
                                         MB_MACH_MSG_TYPE_NONE), 94);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND_ONCE,
                                          MB_MACH_MSG_TYPE_NONE), 0x422) == 0,
        95);
    REQ(recv_port(r) == 0 && g_recv.id == 0x422, 96);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MOVE_SEND_ONCE,
                                          MB_MACH_MSG_TYPE_NONE), 0x423)
            == MB_MACH_SEND_INVALID_RIGHT, 97);
    mb_mach_port_destroy(r);

    /* 6. invalid type names and missing rights leave the counts intact
     *    and deliver nothing. */
    REQ(send_bits(q, 0, MB_MACH_MSGH_BITS(5, MB_MACH_MSG_TYPE_NONE), 0x501)
            == MB_MACH_SEND_INVALID_RIGHT, 100);
    REQ(send_bits(q, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_DISPOSE_RECEIVE,
                                          MB_MACH_MSG_TYPE_NONE), 0x502)
            == MB_MACH_SEND_INVALID_RIGHT, 101);
    REQ(send_bits(q, r, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_NONE,
                                          MB_MACH_MSG_TYPE_MOVE_SEND), 0x503)
            == MB_MACH_SEND_INVALID_RIGHT, 102);
    REQ(send_bits(q, r, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND, 7),
                  0x504) == MB_MACH_SEND_INVALID_RIGHT, 103);
    REQ(send_bits(q, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_COPY_SEND), 0x505)
            == MB_MACH_SEND_INVALID_RIGHT, 104);
    REQ(send_bits(q, 0x7fffffffu,
                  MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                    MB_MACH_MSG_TYPE_MAKE_SEND), 0x506)
            == MB_MACH_SEND_INVALID_RIGHT, 105);
    REQ(send_bits(0x7fffffffu, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                                    MB_MACH_MSG_TYPE_NONE),
                  0x507) == MB_MACH_SEND_INVALID_DEST, 106);
    REQ(recv_port(q) == MB_MACH_RCV_TIMED_OUT, 107);
    /* local NONE ignores a non-null local_port value */
    REQ(send_bits(q, 0x7fffffffu,
                  MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                    MB_MACH_MSG_TYPE_NONE), 0x508) == 0, 108);
    REQ(recv_port(q) == 0 && g_recv.id == 0x508 &&
        g_recv.remote_port == 0 && g_recv.bits == 0, 109);
    /* MAKE_SEND needs a RECEIVE right on the destination */
    r = mb_mach_port_alloc();
    REQ(r != MB_MACH_PORT_NULL, 110);
    REQ(mb_mach_port_mod_refs(r, MB_MACH_PORT_RIGHT_RECEIVE, -1)
            == MB_MACH_KERN_SUCCESS, 111);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MAKE_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x511)
            == MB_MACH_SEND_INVALID_RIGHT, 112);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_MAKE_SEND_ONCE,
                                          MB_MACH_MSG_TYPE_NONE), 0x512)
            == MB_MACH_SEND_INVALID_RIGHT, 113);
    REQ(send_bits(r, 0, MB_MACH_MSGH_BITS(MB_MACH_MSG_TYPE_COPY_SEND,
                                          MB_MACH_MSG_TYPE_NONE), 0x513) == 0,
        114);
    mb_mach_port_destroy(r);

    /* 7. Darwin bridges: mod_refs and destroy report the local codes. */
    r = mb_mach_port_alloc();
    REQ(r != MB_MACH_PORT_NULL, 120);
    REQ(mb_darwin_mach_port_mod_refs(0, r, MB_MACH_PORT_RIGHT_SEND, -1)
            == MB_MACH_KERN_SUCCESS, 121);
    REQ(mb_darwin_mach_port_mod_refs(0, r, MB_MACH_PORT_RIGHT_SEND,
                                     (uint64_t)-1)
            == MB_MACH_KERN_INVALID_RIGHT, 122);
    REQ(mb_darwin_mach_port_mod_refs(0, r, 9, 1)
            == MB_MACH_KERN_INVALID_ARGUMENT, 123);
    REQ(mb_darwin_mach_port_mod_refs(0, 0x7fffffffu,
                                     MB_MACH_PORT_RIGHT_SEND, 1)
            == MB_MACH_KERN_INVALID_NAME, 124);
    mb_mach_port_destroy(r);

    mb_mach_port_destroy(q);
    REQ(mb_mach_port_mod_refs(q, MB_MACH_PORT_RIGHT_SEND, 1)
            == MB_MACH_KERN_INVALID_NAME, 130);
    REQ(recv_port(q) == MB_MACH_RCV_INVALID_NAME, 131);

done:
    if (g_failed) return 1;
    printf("OK host-mach-rights-test\n");
    return 0;
}
