#import "objc_test.h"
#include "../arm64_test.h"

/* NSNotificationCenter selector observations: name/object filtering,
 * userInfo, removeObserver:name:object:, removeObserver:, postNotification:
 * and the NSNotification object API. */

@interface NCObs : NSObject {
    int _pings;
    int _lastTag;
    int _nameOk;
    int _objOk;
    int _userOk;
}
- (void)onPing:(NSNotification *)note;
- (void)onOther:(NSNotification *)note;
- (void)reset;
- (int)pings;
- (int)lastTag;
- (int)nameOk;
- (int)objOk;
- (int)userOk;
@end
@implementation NCObs
- (void)onPing:(NSNotification *)note {
    _pings = _pings + 1;
    _lastTag = 1;
    _nameOk = [[note name] isEqualToString:@"Ping"];
    _objOk = [note object] == (__bridge id)(void *)0x2222;
    NSDictionary *ui = [note userInfo];
    id v = ui ? [ui objectForKey:@"k"] : nil;
    _userOk = v && [v intValue] == 7;
}
- (void)onOther:(NSNotification *)note {
    (void)note;
    _pings = _pings + 1;
    _lastTag = 2;
}
- (void)reset {
    _pings = 0; _lastTag = 0; _nameOk = 0; _objOk = 0; _userOk = 0;
}
- (int)pings { return _pings; }
- (int)lastTag { return _lastTag; }
- (int)nameOk { return _nameOk; }
- (int)objOk { return _objOk; }
- (int)userOk { return _userOk; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        NSNotificationCenter *c = [NSNotificationCenter defaultCenter];
        NCObs *o = [[NCObs alloc] init];
        if (!c) FAIL(1);

        [c addObserver:o selector:@selector(onPing:) name:@"Ping"
                 object:(__bridge id)(void *)0x2222];
        [c postNotificationName:@"Ping" object:nil];
        if ([o pings] != 0) FAIL(2);      /* object mismatch */
        [c postNotificationName:@"Nope" object:(__bridge id)(void *)0x2222];
        if ([o pings] != 0) FAIL(3);      /* name mismatch */

        NSMutableDictionary *ui = [NSMutableDictionary dictionary];
        [ui setObject:[NSNumber numberWithInt:7] forKey:@"k"];
        [c postNotificationName:@"Ping"
                          object:(__bridge id)(void *)0x2222
                        userInfo:ui];
        if ([o pings] != 1) FAIL(4);
        if (![o nameOk] || ![o objOk] || ![o userOk]) FAIL(5);
        if ([o lastTag] != 1) FAIL(6);

        [c removeObserver:o name:@"Ping" object:nil];
        [c postNotificationName:@"Ping"
                          object:(__bridge id)(void *)0x2222
                        userInfo:ui];
        if ([o pings] != 1) FAIL(7);

        NSNotification *n = [NSNotification notificationWithName:@"X"
                                                           object:(__bridge id)(void *)0x3333
                                                         userInfo:nil];
        if (!n) FAIL(8);
        else {
            if (![[n name] isEqualToString:@"X"]) FAIL(9);
            if ([n object] != (__bridge id)(void *)0x3333) FAIL(10);
            if ([n userInfo] != nil) FAIL(11);
        }

        [c addObserver:o selector:@selector(onOther:) name:@"Other"
                 object:nil];
        if (n) [c postNotification:n];
        if ([o pings] != 1) FAIL(12);
        NSNotification *n2 = [NSNotification notificationWithName:@"Other"
                                                            object:(__bridge id)(void *)0x4444
                                                          userInfo:nil];
        if (n2) [c postNotification:n2];
        if ([o pings] != 2 || [o lastTag] != 2) FAIL(13);

        [c removeObserver:o];
        if (n2) [c postNotification:n2];
        if ([o pings] != 2) FAIL(14);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-notification-selector\n");
    else
        mb_fail("objc-notification-selector", fail ? fail : 99);
    return 0;
}
