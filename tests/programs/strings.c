/* strings.c — compiled ARM64 string / byte array test. */
#include "arm64_test.h"

static volatile unsigned int g_seed = 'a';

int main(void) {
    char buf[64];
    unsigned int seed = g_seed;
    for (int i = 0; i < 32; i++) buf[i] = (char)(seed + (unsigned int)(i % 26));
    buf[32] = 0;

    mb_size len = 0;
    while (buf[len]) len++;
    if (len != 32) mb_fail("strings", (int)len);
    for (int i = 0; i < 32; i++)
        if (buf[i] != (char)(seed + (unsigned int)(i % 26))) mb_fail("strings", 2);

    for (int i = 0; i < 16; i++) {
        char t = buf[i];
        buf[i] = buf[31 - i];
        buf[31 - i] = t;
    }
    if (buf[0] != (char)(seed + (unsigned int)(31 % 26))) mb_fail("strings", 3);
    if (buf[31] != (char)seed) mb_fail("strings", 4);

    /* compare two strings byte by byte */
    char a[8] = "bridge", b[8] = "bridge";
    int cmp = 0;
    for (int i = 0; i < 8; i++) {
        if (a[i] != b[i]) { cmp = (int)(unsigned char)a[i] - (int)(unsigned char)b[i]; break; }
        if (!a[i]) break;
    }
    if (cmp != 0) mb_fail("strings", 5);
    b[2] = 'x';
    if (!(a[2] != b[2])) mb_fail("strings", 6);

    /* uppercase transform */
    char text[] = "hello, arm64 world";
    for (int i = 0; text[i]; i++)
        if (text[i] >= 'a' && text[i] <= 'z') text[i] = (char)(text[i] - 32);
    if (text[0] != 'H' || text[13] != 'W') mb_fail("strings", 7);

    return mb_pass("strings");
}
