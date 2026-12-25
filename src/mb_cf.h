/*
 * mb_cf.h — CoreFoundation-compatible subset for MacBridge (DD2 option b).
 *
 * Contract owner: agent D (CF + AppKit + .app loader).
 * Status (T3): published interface; implementation lands in T4/T5 after owner
 * signoff on DD1-DD4. Every symbol declared here is a host-side C symbol in
 * mb-loader; guest ARM64 imports are resolved through mb_shim_lookup or the
 * libCoreFoundation-compatible shim table wired by the coordinator.
 *
 * Design rules:
 *  - Opaque handle types stay distinct pointer types (no accidental mixing).
 *  - "Create"/"Copy" return a +1 reference; CFRelease releases it.
 *  - CFAllocatorRef is accepted for source compatibility and ignored: all
 *    allocations use the host C heap (documented limitation, no silent
 *    behaviour claim beyond memory lifetime being process lifetime).
 *  - Information naming follows Apple's where it exists; mb_* extensions are
 *    additions, never replacements for an Apple symbol.
 *  - No Foundation dependency: mb_foundation.h may include mb_cf.h and build
 *    toll-free NS* wrappers over these CF objects.
 */
#ifndef MB_CF_H
#define MB_CF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- base types */

typedef const void *CFTypeRef;
typedef const struct __CFAllocator *CFAllocatorRef;
typedef const struct __CFString *CFStringRef;
typedef const struct __CFArray *CFArrayRef;
typedef const struct __CFDictionary *CFDictionaryRef;
typedef const struct __CFNumber *CFNumberRef;
typedef const struct __CFBoolean *CFBooleanRef;
typedef const struct __CFData *CFDataRef;
typedef const struct __CFURL *CFURLRef;
typedef const struct __CFBundle *CFBundleRef;
typedef const struct __CFRunLoop *CFRunLoopRef;
typedef const struct __CFRunLoopSource *CFRunLoopSourceRef;
typedef const struct __CFRunLoopTimer *CFRunLoopTimerRef;
typedef const struct __CFError *CFErrorRef;
typedef const struct __CFDate *CFDateRef;

typedef CFTypeRef CFPropertyListRef;

typedef long CFIndex;
typedef unsigned long CFTypeID;
typedef unsigned long CFHashCode;
typedef unsigned long CFOptionFlags;
typedef unsigned long CFStringEncoding;
typedef unsigned long CFArrayCallBacksVersion;
typedef unsigned char Boolean;
typedef unsigned char UInt8;
typedef uint16_t UniChar;

typedef double CFTimeInterval;
typedef double CFAbsoluteTime;
typedef CFIndex CFComparisonResult;

/* CFAllocatorRef is ignored by every implementation in this subset. */
#define kCFAllocatorDefault ((CFAllocatorRef)0)
#define kCFAllocatorNull    ((CFAllocatorRef)1)

#define kCFNotFound (-1)

/* Type IDs are non-zero opaque tags. Apple numeric values are not required;
 * callers must use CFGetTypeID() comparisons, never literal numbers. */
CFTypeID CFGetTypeID(CFTypeRef cf);
CFTypeRef CFRetain(CFTypeRef cf);
void CFRelease(CFTypeRef cf);
Boolean CFEqual(CFTypeRef cf1, CFTypeRef cf2);
CFHashCode CFHash(CFTypeRef cf);

/* ---------------------------------------------------------------- strings */

enum {
    kCFStringEncodingMacRoman    = 0,
    kCFStringEncodingUTF16       = 0x0100,
    kCFStringEncodingASCII       = 0x0600,
    kCFStringEncodingUTF8        = 0x08000100,
    kCFStringEncodingUTF16BE     = 0x10000100,
    kCFStringEncodingUTF16LE     = 0x14000100,
    kCFStringEncodingUTF32       = 0x0c000100,
    kCFStringEncodingUTF32BE     = 0x18000100,
    kCFStringEncodingUTF32LE     = 0x1c000100
};

enum {
    kCFCompareLessThan = -1,
    kCFCompareEqualTo = 0,
    kCFCompareGreaterThan = 1
};

enum {
    kCFCompareCaseInsensitive = 1,
    kCFCompareBackwards = 4,
    kCFCompareAnchored = 8,
    kCFCompareNonliteral = 16,
    kCFCompareLocalized = 32,
    kCFCompareNumerically = 64,
    kCFCompareDiacriticInsensitive = 128,
    kCFCompareWidthInsensitive = 256,
    kCFCompareForcedOrdering = 512
};

/* T4 required. Supported encodings: ASCII and UTF-8 (plus an ASCII-compatible
 * MacRoman fast path for bytes < 0x80). Unsupported encodings return NULL and
 * set mb_cf_last_error(); they are never silently re-decoded. */
CFStringRef CFStringCreateWithCString(CFAllocatorRef allocator,
                                      const char *cStr,
                                      CFStringEncoding encoding);
CFStringRef CFStringCreateWithBytes(CFAllocatorRef allocator,
                                    const UInt8 *bytes, CFIndex numBytes,
                                    CFStringEncoding encoding,
                                    Boolean isExternalRepresentation);
CFStringRef CFStringCreateCopy(CFAllocatorRef allocator, CFStringRef theString);
CFIndex CFStringGetLength(CFStringRef theString);          /* UTF-16 code units */
Boolean CFStringGetCString(CFStringRef theString, char *buffer,
                           CFIndex bufferSize, CFStringEncoding encoding);
const char *CFStringGetCStringPtr(CFStringRef theString,
                                  CFStringEncoding encoding);
CFComparisonResult CFStringCompare(CFStringRef string1, CFStringRef string2,
                                   CFOptionFlags compareOptions);
CFStringRef CFStringCreateWithFormat(CFAllocatorRef allocator,
                                     CFStringRef format, ...);
CFTypeID CFStringGetTypeID(void);

/* ---------------------------------------------------------------- arrays */

typedef const void *(*CFArrayRetainCallBack)(CFAllocatorRef allocator,
                                            const void *value);
typedef void (*CFArrayReleaseCallBack)(CFAllocatorRef allocator,
                                      const void *value);
typedef CFStringRef (*CFArrayCopyDescriptionCallBack)(const void *value);
typedef Boolean (*CFArrayEqualCallBack)(const void *value1, const void *value2);

typedef struct {
    CFIndex version;
    CFArrayRetainCallBack retain;
    CFArrayReleaseCallBack release;
    CFArrayCopyDescriptionCallBack copyDescription;
    CFArrayEqualCallBack equal;
} CFArrayCallBacks;

extern const CFArrayCallBacks kCFTypeArrayCallBacks;

CFArrayRef CFArrayCreate(CFAllocatorRef allocator, const void **values,
                         CFIndex numValues, const CFArrayCallBacks *callBacks);
CFArrayRef CFArrayCreateCopy(CFAllocatorRef allocator, CFArrayRef theArray);
CFIndex CFArrayGetCount(CFArrayRef theArray);
const void *CFArrayGetValueAtIndex(CFArrayRef theArray, CFIndex idx);
CFTypeID CFArrayGetTypeID(void);

/* ---------------------------------------------------------------- dictionaries */

typedef const void *(*CFDictionaryRetainCallBack)(CFAllocatorRef allocator,
                                                 const void *value);
typedef void (*CFDictionaryReleaseCallBack)(CFAllocatorRef allocator,
                                            const void *value);
typedef CFStringRef (*CFDictionaryCopyDescriptionCallBack)(const void *value);
typedef Boolean (*CFDictionaryEqualCallBack)(const void *value1,
                                            const void *value2);
typedef CFHashCode (*CFDictionaryHashCallBack)(const void *value);

typedef struct {
    CFIndex version;
    CFDictionaryRetainCallBack retain;
    CFDictionaryReleaseCallBack release;
    CFDictionaryCopyDescriptionCallBack copyDescription;
    CFDictionaryEqualCallBack equal;
    CFDictionaryHashCallBack hash;
} CFDictionaryKeyCallBacks;

typedef struct {
    CFIndex version;
    CFDictionaryRetainCallBack retain;
    CFDictionaryReleaseCallBack release;
    CFDictionaryCopyDescriptionCallBack copyDescription;
    CFDictionaryEqualCallBack equal;
} CFDictionaryValueCallBacks;

extern const CFDictionaryKeyCallBacks kCFTypeDictionaryKeyCallBacks;
extern const CFDictionaryValueCallBacks kCFTypeDictionaryValueCallBacks;

CFDictionaryRef CFDictionaryCreate(CFAllocatorRef allocator,
                                    const void **keys, const void **values,
                                    CFIndex numValues,
                                    const CFDictionaryKeyCallBacks *keyCallBacks,
                                    const CFDictionaryValueCallBacks *valueCallBacks);
CFDictionaryRef CFDictionaryCreateCopy(CFAllocatorRef allocator,
                                       CFDictionaryRef theDict);
CFIndex CFDictionaryGetCount(CFDictionaryRef theDict);
const void *CFDictionaryGetValue(CFDictionaryRef theDict, const void *key);
Boolean CFDictionaryGetValueIfPresent(CFDictionaryRef theDict, const void *key,
                                      const void **value);
Boolean CFDictionaryContainsKey(CFDictionaryRef theDict, const void *key);
CFTypeID CFDictionaryGetTypeID(void);

/* ---------------------------------------------------------------- numbers / booleans / dates */

typedef CFIndex CFNumberType;
enum {
    kCFNumberSInt8Type = 1,
    kCFNumberSInt16Type = 2,
    kCFNumberSInt32Type = 3,
    kCFNumberSInt64Type = 4,
    kCFNumberFloat32Type = 5,
    kCFNumberFloat64Type = 6,
    kCFNumberCharType = 7,
    kCFNumberShortType = 8,
    kCFNumberIntType = 9,
    kCFNumberLongType = 10,
    kCFNumberLongLongType = 11,
    kCFNumberFloatType = 12,
    kCFNumberDoubleType = 13,
    kCFNumberCFIndexType = 14,
    kCFNumberNSIntegerType = 15,
    kCFNumberCGFloatType = 16
};

CFNumberRef CFNumberCreate(CFAllocatorRef allocator, CFNumberType theType,
                            const void *valuePtr);
Boolean CFNumberGetValue(CFNumberRef number, CFNumberType theType,
                         void *valuePtr);
CFNumberType CFNumberGetType(CFNumberRef number);
CFTypeID CFNumberGetTypeID(void);

extern const CFBooleanRef kCFBooleanTrue;
extern const CFBooleanRef kCFBooleanFalse;
Boolean CFBooleanGetValue(CFBooleanRef boolean);
CFTypeID CFBooleanGetTypeID(void);

/* Minimal date object so the binary plist parser can represent bplist dates.
 * Not CI-exercised by the D12 test; documented in the T1 inventory. */
CFDateRef CFDateCreate(CFAllocatorRef allocator, CFAbsoluteTime at);
CFAbsoluteTime CFDateGetAbsoluteTime(CFDateRef theDate);
CFTypeID CFDateGetTypeID(void);

/* ---------------------------------------------------------------- data / URL */

CFDataRef CFDataCreate(CFAllocatorRef allocator, const UInt8 *bytes,
                       CFIndex length);
CFDataRef CFDataCreateCopy(CFAllocatorRef allocator, CFDataRef theData);
CFIndex CFDataGetLength(CFDataRef theData);
const UInt8 *CFDataGetBytePtr(CFDataRef theData);
CFTypeID CFDataGetTypeID(void);

typedef CFIndex CFURLPathStyle;
enum {
    kCFURLPOSIXPathStyle = 0,
    kCFURLHFSPathStyle = 1,
    kCFURLWindowsPathStyle = 2
};

CFURLRef CFURLCreateFromFileSystemRepresentation(CFAllocatorRef allocator,
                                                 const UInt8 *path,
                                                 CFIndex pathLength,
                                                 Boolean isDirectory);
Boolean CFURLGetFileSystemRepresentation(CFURLRef url,
                                         Boolean resolveAgainstBase,
                                         UInt8 *buffer,
                                         CFIndex maxBufLen);
CFURLRef CFURLCreateWithFileSystemPath(CFAllocatorRef allocator,
                                       CFStringRef filePath,
                                       CFURLPathStyle pathStyle,
                                       Boolean isDirectory);
CFStringRef CFURLCopyFileSystemPath(CFURLRef url, CFURLPathStyle pathStyle);
CFStringRef CFURLCopyPath(CFURLRef url);
CFTypeID CFURLGetTypeID(void);

/* ---------------------------------------------------------------- property lists / binary plist */

typedef unsigned long CFPropertyListFormat;
enum {
    kCFPropertyListOpenStepFormat = 1,
    kCFPropertyListXMLFormat_v1_0 = 100,
    kCFPropertyListBinaryFormat_v1_0 = 200
};

/* Parse a bplist00 payload and return the newly created root object (ordinary
 * CF object, +1 reference). Supported object types: false/true, fill padding
 * between objects (a fill marker referenced as an object is an error), int
 * (1/2/4/8 bytes), real (Float32/Float64), date, data, ASCII string, UTF-16BE
 * string (converted to UTF-8 internally), array, ordered set and set (both
 * returned as CFArray), dictionary, UID (reported as CFNumber of the UID
 * integer). bplist null and unknown marker nibbles are rejected with a parse
 * error (there is no CFNull in this subset).
 *
 * Return type note: the coordinator's export list wrote CFDataRef; a parsed
 * root is a CFTypeRef (CFDictionary for Info.plist). This declaration returns
 * CFTypeRef; on x86-64 the ABI is identical (RAX), and callers must inspect
 * the root with CFGetTypeID() before casting. Requested correction in DESIGN.md
 * section 6/12; owner confirmation requested.
 *
 * Returns NULL and sets mb_cf_last_error() on malformed/unsupported data. */
CFTypeRef CFBinaryPListCreate(CFAllocatorRef allocator, const UInt8 *bytes,
                              size_t length);

/* Convenience wrapper over CFBinaryPListCreate for a CFData payload.
 * Returns NULL and sets mb_cf_last_error() on failure. */
CFPropertyListRef CFPropertyListCreateWithData(CFAllocatorRef allocator,
                                               CFDataRef data,
                                               CFOptionFlags options,
                                               CFPropertyListFormat *format,
                                               CFErrorRef *error);

/* Last CF error text for parsing/bundle creation (process-global, valid until
 * the next failing CF call on this process). mb_* extension. */
const char *mb_cf_last_error(void);

/* ---------------------------------------------------------------- bundles */

/* Create a bundle for the Contents/Info.plist inside bundleURL's directory.
 * CFBundleCreate reads and parses Info.plist as a binary plist (bplist00);
 * XML Info.plist bundles are parsed by the .app loader (agent H's public
 * NSPropertyListSerialization API) and turned into a bundle through
 * mb_cf_bundle_create_with_info below. Returns NULL and leaves a message
 * in mb_cf_last_error() when the plist is missing, not bplist00, or
 * malformed, or when the root is not a dictionary. The dictionary is
 * retained by the bundle; CFBundleGetValueForInfoDictionaryKey reads it. */
CFBundleRef CFBundleCreate(CFAllocatorRef allocator, CFURLRef bundleURL);
/* MacBridge extension: create a bundle at bundleURL from an already parsed
 * Info.plist CFDictionary (retained by the bundle). No file is read; the
 * bundle path/executable lookups share the CFBundle object used by
 * CFBundleCreate, CFBundleGetMainBundle and NSApplicationMain. */
CFBundleRef mb_cf_bundle_create_with_info(CFAllocatorRef allocator,
                                          CFURLRef bundleURL,
                                          CFDictionaryRef info);
CFBundleRef CFBundleGetMainBundle(void);
/* CFBundleExecutable for the bundle, or NULL when missing/not a string.
 * The returned string is owned by the bundle (do not release). */
CFStringRef CFBundleGetExecutableName(CFBundleRef bundle);
CFStringRef CFBundleGetValueForInfoDictionaryKey(CFBundleRef bundle,
                                                 CFStringRef key);
CFStringRef CFBundleGetIdentifier(CFBundleRef bundle);
CFTypeID CFBundleGetTypeID(void);

/* MacBridge extension: app-bundle launch records its bundle as the main
 * bundle (retained) so CFBundleGetMainBundle()/NSApplicationMain can find
 * it. Passing NULL clears it. */
void mb_cf_bundle_set_main(CFBundleRef bundle);

/* ---------------------------------------------------------------- run loop */

typedef CFIndex CFRunLoopRunResult;
enum {
    kCFRunLoopRunFinished = 1,
    kCFRunLoopRunTimedOut = 2,
    kCFRunLoopRunStopped = 3,
    kCFRunLoopRunHandledSource = 4
};

extern const CFStringRef kCFRunLoopDefaultMode;
extern const CFStringRef kCFRunLoopCommonModes;

CFRunLoopRef CFRunLoopGetCurrent(void);
CFRunLoopRef CFRunLoopGetMain(void);
void CFRunLoopRun(void);
CFRunLoopRunResult CFRunLoopRunInMode(CFStringRef mode, CFTimeInterval seconds,
                                      Boolean returnAfterSourceHandled);
void CFRunLoopStop(CFRunLoopRef rl);
void CFRunLoopWakeUp(CFRunLoopRef rl);
Boolean CFRunLoopIsWaiting(CFRunLoopRef rl);

typedef void (*CFRunLoopSourcePerformCallBack)(void *info);
typedef const void *(*CFRunLoopSourceRetainCallBack)(const void *info);
typedef void (*CFRunLoopSourceReleaseCallBack)(const void *info);
typedef CFStringRef (*CFRunLoopSourceCopyDescriptionCallBack)(const void *info);
typedef Boolean (*CFRunLoopSourceEqualCallBack)(const void *info1,
                                               const void *info2);
typedef CFHashCode (*CFRunLoopSourceHashCallBack)(const void *info);
typedef void (*CFRunLoopSourceScheduleCallBack)(void *info, CFRunLoopRef rl,
                                               CFStringRef mode);
typedef void (*CFRunLoopSourceCancelCallBack)(void *info, CFRunLoopRef rl,
                                             CFStringRef mode);

/* Apple's caller-provided context layout; only `info` and `perform` drive the
 * event loop, while retain/release/copyDescription/equal/hash and schedule/
 * cancel callbacks are honoured when non-NULL (T4 design). */
typedef struct {
    CFIndex version;
    void *info;
    CFRunLoopSourceRetainCallBack retain;
    CFRunLoopSourceReleaseCallBack release;
    CFRunLoopSourceCopyDescriptionCallBack copyDescription;
    CFRunLoopSourceEqualCallBack equal;
    CFRunLoopSourceHashCallBack hash;
    CFRunLoopSourceScheduleCallBack schedule;
    CFRunLoopSourceCancelCallBack cancel;
    CFRunLoopSourcePerformCallBack perform;
} CFRunLoopSourceContext;

CFRunLoopSourceRef CFRunLoopSourceCreate(CFAllocatorRef allocator,
                                          CFIndex order,
                                          const CFRunLoopSourceContext *context);
void CFRunLoopAddSource(CFRunLoopRef rl, CFRunLoopSourceRef source,
                        CFStringRef mode);
void CFRunLoopRemoveSource(CFRunLoopRef rl, CFRunLoopSourceRef source,
                           CFStringRef mode);
void CFRunLoopSourceSignal(CFRunLoopSourceRef source);
void CFRunLoopSourceInvalidate(CFRunLoopSourceRef source);
Boolean CFRunLoopSourceIsValid(CFRunLoopSourceRef source);

typedef void (*CFRunLoopTimerCallBack)(CFRunLoopTimerRef timer, void *info);
typedef const void *(*CFRunLoopTimerRetainCallBack)(const void *info);
typedef void (*CFRunLoopTimerReleaseCallBack)(const void *info);
typedef CFStringRef (*CFRunLoopTimerCopyDescriptionCallBack)(const void *info);
typedef Boolean (*CFRunLoopTimerEqualCallBack)(const void *info1,
                                              const void *info2);
typedef CFHashCode (*CFRunLoopTimerHashCallBack)(const void *info);

typedef struct {
    CFIndex version;
    void *info;
    CFRunLoopTimerRetainCallBack retain;
    CFRunLoopTimerReleaseCallBack release;
    CFRunLoopTimerCopyDescriptionCallBack copyDescription;
    CFRunLoopTimerEqualCallBack equal;
    CFRunLoopTimerHashCallBack hash;
} CFRunLoopTimerContext;

/* Timers use CFAbsoluteTime (seconds since 2001-01-01 UTC). interval == 0 is a
 * one-shot timer; interval > 0 repeats. fireDate in the past fires immediately. */
CFRunLoopTimerRef CFRunLoopTimerCreate(CFAllocatorRef allocator,
                                       CFAbsoluteTime fireDate,
                                       CFTimeInterval interval,
                                       CFOptionFlags flags, CFIndex order,
                                       CFRunLoopTimerCallBack callout,
                                       CFRunLoopTimerContext *context);
void CFRunLoopAddTimer(CFRunLoopRef rl, CFRunLoopTimerRef timer,
                       CFStringRef mode);
void CFRunLoopRemoveTimer(CFRunLoopRef rl, CFRunLoopTimerRef timer,
                          CFStringRef mode);
void CFRunLoopTimerInvalidate(CFRunLoopTimerRef timer);
Boolean CFRunLoopTimerIsValid(CFRunLoopTimerRef timer);
CFAbsoluteTime CFAbsoluteTimeGetCurrent(void);

/* MacBridge extension: poll an OS file descriptor (the X11 connection, backend
 * self-pipe) inside the run loop. events use POLLIN/POLLOUT/POLLERR bit values
 * from <poll.h>; callback runs on the loop's single thread when revents != 0.
 * Returns 0 on success, -1 on duplicate/unsupported fd. Not an Apple symbol. */
typedef void (*MBRunLoopFDCallBack)(int fd, short revents, void *info);
int mb_cf_runloop_add_fd(CFRunLoopRef rl, int fd, short events,
                        MBRunLoopFDCallBack callback, void *info);
void mb_cf_runloop_remove_fd(CFRunLoopRef rl, int fd);

/* MacBridge run-loop composition test probes (D-owned): arm one
 * host-perform CFRunLoop source on the current run loop's default mode
 * (created, added and signaled) and report how many times its perform
 * callback has fired. */
int mb_cf_runloop_test_source_arm(void);
int mb_cf_runloop_test_source_fires(void);

/* ---------------------------------------------------------------- shim dispatch (coordinator wiring) */

/* Look up and call a CF export by its Mach-O import name (with leading
 * underscore, e.g. "_CFStringCreateWithCString"). mb_cf_shim_lookup returns the
 * host address, or NULL. mb_cf_shim_call calls a pointer previously returned by
 * mb_cf_shim_lookup with up to six uint64 arguments (x0..x5 from the ARM64
 * engine) and stores the RAX result in *ret. Returns 1 when fn belongs to this
 * module, 0 otherwise (so shims.c can fall through to other tables).
 *
 * Wiring request for coordinator's src/shims.c:
 *   mb_shim_lookup: after the built-in table, try mb_cf_shim_lookup(name).
 *   mb_shim_call:   if not in g_shims, try mb_cf_shim_call(fn, args, ret).
 */
void *mb_cf_shim_lookup(const char *name);
int mb_cf_shim_call(void *fn, const uint64_t args[6], uint64_t *ret);

/* ---------------------------------------------------------------- implementation details (agent D only) */
/* Implementation files define MB_CF_IMPL before including this header. The
 * public ABI is never affected; these declarations are not installed as a
 * separate header and are not part of the guest contract. */
#ifdef MB_CF_IMPL
#include <stdarg.h>

#define MB_CF_MAGIC 0x4d424346U /* 'MBCF' */
#define MB_CF_FLAG_IMMORTAL 1U

typedef struct {
    uint32_t magic;
    uint32_t kind;
    uint32_t refcount;
    uint32_t flags;
} mb_cf_header_t;

enum {
    MB_CF_KIND_STRING = 1,
    MB_CF_KIND_ARRAY,
    MB_CF_KIND_DICTIONARY,
    MB_CF_KIND_NUMBER,
    MB_CF_KIND_BOOLEAN,
    MB_CF_KIND_DATA,
    MB_CF_KIND_URL,
    MB_CF_KIND_DATE,
    MB_CF_KIND_BUNDLE,
    MB_CF_KIND_RUNLOOP,
    MB_CF_KIND_SOURCE,
    MB_CF_KIND_TIMER
};

struct __CFString {
    mb_cf_header_t hdr;
    char *utf8;
    size_t utf8_len;
    size_t utf16_len;
};

struct __CFArray {
    mb_cf_header_t hdr;
    const void **values;
    CFIndex count;
    CFArrayCallBacks callbacks;
    int has_callbacks;
};

struct __CFDictionary {
    mb_cf_header_t hdr;
    void **keys;
    void **values;
    CFIndex count;
    CFDictionaryKeyCallBacks key_callbacks;
    int has_key_callbacks;
    CFDictionaryValueCallBacks value_callbacks;
    int has_value_callbacks;
};

struct __CFNumber {
    mb_cf_header_t hdr;
    int is_float;
    int64_t i;
    double d;
};

struct __CFBoolean {
    mb_cf_header_t hdr;
    int value;
};

struct __CFData {
    mb_cf_header_t hdr;
    uint8_t *bytes;
    size_t len;
};

struct __CFURL {
    mb_cf_header_t hdr;
    char *path;
    size_t path_len;
    int is_dir;
};

struct __CFDate {
    mb_cf_header_t hdr;
    double at;
};

struct __CFBundle {
    mb_cf_header_t hdr;
    char *path;
    const void *info;          /* CFDictionaryRef */
    CFStringRef executable;    /* borrowed from info, or NULL */
};

void mb_cf_set_error(const char *fmt, ...);
void *mb_cf_alloc(uint32_t kind, size_t size);
void mb_cf_array_free(struct __CFArray *a);
void mb_cf_dictionary_free(struct __CFDictionary *d);
void mb_cf_runloop_free(void *rl);
void mb_cf_source_free(void *src);
void mb_cf_timer_free(void *timer);
void mb_cf_bundle_free(struct __CFBundle *b);
void mb_cf_runloop_init(void);

/* bplist00 parser: returns a +1 root object or NULL and fills err (when
 * err != NULL). Used by CFBinaryPListCreate and CFBundleCreate. */
CFTypeRef mb_cf_bplist_parse(const uint8_t *bytes, size_t len,
                            char *err, size_t errlen);

/* String helper shared by AppKit/CFBundle: borrowed UTF-8 bytes plus length
 * (not NUL-safe use for embedded NUL; callers copy). Returns NULL on error. */
const char *mb_cf_string_utf8(CFStringRef s, size_t *len_out);
#endif /* MB_CF_IMPL */

#ifdef __cplusplus
}
#endif

#endif /* MB_CF_H */
