#import "foundation_io_test.h"
#include "../arm64_test.h"

@interface NSCoder : NSObject
- (void)encodeObject:(id)obj forKey:(NSString *)key;
- (void)encodeInt:(int)value forKey:(NSString *)key;
- (id)decodeObjectForKey:(NSString *)key;
- (int)decodeInt32ForKey:(NSString *)key;
@end

static int g_model_num = 0;
static int g_model_name_ok = 0;

@interface HTKeyedModel : NSObject
+ (BOOL)supportsSecureCoding;
- (void)encodeWithCoder:(NSCoder *)coder;
- (instancetype)initWithCoder:(NSCoder *)coder;
@end

@implementation HTKeyedModel
+ (BOOL)supportsSecureCoding { return YES; }
- (void)encodeWithCoder:(NSCoder *)coder {
    [coder encodeInt:77 forKey:@"num"];
    [coder encodeObject:@"hello" forKey:@"str"];
}
- (instancetype)initWithCoder:(NSCoder *)coder {
    g_model_num = [coder decodeInt32ForKey:@"num"];
    NSString *s = [coder decodeObjectForKey:@"str"];
    g_model_name_ok = (s != nil && [s isEqualToString:@"hello"]);
    return self;
}
@end

static int bytes_eq(NSData *d, const char *s, NSUInteger n) {
    if (!d || [d length] != n) return 0;
    const unsigned char *b = (const unsigned char *)[d bytes];
    if (!b) return 0;
    for (NSUInteger i = 0; i < n; i++)
        if (b[i] != (unsigned char)s[i]) return 0;
    return 1;
}

int main(void) {
    @autoreleasepool {
        NSMutableDictionary *root = [NSMutableDictionary dictionary];
        NSMutableArray *arr = [NSMutableArray array];
        [arr addObject:[NSNumber numberWithLongLong:1]];
        [arr addObject:@"two"];
        NSMutableDictionary *nested = [NSMutableDictionary dictionary];
        [nested setObject:@"v" forKey:@"k"];
        [arr addObject:nested];
        NSMutableArray *shared = [NSMutableArray array];
        [shared addObject:@"shared"];
        double rect[4] = { 1.0, 2.0, 30.0, 40.0 };
        NSValue *rv = [NSValue valueWithBytes:rect
                                     objCType:"{CGRect={CGPoint=dd}{CGSize=dd}}"];
        NSIndexSet *ix = [NSIndexSet indexSetWithIndexesInRange:NSMakeRange(2, 3)];
        HTKeyedModel *model = [[HTKeyedModel alloc] init];
        [root setObject:@"MacBridge" forKey:@"str"];
        [root setObject:[NSNumber numberWithLongLong:42] forKey:@"int"];
        [root setObject:[NSNumber numberWithLongLong:-7] forKey:@"neg"];
        [root setObject:[NSNumber numberWithBool:YES] forKey:@"flag"];
        [root setObject:[NSNumber numberWithDouble:2.5] forKey:@"dbl"];
        [root setObject:[NSData dataWithBytes:"abc" length:3] forKey:@"data"];
        [root setObject:[NSNull null] forKey:@"null"];
        [root setObject:arr forKey:@"arr"];
        [root setObject:nested forKey:@"dict"];
        [root setObject:rv forKey:@"rect"];
        [root setObject:ix forKey:@"ix"];
        [root setObject:model forKey:@"model"];
        [root setObject:shared forKey:@"s1"];
        [root setObject:shared forKey:@"s2"];

        NSData *arch = [NSKeyedArchiver archivedDataWithRootObject:root];
        int magic_ok = 0;
        if (arch && [arch length] > 8) {
            const unsigned char *b = (const unsigned char *)[arch bytes];
            magic_ok = (b != nil && b[0] == 'b' && b[1] == 'p' &&
                        b[2] == 'l' && b[3] == 'i' && b[4] == 's' &&
                        b[5] == 't' && b[6] == '0' && b[7] == '0');
        }

        NSKeyedUnarchiver *u = [[NSKeyedUnarchiver alloc]
            initForReadingWithData:arch];
        int count_ok = (u != nil && [u containsValueForKey:@"root"] == 1);
        id back = (u != nil) ? [u decodeObjectForKey:@"root"] : nil;
        int v_str = 0, v_int = 0, v_neg = 0, v_flag = 0, v_dbl = 0;
        int v_data = 0, v_null = 0, v_arr = 0, v_dict = 0, v_rect = 0;
        int v_ix = 0, v_model = 0, v_link = 0;
        int values_ok = 0;
        if (back != nil && [back isKindOfClass:[NSDictionary class]]) {
            NSDictionary *rd = (NSDictionary *)back;
            NSString *str = (NSString *)[rd objectForKey:@"str"];
            NSNumber *iv = (NSNumber *)[rd objectForKey:@"int"];
            NSNumber *nv = (NSNumber *)[rd objectForKey:@"neg"];
            NSNumber *fv = (NSNumber *)[rd objectForKey:@"flag"];
            NSNumber *dv = (NSNumber *)[rd objectForKey:@"dbl"];
            NSData *dat = (NSData *)[rd objectForKey:@"data"];
            id nul = [rd objectForKey:@"null"];
            NSArray *ra = (NSArray *)[rd objectForKey:@"arr"];
            NSDictionary *nd = (NSDictionary *)[rd objectForKey:@"dict"];
            NSValue *rval = (NSValue *)[rd objectForKey:@"rect"];
            NSIndexSet *rix = (NSIndexSet *)[rd objectForKey:@"ix"];
            id m1 = [rd objectForKey:@"model"];
            id s1 = [rd objectForKey:@"s1"];
            id s2 = [rd objectForKey:@"s2"];
            double rv2[4] = { 0, 0, 0, 0 };
            if (rval) [rval getValue:rv2];
            v_str = (str != nil && [str isEqualToString:@"MacBridge"]);
            v_int = (iv != nil && [iv longLongValue] == 42);
            v_neg = (nv != nil && [nv longLongValue] == -7);
            v_flag = (fv != nil && [fv boolValue] == 1);
            v_dbl = (dv != nil && [dv doubleValue] == 2.5);
            v_data = bytes_eq(dat, "abc", 3);
            v_null = (nul != nil && [nul isEqual:[NSNull null]]);
            v_arr = (ra != nil && [ra count] == 3);
            v_dict = (nd != nil && [[(NSString *)[nd objectForKey:@"k"]
                description] isEqualToString:@"v"]);
            v_rect = (rval != nil && rv2[0] == 1.0 && rv2[1] == 2.0 &&
                      rv2[2] == 30.0 && rv2[3] == 40.0);
            v_ix = (rix != nil && [rix count] == 3 &&
                    [rix containsIndex:2] == 1 &&
                    [rix containsIndex:4] == 1 &&
                    [rix containsIndex:5] == 0);
            v_model = (m1 != nil &&
                       [m1 isKindOfClass:[HTKeyedModel class]] &&
                       g_model_num == 77 && g_model_name_ok == 1);
            v_link = (s1 != nil && s1 == s2);
            values_ok = (v_str && v_int && v_neg && v_flag && v_dbl &&
                         v_data && v_null && v_arr && v_dict && v_rect &&
                         v_ix && v_model && v_link);
        }
        if (u) [u finishDecoding];

        NSData *buf = [NSData dataWithBytes:"" length:0];
        NSKeyedArchiver *aw = [[NSKeyedArchiver alloc]
            initForWritingWithMutableData:buf];
        [aw encodeObject:@"mutable" forKey:@"root"];
        [aw finishEncoding];
        NSData *arch2 = [aw encodedData];
        id back2 = [NSKeyedUnarchiver unarchiveObjectWithData:arch2];
        int mutable_ok = (back2 != nil &&
                          [(NSString *)back2 isEqualToString:@"mutable"]);

        unsigned char badb[4] = { 'n', 'o', 'p', 'e' };
        NSData *bad = [NSData dataWithBytes:badb length:4];
        id badback = [NSKeyedUnarchiver unarchiveObjectWithData:bad];
        int bad_ok = (badback == nil);

        NSError *serr = nil;
        id sec = [NSKeyedUnarchiver unarchivedObjectOfClass:[NSDictionary class]
                                                   fromData:arch
                                                      error:&serr];
        int sec_ok = (sec != nil && serr == nil);
        NSError *werr = nil;
        id wrong = [NSKeyedUnarchiver unarchivedObjectOfClass:[NSArray class]
                                                     fromData:arch
                                                        error:&werr];
        int wrong_ok = (wrong == nil && werr != nil);

        id plain = [[NSObject alloc] init];
        NSData *failarch = [NSKeyedArchiver archivedDataWithRootObject:plain];
        int fail_ok = (failarch == nil);
        mb_puts("z1\n");

        if (magic_ok && count_ok && values_ok && mutable_ok && bad_ok &&
            sec_ok && wrong_ok && fail_ok) {
            mb_puts("z2\n");
            mb_pass("agent-h-keyed-archive");
        } else {
            mb_puts("z3\n");
            mb_puts("dbg keyed-archive magic=");
            mb_puts((char[]){ '0' + (int)(magic_ok != 0), 0 });
            mb_puts(" count=");
            mb_puts((char[]){ '0' + (int)(count_ok != 0), 0 });
            mb_puts(" values=");
            mb_puts((char[]){ '0' + (int)(values_ok != 0), 0 });
            mb_puts(" vbits=");
            mb_puts((char[]){ '0' + (v_str != 0), '0' + (v_int != 0),
                              '0' + (v_neg != 0), '0' + (v_flag != 0),
                              '0' + (v_dbl != 0), '0' + (v_data != 0),
                              '0' + (v_null != 0), '0' + (v_arr != 0),
                              '0' + (v_dict != 0), '0' + (v_rect != 0),
                              '0' + (v_ix != 0), '0' + (v_model != 0),
                              '0' + (v_link != 0), '\n', 0 });
            mb_puts(" mutable=");
            mb_puts((char[]){ '0' + (int)(mutable_ok != 0), 0 });
            mb_puts(" bad=");
            mb_puts((char[]){ '0' + (int)(bad_ok != 0), 0 });
            mb_puts(" sec=");
            mb_puts((char[]){ '0' + (int)(sec_ok != 0), 0 });
            mb_puts(" wrong=");
            mb_puts((char[]){ '0' + (int)(wrong_ok != 0), 0 });
            mb_puts(" fail=");
            mb_puts((char[]){ '0' + (int)(fail_ok != 0), '\n', 0 });
            mb_fail("agent-h-keyed-archive", 1);
        }
    }
    return 0;
}
