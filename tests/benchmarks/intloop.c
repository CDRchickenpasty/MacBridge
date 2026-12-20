/* intloop.c — scalar integer loop benchmark for interpreter vs JIT timing. */
#include "../programs/arm64_test.h"

static volatile unsigned int g_n = 2000000u;

int main(void) {
    unsigned int n = g_n;
    volatile unsigned int acc = 0;
    for (unsigned int i = 0; i < n; i++) acc += i;
    unsigned long long expect = (unsigned long long)n * (n - 1) / 2;
    if (acc != (unsigned int)expect) mb_fail("intloop", 1);
    return mb_pass("intloop");
}
