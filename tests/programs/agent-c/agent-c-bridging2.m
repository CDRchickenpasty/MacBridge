#import "objc_test.h"
#include "../arm64_test.h"

/* NSURL / NSDate declarations live here (not in objc_test.h) so agent H's
 * foundation_io_test.h, which includes objc_test.h and declares its own
 * NSURL/NSDate, does not see duplicate interfaces. */
@interface NSURL : NSObject
+ (instancetype)fileURLWithPath:(NSString *)path;
- (NSString *)path;
@end

@interface NSDate : NSObject
+ (instancetype)dateWithTimeIntervalSince1970:(double)secs;
- (double)timeIntervalSince1970;
@end

/* Wave 4 bridging gaps (DC4.5): CFBoolean/CFURL/CFDate/CFNumber/
 * CFDictionary bridges plus the NS-object CF type-ID map.  Uses only D's
 * public mb_cf.h API:
 *   - boolean NSNumber <-> CFBoolean (kCFBooleanTrue/False immortal),
 *   - integer/double NSNumber <-> CFNumber (integer CFNumbers convert to
 *     numberWithLongLong:, floats to numberWithDouble:),
 *   - file NSURL <-> CFURL (CFURLCreateWithFileSystemPath / CFURLCopyPath),
 *   - NSDate <-> CFDate (978307200 s epoch offset),
 *   - CFDictionary -> NSDictionary by cache identity, and a foreign
 *     CFDictionary via mb_objc_bridge_cf_dictionary_to_ns with a caller
 *     key list (the public CF API has no key enumeration; calling
 *     mb_objc_bridge_cf_to_ns without a key list yields NULL). */

#define CF_STR_UTF8 0x08000100UL
#define CF_NUM_LL 11L
#define CF_NUM_DOUBLE 13L
/* CFNumberGetType normalises integers to SInt64 and floats to Float64 in
 * the CF subset (kCFNumberSInt64Type = 4, kCFNumberFloat64Type = 6). */
#define CF_TYPE_INT 4L
#define CF_TYPE_FLOAT64 6L
#define CF_DATE_OFFSET 978307200.0

int main(void) {
    int ok = 1, fail = 0;
#define FAIL(n) do { ok = 0; if (!fail) fail = (n); } while (0)
    @autoreleasepool {
        /* CF type IDs are non-zero */
        CFTypeID tidBool = CFBooleanGetTypeID();
        CFTypeID tidUrl = CFURLGetTypeID();
        CFTypeID tidDate = CFDateGetTypeID();
        CFTypeID tidDict = CFDictionaryGetTypeID();
        CFTypeID tidNum = CFNumberGetTypeID();
        if (!tidBool || !tidUrl || !tidDate || !tidDict || !tidNum) FAIL(1);
        if (tidBool == tidUrl || tidUrl == tidDate || tidDate == tidDict)
            FAIL(2);

        /* boolean NSNumber -> CFBoolean (immortal singletons) and back */
        NSNumber *bt = [NSNumber numberWithBool:YES];
        NSNumber *bf = [NSNumber numberWithBool:NO];
        if (!bt || !bf) FAIL(3);
        else {
            if (mb_objc_bridge_get_type_id((__bridge void *)bt) != tidBool)
                FAIL(4);
            if (mb_objc_bridge_get_type_id((__bridge void *)bf) != tidBool)
                FAIL(5);
            const void *cft = mb_objc_bridge_ns_to_cf((__bridge void *)bt);
            const void *cff = mb_objc_bridge_ns_to_cf((__bridge void *)bf);
            if (!cft || !cff) FAIL(6);
            else {
                if (CFGetTypeID(cft) != tidBool) FAIL(7);
                if (CFGetTypeID(cff) != tidBool) FAIL(8);
                if (CFBooleanGetValue(cft) != 1) FAIL(9);
                if (CFBooleanGetValue(cff) != 0) FAIL(10);
                if (cft != mb_objc_bridge_cf_boolean(1)) FAIL(11);
                if (cff != mb_objc_bridge_cf_boolean(0)) FAIL(12);
                if (mb_objc_bridge_cf_to_ns(cft) != (__bridge void *)bt)
                    FAIL(13);
                NSNumber *bt2 = [NSNumber numberWithBool:YES];
                const void *cft2 = mb_objc_bridge_ns_to_cf((__bridge void *)bt2);
                if (!cft2 || cft2 != cft) FAIL(83);
                /* a CFBoolean created first wraps once and caches */
                const void *cfFalse = mb_objc_bridge_cf_boolean(0);
                void *w1 = mb_objc_bridge_cf_to_ns(cfFalse);
                void *w2 = mb_objc_bridge_cf_to_ns(cfFalse);
                if (!w1) FAIL(14);
                else {
                    if (w1 != w2) FAIL(15);
                    NSNumber *nb = (__bridge NSNumber *)w1;
                    if ([nb boolValue] != 0) FAIL(16);
                    if (mb_objc_bridge_get_type_id(w1) != tidBool) FAIL(17);
                    if (mb_objc_bridge_ns_to_cf(w1) != cfFalse)
                        FAIL(18);
                }
            }
        }

        /* integer/double NSNumber <-> CFNumber */
        NSNumber *ni = [NSNumber numberWithInt:42];
        NSNumber *nd = [NSNumber numberWithDouble:3.5];
        if (!ni || !nd) FAIL(19);
        else {
            if (mb_objc_bridge_get_type_id((__bridge void *)ni) != tidNum)
                FAIL(20);
            if (mb_objc_bridge_get_type_id((__bridge void *)nd) != tidNum)
                FAIL(21);
            const void *cfi = mb_objc_bridge_ns_to_cf((__bridge void *)ni);
            const void *cfd = mb_objc_bridge_ns_to_cf((__bridge void *)nd);
            if (!cfi || !cfd) FAIL(22);
            else {
                if (CFGetTypeID(cfi) != tidNum) FAIL(23);
                if (CFNumberGetType(cfi) != CF_TYPE_INT) FAIL(24);
                long long ll = 0;
                if (!CFNumberGetValue(cfi, CF_NUM_LL, &ll) || ll != 42)
                    FAIL(25);
                if (CFNumberGetType(cfd) != CF_TYPE_FLOAT64) FAIL(26);
                double dv = 0.0;
                if (!CFNumberGetValue(cfd, CF_NUM_DOUBLE, &dv) || dv != 3.5)
                    FAIL(27);
                if (mb_objc_bridge_cf_to_ns(cfi) != (__bridge void *)ni)
                    FAIL(28);
                if (mb_objc_bridge_cf_to_ns(cfd) != (__bridge void *)nd)
                    FAIL(29);
            }
        }
        long long iv = -77;
        const void *cfInt = CFNumberCreate(0, CF_NUM_LL, &iv);
        double fv = 2.25;
        const void *cfDbl = CFNumberCreate(0, CF_NUM_DOUBLE, &fv);
        if (!cfInt || !cfDbl) FAIL(30);
        else {
            NSNumber *wi = (__bridge NSNumber *)mb_objc_bridge_cf_to_ns(cfInt);
            NSNumber *wd = (__bridge NSNumber *)mb_objc_bridge_cf_to_ns(cfDbl);
            if (!wi || !wd) FAIL(31);
            else {
                if ([wi longLongValue] != -77) FAIL(32);
                if ([wd doubleValue] != 2.25) FAIL(33);
                if (mb_objc_bridge_get_type_id((__bridge void *)wi) != tidNum)
                    FAIL(34);
                if (mb_objc_bridge_get_type_id((__bridge void *)wd) != tidNum)
                    FAIL(35);
                if (mb_objc_bridge_ns_to_cf((__bridge void *)wi) != cfInt)
                    FAIL(36);
                if (mb_objc_bridge_ns_to_cf((__bridge void *)wd) != cfDbl)
                    FAIL(37);
            }
        }

        /* NSURL <-> CFURL for file URLs */
        NSURL *url = [NSURL fileURLWithPath:@"/tmp/mbtest"];
        if (!url) FAIL(38);
        else {
            if (mb_objc_bridge_get_type_id((__bridge void *)url) != tidUrl)
                FAIL(39);
            const void *cfu = mb_objc_bridge_ns_to_cf((__bridge void *)url);
            if (!cfu) FAIL(40);
            else {
                if (CFGetTypeID(cfu) != tidUrl) FAIL(41);
                const void *cfPath = CFURLCopyPath(cfu);
                if (!cfPath) FAIL(42);
                else {
                    char buf[64];
                    if (!CFStringGetCString(cfPath, buf, 64, CF_STR_UTF8))
                        FAIL(43);
                    else if (strcmp(buf, "/tmp/mbtest") != 0) FAIL(44);
                    CFRelease(cfPath);
                }
                if (mb_objc_bridge_cf_to_ns(cfu) != (__bridge void *)url)
                    FAIL(45);
            }
        }
        const void *cfStrPath = CFStringCreateWithCString(0, "/tmp/mbtest2",
                                                          CF_STR_UTF8);
        const void *cfu2 = cfStrPath
            ? CFURLCreateWithFileSystemPath(0, cfStrPath, 0, 0) : 0;
        if (cfStrPath) CFRelease(cfStrPath);
        if (!cfu2) FAIL(46);
        else {
            void *nsu2 = mb_objc_bridge_cf_to_ns(cfu2);
            if (!nsu2) FAIL(47);
            else {
                NSURL *u2 = (__bridge NSURL *)nsu2;
                if (![[u2 path] isEqualToString:@"/tmp/mbtest2"]) FAIL(48);
                if (mb_objc_bridge_get_type_id(nsu2) != tidUrl) FAIL(49);
                if (mb_objc_bridge_cf_to_ns(cfu2) != nsu2) FAIL(50);
                if (!mb_objc_bridge_is_cf(cfu2)) FAIL(51);
            }
        }

        /* NSDate <-> CFDate (978307200 s epoch offset) */
        NSDate *date = [NSDate dateWithTimeIntervalSince1970:1700000000.0];
        if (!date) FAIL(52);
        else {
            if (mb_objc_bridge_get_type_id((__bridge void *)date) != tidDate)
                FAIL(53);
            const void *cfd = mb_objc_bridge_ns_to_cf((__bridge void *)date);
            if (!cfd) FAIL(54);
            else {
                if (CFGetTypeID(cfd) != tidDate) FAIL(55);
                double at = 0.0;
                unsigned long atbits = 0;
                if (!mb_objc_bridge_cf_date_bits(cfd, &atbits)) FAIL(56);
                memcpy(&at, &atbits, sizeof(at));
                if (at != 1700000000.0 - CF_DATE_OFFSET) FAIL(56);
                if (mb_objc_bridge_cf_to_ns(cfd) != (__bridge void *)date)
                    FAIL(57);
            }
        }
        double in_at = 12345.5;
        unsigned long in_bits = 0;
        memcpy(&in_bits, &in_at, sizeof(in_bits));
        const void *cfDate2 = mb_objc_bridge_cf_date_create_bits(in_bits);
        if (!cfDate2) FAIL(58);
        else {
            void *nsd2 = mb_objc_bridge_cf_to_ns(cfDate2);
            if (!nsd2) FAIL(59);
            else {
                NSDate *d2 = (__bridge NSDate *)nsd2;
                if ([d2 timeIntervalSince1970] != 12345.5 + CF_DATE_OFFSET)
                    FAIL(60);
                if (mb_objc_bridge_get_type_id(nsd2) != tidDate) FAIL(61);
                if (mb_objc_bridge_ns_to_cf(nsd2) != cfDate2) FAIL(62);
            }
        }

        /* NSDictionary -> CFDictionary and back by identity */
        NSMutableDictionary *md = [NSMutableDictionary dictionary];
        [md setObject:@"val" forKey:@"key"];
        if (!md) FAIL(63);
        else {
            if (mb_objc_bridge_get_type_id((__bridge void *)md) != tidDict)
                FAIL(64);
            const void *cfmd = mb_objc_bridge_ns_to_cf((__bridge void *)md);
            if (!cfmd) FAIL(65);
            else {
                if (CFGetTypeID(cfmd) != tidDict) FAIL(66);
                if (CFDictionaryGetCount(cfmd) != 1) FAIL(67);
                if (mb_objc_bridge_cf_to_ns(cfmd) != (__bridge void *)md)
                    FAIL(68);
            }
        }

        /* foreign CFDictionary: needs a key list */
        const void *k1 = CFStringCreateWithCString(0, "a", CF_STR_UTF8);
        const void *k2 = CFStringCreateWithCString(0, "b", CF_STR_UTF8);
        const void *v2 = CFStringCreateWithCString(0, "x", CF_STR_UTF8);
        long long one = 1;
        const void *v1 = CFNumberCreate(0, CF_NUM_LL, &one);
        if (!k1 || !k2 || !v2 || !v1) FAIL(69);
        else {
            const void *keys[2] = { k1, k2 };
            const void *vals[2] = { v1, v2 };
            const void *fd = CFDictionaryCreate(0, keys, vals, 2, 0, 0);
            if (!fd) FAIL(70);
            else {
                if (mb_objc_bridge_get_type_id(fd) != tidDict) FAIL(71);
                if (mb_objc_bridge_is_cf(fd) != 1) FAIL(72);
                /* no key enumeration: without a key list the bridge
                 * conversion returns NULL (documented) */
                if (mb_objc_bridge_cf_to_ns(fd) != 0) FAIL(73);
                void *nsfd = mb_objc_bridge_cf_dictionary_to_ns(fd, keys, 2);
                if (!nsfd) FAIL(74);
                else {
                    NSDictionary *nfd = (__bridge NSDictionary *)nsfd;
                    if ([nfd count] != 2) FAIL(75);
                    NSNumber *na = [nfd objectForKey:@"a"];
                    NSString *sb = [nfd objectForKey:@"b"];
                    if (!na || [na intValue] != 1) FAIL(76);
                    if (!sb || ![sb isEqualToString:@"x"]) FAIL(77);
                    if (mb_objc_bridge_cf_dictionary_to_ns(fd, keys, 2) != nsfd)
                        FAIL(78);
                    if (mb_objc_bridge_cf_to_ns(fd) != nsfd) FAIL(79);
                    if (mb_objc_bridge_get_type_id(nsfd) != tidDict) FAIL(80);
                }
            }
        }

        /* documented gap: CFGetTypeID directly on an NS object is 0 (the
         * NS object has no CF header); the bridge mapping is used instead */
        if (CFGetTypeID((__bridge void *)bt) != 0) FAIL(81);
        if (mb_objc_bridge_is_cf((__bridge void *)bt) != 0) FAIL(82);
    }
    [NSObject class];
    if (ok)
        mb_puts("OK objc-bridging2\n");
    else
        mb_fail("objc-bridging2", fail ? fail : 99);
    return 0;
}
