#import "objc_test.h"
#include "../arm64_test.h"

/* NSProxy: a root class whose unimplemented selectors go through
 * methodSignatureForSelector: / forwardInvocation: (invokeWithTarget: on
 * the NSInvocation reaches the target's guest method). */

@interface PXTarget : NSObject
- (int)val;
@end
@implementation PXTarget
- (int)val { return 42; }
@end

@interface PXProxy : NSProxy {
    id _target;
    int _fwdCalls;
}
- (void)setTarget:(id)t;
- (int)fwdCalls;
- (NSMethodSignature *)methodSignatureForSelector:(SEL)sel;
- (void)forwardInvocation:(NSInvocation *)inv;
@end
@implementation PXProxy
- (void)setTarget:(id)t { _target = t; }
- (int)fwdCalls { return _fwdCalls; }
- (NSMethodSignature *)methodSignatureForSelector:(SEL)sel {
    if (_target) return [_target methodSignatureForSelector:sel];
    return [super methodSignatureForSelector:sel];
}
- (void)forwardInvocation:(NSInvocation *)inv {
    _fwdCalls = _fwdCalls + 1;
    [inv invokeWithTarget:_target];
}
@end

/* Not implemented by PXProxy: forwarding must be used. */
@interface PXProxy (Forwarded)
- (int)val;
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        PXTarget *t = [[PXTarget alloc] init];
        PXProxy *px = [[PXProxy alloc] init];
        [px setTarget:t];
        if ([px isKindOfClass:[PXProxy class]] != 1) FAIL(1);
        if ([px val] != 42) FAIL(2);
        if ([px fwdCalls] != 1) FAIL(3);
        if ([px val] != 42) FAIL(4);
        if ([px fwdCalls] != 2) FAIL(5);
        if ([px description] == nil) FAIL(6);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-proxy\n");
    else
        mb_fail("objc-proxy", fail ? fail : 99);
    return 0;
}
