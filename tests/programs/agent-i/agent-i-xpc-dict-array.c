/*
 * agent-i-xpc-dict-array.c — two-process dictionary/array round trip.
 * Exercises dictionary values of type string, int64, data and array of
 * strings (plus the array echo path).  Prints "OK agent-i-xpc-dict-array".
 */
#include "agent_i_test.h"

static const char *const kName = "agent-i-xpc-dict-array";
static const char *const kService = "com.macbridge.agent-i.dictarray";

static const ai_i64 kNum = -1234567890123LL;
static const ai_u8 kBytes[6] = { 0xde, 0xad, 0xbe, 0xef, 0x00, 0x7f };
static const char *const kTags[3] = { "alpha", "beta", "gamma" };

static int bytes_match(const ai_u8 *p, ai_size len) {
    if (!p || len != 6) return 0;
    for (ai_size i = 0; i < 6; i++)
        if (p[i] != kBytes[i]) return 0;
    return 1;
}

static int tags_match(xpc_object_t arr) {
    if (!arr) return 0;
    if (xpc_array_get_count(arr) != 3) return 0;
    for (ai_size i = 0; i < 3; i++) {
        const char *s = xpc_array_get_string(arr, i);
        if (!s || !ai_streq(s, kTags[i])) return 0;
    }
    return 1;
}

static xpc_object_t make_tags_array(void) {
    xpc_object_t tags[3];
    for (int i = 0; i < 3; i++) {
        tags[i] = xpc_string_create(kTags[i]);
        if (!tags[i]) return 0;
    }
    xpc_object_t arr = xpc_array_create(tags, 3);
    for (int i = 0; i < 3; i++) xpc_object_release(tags[i]);
    return arr;
}

static volatile int g_done;
static volatile int g_fail;
static volatile int g_listener_err;
static xpc_connection_t g_peer;

static void server_peer_event(xpc_object_t event) {
    if (!event) return;
    const char *kind = xpc_dictionary_get_string(event, "kind");
    ai_i64 num = xpc_dictionary_get_int64(event, "num");
    ai_size dlen = 0;
    const void *data = xpc_dictionary_get_data(event, "data", &dlen);
    xpc_object_t tags = xpc_dictionary_get_array(event, "tags");
    if (!kind || !ai_streq(kind, "roundtrip")) { g_fail = 21; g_done = 1; return; }
    if (num != kNum) { g_fail = 22; g_done = 1; return; }
    if (!bytes_match((const ai_u8 *)data, dlen)) { g_fail = 23; g_done = 1; return; }
    if (!tags_match(tags)) { g_fail = 24; g_done = 1; return; }
    if (!g_peer) { g_fail = 25; g_done = 1; return; }

    xpc_object_t reply = xpc_dictionary_create(0, 0, 0);
    if (!reply) { g_fail = 26; g_done = 1; return; }
    xpc_dictionary_set_string(reply, "kind", "ok");
    xpc_dictionary_set_int64(reply, "num", num + 1);
    xpc_dictionary_set_data(reply, "data", kBytes, 6);
    xpc_dictionary_set_array(reply, "tags", tags);
    xpc_connection_send_message(g_peer, reply);
    xpc_object_release(reply);
    g_done = 1;
}

static void server_listener_event(xpc_object_t event) {
    if (!event) { g_listener_err = 1; return; }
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
    const char *kind = xpc_dictionary_get_string(event, "kind");
    ai_i64 num = xpc_dictionary_get_int64(event, "num");
    ai_size dlen = 0;
    const void *data = xpc_dictionary_get_data(event, "data", &dlen);
    xpc_object_t tags = xpc_dictionary_get_array(event, "tags");
    if (!kind || !ai_streq(kind, "ok")) { g_client_err = 31; return; }
    if (num != kNum + 1) { g_client_err = 32; return; }
    if (!bytes_match((const ai_u8 *)data, dlen)) { g_client_err = 33; return; }
    if (!tags_match(tags)) { g_client_err = 34; return; }
    g_reply = 1;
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
    if (!conn) ai_fail(kName, 41);
    xpc_connection_set_event_handler(conn, client_event);
    xpc_connection_resume(conn);

    xpc_object_t msg = xpc_dictionary_create(0, 0, 0);
    if (!msg) ai_fail(kName, 42);
    xpc_dictionary_set_string(msg, "kind", "roundtrip");
    xpc_dictionary_set_int64(msg, "num", kNum);
    xpc_dictionary_set_data(msg, "data", kBytes, 6);
    xpc_object_t tags = make_tags_array();
    if (!tags) ai_fail(kName, 43);
    xpc_dictionary_set_array(msg, "tags", tags);
    xpc_object_release(tags);
    xpc_connection_send_message(conn, msg);
    xpc_object_release(msg);

    if (!ai_wait_flag(&g_reply, 600)) ai_fail(kName, 44);
    if (g_client_err) ai_fail(kName, g_client_err);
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
