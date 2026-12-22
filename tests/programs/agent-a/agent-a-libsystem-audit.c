/*
 * agent-a-libsystem-audit.c — guest test: Wave 3 libSystem additions.
 *
 * Exercises strlcpy/strlcat/strnlen/strspn/strcspn/strpbrk/memmem/bcmp,
 * clock_gettime_nsec_np, getpagesize, uname, dlopen/dlsym/dlclose and
 * weak-import resolution of the new symbols.
 * Prints "OK agent-a-libsystem-audit" on success.
 */
#include "agent_a_test.h"

extern unsigned long strlcpy(char *dst, const char *src, unsigned long n)
    __attribute__((weak_import));
extern unsigned long strlcat(char *dst, const char *src, unsigned long n);
extern unsigned long strnlen(const char *s, unsigned long max);
extern unsigned long strspn(const char *s, const char *accept);
extern unsigned long strcspn(const char *s, const char *reject);
extern char *strpbrk(const char *s, const char *accept);
extern void *memmem(const void *h, unsigned long hlen, const void *n,
                    unsigned long nlen);
extern int bcmp(const void *a, const void *b, unsigned long n);
extern unsigned long clock_gettime_nsec_np(unsigned int clock_id)
    __attribute__((weak_import));
extern int getpagesize(void);
extern int uname(void *buf);
extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *sym);
extern int dlclose(void *handle);

extern double sin(double) __attribute__((weak_import));
extern void *os_log_create(const char *, const char *)
    __attribute__((weak_import));
extern int __isPlatformVersionAtLeast(unsigned int, unsigned int,
                                       unsigned int, unsigned int)
    __attribute__((weak_import));

static const char *const kName = "agent-a-libsystem-audit";

int main(void) {
    /* Weak imports resolve to non-zero shim addresses. */
    double (*volatile p_sin)(double) = sin;
    void *(*volatile p_create)(const char *, const char *) = os_log_create;
    unsigned long (*volatile p_lcpy)(char *, const char *, unsigned long) =
        strlcpy;
    unsigned long (*volatile p_tm)(unsigned int) = clock_gettime_nsec_np;
    int (*volatile p_ver)(unsigned int, unsigned int, unsigned int,
                          unsigned int) = __isPlatformVersionAtLeast;
    if (!p_sin) aa_fail(kName, 1);
    if (!p_create) aa_fail(kName, 2);
    if (!p_lcpy) aa_fail(kName, 3);
    if (!p_tm) aa_fail(kName, 4);
    if (!p_ver) aa_fail(kName, 5);

    /* strlcpy truncates and returns the source length. */
    char buf[8];
    buf[0] = 'X';
    buf[1] = 'X';
    buf[2] = 'X';
    buf[3] = 'X';
    buf[4] = 'X';
    if (strlcpy(buf, "hello", 4) != 5) aa_fail(kName, 6);
    if (buf[0] != 'h' || buf[1] != 'e' || buf[2] != 'l' || buf[3] != 0)
        aa_fail(kName, 7);
    if (strlcpy(0, "abc", 0) != 3) aa_fail(kName, 8);

    /* strlcat appends within n and returns the would-be length. */
    char cat[8];
    cat[0] = 'a';
    cat[1] = 'b';
    cat[2] = 0;
    cat[3] = 'X';
    cat[4] = 'X';
    if (strlcat(cat, "cdef", 5) != 6) aa_fail(kName, 9);
    if (cat[2] != 'c' || cat[3] != 'd' || cat[4] != 0)
        aa_fail(kName, 10);

    if (strnlen("abc", 10) != 3) aa_fail(kName, 11);
    if (strnlen("abc", 2) != 2) aa_fail(kName, 12);
    if (strspn("aaabbb", "a") != 3) aa_fail(kName, 13);
    if (strcspn("aaabbb", "b") != 3) aa_fail(kName, 14);
    const char *hit = "hello";
    char *brk = strpbrk(hit, "lo");
    if (brk != hit + 2) aa_fail(kName, 15);
    const char *hay = "abcabc";
    if (memmem(hay, 6, "cab", 3) != hay + 2) aa_fail(kName, 16);
    if (memmem(hay, 6, "zz", 2) != 0) aa_fail(kName, 17);
    if (bcmp("abc", "abc", 3) != 0) aa_fail(kName, 18);
    if (bcmp("abc", "abd", 3) == 0) aa_fail(kName, 19);

    if (clock_gettime_nsec_np(6) == 0) aa_fail(kName, 20);
    if (clock_gettime_nsec_np(0) == 0) aa_fail(kName, 21);
    int pagesize = getpagesize();
    if (pagesize < 4096 || (pagesize & (pagesize - 1)) != 0)
        aa_fail(kName, 22);

    /* Darwin utsname layout: five 256-byte fields. */
    unsigned char uts[5 * 256];
    aa_zero(uts, sizeof(uts));
    if (uname(uts) != 0) aa_fail(kName, 23);
    if (uts[0] != 'D' || uts[1] != 'a' || uts[2] != 'r' || uts[5] != 'n')
        aa_fail(kName, 24);
    if (uts[2 * 256] != '2' || uts[2 * 256 + 1] != '3')
        aa_fail(kName, 25);
    if (uts[4 * 256] != 'a' || uts[4 * 256 + 1] != 'r' ||
        uts[4 * 256 + 2] != 'm' || uts[4 * 256 + 3] != '6' ||
        uts[4 * 256 + 4] != '4')
        aa_fail(kName, 26);

    if (dlopen("/nonexistent/agent-a-libsystem-audit.dylib", 0) != 0)
        aa_fail(kName, 27);
    if (dlsym(0, "agent_a_missing_symbol") != 0) aa_fail(kName, 28);
    if (dlclose(0) != 0) aa_fail(kName, 29);

    return aa_pass(kName);
}
