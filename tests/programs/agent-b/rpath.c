#include "../arm64_test.h"

extern int c_value(void);
int main(void) {
    if (c_value() != 10) mb_fail("agent-b-rpath", 1);
    return mb_pass("agent-b-rpath");
}
