#import "objc_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSLog(@"nslog %s %d %@", "value", 7, @"item");
        NSLog(@"plain %ld", 1234567890L);
        mb_puts("OK foundation-nslog\n");
    }
    return 0;
}
