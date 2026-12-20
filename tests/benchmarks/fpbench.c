/* fpbench.c — floating-point benchmark (compiled at O2/O3, vectorisable). */
#include "../programs/arm64_test.h"

#ifndef FPBENCH_NAME
#define FPBENCH_NAME "fpbench"
#define FPBENCH_REPEATS 1
#else
__attribute__((noinline))
#endif
static void check_workload(void);

#define N 1024
static double arr[N];
static volatile int g_n = N;
static volatile double g_scale = 0.25;

static void check_workload(void) {
    int n = g_n;
    if (n > N) n = N;
    double scale = g_scale;
    for (int i = 0; i < n; i++) arr[i] = ((double)(2 * i - (n - 1))) * scale;
    double sum = 0.0;
    double sumsq = 0.0;
    for (int i = 0; i < n; i++) {
        double v = arr[i];
        sumsq += v * v;
        sum += v;
    }
    if (sum != 0.0) mb_fail(FPBENCH_NAME, 1);
    /* symmetric odd values: total true = 2 * m*(4m^2-1)/3, m = n/2 */
    unsigned long m = (unsigned long)(n / 2);
    unsigned long long total = 2ULL * m * (4ULL * m * m - 1ULL) / 3ULL;
    double expect = (double)total * scale * scale;
    if (sumsq != expect) mb_fail(FPBENCH_NAME, 2);
}

int main(void) {
    for (int i = 0; i < FPBENCH_REPEATS; ++i) check_workload();
    return mb_pass(FPBENCH_NAME);
}
