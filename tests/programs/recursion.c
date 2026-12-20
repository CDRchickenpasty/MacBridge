/* recursion.c — compiled ARM64 recursive function / stack frame test. */
#include "arm64_test.h"

static volatile int g_n15 = 15;
static volatile int g_n10 = 10;
static volatile int g_m = 2, g_k = 3;

static int fib(int n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

static int fact(int n) {
    if (n <= 1) return 1;
    return n * fact(n - 1);
}

static int ack(int m, int n) {
    if (m == 0) return n + 1;
    if (n == 0) return ack(m - 1, 1);
    return ack(m - 1, ack(m, n - 1));
}

int main(void) {
    int f = fib(g_n15);
    if (f != 610) mb_fail("recursion", 1);
    int fa = fact(g_n10);
    if (fa != 3628800) mb_fail("recursion", 2);
    int a = ack(g_m, g_k);
    if (a != 9) mb_fail("recursion", 3);
    return mb_pass("recursion");
}
