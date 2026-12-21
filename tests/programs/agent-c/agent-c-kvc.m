#import "objc_test.h"
#include "../arm64_test.h"

/* Key-Value Coding: accessor auto-discovery (get<Key>/<key>/is<Key>/
 * _get<Key> and set<Key>:), ivar fallback when +accessInstanceVariablesDirectly
 * is YES (default), valueForUndefinedKey:/setValue:forUndefinedKey: when NO,
 * key paths, scalar boxing/unboxing and dictionary batch access. */

@interface KPerson : NSObject {
    NSString *_name;
    int _age;
    double _ratio;
    KPerson *_child;
}
@property (nonatomic, copy) NSString *name;
@property (nonatomic, assign) int age;
@property (nonatomic, assign) double ratio;
@property (nonatomic, strong) KPerson *child;
@end
@implementation KPerson
@end

@interface KIvar : NSObject {
    int _secret;
    id _thing;
    int _isFlag;
}
@end
@implementation KIvar
@end

@interface KNoDirect : NSObject {
    int _hidden;
    int _undefSet;
}
+ (BOOL)accessInstanceVariablesDirectly;
- (id)valueForUndefinedKey:(NSString *)key;
- (void)setValue:(id)value forUndefinedKey:(NSString *)key;
- (int)undefSet;
@end
@implementation KNoDirect
+ (BOOL)accessInstanceVariablesDirectly { return NO; }
- (id)valueForUndefinedKey:(NSString *)key {
    if ([key isEqualToString:@"missing"]) return @"fallback";
    return nil;
}
- (void)setValue:(id)value forUndefinedKey:(NSString *)key {
    (void)value;
    if ([key isEqualToString:@"missing"]) _undefSet = 1;
}
- (int)undefSet { return _undefSet; }
@end

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        KPerson *p = [[KPerson alloc] init];
        [p setValue:@"Alice" forKey:@"name"];
        if (![p.name isEqualToString:@"Alice"]) FAIL(1);
        if (![[p valueForKey:@"name"] isEqualToString:@"Alice"]) FAIL(2);
        [p setValue:[NSNumber numberWithInt:42] forKey:@"age"];
        if (p.age != 42) FAIL(3);
        if ([[p valueForKey:@"age"] intValue] != 42) FAIL(4);
        [p setValue:[NSNumber numberWithDouble:3.5] forKey:@"ratio"];
        if (p.ratio != 3.5) FAIL(5);
        if ([[p valueForKey:@"ratio"] doubleValue] != 3.5) FAIL(6);

        /* key path through an object property */
        KPerson *c = [[KPerson alloc] init];
        c.name = @"kid";
        p.child = c;
        if (![[p valueForKeyPath:@"child.name"] isEqualToString:@"kid"])
            FAIL(7);
        [p setValue:@"teen" forKeyPath:@"child.name"];
        if (![c.name isEqualToString:@"teen"]) FAIL(8);

        /* ivar auto-discovery (no accessors exist on KIvar) */
        KIvar *iv = [[KIvar alloc] init];
        [iv setValue:[NSNumber numberWithInt:77] forKey:@"secret"];
        if ([[iv valueForKey:@"secret"] intValue] != 77) FAIL(9);
        [iv setValue:@"held" forKey:@"thing"];
        if (![[iv valueForKey:@"thing"] isEqualToString:@"held"]) FAIL(10);
        [iv setValue:[NSNumber numberWithInt:1] forKey:@"flag"];
        if ([[iv valueForKey:@"flag"] intValue] != 1) FAIL(11);
        if ([iv valueForKey:@"nope"] != nil) FAIL(12);

        /* +accessInstanceVariablesDirectly = NO routes to the undefined
         * key methods */
        KNoDirect *nd = [[KNoDirect alloc] init];
        if (![[nd valueForKey:@"missing"] isEqualToString:@"fallback"])
            FAIL(13);
        if ([nd valueForKey:@"hidden"] != nil) FAIL(14);
        [nd setValue:@"x" forKey:@"missing"];
        if ([nd undefSet] != 1) FAIL(15);
        if ([KNoDirect accessInstanceVariablesDirectly] != 0) FAIL(16);
        if ([KPerson accessInstanceVariablesDirectly] != 1) FAIL(17);

        /* batch dictionary access */
        NSDictionary *d = [p dictionaryWithValuesForKeys:
                              [NSArray arrayWithObjects:@"name", @"age", nil]];
        if (!d) FAIL(18);
        else {
            if (![[d objectForKey:@"name"] isEqualToString:@"Alice"])
                FAIL(19);
            if ([[d objectForKey:@"age"] intValue] != 42) FAIL(20);
        }
        p.name = @"changed";
        p.age = 1;
        if (d) [p setValuesForKeysWithDictionary:d];
        if (![p.name isEqualToString:@"Alice"] || p.age != 42) FAIL(21);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-kvc\n");
    else
        mb_fail("objc-kvc", fail ? fail : 99);
    return 0;
}
