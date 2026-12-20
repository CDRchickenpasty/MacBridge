/*
 * cf_core.c — compiled ARM64 guest test for the CoreFoundation subset.
 *
 * Runs in the ARM64 engine; every CoreFoundation call is a host shim resolved
 * through the CF shim table. Exercises strings, arrays, dictionaries, numbers,
 * the bplist00 parser (embedded object table) and the run loop. Prints
 * "OK cf_core" on success; mb_fail() exits with a code otherwise.
 */
#include "arm64_test.h"
#include "../../src/mb_cf.h"

/* bplist00 for {"k": "v"}: header, dict refs, two ASCII strings, offset
 * table, trailer. */
static const unsigned char g_plist[] = {
    0x62, 0x70, 0x6c, 0x69, 0x73, 0x74, 0x30, 0x30,
    0xd1, 0x01, 0x02,
    0x51, 0x6b,
    0x51, 0x76,
    0x08, 0x0b, 0x0d,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f
};

int main(void) {
    /* ---- CFString */
    CFStringRef s = CFStringCreateWithCString(NULL, "Hello", kCFStringEncodingUTF8);
    if (!s) mb_fail("cf_core", 1);
    if (CFStringGetLength(s) != 5) mb_fail("cf_core", 2);
    char buf[16];
    if (!CFStringGetCString(s, buf, (CFIndex)sizeof(buf), kCFStringEncodingUTF8))
        mb_fail("cf_core", 3);
    if (buf[0] != 'H' || buf[4] != 'o' || buf[5] != '\0') mb_fail("cf_core", 4);
    const char *p = CFStringGetCStringPtr(s, kCFStringEncodingUTF8);
    if (!p || p[0] != 'H' || p[4] != 'o') mb_fail("cf_core", 5);
    CFStringRef sc = CFStringCreateCopy(NULL, s);
    if (!sc || CFStringCompare(s, sc, 0) != kCFCompareEqualTo)
        mb_fail("cf_core", 6);
    if (CFStringCompare(s, sc, kCFCompareCaseInsensitive) != kCFCompareEqualTo)
        mb_fail("cf_core", 7);

    /* ---- CFArray with kCFType callbacks (data symbol through the shim) */
    const void *vals[2];
    vals[0] = s;
    vals[1] = sc;
    CFArrayRef arr = CFArrayCreate(NULL, vals, 2, &kCFTypeArrayCallBacks);
    if (!arr) mb_fail("cf_core", 8);
    if (CFArrayGetCount(arr) != 2) mb_fail("cf_core", 9);
    if (CFArrayGetValueAtIndex(arr, 0) != s) mb_fail("cf_core", 10);
    if (CFArrayGetValueAtIndex(arr, 2) != NULL) mb_fail("cf_core", 11);

    /* ---- CFDictionary with CFString keys and string/number values */
    CFStringRef k1 = CFStringCreateWithCString(NULL, "k", kCFStringEncodingUTF8);
    CFStringRef k2 = CFStringCreateWithCString(NULL, "n", kCFStringEncodingUTF8);
    CFStringRef v1 = CFStringCreateWithCString(NULL, "v", kCFStringEncodingUTF8);
    int64_t nv = 42;
    CFNumberRef v2 = CFNumberCreate(NULL, kCFNumberSInt64Type, &nv);
    if (!k1 || !k2 || !v1 || !v2) mb_fail("cf_core", 12);
    const void *keys[2];
    const void *values[2];
    keys[0] = k1; keys[1] = k2;
    values[0] = v1; values[1] = v2;
    CFDictionaryRef dict = CFDictionaryCreate(NULL, keys, values, 2,
                                               &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    if (!dict) mb_fail("cf_core", 13);
    if (CFDictionaryGetCount(dict) != 2) mb_fail("cf_core", 14);
    if (!CFDictionaryContainsKey(dict, k1)) mb_fail("cf_core", 15);
    CFStringRef got = (CFStringRef)CFDictionaryGetValue(dict, k1);
    if (!got || CFStringCompare(got, v1, 0) != kCFCompareEqualTo)
        mb_fail("cf_core", 16);
    CFNumberRef gotn = (CFNumberRef)CFDictionaryGetValue(dict, k2);
    int64_t outn = 0;
    if (!gotn || !CFNumberGetValue(gotn, kCFNumberSInt64Type, &outn) || outn != 42)
        mb_fail("cf_core", 17);
    const void *missing = NULL;
    if (CFDictionaryGetValueIfPresent(dict, s, &missing) || missing != NULL)
        mb_fail("cf_core", 18);

    /* ---- bplist00 parser */
    CFTypeRef root = CFBinaryPListCreate(NULL, g_plist, sizeof(g_plist));
    if (!root) mb_fail("cf_core", 19);
    if (CFGetTypeID(root) != CFDictionaryGetTypeID()) mb_fail("cf_core", 20);
    CFStringRef bk = CFStringCreateWithCString(NULL, "k", kCFStringEncodingUTF8);
    if (!bk) mb_fail("cf_core", 21);
    CFStringRef bv = (CFStringRef)CFDictionaryGetValue((CFDictionaryRef)root, bk);
    if (!bv || CFStringCompare(bv, v1, 0) != kCFCompareEqualTo)
        mb_fail("cf_core", 22);

    /* ---- CFData */
    const unsigned char bytes[3] = { 1, 2, 3 };
    CFDataRef d = CFDataCreate(NULL, bytes, 3);
    if (!d || CFDataGetLength(d) != 3 || CFDataGetBytePtr(d)[1] != 2)
        mb_fail("cf_core", 23);
    CFDataRef d2 = CFDataCreateCopy(NULL, d);
    if (!d2 || CFDataGetLength(d2) != 3) mb_fail("cf_core", 24);

    /* ---- CFRunLoop: stop before run returns immediately, no thread */
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    if (!rl) mb_fail("cf_core", 25);
    if (CFRunLoopIsWaiting(rl)) mb_fail("cf_core", 26);
    CFRunLoopStop(rl);
    CFRunLoopRun();

    /* ---- releases */
    CFRelease(root);
    CFRelease(bk);
    CFRelease(d2);
    CFRelease(d);
    CFRelease(dict);
    CFRelease(v2);
    CFRelease(v1);
    CFRelease(k2);
    CFRelease(k1);
    CFRelease(arr);
    CFRelease(sc);
    CFRelease(s);
    return mb_pass("cf_core");
}
