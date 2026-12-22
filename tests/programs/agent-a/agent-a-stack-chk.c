/*
 * agent-a-stack-chk.c — guest test: libSystem stack-protector guard
 * (agent A Wave 4).
 *
 * Built with -fstack-protector-all (scripts/build-clang-programs.sh and
 * tests/programs/agent-a/build.sh): every function reads the 8-byte
 * ___stack_chk_guard data symbol at entry and compares it on return.
 * The weak imports assert that both ___stack_chk_guard and
 * ___stack_chk_fail resolve; a canary mismatch would call
 * ___stack_chk_fail (diagnostic + abort) instead of reaching
 * "OK agent-a-stack-chk".
 */
#include "agent_a_test.h"

extern unsigned long __stack_chk_guard __attribute__((weak_import));
extern void __stack_chk_fail(void) __attribute__((weak_import));

static const char *const kName = "agent-a-stack-chk";

static volatile unsigned char g_sink;

/* A function with a local buffer: -fstack-protector-all places a
 * canary copy on the stack here and checks it on return. */
static int aa_protected_sum(const unsigned char *buf, int n) {
    volatile unsigned char local[24];
    int i;
    for (i = 0; i < 24; i++) local[i] = (unsigned char)(i * 3 + 1);
    for (i = 0; i < n; i++) local[i & 23] ^= buf[i];
    int sum = 0;
    for (i = 0; i < n; i++) sum += buf[i];
    for (i = 0; i < 24; i++) g_sink = local[i];
    return sum;
}

int main(void) {
    unsigned long *guard = &__stack_chk_guard;
    if (!guard) aa_fail(kName, 1);
    if (*guard == 0) aa_fail(kName, 2);
    void (*volatile fail_fn)(void) = __stack_chk_fail;
    if (!fail_fn) aa_fail(kName, 3);

    unsigned char input[16];
    for (int i = 0; i < 16; i++) input[i] = (unsigned char)(i + 1);
    if (aa_protected_sum(input, 16) != 136) aa_fail(kName, 4);
    return aa_pass(kName);
}
