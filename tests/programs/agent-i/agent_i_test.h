/*
 * agent_i_test.h — freestanding guest helpers and XPC/CFMessagePort imports
 * for agent I.  Built for arm64-apple-macos11 and linked with
 * -undefined dynamic_lookup; every libSystem/XPC import is resolved by the
 * loader's shim tables (mb_xpc_shim_lookup / mb_cf_shim_lookup).
 */
#ifndef AGENT_I_TEST_H
#define AGENT_I_TEST_H

typedef unsigned long long ai_u64;
typedef long long ai_i64;
typedef unsigned int ai_u32;
typedef int ai_i32;
typedef unsigned char ai_u8;
typedef unsigned long ai_size;

struct ai_timespec {
    long tv_sec;
    long tv_nsec;
};

static __attribute__((unused)) long ai_syscall(long nr, long a0, long a1,
                                                long a2, long a3, long a4,
                                                long a5) {
    register long x16 __asm__("x16") = 0x2000000L | nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0x80"
                     : "+r"(x0)
                     : "r"(x16), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory", "cc");
    return x0;
}

static __attribute__((unused)) ai_u64 ai_strlen(const char *s) {
    ai_u64 n = 0;
    while (s[n]) n++;
    return n;
}

static __attribute__((unused)) void ai_write(const char *s, ai_u64 n) {
    ai_syscall(4, 1, (long)s, (long)n, 0, 0, 0);
}

static __attribute__((unused)) void ai_puts(const char *s) {
    ai_write(s, ai_strlen(s));
}

static __attribute__((unused)) int ai_streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static __attribute__((unused)) void ai_zero(void *p, ai_u64 n) {
    volatile ai_u8 *b = (volatile ai_u8 *)p;
    while (n--) *b++ = 0;
}

static __attribute__((unused)) void ai_copy(void *d, const void *s, ai_u64 n) {
    volatile ai_u8 *dp = (volatile ai_u8 *)d;
    const volatile ai_u8 *sp = (const volatile ai_u8 *)s;
    while (n--) *dp++ = *sp++;
}

static __attribute__((unused)) void ai_exit(int code) {
    ai_syscall(1, code, 0, 0, 0, 0, 0);
    for (;;) { }
}

static __attribute__((unused)) int ai_pass(const char *name) {
    ai_puts("OK ");
    ai_puts(name);
    ai_puts("\n");
    return 0;
}

static __attribute__((unused)) void ai_fail(const char *name, int code) {
    char digits[12];
    int n = 0;
    ai_puts("FAIL ");
    ai_puts(name);
    ai_puts(" ");
    if (code <= 0) {
        ai_puts("0\n");
        ai_exit(1);
    }
    while (code > 0 && n < 10) {
        digits[n++] = (char)('0' + (code % 10));
        code /= 10;
    }
    while (n > 0) ai_write(&digits[--n], 1);
    ai_puts("\n");
    ai_exit(1);
}

/* Poll a volatile guest flag with 5 ms host nanosleep slices (the nanosleep
 * shim does not check mem_ok; the timespec lives in the image). */
extern int nanosleep(const struct ai_timespec *, void *);

static __attribute__((unused)) int ai_wait_flag(volatile int *flag, int slices) {
    static struct ai_timespec ts = { 0, 5000000 };
    for (int i = 0; i < slices; i++) {
        if (*flag) return 1;
        nanosleep(&ts, 0);
    }
    return *flag;
}

static __attribute__((unused)) void ai_delay_slices(int slices) {
    static struct ai_timespec ts = { 0, 10000000 };
    for (int i = 0; i < slices; i++) nanosleep(&ts, 0);
}

/* ------------------------------------------------------------- XPC imports */

typedef void *xpc_object_t;
typedef xpc_object_t xpc_connection_t;

extern xpc_connection_t xpc_connection_create(const char *name, void *targetq);
extern void xpc_connection_set_event_handler(xpc_connection_t conn,
                                              void (*handler)(xpc_object_t));
extern void xpc_connection_resume(xpc_connection_t conn);
extern void xpc_connection_send_message(xpc_connection_t conn,
                                         xpc_object_t message);
extern xpc_object_t xpc_dictionary_create(const char *const *keys,
                                           const xpc_object_t *values,
                                           ai_size count);
extern void xpc_dictionary_set_string(xpc_object_t dict, const char *key,
                                       const char *value);
extern void xpc_dictionary_set_int64(xpc_object_t dict, const char *key,
                                      ai_i64 value);
extern void xpc_dictionary_set_data(xpc_object_t dict, const char *key,
                                     const void *bytes, ai_size len);
extern void xpc_dictionary_set_array(xpc_object_t dict, const char *key,
                                      xpc_object_t array);
extern const char *xpc_dictionary_get_string(xpc_object_t dict,
                                              const char *key);
extern ai_i64 xpc_dictionary_get_int64(xpc_object_t dict, const char *key);
extern const void *xpc_dictionary_get_data(xpc_object_t dict, const char *key,
                                            ai_size *len);
extern xpc_object_t xpc_dictionary_get_array(xpc_object_t dict,
                                              const char *key);
extern xpc_object_t xpc_string_create(const char *s);
extern xpc_object_t xpc_int64_create(ai_i64 v);
extern xpc_object_t xpc_data_create(const void *bytes, ai_size len);
extern xpc_object_t xpc_array_create(const xpc_object_t *objs, ai_size count);
extern void xpc_array_append(xpc_object_t array, xpc_object_t value);
extern ai_size xpc_array_get_count(xpc_object_t array);
extern const char *xpc_array_get_string(xpc_object_t array, ai_size idx);
extern xpc_object_t xpc_array_get_value(xpc_object_t array, ai_size idx);
extern void xpc_object_release(xpc_object_t object);
extern xpc_object_t xpc_retain(xpc_object_t object);

/* ------------------------------------------ CoreFoundation / CFMessagePort */

typedef const void *CFStringRef;
typedef const void *CFDataRef;
typedef const void *CFMessagePortRef;
typedef const void *CFAllocatorRef;

struct ai_cf_port_context {
    long version;
    void *info;
    void *retain;
    void *release;
    void *copyDescription;
};

extern CFStringRef CFStringCreateWithCString(CFAllocatorRef alloc,
                                              const char *s,
                                              ai_u32 encoding);
extern CFDataRef CFDataCreate(CFAllocatorRef alloc, const ai_u8 *bytes,
                              long length);
extern long CFDataGetLength(CFDataRef data);
extern const ai_u8 *CFDataGetBytePtr(CFDataRef data);
extern ai_u8 CFEqual(const void *cf1, const void *cf2);
extern void CFRelease(const void *cf);
extern CFMessagePortRef CFMessagePortCreateLocal(
    CFAllocatorRef alloc, CFStringRef name,
    CFDataRef (*callout)(CFMessagePortRef local, ai_i32 msgid,
                         CFDataRef data, void *info),
    struct ai_cf_port_context *context, ai_u8 *shouldFreeInfo);
extern CFMessagePortRef CFMessagePortCreateRemote(CFAllocatorRef alloc,
                                                    CFStringRef name);
extern ai_i32 CFMessagePortSendRequest(CFMessagePortRef remote, ai_i32 msgid,
                                       CFDataRef data, double sendTimeout,
                                       double rcvTimeout, CFStringRef replyMode,
                                       CFDataRef *returnData);
extern void CFMessagePortInvalidate(CFMessagePortRef ms);
extern const void *kCFRunLoopDefaultMode;

#define AI_CF_UTF8 0x08000100u

/* Image-resident main stack: callbacks run nested mb_a64_run() calls that
 * replace the engine's global stack-bounds window, so the test's own stack
 * must live in the mapped image (see agent A's agent_a_thread_test.h). */
static unsigned char ai_main_stack[65536] __attribute__((used, aligned(16)));
int ai_real_main(int argc, char **argv);

__attribute__((naked, used)) int main(void) {
    __asm__ volatile(
        "adrp x9, _ai_main_stack@PAGE\n"
        "add x9, x9, _ai_main_stack@PAGEOFF\n"
        "movz x10, #1, lsl #16\n"
        "add x9, x9, x10\n"
        "add sp, x9, #0\n"
        "stp x29, x30, [sp, #-16]!\n"
        "bl _ai_real_main\n"
        "ldp x29, x30, [sp], #16\n"
        "ret\n");
}

#endif
