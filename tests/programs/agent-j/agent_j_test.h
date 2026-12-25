/*
 * agent_j_test.h — freestanding guest test helpers for agent J (Wave 4).
 * Built with clang --target=arm64-apple-macos11 and linked with
 * -undefined dynamic_lookup; talks to Darwin syscalls via SVC #0x80.
 */
#ifndef AGENT_J_TEST_H
#define AGENT_J_TEST_H

typedef unsigned long aj_u64;
typedef long aj_i64;
typedef unsigned int aj_u32;
typedef unsigned char aj_u8;

static long aj_syscall(long nr, long a0, long a1, long a2, long a3,
                        long a4, long a5) {
    register long x16 __asm__("x16") = 0x2000000L | nr;
    register long x0 __asm__("x0") = a0;
    register long x1 __asm__("x1") = a1;
    register long x2 __asm__("x2") = a2;
    register long x3 __asm__("x3") = a3;
    register long x4 __asm__("x4") = a4;
    register long x5 __asm__("x5") = a5;
    __asm__ volatile("svc #0x80"
                     : "+r"(x0)
                     : "r"(x16), "r"(x1), "r"(x2), "r"(x3), "r"(x4),
                       "r"(x5)
                     : "memory", "cc");
    return x0;
}

static aj_u64 aj_strlen(const char *s) {
    aj_u64 n = 0;
    while (s[n]) n++;
    return n;
}

static void aj_write(const char *s, aj_u64 n) {
    aj_syscall(4, 1, (long)s, (long)n, 0, 0, 0);
}

static void aj_puts(const char *s) {
    aj_write(s, aj_strlen(s));
}

static void aj_exit(int code) {
    aj_syscall(1, code, 0, 0, 0, 0, 0);
    for (;;) { }
}

static int aj_pass(const char *name) {
    aj_puts("OK ");
    aj_puts(name);
    aj_puts("\n");
    return 0;
}

static void aj_fail(const char *name, int code) {
    char digits[12];
    int n = 0;
    aj_puts("FAIL ");
    aj_puts(name);
    aj_puts(" ");
    if (code <= 0) {
        aj_puts("0\n");
        aj_exit(1);
    }
    while (code > 0 && n < 10) {
        digits[n++] = (char)('0' + (code % 10));
        code /= 10;
    }
    while (n > 0) aj_write(&digits[--n], 1);
    aj_puts("\n");
    aj_exit(1);
}

#endif
