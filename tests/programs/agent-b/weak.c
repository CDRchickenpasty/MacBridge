#include "../arm64_test.h"

extern int weak_fn(void) __attribute__((weak_import));
int main(void) {
    int (*volatile p)(void) = weak_fn;
    if (p != 0) mb_fail("agent-b-weak", 1);
    return mb_pass("agent-b-weak");
}
