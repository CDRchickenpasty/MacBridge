/*
 * agent-a-shim-fp.c — guest test: full-register shim ABI (Wave 3).
 *
 * Calls _mb_shim_test_fp with x0..x7 and d0..d7 and checks the v0..v3 HFA
 * result; calls _mb_shim_test_x01 for the x0/x1 16-byte struct result;
 * calls libm FP shims (double in d0/d1, double out in v0).
 * Prints "OK agent-a-shim-fp" on success.
 */
#include "agent_a_test.h"

typedef struct { double v0, v1, v2, v3; } aa_fp4;
typedef struct { unsigned long a, b; } aa_pair;

extern aa_fp4 mb_shim_test_fp(unsigned long i0, unsigned long i1,
                              unsigned long i2, unsigned long i3,
                              unsigned long i4, unsigned long i5,
                              unsigned long i6, unsigned long i7,
                              double d0, double d1, double d2, double d3,
                              double d4, double d5, double d6, double d7);
extern aa_pair mb_shim_test_x01(unsigned long a, unsigned long b);
extern double sin(double);
extern double cos(double);
extern double sqrt(double);
extern double pow(double, double);
extern double fabs(double);
extern double floor(double);
extern double ceil(double);
extern double fmod(double, double);
extern double hypot(double, double);
extern double atan2(double, double);
extern double ldexp(double, int);
extern double modf(double, double *);

static int aa_near(double a, double b) {
    double d = a - b;
    if (d < 0.0) d = -d;
    return d < 1e-12;
}

int main(void) {
    aa_fp4 r = mb_shim_test_fp(1, 2, 3, 4, 5, 6, 7, 8,
                               0.5, 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5);
    if (r.v0 != 12.0) aa_fail("agent-a-shim-fp", 1);
    if (r.v1 != 15.0) aa_fail("agent-a-shim-fp", 2);
    if (r.v2 != 7.5) aa_fail("agent-a-shim-fp", 3);
    if (r.v3 != 9.5) aa_fail("agent-a-shim-fp", 4);

    aa_fp4 r2 = mb_shim_test_fp(0x11, 0x22, 0x33, 0x44,
                                0x55, 0x66, 0x77, 0x88,
                                1.0, 2.0, 3.0, 4.0,
                                5.0, 6.0, 7.0, 8.0);
    if (r2.v0 != 125.0) aa_fail("agent-a-shim-fp", 5);
    if (r2.v1 != 144.0) aa_fail("agent-a-shim-fp", 6);
    if (r2.v2 != 24.0) aa_fail("agent-a-shim-fp", 7);
    if (r2.v3 != 42.0) aa_fail("agent-a-shim-fp", 8);

    aa_pair p = mb_shim_test_x01(0x1122334455667788UL,
                                 0x99aabbccddeeff00UL);
    if (p.a != 0x99aabbccddeeff00UL) aa_fail("agent-a-shim-fp", 9);
    if (p.b != 0x1122334455667788UL) aa_fail("agent-a-shim-fp", 10);

    if (sin(0.0) != 0.0) aa_fail("agent-a-shim-fp", 11);
    if (cos(0.0) != 1.0) aa_fail("agent-a-shim-fp", 12);
    if (sqrt(9.0) != 3.0) aa_fail("agent-a-shim-fp", 13);
    if (pow(2.0, 10.0) != 1024.0) aa_fail("agent-a-shim-fp", 14);
    if (fabs(-2.5) != 2.5) aa_fail("agent-a-shim-fp", 15);
    if (floor(2.9) != 2.0) aa_fail("agent-a-shim-fp", 16);
    if (ceil(2.1) != 3.0) aa_fail("agent-a-shim-fp", 17);
    if (fmod(7.5, 2.0) != 1.5) aa_fail("agent-a-shim-fp", 18);
    if (hypot(3.0, 4.0) != 5.0) aa_fail("agent-a-shim-fp", 19);
    if (!aa_near(atan2(1.0, 1.0), 0.7853981633974483))
        aa_fail("agent-a-shim-fp", 20);
    if (ldexp(0.5, 4) != 8.0) aa_fail("agent-a-shim-fp", 21);
    double ip = 0.0;
    double frac = modf(3.25, &ip);
    if (frac != 0.25) aa_fail("agent-a-shim-fp", 22);
    if (ip != 3.0) aa_fail("agent-a-shim-fp", 23);
    return aa_pass("agent-a-shim-fp");
}
