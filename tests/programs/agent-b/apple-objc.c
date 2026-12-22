/* apple-objc.c — synthetic guest fixture linked by ld64.lld against an
 * Apple install name (/usr/lib/libobjc.A.dylib). The executable has no
 * Apple-built provenance; it is built with clang -target arm64-apple-macosx11
 * and linked against the generated replacement dylib. */
#include "../arm64_test.h"

extern void *sel_registerName(const char *name);

int main(void) {
    void *s = sel_registerName("agent-b");
    if (!s) return 1;
    return mb_pass("agent-b-apple-objc");
}
