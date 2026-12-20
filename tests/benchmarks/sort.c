/* sort.c — sorting benchmark (compiled at O2/O3). */
#include "../programs/arm64_test.h"

#define N 256
static int arr[N];
static volatile unsigned int g_seed = 0x1234567u;
static volatile int g_n = N;

int main(void) {
    int n = g_n;
    if (n > N) n = N;
    unsigned int s = g_seed;
    long sum_before = 0;
    for (int i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        arr[i] = (int)((s >> 16) & 0x7fff) - 16384;
        sum_before += arr[i];
    }
    /* insertion sort */
    for (int i = 1; i < n; i++) {
        int key = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j] > key) { arr[j + 1] = arr[j]; j--; }
        arr[j + 1] = key;
    }
    long sum_after = 0;
    for (int i = 0; i < n; i++) {
        if (i > 0 && arr[i - 1] > arr[i]) mb_fail("sort", 1);
        sum_after += arr[i];
    }
    if (sum_after != sum_before) mb_fail("sort", 2);
    return mb_pass("sort");
}
