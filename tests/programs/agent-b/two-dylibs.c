#include "../arm64_test.h"

extern int a_value(void);
int main(void) {
    if (a_value() != 10) mb_fail("agent-b-two-dylibs", 1);
    return mb_pass("agent-b-two-dylibs");
}
