#import "foundation_io_test.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        static const char jtext[] =
            "{\"name\":\"MacBridge\",\"n\":42,\"neg\":-7,"
            "\"ok\":true,\"no\":false,\"nil\":null,"
            "\"arr\":[1,2.5,\"x\"],\"obj\":{\"k\":\"v\"}}";
        NSData *in = [NSData dataWithBytes:jtext length:sizeof(jtext) - 1];
        NSError *err = nil;
        id parsed = [NSJSONSerialization JSONObjectWithData:in
                                                    options:0
                                                      error:&err];
        int parse_ok = (parsed != nil && err == nil &&
                        [parsed isKindOfClass:[NSDictionary class]]);
        if (parse_ok) {
            NSDictionary *d = (NSDictionary *)parsed;
            NSString *name = (NSString *)[d objectForKey:@"name"];
            NSNumber *n = (NSNumber *)[d objectForKey:@"n"];
            NSNumber *neg = (NSNumber *)[d objectForKey:@"neg"];
            NSNumber *okv = (NSNumber *)[d objectForKey:@"ok"];
            NSNumber *nov = (NSNumber *)[d objectForKey:@"no"];
            id nullv = [d objectForKey:@"nil"];
            NSArray *arr = (NSArray *)[d objectForKey:@"arr"];
            NSDictionary *obj = (NSDictionary *)[d objectForKey:@"obj"];
            NSNumber *f = (NSNumber *)[arr objectAtIndex:1];
            NSNumber *zero = (NSNumber *)[arr objectAtIndex:0];
            NSString *objk = (NSString *)[obj objectForKey:@"k"];
            parse_ok = (name != nil && [name isEqualToString:@"MacBridge"] &&
                        n != nil && [n longLongValue] == 42 &&
                        neg != nil && [neg longLongValue] == -7 &&
                        okv != nil && [okv boolValue] == 1 &&
                        nov != nil && [nov boolValue] == 0 &&
                        nullv != nil && [nullv isEqual:[NSNull null]] &&
                        arr != nil && [arr count] == 3 &&
                        zero != nil && [zero longLongValue] == 1 &&
                        f != nil && [f doubleValue] == 2.5 &&
                        obj != nil && objk != nil &&
                        [objk isEqualToString:@"v"]);
        }

        static const char bad1[] = "{\"a\":}";
        static const char bad2[] = "{} x";
        NSData *b1 = [NSData dataWithBytes:bad1 length:sizeof(bad1) - 1];
        NSData *b2 = [NSData dataWithBytes:bad2 length:sizeof(bad2) - 1];
        NSError *berr1 = nil, *berr2 = nil;
        id r1 = [NSJSONSerialization JSONObjectWithData:b1 options:0
                                                  error:&berr1];
        id r2 = [NSJSONSerialization JSONObjectWithData:b2 options:0
                                                  error:&berr2];
        int bad_ok = (r1 == nil && berr1 != nil && r2 == nil &&
                      berr2 != nil);

        NSDictionary *out = @{
            @"a": @"x",
            @"n": [NSNumber numberWithLongLong:5],
            @"b": [NSNumber numberWithBool:NO],
            @"arr": @[[NSNumber numberWithLongLong:1],
                      [NSNumber numberWithBool:YES]],
            @"z": [NSNull null]
        };
        int valid_ok = ([NSJSONSerialization isValidJSONObject:out] == 1);
        NSError *eerr = nil;
        NSData *data = [NSJSONSerialization dataWithJSONObject:out
                                                       options:0
                                                         error:&eerr];
        NSError *perr = nil;
        id back = [NSJSONSerialization JSONObjectWithData:data options:0
                                                   error:&perr];
        int round_ok = (data != nil && eerr == nil && back != nil &&
                        perr == nil && [back isKindOfClass:[NSDictionary class]]);
        if (round_ok) {
            NSDictionary *bd = (NSDictionary *)back;
            NSString *a = (NSString *)[bd objectForKey:@"a"];
            NSNumber *n = (NSNumber *)[bd objectForKey:@"n"];
            NSNumber *b = (NSNumber *)[bd objectForKey:@"b"];
            NSArray *arr = (NSArray *)[bd objectForKey:@"arr"];
            id z = [bd objectForKey:@"z"];
            round_ok = (a != nil && [a isEqualToString:@"x"] &&
                        n != nil && [n longLongValue] == 5 &&
                        b != nil && [b boolValue] == 0 &&
                        arr != nil && [arr count] == 2 &&
                        z != nil && [z isEqual:[NSNull null]]);
        }

        if (parse_ok && bad_ok && valid_ok && round_ok)
            mb_pass("agent-h-json");
        else {
            mb_puts("dbg json parse=");
            mb_puts((char[]){ '0' + (int)(parse_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), 0 });
            mb_puts(" valid=");
            mb_puts((char[]){ '0' + (int)(valid_ok != 0), 0 });
            mb_puts(" round=");
            mb_puts((char[]){ '0' + (int)(round_ok != 0), '\n', 0 });
            mb_fail("agent-h-json", 1);
        }
    }
    return 0;
}
