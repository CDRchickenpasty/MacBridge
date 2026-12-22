/*
 * agent-a-platform.c — guest test: runtime version probes (Wave 3).
 *
 * Default platform version is 14.0.0:
 *   __isPlatformVersionAtLeast(platform, major, minor, patch)
 *   __isOSVersionAtLeast(major, minor, patch)
 * The Mach-O imports are ___isPlatformVersionAtLeast and
 * ___isOSVersionAtLeast.  Prints "OK agent-a-platform" on success.
 */
#include "agent_a_test.h"

extern int __isPlatformVersionAtLeast(unsigned int platform,
                                       unsigned int major,
                                       unsigned int minor,
                                       unsigned int patch);
extern int __isOSVersionAtLeast(unsigned int major, unsigned int minor,
                                 unsigned int patch);

static const char *const kName = "agent-a-platform";

int main(void) {
    if (__isPlatformVersionAtLeast(1, 11, 0, 0) != 1) aa_fail(kName, 1);
    if (__isPlatformVersionAtLeast(1, 14, 0, 0) != 1) aa_fail(kName, 2);
    if (__isPlatformVersionAtLeast(1, 14, 0, 1) != 0) aa_fail(kName, 3);
    if (__isPlatformVersionAtLeast(1, 15, 0, 0) != 0) aa_fail(kName, 4);
    if (__isPlatformVersionAtLeast(1, 99, 0, 0) != 0) aa_fail(kName, 5);
    if (__isPlatformVersionAtLeast(2, 11, 0, 0) != 1) aa_fail(kName, 6);
    if (__isOSVersionAtLeast(11, 0, 0) != 1) aa_fail(kName, 7);
    if (__isOSVersionAtLeast(14, 0, 0) != 1) aa_fail(kName, 8);
    if (__isOSVersionAtLeast(14, 1, 0) != 0) aa_fail(kName, 9);
    if (__isOSVersionAtLeast(99, 0, 0) != 0) aa_fail(kName, 10);
    return aa_pass(kName);
}
