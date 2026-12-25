/* apple-shells.c — synthetic ld64.lld guest fixture linked against the
 * CoreServices framework shell replacement (Wave 4 DB4.1 A). The call must
 * reach the shell's not-implemented stub, print the framework + symbol and
 * exit 127; it is not a claim that CoreServices works. */
#include "../arm64_test.h"

extern void *UTTypeCreatePreferredIdentifierForTag(const void *tag,
                                                  const void *tagClass,
                                                  const void *conformingTo);

int main(void) {
    (void)UTTypeCreatePreferredIdentifierForTag(0, 0, 0);
    return 0;
}
