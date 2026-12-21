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

@interface DSub : DSuper {
    int _extra;
}
- (int)extra;
@end

@implementation DSub
- (instancetype)init {
    self = [super init];
    if (self) _extra = 35;
    return self;
}
- (int)extra { return _extra; }
@end

int main(void) {
    @autoreleasepool {
        DSub *s = [[DSub alloc] init];
        int ok = s != nil && [s value] == 7 && [s extra] == 35 &&
                 [s isKindOfClass:[DSuper class]];
        if (ok)
            mb_puts("OK agent-d-super-init\n");
        else
            mb_fail("agent-d-super-init", 1);
    }
    return 0;
}
