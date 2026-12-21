#import "Foundation.h"
#include "../arm64_test.h"

int main(void) {
    @autoreleasepool {
        NSString *fmt = [NSString stringWithFormat:@"%s:%d:%@", "n", 42, @"x"];
        const char *s = [fmt UTF8String];
        int f_ok = s && s[0] == 'n' && s[1] == ':' && s[2] == '4' &&
                   s[3] == '2' && s[4] == ':' && s[5] == 'x' && s[6] == 0;
        NSArray *arr = [NSArray array];
        int a_ok = arr != nil && [arr count] == 0;
        NSNumber *num = [NSNumber numberWithInt:7];
        int n_ok = num != nil && [num intValue] == 7;
        NSMutableArray *ma = [NSMutableArray array];
        [ma addObject:fmt];
        int m_ok = [ma count] == 1 && [ma objectAtIndex:0] == fmt;
        NSMutableDictionary *md = [NSMutableDictionary dictionary];
        [md setObject:num forKey:@"k"];
        int d_ok = [md objectForKey:@"k"] == num;
        NSString *u = [NSString stringWithUTF8String:"abc"];
        int u_ok = [u length] == 3 && [u isEqualToString:@"abc"];
        if (f_ok && a_ok && n_ok && m_ok && d_ok && u_ok)
            mb_puts("OK agent-d-foundation-dispatch\n");
        else {
            mb_puts("agent-d-foundation-dispatch failure f=");
            mb_puts((char[]){ '0' + (f_ok != 0), 0 });
            mb_puts(" a=");
            mb_puts((char[]){ '0' + (a_ok != 0), 0 });
            mb_puts(" n=");
            mb_puts((char[]){ '0' + (n_ok != 0), 0 });
            mb_puts(" m=");
            mb_puts((char[]){ '0' + (m_ok != 0), 0 });
            mb_puts(" d=");
            mb_puts((char[]){ '0' + (d_ok != 0), 0 });
            mb_puts(" u=");
            mb_puts((char[]){ '0' + (u_ok != 0), '\n', 0 });
            mb_fail("agent-d-foundation-dispatch", 1);
        }
    }
    return 0;
}
