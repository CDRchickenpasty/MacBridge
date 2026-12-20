#import "objc_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSLog(@"nslog deterministic line");
        NSLog(@"plain second line");
        mb_puts("OK foundation-nslog\n");
    }
    return 0;
}
