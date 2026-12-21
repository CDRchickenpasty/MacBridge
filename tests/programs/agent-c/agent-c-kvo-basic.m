#import "objc_test.h"
#include "../arm64_test.h"

/* KVO basic subset: addObserver:forKeyPath:options:context:, automatic KVO
 * on setters (per-class NSKVONotifying subclass, -class reports the
 * original class), change dictionary kind/old/new keys, context, and
 * removeObserver. */

@interface KVOBox : NSObject {
    int _count;
    NSString *_label;
}
@property (nonatomic, assign) int count;
@property (nonatomic, copy) NSString *label;
@end
@implementation KVOBox
@end

@interface KVOObs : NSObject {
    int _calls;
    int _lastKind;
    int _hasOld;
    int _oldInt;
    int _hasNew;
    int _newInt;
    int _ctxOk;
    int _keyOk;
    int _objOk;
    int _labelOk;
    int _priorKey;
}
- (void)reset;
- (int)calls;
- (int)lastKind;
- (int)hasOld;
- (int)oldInt;
- (int)hasNew;
- (int)newInt;
- (int)ctxOk;
- (int)keyOk;
- (int)objOk;
- (int)labelOk;
- (int)priorKey;
@end
@implementation KVOObs
- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context {
    _calls = _calls + 1;
    _lastKind = [[change objectForKey:NSKeyValueChangeKindKey] intValue];
    id ov = [change objectForKey:NSKeyValueChangeOldKey];
    id nv = [change objectForKey:NSKeyValueChangeNewKey];
    _hasOld = ov != nil;
    if (ov) _oldInt = [ov intValue];
    _hasNew = nv != nil;
    if (nv) _newInt = [nv intValue];
    _ctxOk = context == (void *)0x1234;
    _keyOk = [keyPath isEqualToString:@"count"] ||
             [keyPath isEqualToString:@"label"];
    _objOk = [object isKindOfClass:[KVOBox class]];
    _priorKey = [[change objectForKey:
                     NSKeyValueChangeNotificationIsPriorKey] boolValue];
    if ([keyPath isEqualToString:@"label"])
        _labelOk = nv != nil && [nv isEqualToString:@"bob"];
}
- (void)reset {
    _calls = 0; _lastKind = 0; _hasOld = 0; _oldInt = 0; _hasNew = 0;
    _newInt = 0; _ctxOk = 0; _keyOk = 0; _objOk = 0; _labelOk = 0;
    _priorKey = 0;
}
- (int)calls { return _calls; }
- (int)lastKind { return _lastKind; }
- (int)hasOld { return _hasOld; }
- (int)oldInt { return _oldInt; }
- (int)hasNew { return _hasNew; }
- (int)newInt { return _newInt; }
- (int)ctxOk { return _ctxOk; }
- (int)keyOk { return _keyOk; }
- (int)objOk { return _objOk; }
- (int)labelOk { return _labelOk; }
- (int)priorKey { return _priorKey; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        KVOBox *box = [[KVOBox alloc] init];
        KVOBox *plain = [[KVOBox alloc] init];
        KVOObs *obs = [[KVOObs alloc] init];
        box.count = 1;
        plain.count = 3;
        if (plain.count != 3) FAIL(1);

        [box addObserver:obs
              forKeyPath:@"count"
                 options:(NSKeyValueObservingOptionNew |
                          NSKeyValueObservingOptionOld)
                 context:(void *)0x1234];
        if ([obs calls] != 0) FAIL(2);

        box.count = 5;
        if (box.count != 5) FAIL(3);
        if ([obs calls] != 1) FAIL(4);
        if ([obs lastKind] != 1) FAIL(5);
        if (![obs hasOld] || [obs oldInt] != 1) FAIL(6);
        if (![obs hasNew] || [obs newInt] != 5) FAIL(7);
        if (![obs ctxOk]) FAIL(8);
        if (![obs keyOk]) FAIL(9);
        if (![obs objOk]) FAIL(10);
        if ([obs priorKey] != 0) FAIL(11);
        if ([box class] != [KVOBox class]) FAIL(12);
        if (![box isKindOfClass:[KVOBox class]]) FAIL(13);
        if ([plain class] != [KVOBox class]) FAIL(14);

        /* second observed key (object property) */
        [box addObserver:obs
              forKeyPath:@"label"
                 options:NSKeyValueObservingOptionNew
                 context:(void *)0x1234];
        [obs reset];
        box.label = @"bob";
        if (![box.label isEqualToString:@"bob"]) FAIL(15);
        if ([obs calls] != 1) FAIL(16);
        if ([obs hasNew] != 1 || ![obs labelOk]) FAIL(17);
        if ([obs hasOld] != 0) FAIL(18);

        /* removal stops the notifications; the subclass setter still
         * forwards to the original implementation */
        [box removeObserver:obs forKeyPath:@"count"];
        [obs reset];
        box.count = 7;
        if (box.count != 7) FAIL(19);
        if ([obs calls] != 0) FAIL(20);   /* count observation removed */
        [box removeObserver:obs forKeyPath:@"label"];
        [obs reset];
        box.label = @"nobody";
        box.count = 8;
        if ([obs calls] != 0) FAIL(21);
        if (box.count != 8) FAIL(22);
        if (![box.label isEqualToString:@"nobody"]) FAIL(23);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-kvo-basic\n");
    else
        mb_fail("objc-kvo-basic", fail ? fail : 99);
    return 0;
}
