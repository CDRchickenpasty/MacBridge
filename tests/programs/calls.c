/* calls.c — compiled ARM64 function call, ABI, struct and function-pointer test. */
#include "arm64_test.h"

typedef struct { int x; int y; int z; } vec3;

static volatile int g_sel = 2;

static int add8(int a, int b, int c, int d, int e, int f, int g, int h) {
    return a + b + c + d + e + f + g + h;
}

static int add2(int a, int b) { return a + b; }
static int sub2(int a, int b) { return a - b; }
static int mul2(int a, int b) { return a * b; }

static vec3 make_vec(int x, int y, int z) {
    vec3 v;
    v.x = x; v.y = y; v.z = z;
    return v;
}

static int dot(vec3 a, vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static int classify(int n) {
    switch (n) {
        case 0: return 100;
        case 1: return 200;
        case 2: return 300;
        case 3: return 400;
        case 4: return 500;
        default: return -1;
    }
}

int main(void) {
    if (add8(1, 2, 3, 4, 5, 6, 7, 8) != 36) mb_fail("calls", 1);

    int (*fn)(int, int);
    int sel = g_sel;
    if (sel == 0) fn = sub2;
    else if (sel == 1) fn = add2;
    else fn = mul2;
    int r = fn(7, 5);
    if (r != 35) mb_fail("calls", 2);

    vec3 a = make_vec(1, 2, 3);
    vec3 b = make_vec(4, 5, 6);
    if (dot(a, b) != 32) mb_fail("calls", 3);

    int total = 0;
    for (int i = 0; i < 6; i++) total += classify(i);
    if (total != 1499) mb_fail("calls", 4);

    return mb_pass("calls");
}
