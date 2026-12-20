/* arith.c — compiled ARM64 integer arithmetic / bit operation test. */
#include "arm64_test.h"

static volatile mb_u64 g_x = 0x123456789abcdef0UL;
static volatile mb_i64 g_a = -1000;
static volatile mb_i64 g_b = 7;
static volatile mb_u32 g_u = 0xdeadbeefU;

int main(void) {
    mb_u64 x = g_x;
    mb_i64 a = g_a, b = g_b;
    mb_u32 u = g_u;

    mb_i64 r = a * b + 13;
    if (r != -6987) mb_fail("arith", 1);
    mb_i64 q = a / b;
    if (q != -142) mb_fail("arith", 2);
    mb_i64 m = a % b;
    if (m != -6) mb_fail("arith", 3);
    if ((u >> 8) != 0x00deadbeU) mb_fail("arith", 4);
    if ((u << 4) != 0xeadbeef0U) mb_fail("arith", 5);
    if ((x >> 32) != 0x12345678UL) mb_fail("arith", 6);
    if ((x & 0xffffffffUL) != 0x9abcdef0UL) mb_fail("arith", 7);
    mb_u64 y = (x >> 12) & 0xffffUL;
    if (y != 0xabcdUL) mb_fail("arith", 8);
    mb_u64 z = (x ^ 0x00ff00ff00ff00ffUL) & 0xffffUL;
    if (z != 0xde0fUL) mb_fail("arith", 9);
    mb_i32 neg = -12345;
    mb_i64 sn = neg;
    if (sn != -12345) mb_fail("arith", 10);
    mb_u64 acc = 0;
    for (int i = 0; i < 64; i += 7) acc ^= (x >> i);
    if (acc == 0) mb_fail("arith", 11);
    mb_u64 sh = x;
    sh ^= sh << 13;
    sh ^= sh >> 7;
    if (sh == x) mb_fail("arith", 12);
    return mb_pass("arith");
}
