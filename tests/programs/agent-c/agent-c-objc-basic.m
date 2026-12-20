#import "objc_test.h"
#include "../arm64_test.h"

@interface Basic : NSObject {
    int _value;
    int _extra;
}
- (instancetype)init;
- (int)add:(int)x;
- (int)value;
- (void)setValue:(int)v;
- (int)extra;
+ (int)classAdd:(int)x;
+ (int)classFixed;
@end

@implementation Basic
- (instancetype)init {
    self = [super init];
    if (self) {
        _value = 10;
        _extra = 3;
    }
    return self;
}
- (int)add:(int)x { _value = _value + x; return _value; }
- (int)value { return _value; }
- (void)setValue:(int)v { _value = v; }
- (int)extra { return _extra; }
+ (int)classAdd:(int)x { return x + 5; }
+ (int)classFixed { return 44; }
@end

int main(void) {
    @autoreleasepool {
        Basic *b = [[Basic alloc] init];
        int v1 = [b add:5];       /* 15 */
        [b setValue:7];
        int v2 = [b value];       /* 7 */
        int c1 = [Basic classAdd:4]; /* 9 */
        int c2 = [Basic classFixed]; /* 44 */
        int e = [b isEqual:b];
        int k = [b isKindOfClass:[Basic class]];
        int r = [b respondsToSelector:@selector(add:)];
        int x = [b extra];
        if (v1 == 15 && v2 == 7 && c1 == 9 && c2 == 44 && x == 3 &&
            e == 1 && k == 1 && r == 1)
            mb_puts("OK objc-basic\n");
        else
            mb_fail("objc-basic", 1);
    }
    return 0;
}
