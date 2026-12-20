/*
 * arm64_test.h — minimal freestanding support for ARM64 Mach-O test programs
 * compiled with Clang and linked with ld64.lld (no macOS SDK, no libSystem).
 *
 * Programs talk to the MacBridge Darwin syscall layer directly:
 *   svc #0x80 with x16 = 0x2000000 | nr, args x0..x2, result x0.
 */
#ifndef MB_ARM64_TEST_H
#define MB_ARM64_TEST_H

typedef unsigned long mb_size;
typedef long mb_ssize;
typedef unsigned long mb_u64;
typedef long mb_i64;
typedef unsigned int mb_u32;
typedef int mb_i32;
typedef unsigned char mb_u8;

static long mb_syscall(long nr, long a0, long a1, long a2) {
    register long x16 __asm__("x16") = 0x2000000L | nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    __asm__ volatile("svc #0x80"
                     : "+r"(x0)
                     : "r"(x16), "r"(x1), "r"(x2)
                     : "memory", "cc");
    return x0;
}

static mb_size mb_strlen(const char *s) {
    mb_size n = 0;
    while (s[n]) n++;
    return n;
}

static void mb_write(const char *s, mb_size n) {
    mb_syscall(4, 1, (long)s, (long)n);
}

static void mb_puts(const char *s) {
    mb_write(s, mb_strlen(s));
}

static void mb_exit(int code) {
    mb_syscall(1, code, 0, 0);
    for (;;) {}
}

static int mb_pass(const char *name) {
    mb_puts("OK ");
    mb_puts(name);
    mb_puts("\n");
    return 0;
}

static void mb_fail(const char *name, int code) {
    mb_puts("FAIL ");
    mb_puts(name);
    mb_puts(" ");
    if (code >= 10) mb_puts((char[]){ (char)('0' + code / 10), 0 });
    mb_puts((char[]){ (char)('0' + code % 10), '\n', 0 });
    mb_exit(code);
}

#endif
