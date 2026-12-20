/* matmul.c — matrix multiplication benchmark (compiled at O2/O3, vectorisable). */
#include "../programs/arm64_test.h"

#define N 24
static int A[N * N];
static int B[N * N];
static int C[N * N];
static volatile int g_n = N;

int main(void) {
    int n = g_n;
    if (n > N) n = N;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            A[i * n + j] = i + 1;
            B[i * n + j] = j + 1;
            C[i * n + j] = 0;
        }
    }
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            int acc = 0;
            for (int k = 0; k < n; k++) acc += A[i * n + k] * B[k * n + j];
            C[i * n + j] = acc;
        }
    }
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            int expect = n * (i + 1) * (j + 1);
            if (C[i * n + j] != expect) mb_fail("matmul", 1 + (i * n + j) % 90);
        }
    return mb_pass("matmul");
}
