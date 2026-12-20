#include "../arm64_test.h"

extern int d_value(void);
int c_value(void) { return d_value() + 1; }
