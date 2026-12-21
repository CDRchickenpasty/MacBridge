#import "objc_test.h"
#include "../arm64_test.h"

/* KVO options: Prior (prior notification with the old value before the
 * setter runs), Initial (immediate notification with the current value),
 * New/Old change keys, and context-specific removeObserver. */

@interface KVOOptBox : NSObject {
    int _n;
}
@property (nonatomic, assign) int n;
@end
@implementation KVOOptBox
@end

@interface KVOOptObs : NSObject {
    int _calls;
    int _seq[8];
    int _prior[8];
    int _old[8];
    int _hasOld[8];
    int _new[8];
    int _hasNew[8];
    unsigned long _ctx[8];
}
- (void)reset;
- (int)calls;
- (int)seq:(int)i;
- (int)prior:(int)i;
- (int)old:(int)i;
- (int)hasOld:(int)i;
- (int)new:(int)i;
- (int)hasNew:(int)i;
- (unsigned long)ctx:(int)i;
@end
@implementation KVOOptObs
- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context {
    (void)keyPath; (void)object;
    int i = _calls;
    if (i < 8) {
        _seq[i] = [[change objectForKey:NSKeyValueChangeKindKey] intValue];
        _prior[i] = [[change objectForKey:
                        NSKeyValueChangeNotificationIsPriorKey] boolValue];
        id ov = [change objectForKey:NSKeyValueChangeOldKey];
        id nv = [change objectForKey:NSKeyValueChangeNewKey];
        _hasOld[i] = ov != nil;
        if (ov) _old[i] = [ov intValue];
        _hasNew[i] = nv != nil;
        if (nv) _new[i] = [nv intValue];
        _ctx[i] = (unsigned long)context;
    }
    _calls = _calls + 1;
}
- (void)reset {
    _calls = 0;
    for (int i = 0; i < 8; i++) {
        _seq[i] = 0; _prior[i] = 0; _old[i] = 0; _hasOld[i] = 0;
        _new[i] = 0; _hasNew[i] = 0; _ctx[i] = 0;
    }
}
- (int)calls { return _calls; }
- (int)seq:(int)i { return i >= 0 && i < 8 ? _seq[i] : -1; }
- (int)prior:(int)i { return i >= 0 && i < 8 ? _prior[i] : -1; }
- (int)old:(int)i { return i >= 0 && i < 8 ? _old[i] : -1; }
- (int)hasOld:(int)i { return i >= 0 && i < 8 ? _hasOld[i] : -1; }
- (int)new:(int)i { return i >= 0 && i < 8 ? _new[i] : -1; }
- (int)hasNew:(int)i { return i >= 0 && i < 8 ? _hasNew[i] : -1; }
- (unsigned long)ctx:(int)i { return i >= 0 && i < 8 ? _ctx[i] : 0; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        KVOOptBox *b = [[KVOOptBox alloc] init];
        KVOOptObs *o = [[KVOOptObs alloc] init];
        b.n = 4;

        /* Prior | Old | New: prior notification first, then didChange */
        [b addObserver:o
            forKeyPath:@"n"
               options:(NSKeyValueObservingOptionPrior |
                        NSKeyValueObservingOptionOld |
                        NSKeyValueObservingOptionNew)
               context:(void *)0x11];
        b.n = 9;
        if ([o calls] != 2) FAIL(1);
        if ([o seq:0] != 1 || [o prior:0] != 1) FAIL(2);
        if (![o hasOld:0] || [o old:0] != 4) FAIL(3);
        if ([o hasNew:0] != 0) FAIL(4);
        if ([o ctx:0] != 0x11) FAIL(5);
        if ([o seq:1] != 1 || [o prior:1] != 0) FAIL(6);
        if (![o hasOld:1] || [o old:1] != 4) FAIL(7);
        if (![o hasNew:1] || [o new:1] != 9) FAIL(8);
        if (b.n != 9) FAIL(9);
        [b removeObserver:o forKeyPath:@"n"];

        /* Initial | New: immediate notification with the current value */
        [o reset];
        [b addObserver:o
            forKeyPath:@"n"
               options:(NSKeyValueObservingOptionInitial |
                        NSKeyValueObservingOptionNew)
               context:(void *)0x22];
        if ([o calls] != 1) FAIL(10);
        if ([o seq:0] != 1 || [o prior:0] != 0) FAIL(11);
        if (![o hasNew:0] || [o new:0] != 9) FAIL(12);
        if ([o hasOld:0] != 0) FAIL(13);
        if ([o ctx:0] != 0x22) FAIL(14);
        [b removeObserver:o forKeyPath:@"n"];

        /* context-specific removal leaves the other observation active */
        [o reset];
        [b addObserver:o forKeyPath:@"n" options:NSKeyValueObservingOptionNew
               context:(void *)0x33];
        [b addObserver:o forKeyPath:@"n" options:NSKeyValueObservingOptionNew
               context:(void *)0x44];
        [b removeObserver:o forKeyPath:@"n" context:(void *)0x33];
        b.n = 12;
        if ([o calls] != 1) FAIL(15);
        if ([o ctx:0] != 0x44) FAIL(16);
        if (![o hasNew:0] || [o new:0] != 12) FAIL(17);
        [b removeObserver:o forKeyPath:@"n"];
        [o reset];
        b.n = 13;
        if ([o calls] != 0) FAIL(18);
        if (b.n != 13) FAIL(19);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-kvo-options\n");
    else
        mb_fail("objc-kvo-options", fail ? fail : 99);
    return 0;
}
