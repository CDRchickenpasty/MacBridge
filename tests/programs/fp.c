/* fp.c — compiled ARM64 scalar floating-point test (double/float arithmetic). */
#include "arm64_test.h"

static volatile double g_a = 3.5;
static volatile double g_b = 2.0;
static volatile double g_c = 16.0;
static volatile int g_i = -7;

int main(void) {
    double a = g_a, b = g_b;
    if (a + b != 5.5) mb_fail("fp", 1);
    if (a - b != 1.5) mb_fail("fp", 2);
    if (a * b != 7.0) mb_fail("fp", 3);
    if (a / b != 1.75) mb_fail("fp", 4);
    if (!(a > b)) mb_fail("fp", 5);
    if (a < b) mb_fail("fp", 6);
    if (a == b) mb_fail("fp", 7);
    if (a <= b) mb_fail("fp", 8);
    if (a >= b) { } else mb_fail("fp", 9);

    double c = g_c;
    double s = __builtin_sqrt(c);
    if (s != 4.0) mb_fail("fp", 10);

    int i = g_i;
    double di = (double)i;
    if (di != -7.0) mb_fail("fp", 11);
    int back = (int)a;
    if (back != 3) mb_fail("fp", 12);

    float f = (float)a;
    double df = (double)f;
    if (df != 3.5) mb_fail("fp", 13);
    if (f + 1.0f != 4.5f) mb_fail("fp", 14);

    double neg = -a;
    if (neg != -3.5) mb_fail("fp", 15);
    double ab = __builtin_fabs(neg);
    if (ab != 3.5) mb_fail("fp", 16);

    /* float/double conversions in a loop */
    double acc = 0.0;
    for (int k = 0; k < 8; k++) acc += (double)k * 0.25;
    if (acc != 7.0) mb_fail("fp", 17);

    /* int -> float -> int round trip */
    int n = 42;
    double dn = (double)n;
    if ((int)dn != 42) mb_fail("fp", 18);
    return mb_pass("fp");
}
