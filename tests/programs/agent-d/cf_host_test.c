/*
 * cf_host_test.c — host-side validation of the D CoreFoundation subset.
 *
 * Not shipped to guests. Exercises CFString, CFArray, CFDictionary,
 * CFNumber/Boolean/Data/URL/Date, the bplist00 parser (valid and malformed),
 * CFRunLoop stop/run and CFBundle over TestApp.app's binary Info.plist.
 * Usage: cf-host-test <TestApp.app>   (exit 0 on success)
 */
#include "../../../src/mb_cf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
        failures++; \
    } \
} while (0)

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

int main(int argc, char **argv) {
    /* ---- CFString */
    CFStringRef s = CFStringCreateWithCString(NULL, "Hello", kCFStringEncodingUTF8);
    CHECK(s != NULL, "CFStringCreateWithCString");
    CHECK(s && CFStringGetLength(s) == 5, "CFStringGetLength");
    char buf[16] = {0};
    CHECK(s && CFStringGetCString(s, buf, (CFIndex)sizeof(buf), kCFStringEncodingUTF8),
          "CFStringGetCString");
    CHECK(strcmp(buf, "Hello") == 0, "CFStringGetCString content");
    CHECK(s && CFStringGetCStringPtr(s, kCFStringEncodingUTF8) != NULL,
          "CFStringGetCStringPtr");
    CFStringRef sc = s ? CFStringCreateCopy(NULL, s) : NULL;
    CHECK(s && sc && CFStringCompare(s, sc, 0) == kCFCompareEqualTo,
          "CFStringCompare equal");
    CHECK(s && sc && CFStringCompare(s, sc, kCFCompareCaseInsensitive) ==
          kCFCompareEqualTo, "CFStringCompare case-insensitive");
    CFStringRef upper = CFStringCreateWithCString(NULL, "HELLO", kCFStringEncodingASCII);
    CHECK(s && upper && CFStringCompare(s, upper, kCFCompareCaseInsensitive) ==
          kCFCompareEqualTo, "CFStringCompare ASCII case-insensitive");
    CFStringRef fmt = CFStringCreateWithCString(NULL, "n=%d", kCFStringEncodingUTF8);
    CFStringRef formatted = fmt ? CFStringCreateWithFormat(NULL, fmt, 7) : NULL;
    CHECK(formatted != NULL, "CFStringCreateWithFormat");
    if (formatted) {
        char fbuf[16] = {0};
        CHECK(CFStringGetCString(formatted, fbuf, (CFIndex)sizeof(fbuf),
                                 kCFStringEncodingUTF8) && strcmp(fbuf, "n=7") == 0,
              "CFStringCreateWithFormat content");
        CFRelease(formatted);
    }
    if (fmt) CFRelease(fmt);
    if (upper) CFRelease(upper);
    char utf16[32];
    CHECK(s && CFStringGetCString(s, utf16, (CFIndex)sizeof(utf16),
                                  kCFStringEncodingUTF16BE),
          "CFStringGetCString UTF16BE");
    CFStringRef utf16s = s ? CFStringCreateCopy(NULL, s) : NULL;
    CHECK(utf16s != NULL, "CFString UTF-16 copy");
    if (utf16s) CFRelease(utf16s);
    CFStringRef bad_utf8 = CFStringCreateWithBytes(
        NULL, (const UInt8 *)"\xff\xfe", 2, kCFStringEncodingUTF8, 0);
    CHECK(bad_utf8 == NULL, "invalid UTF-8 rejected");
    if (bad_utf8) CFRelease(bad_utf8);
    CHECK(s && CFGetTypeID(s) == CFStringGetTypeID(), "CFStringGetTypeID");

    /* ---- CFArray */
    const void *vals[2];
    vals[0] = s;
    vals[1] = sc;
    CFArrayRef arr = CFArrayCreate(NULL, vals, 2, &kCFTypeArrayCallBacks);
    CHECK(arr != NULL, "CFArrayCreate");
    CHECK(arr && CFArrayGetCount(arr) == 2, "CFArrayGetCount");
    CHECK(arr && CFArrayGetValueAtIndex(arr, 0) == s, "CFArray value 0");
    CHECK(arr && CFArrayGetValueAtIndex(arr, 2) == NULL, "CFArray OOB");
    CFArrayRef arr2 = arr ? CFArrayCreateCopy(NULL, arr) : NULL;
    CHECK(arr2 != NULL && CFArrayGetCount(arr2) == 2, "CFArrayCreateCopy");
    if (arr2) CFRelease(arr2);

    /* ---- CFDictionary */
    CFStringRef k1 = CFStringCreateWithCString(NULL, "k", kCFStringEncodingUTF8);
    CFStringRef k2 = CFStringCreateWithCString(NULL, "n", kCFStringEncodingUTF8);
    CFStringRef v1 = CFStringCreateWithCString(NULL, "v", kCFStringEncodingUTF8);
    int64_t nv = 42;
    CFNumberRef v2 = CFNumberCreate(NULL, kCFNumberSInt64Type, &nv);
    const void *keys[2];
    const void *values[2];
    keys[0] = k1; keys[1] = k2;
    values[0] = v1; values[1] = v2;
    CFDictionaryRef dict = (k1 && k2 && v1 && v2)
        ? CFDictionaryCreate(NULL, keys, values, 2,
                             &kCFTypeDictionaryKeyCallBacks,
                             &kCFTypeDictionaryValueCallBacks) : NULL;
    CHECK(dict != NULL, "CFDictionaryCreate");
    CHECK(dict && CFDictionaryGetCount(dict) == 2, "CFDictionaryGetCount");
    CHECK(dict && CFDictionaryContainsKey(dict, k1), "CFDictionaryContainsKey");
    CFStringRef got = dict ? (CFStringRef)CFDictionaryGetValue(dict, k1) : NULL;
    CHECK(got && CFStringCompare(got, v1, 0) == kCFCompareEqualTo,
          "CFDictionary string value");
    CFNumberRef gotn = dict ? (CFNumberRef)CFDictionaryGetValue(dict, k2) : NULL;
    int64_t outn = 0;
    CHECK(gotn && CFNumberGetValue(gotn, kCFNumberSInt64Type, &outn) && outn == 42,
          "CFDictionary number value");
    CHECK(dict && CFDictionaryGetValue(dict, s) == NULL, "CFDictionary miss");
    if (dict) {
        CFDictionaryRef dict2 = CFDictionaryCreateCopy(NULL, dict);
        CHECK(dict2 != NULL && CFDictionaryGetCount(dict2) == 2,
              "CFDictionaryCreateCopy");
        if (dict2) CFRelease(dict2);
    }

    /* ---- bplist00 parser */
    CFTypeRef root = CFBinaryPListCreate(NULL, g_plist, sizeof(g_plist));
    CHECK(root != NULL, "CFBinaryPListCreate");
    CHECK(root && CFGetTypeID(root) == CFDictionaryGetTypeID(),
          "bplist root is dictionary");
    if (root) {
        CFStringRef bk = CFStringCreateWithCString(NULL, "k", kCFStringEncodingUTF8);
        CFStringRef bv = bk ? (CFStringRef)CFDictionaryGetValue((CFDictionaryRef)root, bk)
                            : NULL;
        CHECK(bv && CFStringCompare(bv, v1, 0) == kCFCompareEqualTo,
              "bplist dictionary value");
        if (bk) CFRelease(bk);
    }
    const uint8_t badplist[8] = {'b','p','l','i','s','t','0','0'};
    CHECK(CFBinaryPListCreate(NULL, badplist, sizeof(badplist)) == NULL,
          "truncated bplist rejected");
    CHECK(mb_cf_last_error()[0] != '\0', "bplist error message set");
    CHECK(CFBinaryPListCreate(NULL, (const uint8_t *)"bplist15", 8) == NULL,
          "bplist15 rejected");

    /* ---- CFData / CFNumber / CFBoolean / CFDate / CFURL */
    const unsigned char bytes[3] = {1, 2, 3};
    CFDataRef d = CFDataCreate(NULL, bytes, 3);
    CHECK(d && CFDataGetLength(d) == 3 && CFDataGetBytePtr(d)[1] == 2,
          "CFData");
    CFDataRef d2 = d ? CFDataCreateCopy(NULL, d) : NULL;
    CHECK(d2 && CFDataGetLength(d2) == 3, "CFDataCreateCopy");
    if (d2) CFRelease(d2);
    if (d) CFRelease(d);
    CHECK(CFBooleanGetValue(kCFBooleanTrue) == 1, "CFBoolean true");
    CHECK(CFBooleanGetValue(kCFBooleanFalse) == 0, "CFBoolean false");
    CFDateRef date = CFDateCreate(NULL, 1234.5);
    CHECK(date && CFDateGetAbsoluteTime(date) == 1234.5, "CFDate");
    if (date) CFRelease(date);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        NULL, (const UInt8 *)"/tmp/macbridge-test", 19, 0);
    CHECK(url != NULL, "CFURLCreateFromFileSystemRepresentation");
    if (url) {
        UInt8 pbuf[64];
        CHECK(CFURLGetFileSystemRepresentation(url, 1, pbuf, (CFIndex)sizeof(pbuf)),
              "CFURLGetFileSystemRepresentation");
        CHECK(strcmp((const char *)pbuf, "/tmp/macbridge-test") == 0,
              "CFURL path content");
        CFStringRef ps = CFURLCopyPath(url);
        CHECK(ps != NULL, "CFURLCopyPath");
        if (ps) CFRelease(ps);
        CFRelease(url);
    }

    /* ---- CFRunLoop: single-threaded stop before run returns */
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    CHECK(rl != NULL, "CFRunLoopGetCurrent");
    CHECK(!CFRunLoopIsWaiting(rl), "CFRunLoopIsWaiting false");
    CFRunLoopStop(rl);
    CFRunLoopRun();

    /* ---- CFBundle over the generated binary Info.plist */
    if (argc > 1) {
        CFURLRef appurl = CFURLCreateFromFileSystemRepresentation(
            NULL, (const UInt8 *)argv[1], (CFIndex)strlen(argv[1]), 1);
        CHECK(appurl != NULL, "bundle URL");
        CFBundleRef bundle = appurl ? CFBundleCreate(NULL, appurl) : NULL;
        CHECK(bundle != NULL, "CFBundleCreate (binary Info.plist)");
        if (bundle) {
            CFStringRef exe = CFBundleGetExecutableName(bundle);
            CHECK(exe != NULL, "CFBundleGetExecutableName");
            char name[64] = {0};
            CHECK(exe && CFStringGetCString(exe, name, (CFIndex)sizeof(name),
                                            kCFStringEncodingUTF8) &&
                  strcmp(name, "TestApp") == 0,
                  "CFBundleExecutable == TestApp");
            CFStringRef ident = CFBundleGetIdentifier(bundle);
            char idbuf[64] = {0};
            CHECK(ident && CFStringGetCString(ident, idbuf, (CFIndex)sizeof(idbuf),
                                              kCFStringEncodingUTF8) &&
                  strcmp(idbuf, "dev.macbridge.testapp") == 0,
                  "CFBundleIdentifier");
            CFRelease(bundle);
        }
        if (appurl) CFRelease(appurl);
    } else {
        CHECK(0, "no TestApp.app path argument");
    }

    /* ---- releases */
    if (root) CFRelease(root);
    if (dict) CFRelease(dict);
    if (v2) CFRelease(v2);
    if (v1) CFRelease(v1);
    if (k2) CFRelease(k2);
    if (k1) CFRelease(k1);
    if (arr) CFRelease(arr);
    if (sc) CFRelease(sc);
    if (s) CFRelease(s);

    if (failures) {
        fprintf(stderr, "cf-host-test: %d failure(s)\n", failures);
        return 1;
    }
    printf("OK cf-host-test\n");
    return 0;
}
