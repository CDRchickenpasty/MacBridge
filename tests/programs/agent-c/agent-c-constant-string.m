#import "objc_test.h"
#include "../arm64_test.h"

/* Constant NSString literals and the Apple constant-string isa symbol:
 * a bare @"literal" messaged directly (length / isEqualToString: / copy /
 * UTF8String), the literal's isa is the NSConstantString class object,
 * and the runtime symbol lookup maps the Apple clang -fconstant-cfstrings
 * isa data symbol ___CFConstantStringClassReference (Mach-O spelling,
 * three leading underscores; C name __CFConstantStringClassReference) to
 * the same NSConstantString class object as _OBJC_CLASS_$_NSConstantString.
 * Also checks an unknown symbol still resolves to NULL. */

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        NSString *lit = @"literal";
        if (!lit) FAIL(1);
        if ([lit length] != 7) FAIL(2);
        if (![lit isEqualToString:@"literal"]) FAIL(3);
        if ([@"literal" length] != 7) FAIL(4);
        if (![@"other" isEqualToString:@"other"]) FAIL(5);
        if ([[lit copy] length] != 7) FAIL(6);
        if ([lit UTF8String] == 0) FAIL(7);
        if ([[@"a" stringByAppendingString:@"b"] length] != 2) FAIL(8);

        void *cls = objc_getClass("NSConstantString");
        if (!cls) FAIL(9);
        if (object_getClass(lit) != cls) FAIL(10);
        if (object_getClass(@"literal") != cls) FAIL(11);

        void *fromClass =
            mb_objc_lookup_symbol("_OBJC_CLASS_$_NSConstantString");
        void *fromCF =
            mb_objc_lookup_symbol("___CFConstantStringClassReference");
        void *fromCFc =
            mb_objc_lookup_symbol("__CFConstantStringClassReference");
        if (!fromClass) FAIL(12);
        if (fromClass != cls) FAIL(13);
        if (fromCF != fromClass) FAIL(14);
        if (fromCFc != fromClass) FAIL(15);
        if (mb_objc_lookup_symbol("___CFConstantStringClassReference_x") != 0)
            FAIL(16);

        /* Apple -fconstant-cfstrings literal layout: 32-byte
         * __CFConstantString {isa; uint32_t flags; pad; const char *str;
         * long length} whose isa is bound to the NSConstantString class
         * object (the ___CFConstantStringClassReference target). */
        static const char cf_text[] = "cfconst";
        unsigned long cfobj[4];
        cfobj[0] = (unsigned long)(void *)cls;
        cfobj[1] = 0x7C8UL;   /* flags in the low word, pad in the high */
        cfobj[2] = (unsigned long)(const void *)cf_text;
        cfobj[3] = 7UL;       /* length */
        NSString *cfs = (__bridge NSString *)(void *)cfobj;
        if ([cfs length] != 7) FAIL(17);
        if (![cfs isEqualToString:@"cfconst"]) FAIL(18);
        if (![@"cfconst" isEqualToString:cfs]) FAIL(19);
        if ([cfs UTF8String] == 0) FAIL(20);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-constant-string\n");
    else
        mb_fail("objc-constant-string", fail ? fail : 99);
    return 0;
}
