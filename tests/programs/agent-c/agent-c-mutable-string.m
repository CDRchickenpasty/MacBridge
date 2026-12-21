#import "objc_test.h"
#include "../arm64_test.h"

/* NSMutableString: string/stringWithString:/stringWithCapacity:,
 * appendString:, appendFormat: (stack varargs), setString: and copy
 * producing an immutable snapshot. */

static int str_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

int main(void) {
    int ok = 1;
    @autoreleasepool {
        NSMutableString *ms = [NSMutableString string];
        if ([ms length] != 0) ok = 0;
        [ms appendString:@"Hello"];
        [ms appendFormat:@" %@ %d %.1f", @"World", 7, 2.5];
        [ms appendString:@"!"];
        const char *u = [ms UTF8String];
        if (!u || !str_eq(u, "Hello World 7 2.5!")) ok = 0;
        if ([ms length] != 18) ok = 0;
        if (![ms isEqualToString:@"Hello World 7 2.5!"]) ok = 0;
        if (![ms isEqual:ms]) ok = 0;

        NSString *snap = [ms copy];
        if (![snap isEqualToString:@"Hello World 7 2.5!"]) ok = 0;

        [ms setString:@"abc"];
        if ([ms length] != 3 || !str_eq([ms UTF8String], "abc")) ok = 0;
        [ms appendString:@"def"];
        const char *u2 = [ms UTF8String];
        if (!u2 || !str_eq(u2, "abcdef")) ok = 0;
        if (![snap isEqualToString:@"Hello World 7 2.5!"]) ok = 0;
        const char *s2 = [snap UTF8String];
        if (!s2 || !str_eq(s2, "Hello World 7 2.5!")) ok = 0;

        NSMutableString *m2 = [NSMutableString stringWithString:@"xy"];
        [m2 appendString:@"z"];
        if ([m2 length] != 3 || !str_eq([m2 UTF8String], "xyz")) ok = 0;

        NSMutableString *m3 = [NSMutableString stringWithCapacity:64];
        [m3 appendString:@"q"];
        if (!str_eq([m3 UTF8String], "q")) ok = 0;

        NSMutableString *m4 = [NSMutableString string];
        for (int i = 0; i < 8; i++) [m4 appendString:@"ab"];
        if ([m4 length] != 16 ||
            !str_eq([m4 UTF8String], "abababababababab"))
            ok = 0;

        NSMutableString *m5 = [[NSMutableString alloc] init];
        [m5 appendString:@"ok"];
        if (!str_eq([m5 UTF8String], "ok")) ok = 0;
    }
    [NSObject class];
    long live = mb_objc_live_object_count();
    long bal = mb_objc_balance_error_count();
    if (ok && live == 0 && bal == 0)
        mb_puts("OK objc-mutable-string\n");
    else
        mb_fail("objc-mutable-string", 1);
    return 0;
}
