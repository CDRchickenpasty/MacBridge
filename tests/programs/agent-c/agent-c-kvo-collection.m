#import "objc_test.h"
#include "../arm64_test.h"

/* Collection KVO minimal (DC4.2 a): observing "count" on
 * NSMutableArray / NSMutableDictionary.  The mutation methods
 * (addObject:, removeLastObject, setObject:forKey: for a new key,
 * removeObjectForKey:) send Prior and did-change notifications with
 * Old/New counts; the observed collection's isa becomes the
 * NSKVONotifying_<Class> proxy wrapper whose -class reports the public
 * class.  Updating an existing dictionary key keeps count unchanged (no
 * notification).  Other keys on a collection get no automatic
 * notifications, and an immutable NSArray observed for count is fine
 * but never changes. */

@interface KCObs : NSObject {
    int _calls;
    int _kind[8];
    int _prior[8];
    int _old[8];
    int _hasOld[8];
    int _new[8];
    int _hasNew[8];
    int _ctx[8];
    int _isCount[8];
}
- (void)reset;
- (int)calls;
- (int)kind:(int)i;
- (int)prior:(int)i;
- (int)old:(int)i;
- (int)hasOld:(int)i;
- (int)new:(int)i;
- (int)hasNew:(int)i;
- (int)ctx:(int)i;
- (int)isCount:(int)i;
@end
@implementation KCObs
- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context {
    (void)object;
    int i = _calls;
    if (i < 8) {
        _kind[i] = [[change objectForKey:NSKeyValueChangeKindKey] intValue];
        _prior[i] = [[change objectForKey:
                          NSKeyValueChangeNotificationIsPriorKey] boolValue];
        id ov = [change objectForKey:NSKeyValueChangeOldKey];
        id nv = [change objectForKey:NSKeyValueChangeNewKey];
        _hasOld[i] = ov != nil;
        if (ov) _old[i] = [ov intValue];
        _hasNew[i] = nv != nil;
        if (nv) _new[i] = [nv intValue];
        _ctx[i] = (int)(long)context;
        _isCount[i] = [keyPath isEqualToString:@"count"];
    }
    _calls = _calls + 1;
}
- (void)reset {
    _calls = 0;
    for (int i = 0; i < 8; i++) {
        _kind[i] = 0; _prior[i] = 0; _old[i] = 0; _hasOld[i] = 0;
        _new[i] = 0; _hasNew[i] = 0; _ctx[i] = 0; _isCount[i] = 0;
    }
}
- (int)calls { return _calls; }
- (int)kind:(int)i { return i >= 0 && i < 8 ? _kind[i] : -1; }
- (int)prior:(int)i { return i >= 0 && i < 8 ? _prior[i] : -1; }
- (int)old:(int)i { return i >= 0 && i < 8 ? _old[i] : -1; }
- (int)hasOld:(int)i { return i >= 0 && i < 8 ? _hasOld[i] : -1; }
- (int)new:(int)i { return i >= 0 && i < 8 ? _new[i] : -1; }
- (int)hasNew:(int)i { return i >= 0 && i < 8 ? _hasNew[i] : -1; }
- (int)ctx:(int)i { return i >= 0 && i < 8 ? _ctx[i] : -1; }
- (int)isCount:(int)i { return i >= 0 && i < 8 ? _isCount[i] : -1; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        KCObs *o = [[KCObs alloc] init];

        /* NSMutableArray count: Prior|Old|New */
        NSMutableArray *arr = [NSMutableArray array];
        [arr addObserver:o
              forKeyPath:@"count"
                 options:(NSKeyValueObservingOptionPrior |
                          NSKeyValueObservingOptionOld |
                          NSKeyValueObservingOptionNew)
                 context:(void *)0x51];
        if ([arr class] != [NSMutableArray class]) FAIL(1);
        if ([o calls] != 0) FAIL(2);

        [arr addObject:@"a"];
        if ([o calls] != 2) FAIL(3);
        if ([o kind:0] != 1 || [o prior:0] != 1) FAIL(4);
        if (![o hasOld:0] || [o old:0] != 0) FAIL(5);
        if ([o hasNew:0] != 0) FAIL(6);
        if ([o ctx:0] != 0x51 || ![o isCount:0]) FAIL(7);
        if ([o kind:1] != 1 || [o prior:1] != 0) FAIL(8);
        if (![o hasOld:1] || [o old:1] != 0) FAIL(9);
        if (![o hasNew:1] || [o new:1] != 1) FAIL(10);

        [o reset];
        [arr addObject:@"b"];
        if ([o calls] != 2) FAIL(11);
        if ([o old:0] != 1 || [o new:1] != 2) FAIL(12);
        if ([arr count] != 2) FAIL(13);

        [o reset];
        [arr removeLastObject];
        if ([o calls] != 2) FAIL(14);
        if ([o old:0] != 2 || [o new:1] != 1) FAIL(15);
        if ([arr count] != 1) FAIL(16);

        [arr removeObserver:o forKeyPath:@"count"];
        [o reset];
        [arr addObject:@"c"];
        if ([o calls] != 0) FAIL(17);

        /* NSMutableDictionary count: Old|New, no Prior */
        NSMutableDictionary *dict = [NSMutableDictionary dictionary];
        [dict addObserver:o
               forKeyPath:@"count"
                  options:(NSKeyValueObservingOptionOld |
                           NSKeyValueObservingOptionNew)
                  context:(void *)0x52];
        if ([o calls] != 0) FAIL(18);
        [dict setObject:@"v1" forKey:@"k1"];
        if ([o calls] != 1) FAIL(19);
        if (![o hasOld:0] || [o old:0] != 0) FAIL(20);
        if (![o hasNew:0] || [o new:0] != 1) FAIL(21);
        if ([o ctx:0] != 0x52 || ![o isCount:0]) FAIL(22);

        /* updating an existing key keeps count unchanged: no notification */
        [o reset];
        [dict setObject:@"v2" forKey:@"k1"];
        if ([o calls] != 0) FAIL(23);
        if ([dict count] != 1) FAIL(24);

        [dict setObject:@"v3" forKey:@"k2"];
        if ([o calls] != 1) FAIL(25);
        if ([o new:0] != 2) FAIL(26);

        [o reset];
        [dict removeObjectForKey:@"k1"];
        if ([o calls] != 1) FAIL(27);
        if ([o old:0] != 2 || [o new:0] != 1) FAIL(28);
        if ([dict count] != 1) FAIL(29);

        [dict removeObserver:o forKeyPath:@"count"];
        [o reset];
        [dict setObject:@"z" forKey:@"k3"];
        if ([o calls] != 0) FAIL(30);

        /* immutable NSArray: observation registers, count never changes */
        NSArray *imm = [NSArray arrayWithObject:@"x"];
        [o reset];
        [imm addObserver:o forKeyPath:@"count" options:1 context:0];
        if ([o calls] != 0) FAIL(31);
        if (![imm isKindOfClass:[NSArray class]]) FAIL(32);
        if ([imm count] != 1) FAIL(33);
        [imm removeObserver:o forKeyPath:@"count"];

        /* another key on a collection: no automatic notifications */
        [arr addObserver:o forKeyPath:@"other" options:1 context:0];
        [o reset];
        [arr addObject:@"d"];
        if ([o calls] != 0) FAIL(34);
        [arr removeObserver:o forKeyPath:@"other"];
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-kvo-collection\n");
    else
        mb_fail("objc-kvo-collection", fail ? fail : 99);
    return 0;
}
