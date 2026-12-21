/*
 * agent-i-xpc-ping.c — two-process XPC ping/pong exchange.
 * Mode comes from argv ("server" or "client"), set by run-xpc-test.sh.
 * Server listens for NULL-name connection (service from $MB_XPC_SERVICE);
 * client connects to com.macbridge.agent-i.ping.  Prints
 * "OK agent-i-xpc-ping" on success.
 */
#include "agent_i_test.h"

static const char *const kName = "agent-i-xpc-ping";
static const char *const kService = "com.macbridge.agent-i.ping";

static volatile int g_done;
static volatile int g_fail;
static volatile int g_listener_err;
static xpc_connection_t g_peer;

static void server_peer_event(xpc_object_t event) {
    if (!event) return; /* connection closed after the exchange */
    const char *cmd = xpc_dictionary_get_string(event, "cmd");
    ai_i64 seq = xpc_dictionary_get_int64(event, "seq");
    if (!cmd || !ai_streq(cmd, "ping") || seq != 42) {
        g_fail = 21;
        g_done = 1;
        return;
    }
    if (!g_peer) {
        g_fail = 22;
        g_done = 1;
        return;
    }
    xpc_object_t reply = xpc_dictionary_create(0, 0, 0);
    if (!reply) {
        g_fail = 23;
        g_done = 1;
        return;
    }
    xpc_dictionary_set_string(reply, "reply", "pong");
    xpc_dictionary_set_int64(reply, "seq", seq);
    xpc_connection_send_message(g_peer, reply);
    xpc_object_release(reply);
    g_done = 1;
}

static void server_listener_event(xpc_object_t event) {
    if (!event) {
        g_listener_err = 1;
        return;
    }
    g_peer = (xpc_connection_t)event;
    xpc_connection_set_event_handler(g_peer, server_peer_event);
    xpc_connection_resume(g_peer);
}

static volatile int g_reply;
static volatile int g_client_err;

static void client_event(xpc_object_t event) {
    if (!event) {
        if (!g_reply) g_client_err = 1;
        return;
    }
    const char *reply = xpc_dictionary_get_string(event, "reply");
    ai_i64 seq = xpc_dictionary_get_int64(event, "seq");
    if (reply && ai_streq(reply, "pong") && seq == 42) g_reply = 1;
    else g_client_err = 1;
}

static int run_server(void) {
    xpc_connection_t listener = xpc_connection_create(0, 0);
    if (!listener) ai_fail(kName, 11);
    xpc_connection_set_event_handler(listener, server_listener_event);
    xpc_connection_resume(listener);
    if (!ai_wait_flag(&g_done, 600)) ai_fail(kName, 12);
    if (g_fail) ai_fail(kName, g_fail);
    if (g_listener_err) ai_fail(kName, 13);
    ai_delay_slices(10); /* let the handler return before the image unmaps */
    return ai_pass(kName);
}

static int run_client(void) {
    xpc_connection_t conn = xpc_connection_create(kService, 0);
    if (!conn) ai_fail(kName, 31);
    xpc_connection_set_event_handler(conn, client_event);
    xpc_connection_resume(conn);
    xpc_object_t msg = xpc_dictionary_create(0, 0, 0);
    if (!msg) ai_fail(kName, 32);
    xpc_dictionary_set_string(msg, "cmd", "ping");
    xpc_dictionary_set_int64(msg, "seq", 42);
    xpc_connection_send_message(conn, msg);
    xpc_object_release(msg);
    if (!ai_wait_flag(&g_reply, 600)) ai_fail(kName, 33);
    if (g_client_err) ai_fail(kName, 34);
    ai_delay_slices(10);
    return ai_pass(kName);
}

int ai_real_main(int argc, char **argv) {
    if (argc < 2 || !argv[1] || !argv[1][0]) ai_fail(kName, 2);
    if (argv[1][0] == 's') return run_server();
    if (argv[1][0] == 'c') return run_client();
    ai_fail(kName, 3);
    return 1;
}
