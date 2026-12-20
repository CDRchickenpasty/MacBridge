/* loops.c — compiled ARM64 loop / array test (bubble sort, matrix). */
#include "arm64_test.h"

static volatile int g_n = 16;

int main(void) {
    int arr[16];
    int n = g_n;
    if (n > 16) n = 16;
    for (int i = 0; i < n; i++) arr[i] = (i * 37 + 11) % 64;

    for (int i = 0; i < n; i++) {
        for (int j = 0; j + 1 < n - i; j++) {
            if (arr[j] > arr[j + 1]) {
                int t = arr[j];
                arr[j] = arr[j + 1];
                arr[j + 1] = t;
            }
        }
    }
    for (int i = 1; i < n; i++)
        if (arr[i - 1] > arr[i]) mb_fail("loops", 1);

    int sum = 0;
    for (int i = 0; i < n; i++) sum += arr[i];
    if (sum != 520) mb_fail("loops", 2);

    int m1[2][2] = { { 2, 3 }, { 4, 5 } };
    int m2[2][2] = { { 1, 0 }, { 0, 1 } };
    int out[2][2];
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            int acc = 0;
            for (int k = 0; k < 2; k++) acc += m1[i][k] * m2[k][j];
            out[i][j] = acc;
        }
    if (out[0][0] != 2 || out[0][1] != 3 || out[1][0] != 4 || out[1][1] != 5)
        mb_fail("loops", 3);
    return mb_pass("loops");
}
