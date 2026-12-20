#include "../arm64_test.h"

extern int pick(void);
extern int c_pick(void);
int main(void) {
    if (pick() != 111) mb_fail("agent-b-two-level", 1);
    if (c_pick() != 222) mb_fail("agent-b-two-level", 2);
    return mb_pass("agent-b-two-level");
}
