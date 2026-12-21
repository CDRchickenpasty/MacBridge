/*
 * agent-i-cfport.c — two-process CFMessagePort request/reply test.
 * Server mode creates a local port (com.macbridge.agent-i.cfport) and checks
 * the callout's local port, msgid, CFData payload and context info; client
 * mode creates a remote port and uses CFMessagePortSendRequest (through the
 * cfport_stub.S trampoline) to check the "pong" reply and Invalidate.
 * Prints "OK agent-i-cfport".
 */
#include "agent_i_test.h"

static const char *const kName = "agent-i-cfport";
static const char *const kService = "com.macbridge.agent-i.cfport";
static void *const kInfo = (void *)0x12345678;

static volatile int g_handled;
static volatile int g_call_fail;

static CFDataRef server_callout(CFMessagePortRef local, ai_i32 msgid,
                                CFDataRef data, void *info) {
    if (!local || msgid != 77 || !data || info != kInfo) {
        g_call_fail = 21;
        g_handled = 1;
        return 0;
    }
    long len = CFDataGetLength(data);
    CFDataRef expect = CFDataCreate(0, (const ai_u8 *)"ping", 4);
    if (!expect) {
        g_call_fail = 22;
        g_handled = 1;
        return 0;
    }
    ai_u8 eq = (ai_u8)(CFEqual(data, expect) & 1);
    CFRelease(expect);
    if (len != 4 || !CFDataGetBytePtr(data) || eq != 1) {
        g_call_fail = 22;
        g_handled = 1;
        return 0;
    }
    CFDataRef reply = CFDataCreate(0, (const ai_u8 *)"pong", 4);
    if (!reply) {
        g_call_fail = 23;
        g_handled = 1;
        return 0;
    }
    g_handled = 1;
    return reply;
}

static int run_server(void) {
    CFStringRef name = CFStringCreateWithCString(0, kService, AI_CF_UTF8);
    if (!name) ai_fail(kName, 11);
    struct ai_cf_port_context ctx;
    ai_zero(&ctx, sizeof(ctx));
    ctx.version = 0;
    ctx.info = kInfo;
    ai_u8 should_free = 0;
    CFMessagePortRef local = CFMessagePortCreateLocal(0, name, server_callout,
                                                        &ctx, &should_free);
    if (!local) ai_fail(kName, 12);
    CFRelease(name);
    if (!ai_wait_flag(&g_handled, 600)) ai_fail(kName, 13);
    if (g_call_fail) ai_fail(kName, g_call_fail);
    ai_delay_slices(20); /* let the request thread send the reply first */
    CFMessagePortInvalidate(local);
    ai_delay_slices(5);
    return ai_pass(kName);
}

static int run_client(void) {
    CFStringRef name = CFStringCreateWithCString(0, kService, AI_CF_UTF8);
    if (!name) ai_fail(kName, 31);
    CFMessagePortRef remote = CFMessagePortCreateRemote(0, name);
    if (!remote) ai_fail(kName, 32);
    CFDataRef data = CFDataCreate(0, (const ai_u8 *)"ping", 4);
    if (!data) ai_fail(kName, 33);
    /* A real CFString replyMode (not kCFRunLoopDefaultMode: that extern data
     * symbol lives in the host CF binary, so a guest load from it fails the
     * interpreter's mem_ok check; this subset only tests non-NULL). */
    CFStringRef mode = CFStringCreateWithCString(0, "mode", AI_CF_UTF8);
    if (!mode) ai_fail(kName, 35);
    CFDataRef reply = 0;
    ai_i32 rc = CFMessagePortSendRequest(remote, 77, data, 2.0, 2.0,
                                         mode, &reply);
    CFRelease(mode);
    CFRelease(data);
    if (rc != 0) ai_fail(kName, 34 + (rc < 0 ? -rc : rc));
    if (!reply) ai_fail(kName, 41);
    long len = CFDataGetLength(reply);
    CFDataRef expect = CFDataCreate(0, (const ai_u8 *)"pong", 4);
    if (!expect) ai_fail(kName, 42);
    ai_u8 eq = (ai_u8)(CFEqual(reply, expect) & 1);
    CFRelease(expect);
    if (len != 4 || !CFDataGetBytePtr(reply) || eq != 1) {
        CFRelease(reply);
        ai_fail(kName, 43);
    }
    CFRelease(reply);
    CFMessagePortInvalidate(remote);
    CFRelease(name);
    return ai_pass(kName);
}

int ai_real_main(int argc, char **argv) {
    if (argc < 2 || !argv[1] || !argv[1][0]) ai_fail(kName, 2);
    if (argv[1][0] == 's') return run_server();
    if (argv[1][0] == 'c') return run_client();
    ai_fail(kName, 3);
    return 1;
}
