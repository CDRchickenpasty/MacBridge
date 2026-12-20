/*
 * agent_a_test.h — freestanding guest test helpers for agent A.
 * Built with clang --target=arm64-apple-macos11, linked with
 * -undefined dynamic_lookup; talks to Darwin syscalls via SVC #0x80.
 */
#ifndef AGENT_A_TEST_H
#define AGENT_A_TEST_H

typedef unsigned long aa_u64;
typedef long aa_i64;
typedef unsigned int aa_u32;
typedef int aa_i32;
typedef unsigned char aa_u8;

static long aa_syscall(long nr, long a0, long a1, long a2, long a3, long a4, long a5) {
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

static aa_u64 aa_strlen(const char *s) {
    aa_u64 n = 0;
    while (s[n]) n++;
    return n;
}

static void aa_write(const char *s, aa_u64 n) {
    aa_syscall(4, 1, (long)s, (long)n, 0, 0, 0);
}

static void aa_puts(const char *s) {
    aa_write(s, aa_strlen(s));
}

static void aa_zero(void *p, aa_u64 n) {
    volatile aa_u8 *b = (volatile aa_u8 *)p;
    while (n--) *b++ = 0;
}

static void aa_copy(void *d, const void *s, aa_u64 n) {
    volatile aa_u8 *dp = (volatile aa_u8 *)d;
    const volatile aa_u8 *sp = (const volatile aa_u8 *)s;
    while (n--) *dp++ = *sp++;
}

static void aa_exit(int code) {
    aa_syscall(1, code, 0, 0, 0, 0, 0);
    for (;;) { }
}

static int aa_pass(const char *name) {
    aa_puts("OK ");
    aa_puts(name);
    aa_puts("\n");
    return 0;
}

static void aa_fail(const char *name, int code) {
    char digits[12];
    int n = 0;
    aa_puts("FAIL ");
    aa_puts(name);
    aa_puts(" ");
    if (code <= 0) {
        aa_puts("0\n");
        aa_exit(1);
    }
    while (code > 0 && n < 10) {
        digits[n++] = (char)('0' + (code % 10));
        code /= 10;
    }
    while (n > 0) aa_write(&digits[--n], 1);
    aa_puts("\n");
    aa_exit(1);
}

#endif
