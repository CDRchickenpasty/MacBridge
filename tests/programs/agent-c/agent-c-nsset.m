#import "objc_test.h"
#include "../arm64_test.h"

/* Wave 4 collections (DC4.4): NSSet / NSMutableSet (set, setWithObject:,
 * setWithObjects: with a duplicate, count, containsObject:, anyObject,
 * allObjects, addObject:, removeObject:, removeAllObjects, fast
 * enumeration), NSOrderedSet (orderedSetWithObjects:, objectAtIndex:,
 * indexOfObject:, firstObject/lastObject, array, order-sensitive isEqual:),
 * NSIndexPath (indexPathWithIndex:, indexPathWithIndexes:length:,
 * indexPathByAddingIndex:, indexPathByRemovingLastIndex, indexAtPosition:,
 * length, isEqual:) and NSNumber +numberWithUnsignedLongLong: /
 * -unsignedLongLongValue. */

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        /* NSSet basics */
        NSSet *s1 = [NSSet setWithObject:@"only"];
        if (!s1) FAIL(1);
        else {
            if ([s1 count] != 1) FAIL(2);
            if (![s1 containsObject:@"only"]) FAIL(3);
            if ([s1 containsObject:@"other"]) FAIL(4);
            id any = [s1 anyObject];
            if (!any || ![any isEqualToString:@"only"]) FAIL(5);
        }
        NSSet *s3 = [NSSet setWithObjects:@"a", @"b", @"a", nil];
        if (!s3) FAIL(6);
        else {
            if ([s3 count] != 2) FAIL(7);
            if (![s3 containsObject:@"a"] || ![s3 containsObject:@"b"])
                FAIL(8);
            if ([s3 containsObject:@"c"]) FAIL(9);
            NSArray *all = [s3 allObjects];
            if (!all || [all count] != 2) FAIL(10);
            int visited = 0;
            for (id x in s3) {
                if ([x isEqualToString:@"a"] || [x isEqualToString:@"b"])
                    visited++;
            }
            if (visited != 2) FAIL(11);
        }

        /* NSMutableSet: add/remove/removeAll */
        NSMutableSet *ms = [NSMutableSet set];
        if (!ms) FAIL(12);
        else {
            if (![ms isKindOfClass:[NSMutableSet class]]) FAIL(13);
            if ([ms count] != 0) FAIL(14);
            [ms addObject:@"x"];
            [ms addObject:@"y"];
            [ms addObject:@"x"];
            if ([ms count] != 2) FAIL(15);
            if (![ms containsObject:@"x"]) FAIL(16);
            [ms removeObject:@"x"];
            if ([ms count] != 1) FAIL(17);
            if ([ms containsObject:@"x"]) FAIL(18);
            if (![ms containsObject:@"y"]) FAIL(19);
            [ms removeAllObjects];
            if ([ms count] != 0) FAIL(20);
            if ([ms anyObject] != nil) FAIL(21);
        }

        /* NSOrderedSet keeps order and compares order-sensitively */
        NSOrderedSet *os = [NSOrderedSet orderedSetWithObjects:
                            @"one", @"two", @"three", nil];
        if (!os) FAIL(22);
        else {
            if ([os count] != 3) FAIL(23);
            id o0 = [os objectAtIndex:0];
            id o2 = [os objectAtIndex:2];
            if (!o0 || ![o0 isEqualToString:@"one"]) FAIL(24);
            if (!o2 || ![o2 isEqualToString:@"three"]) FAIL(25);
            if ([os indexOfObject:@"two"] != 1) FAIL(26);
            if ([os indexOfObject:@"missing"] != (NSUInteger)-1) FAIL(27);
            id first = [os firstObject];
            id last = [os lastObject];
            if (!first || ![first isEqualToString:@"one"]) FAIL(28);
            if (!last || ![last isEqualToString:@"three"]) FAIL(29);
            NSArray *arr = [os array];
            if (!arr || [arr count] != 3) FAIL(30);
            else {
                id a1 = [arr objectAtIndex:1];
                if (!a1 || ![a1 isEqualToString:@"two"]) FAIL(31);
            }
            if (![os containsObject:@"two"]) FAIL(32);
            if ([os containsObject:@"four"]) FAIL(33);
            NSOrderedSet *osSame = [NSOrderedSet orderedSetWithObjects:
                                    @"one", @"two", @"three", nil];
            NSOrderedSet *osDiff = [NSOrderedSet orderedSetWithObjects:
                                    @"three", @"two", @"one", nil];
            if (![os isEqual:osSame]) FAIL(34);
            if ([os isEqual:osDiff]) FAIL(35);
            int visited = 0;
            for (id x in os) {
                if ([x isEqualToString:@"one"] || [x isEqualToString:@"two"] ||
                    [x isEqualToString:@"three"])
                    visited++;
            }
            if (visited != 3) FAIL(36);
        }

        /* NSIndexPath */
        NSIndexPath *ip = [NSIndexPath indexPathWithIndex:5];
        if (!ip) FAIL(37);
        else {
            if ([ip length] != 1) FAIL(38);
            if ([ip indexAtPosition:0] != 5) FAIL(39);
            NSIndexPath *ip2 = [ip indexPathByAddingIndex:7];
            if (!ip2 || [ip2 length] != 2) FAIL(40);
            else {
                if ([ip2 indexAtPosition:0] != 5) FAIL(41);
                if ([ip2 indexAtPosition:1] != 7) FAIL(42);
                NSIndexPath *ip3 = [ip2 indexPathByRemovingLastIndex];
                if (!ip3 || [ip3 length] != 1) FAIL(43);
                else if ([ip3 indexAtPosition:0] != 5) FAIL(44);
                if (![ip2 isEqual:ip]) FAIL(45);
            }
            if ([ip length] != 1) FAIL(46);   /* original unchanged */
        }
        NSUInteger idxs[3] = { 1, 2, 3 };
        NSIndexPath *ip4 = [NSIndexPath indexPathWithIndexes:idxs length:3];
        if (!ip4) FAIL(47);
        else {
            if ([ip4 length] != 3) FAIL(48);
            if ([ip4 indexAtPosition:0] != 1) FAIL(49);
            if ([ip4 indexAtPosition:2] != 3) FAIL(50);
            NSIndexPath *ip5 = [NSIndexPath indexPathWithIndexes:idxs length:3];
            if (![ip4 isEqual:ip5]) FAIL(51);
            if ([ip4 isEqual:ip]) FAIL(52);
        }

        /* NSNumber unsigned long long */
        unsigned long long big = 123456789012345ULL;
        NSNumber *n = [NSNumber numberWithUnsignedLongLong:big];
        if (!n) FAIL(53);
        else {
            if ([n unsignedLongLongValue] != big) FAIL(54);
            if (![n isKindOfClass:[NSNumber class]]) FAIL(55);
        }
        unsigned long long maxv = 0xFFFFFFFFFFFFF000ULL;
        NSNumber *nm = [NSNumber numberWithUnsignedLongLong:maxv];
        if (!nm || [nm unsignedLongLongValue] != maxv) FAIL(56);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-nsset\n");
    else
        mb_fail("objc-nsset", fail ? fail : 99);
    return 0;
}
