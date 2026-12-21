#import "Foundation.h"
#include "../arm64_test.h"

@interface DSuper : NSObject {
    int _value;
}
- (int)value;
@end

@implementation DSuper
- (instancetype)init {
    self = [super init];
    if (self) _value = 7;
    return self;
}
- (int)value { return _value; }
@end

int main(void) {
    @autoreleasepool {
        DSuper *s = [[DSuper alloc] init];
        int v = s ? [s value] : -1;
        int k = s ? [s isKindOfClass:[DSuper class]] : 0;
        int ok = s != nil && v == 7 && k;
        if (ok)
            mb_puts("OK agent-d-super-init\n");
        else {
            mb_puts("super-init v=");
            mb_puts((char[]){ '0' + (v < 0 ? 9 : v % 10), 0 });
            mb_puts(" k=");
            mb_puts((char[]){ '0' + (k != 0), '\n', 0 });
            mb_fail("agent-d-super-init", 1);
        }
    }
    return 0;
}
