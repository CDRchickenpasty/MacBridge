/*
 * agent-i-xpc-no-server.c — XPC connection error path with no server.
 * Runs standalone (also registered in programs.manifest): connecting to a
 * service with no listener must deliver the NULL error event and never a
 * message.  Prints "OK agent-i-xpc-no-server".
 */
#include "agent_i_test.h"

static const char *const kName = "agent-i-xpc-no-server";
static const char *const kService = "com.macbridge.agent-i.noserver";

static volatile int g_error;
static volatile int g_unexpected;

static void client_event(xpc_object_t event) {
    if (!event) {
        g_error = 1;
        return;
    }
    g_unexpected = 1;
}

int ai_real_main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    xpc_connection_t conn = xpc_connection_create(kService, 0);
    if (!conn) ai_fail(kName, 11);
    xpc_connection_set_event_handler(conn, client_event);
    xpc_connection_resume(conn);
    /* Deliver the error synchronously if the implementation queued it. */
    if (!g_error) (void)ai_wait_flag(&g_error, 40);

    xpc_object_t msg = xpc_dictionary_create(0, 0, 0);
    if (!msg) ai_fail(kName, 12);
    xpc_dictionary_set_string(msg, "cmd", "ping");
    xpc_connection_send_message(conn, msg);
    xpc_object_release(msg);

    if (!ai_wait_flag(&g_error, 40)) ai_fail(kName, 13);
    if (g_unexpected) ai_fail(kName, 14);
    return ai_pass(kName);
}
