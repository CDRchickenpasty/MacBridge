#import "objc_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSArray *lit = @[@"a", @"b", @"c"];
        int c = (int)[lit count];
        id second = [lit objectAtIndex:1];
        int lit_ok = (c == 3 && [second isEqualToString:@"b"] &&
                      [lit containsObject:@"c"] == 1 &&
                      [lit containsObject:@"z"] == 0);

        NSMutableArray *ma = [NSMutableArray array];
        [ma addObject:@"x"];
        [ma addObject:@"y"];
        int mc = (int)[ma count];
        id my = [ma objectAtIndex:1];
        int ma_ok = (mc == 2 && [my isEqualToString:@"y"]);

        NSDictionary *dict = @{ @"k": @7, @"z": @"v" };
        int dc = (int)[dict count];
        NSNumber *n = [dict objectForKey:@"k"];
        id dv = [dict objectForKey:@"z"];
        int dict_ok = (dc == 2 && [n intValue] == 7 &&
                       [dv isEqualToString:@"v"] &&
                       [dict objectForKey:@"missing"] == nil);

        NSMutableDictionary *md = [NSMutableDictionary dictionary];
        [md setObject:@"vv" forKey:@"kk"];
        id mv = [md objectForKey:@"kk"];
        int md_ok = ((int)[md count] == 1 && [mv isEqualToString:@"vv"]);

        NSData *data = [NSData dataWithBytes:"abcd" length:4];
        const char *db = [data bytes];
        int data_ok = ((int)[data length] == 4 && db && db[0] == 'a' &&
                       db[3] == 'd');

        NSNumber *bi = [NSNumber numberWithInt:-5];
        NSNumber *bl = [NSNumber numberWithBool:YES];
        NSNumber *bd = [NSNumber numberWithDouble:3.5];
        double got = 0.0;
        [bd getValue:&got];
        int num_ok = ([bi intValue] == -5 && [bl boolValue] == 1 &&
                      got == 3.5);

        if (lit_ok && ma_ok && dict_ok && md_ok && data_ok && num_ok)
            mb_puts("OK foundation-collections\n");
        else
            mb_fail("foundation-collections", 1);
    }
    return 0;
}
