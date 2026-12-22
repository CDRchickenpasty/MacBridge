#import <Foundation/Foundation.h>
#include <stdio.h>

int main(void) {
    @autoreleasepool {
        NSString *msg = [NSString stringWithFormat:@"Hello %@ %d", @"Apple", 42];
        NSArray *a = @[@1, @2, @3];
        NSDictionary *d = @{@"s": msg, @"a": a};
        NSLog(@"msg=%@ count=%lu", msg, (unsigned long)[a count]);
        NSLog(@"dict-keys=%lu", (unsigned long)[d count]);
        printf("OK apple-cli\n");
    }
    return 0;
}
