#include "../arm64_test.h"

extern int base_value(void);
extern int re_value(void);
int main(void) {
    if (re_value() != 6) mb_fail("agent-b-reexport", 1);
    /* base_value is imported from the re-exporting dylib's re-export. */
    if (base_value() != 5) mb_fail("agent-b-reexport", 2);
    return mb_pass("agent-b-reexport");
}
