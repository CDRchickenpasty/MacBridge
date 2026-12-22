/*
 * mb_foundation_io.h — Foundation I/O and serialization breadth for MacBridge.
 *
 * Contract owner: agent H (NSFileManager, NSURL, NSData file operations,
 * NSPropertyListSerialization, NSJSONSerialization, NSUserDefaults, NSBundle,
 * NSDate, NSRegularExpression).  Wave 2 T3 published interface landed in
 * T4-T6 after owner signoff on DH-E1..DH-E6; the Wave 3 keyed archiving /
 * Foundation breadth additions below are declarations only (T3) and land
 * in T4-T7 after owner signoff on DH3.1..DH3.7.
 *
 * Classes are host-created ObjC classes (superclass NSObject from agent C's
 * minimal Foundation) registered through the runtime; guest ObjC code sends
 * messages through objc_msgSend and resolves `_OBJC_CLASS_$_<name>` imports
 * through mb_foundation_io_lookup_symbol() (wired into mb_shim_lookup by
 * tests/programs/agent-h/apply_registration.py).  Objective-C @interface
 * headers for guest compilation are a registration request to coordinator/D
 * (src/objc_headers later); tests use tests/programs/agent-h/foundation_io_test.h.
 *
 * Design rules:
 *  - New files only: existing src/foundation/ and src/cf/ trees (agents C/D)
 *    are not edited; the public C symbols below are additive.
 *  - Guest-visible byte buffers are allocated from mb_objc_guest_alloc() so the
 *    interpreter's mem_ok() accepts direct guest loads.
 *  - No silent no-op: unsupported formats/options/objects are explicit errors
 *    (nil + NSError where an NSError ** parameter exists, or documented
 *    return value where the API has no error parameter).
 *  - DH-E1 binary plist parsing uses D's CFBinaryPListCreate; XML plist and
 *    binary emission are owned by agent H.  DH-E2 JSON is owned by H.
 *  - No nib loading, no ICU regex, no JSON/plist streaming or options.
 *
 * ABI notes:
 *  - Host IMPs are called through the guest ARM64 stub with x0..x5 only (at most
 *    four user arguments after self/sel); double arguments are read from the FP
 *    snapshot saved by the stub, and double returns use the 'd' return type.
 *  - NSRange arguments are two 64-bit integers in x4/x5 on AAPCS64.
 *  - All selectors/type encodings are listed in tests/programs/agent-h/DESIGN.md.
 */
#ifndef MB_FOUNDATION_IO_H
#define MB_FOUNDATION_IO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- classes */

extern void *NSFileManager_class(void);
extern void *NSURL_class(void);
extern void *NSPropertyListSerialization_class(void);
extern void *NSJSONSerialization_class(void);
extern void *NSUserDefaults_class(void);
extern void *NSBundle_class(void);
extern void *NSDate_class(void);
extern void *NSRegularExpression_class(void);
/* Supporting class for JSON null (DH-E2); Foundation objects represent
 * JSON null as the NSNull singleton. */
extern void *NSNull_class(void);

/* Wave 3 keyed archiving: NSKeyedArchiver/NSKeyedUnarchiver accessors
 * and the C top-entry helpers are published in mb_keyed_archiver.h. */
extern void *NSValue_class(void);
extern void *NSIndexSet_class(void);
extern void *NSDateFormatter_class(void);
extern void *NSNumberFormatter_class(void);
extern void *NSLocale_class(void);
extern void *NSTimeZone_class(void);
extern void *NSCalendar_class(void);
extern void *NSDateComponents_class(void);
extern void *NSProcessInfo_class(void);
extern void *NSFileHandle_class(void);
extern void *NSTimer_class(void);
extern void *NSURLRequest_class(void);
extern void *NSMutableURLRequest_class(void);
extern void *NSURLResponse_class(void);
extern void *NSHTTPURLResponse_class(void);
extern void *NSURLSession_class(void);
extern void *NSURLSessionTask_class(void);

/* Idempotent registration of the classes above and the two NSData file
 * methods; safe before/after mb_objc_bootstrap(). */
void mb_foundation_io_init(void);

/* Look up one of agent H's class objects by name (NSFileManager, NSURL,
 * NSPropertyListSerialization, NSJSONSerialization, NSUserDefaults, NSBundle,
 * NSDate, NSRegularExpression, NSNull, plus the Wave 3 classes and
 * NSKeyedArchiver/NSKeyedUnarchiver).  Returns NULL for other names. */
void *mb_foundation_io_class_named(const char *name);

/* Mach-O import resolver for agent H: `_OBJC_CLASS_$_<name>`,
 * `_OBJC_METACLASS_$_<name>` and the C helper `_mb_fio_*` symbols below.
 * Returns NULL for every other name so existing shim tables are unchanged.
 * The registration script wires this into mb_shim_lookup(). */
void *mb_foundation_io_lookup_symbol(const char *name);

/* ------------------------------------------- Foundation constant values */

/* Apple values (NSUInteger) so guest code can pass the same numbers. */
enum {
    NSPropertyListOpenStepFormat = 1,
    NSPropertyListXMLFormat_v1_0 = 100,
    NSPropertyListBinaryFormat_v1_0 = 200
};

enum {
    NSPropertyListImmutable = 0,
    NSPropertyListMutableContainers = 1,
    NSPropertyListMutableContainersAndLeaves = 2
};

enum {
    NSJSONReadingMutableContainers = 1u << 0,
    NSJSONReadingMutableLeaves = 1u << 1,
    NSJSONReadingAllowFragments = 1u << 2,
    NSJSONWritingPrettyPrinted = 1u << 0,
    NSJSONWritingSortedKeys = 1u << 1
};

enum {
    NSRegularExpressionCaseInsensitive = 1u << 0,
    NSRegularExpressionAllowCommentsAndWhitespace = 1u << 1,
    NSRegularExpressionIgnoreMetacharacters = 1u << 2,
    NSRegularExpressionDotMatchesLineSeparators = 1u << 3,
    NSRegularExpressionAnchorMatchesBeginningOfLine = 1u << 4,
    NSRegularExpressionAnchorMatchesEndOfLine = 1u << 5,
    NSRegularExpressionUseUnixLineSeparators = 1u << 6,
    NSRegularExpressionUseUnicodeWordBoundaries = 1u << 7
};

enum {
    NSMatchingReportProgress = 1u << 0,
    NSMatchingReportCompletion = 1u << 1,
    NSMatchingAnchored = 1u << 2,
    NSMatchingWithTransparentBounds = 1u << 3,
    NSMatchingWithoutAnchoringBounds = 1u << 4
};

/* Wave 3: formatter styles, calendar units, URL task states and URL
 * error codes (Apple values so guest code passes the same numbers). */
enum {
    NSNumberFormatterNoStyle = 0,
    NSNumberFormatterDecimalStyle = 1,
    NSNumberFormatterCurrencyStyle = 2,
    NSNumberFormatterPercentStyle = 3,
    NSNumberFormatterScientificStyle = 4,
    NSNumberFormatterSpellOutStyle = 5
};

enum {
    NSCalendarUnitEra = 1u << 1,
    NSCalendarUnitYear = 1u << 2,
    NSCalendarUnitMonth = 1u << 3,
    NSCalendarUnitDay = 1u << 4,
    NSCalendarUnitHour = 1u << 5,
    NSCalendarUnitMinute = 1u << 6,
    NSCalendarUnitSecond = 1u << 7,
    NSCalendarUnitWeekday = 1u << 9
};

enum {
    NSURLSessionTaskStateRunning = 0,
    NSURLSessionTaskStateSuspended = 1,
    NSURLSessionTaskStateCanceling = 2,
    NSURLSessionTaskStateCompleted = 3
};

enum {
    NSURLErrorUnknown = -1,
    NSURLErrorCancelled = -999,
    NSURLErrorBadURL = -1000,
    NSURLErrorTimedOut = -1001,
    NSURLErrorUnsupportedURL = -1002,
    NSURLErrorCannotFindHost = -1003,
    NSURLErrorCannotConnectToHost = -1004,
    NSURLErrorNetworkConnectionLost = -1005
};

/* Key strings accepted by NSLocale -objectForKey:. */
#define MBFIO_LOCALE_IDENTIFIER "NSLocaleIdentifier"
#define MBFIO_LOCALE_LANGUAGE_CODE "NSLocaleLanguageCode"
#define MBFIO_LOCALE_COUNTRY_CODE "NSLocaleCountryCode"
#define MBFIO_LOCALE_DECIMAL_SEPARATOR "NSLocaleDecimalSeparator"
#define MBFIO_LOCALE_GROUPING_SEPARATOR "NSLocaleGroupingSeparator"
#define MBFIO_LOCALE_CURRENCY_SYMBOL "NSLocaleCurrencySymbol"
#define MBFIO_LOCALE_CURRENCY_CODE "NSLocaleCurrencyCode"
/* NSURLSession error domain and the Gregorian calendar identifier. */
#define MBFIO_URL_ERROR_DOMAIN "NSURLErrorDomain"
#define MBFIO_CALENDAR_GREGORIAN "gregorian"

/* ------------------------------------------------- C helper API (tests) */

/* All functions return 1/0 or a positive count on success where documented
 * and fill err (when non-NULL) with a NUL-terminated diagnostic on failure.
 * errlen is the buffer capacity; err may be NULL with errlen 0. */

int mb_fio_file_exists(const char *path);

/* Create a directory; with_intermediates != 0 behaves like mkdir -p.
 * An existing directory is success; an existing non-directory is failure. */
int mb_fio_create_directory(const char *path, int with_intermediates,
                            char *err, size_t errlen);

/* Remove a file or directory recursively (no symlink following). */
int mb_fio_remove_item(const char *path, char *err, size_t errlen);

/* Read/write a file.  mb_fio_read_file allocates *out_bytes with malloc();
 * the caller frees it.  atomically != 0 writes a temp file and renames. */
int mb_fio_read_file(const char *path, uint8_t **out_bytes,
                     size_t *out_len, char *err, size_t errlen);
int mb_fio_write_file(const char *path, const uint8_t *bytes, size_t len,
                      int atomically, char *err, size_t errlen);

/* List directory entry names sorted bytewise, excluding "." and "..".
 * *out_names is malloc'd (and each name malloc'd); free with
 * mb_fio_free_list().  An empty directory yields count 0 and names NULL. */
int mb_fio_list_directory(const char *path, char ***out_names,
                          size_t *out_count, char *err, size_t errlen);
void mb_fio_free_list(char **names, size_t count);

/* NSDate epoch seconds (Unix epoch) and UTC ISO-8601 helper.
 * mb_fio_format_date_utc writes "YYYY-MM-DDTHH:MM:SSZ" and returns the
 * length (>= 0) or -1 when cap is too small / the time is out of range.
 * mb_fio_parse_date_iso8601 accepts the same seconds-precision UTC form. */
double mb_fio_date_now(void);
int mb_fio_format_date_utc(double epoch, char *buf, size_t cap);
int mb_fio_parse_date_iso8601(const char *text, double *epoch_out);

/* Number of non-overlapping POSIX ERE matches of pattern in subject[range].
 * regex_options maps 0 or NSRegularExpressionCaseInsensitive; matching_options
 * must be 0 in this ticket.  Returns (size_t)-1 on an invalid pattern or
 * unsupported option (with err filled when provided); out-of-range returns 0.
 * POSIX C-locale byte semantics; no ICU/named groups/captures.
 * One pointer argument keeps the helper inside the guest shim-call limit. */
typedef struct {
    const char *pattern;
    unsigned regex_options;
    const char *subject;
    size_t subject_len;
    size_t range_location;
    size_t range_length;
    unsigned matching_options;
    char *err;
    size_t errlen;
} mb_fio_regex_request_t;

size_t mb_fio_regex_count(const mb_fio_regex_request_t *request);

/* Wave 3: guest re-entry link context installed by main.c through the
 * registration script (custom NSCoding callbacks, URLSession completion
 * handlers, NSTimer guest targets).  mb_foundation_io_call_guest runs a
 * guest ARM64 function with x0..x3 on a copied link context and an
 * MB_ENTRY_UNIXTHREAD fake image (LR = MB_SHIM_RETURN_PC).  Returns 1
 * on success and stores x0 in *ret_out when non-NULL; returns 0 when
 * no link context is installed. */
void mb_foundation_io_set_link_ctx(void *link_ctx);
int mb_foundation_io_call_guest(uint64_t fn, uint64_t x0, uint64_t x1,
                                uint64_t x2, uint64_t x3,
                                uint64_t *ret_out);

#ifdef MB_FOUNDATION_IO_IMPL
/* Implementation-only declarations for agent H's new Foundation files.
 * Define MB_FOUNDATION_IO_IMPL before including this header and include
 * ../objc_internal.h first when the caller needs the runtime types. */

/* Mirrors of agent C's immutable collection/data layouts (used read-only;
 * agent C owns the layouts and no C file is edited). */
typedef struct {
    void *isa;
    uint64_t count;
    void **items;
} mb_h_io_array_t;

typedef struct {
    void *isa;
    uint64_t hashOptions;
    uint64_t count;
    void **keys;
    void **objects;
} mb_h_io_dict_t;

typedef struct {
    void *isa;
    uint8_t *bytes;
    uint64_t length;
} mb_h_io_data_t;

typedef struct {
    void *isa;
    char *path;
    char *scheme;
    char *host;
    char *query;
    long port;
} mb_h_io_url_t;

typedef struct {
    void *isa;
    double at;
} mb_h_io_date_t;

typedef struct {
    void *isa;
    char *pattern;
    unsigned options;
} mb_h_io_regex_t;

typedef struct {
    void *isa;
    void *values;
    void *registered;
} mb_h_io_defaults_t;

/* Shared runtime call helpers (implemented in ns_file_manager.c). */
uint64_t mb_h_io_invoke(void *imp, void *self, void *sel,
                        uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5);
uint64_t mb_h_io_call_class(void *cls, const char *selname,
                            uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5);
uint64_t mb_h_io_call_instance(void *obj, const char *selname,
                               uint64_t a2, uint64_t a3, uint64_t a4,
                               uint64_t a5);
int mb_h_io_responds(void *obj, const char *selname);

void *mb_h_io_string(const char *s);
void *mb_h_io_string_len(const char *s, size_t len);
const char *mb_h_io_nsstring_cstr(void *obj, size_t *len);
const char *mb_h_io_cstr_obj(void *obj, size_t *len);
void *mb_h_io_array(const void **items, size_t count);
void *mb_h_io_dictionary(const void **keys, const void **values, size_t count);
void *mb_h_io_number_ll(long long v);
void *mb_h_io_number_bool(int v);
void *mb_h_io_number_double(double v);
void *mb_h_io_data(const uint8_t *bytes, size_t len);
int mb_h_io_data_get(void *obj, const uint8_t **bytes, size_t *len);
int mb_h_io_array_get(void *obj, void ***items, size_t *count);
int mb_h_io_dict_get(void *obj, void ***keys, void ***values, size_t *count);
void *mb_h_io_dict_lookup(void *dict, void *key);
void mb_h_io_dict_set(void *dict, void *key, void *val);
void mb_h_io_dict_remove(void *dict, void *key);
void *mb_h_io_mutable_dict_new(void);
void *mb_h_io_mutable_array_new(void);

void mb_h_io_clear_error(void *errp_addr);
void mb_h_io_set_error(void *errp_addr, long code, const char *fmt, ...);
void *mb_h_io_make_error(const char *domain, long code, const char *msg);

int mb_h_io_utf8_validate(const uint8_t *bytes, size_t len);
int mb_h_io_utf8_to_utf16(const uint8_t *bytes, size_t len,
                         uint16_t **units_out, size_t *units_count);

/* Single wrapper around agent C's private host-class runtime path
 * (mb_objc_host_class_create + mb_objc_host_add_methods from
 * objc_internal.h).  Only ns_file_manager.c calls the private runtime
 * symbols; all other agent H files call this wrapper. */
void *mb_h_io_new_host_class(const char *name, void *super,
                             uint32_t instance_size,
                             const void *instance_methods,
                             const void *class_methods);

/* Per-module registration and helpers. */
void *mb_h_io_register_file_manager(void);
void mb_h_io_register_nsdata_methods(void);
void *mb_h_io_register_url(void);
void *mb_h_io_register_plist(void);
void *mb_h_io_register_json(void);
void *mb_h_io_register_nsnull(void);
void *mb_h_io_register_user_defaults(void);
void *mb_h_io_register_bundle(void);
void *mb_h_io_register_date(void);
void *mb_h_io_register_regex(void);

int mb_h_io_is_nsdate(void *obj);
int mb_h_io_nsdate_get(void *obj, double *out);
void *mb_h_io_nsdate_new(double at);
int mb_h_io_is_nsnull(void *obj);
void *mb_h_io_nsnull(void);
void *mb_h_io_plist_parse_bytes(const uint8_t *bytes, size_t len,
                                uint64_t *format_out, void **errp);
/* H-owned bplist00 reader shared with the keyed archiver (preserves
 * UID as NSNumber and null as NSNull; implemented in
 * ns_keyed_archiver.c). */
void *mb_h_io_bplist_parse_foundation(const uint8_t *bytes, size_t len,
                                      void **errp);
int mb_h_io_plist_emit_bytes(void *plist, uint64_t format, uint64_t options,
                             uint8_t **out, size_t *len, void **errp);
void *mb_h_io_json_parse_bytes(const uint8_t *bytes, size_t len, void **errp);
int mb_h_io_json_emit_bytes(void *obj, uint64_t options, uint8_t **out,
                            size_t *len, void **errp);
char *mb_h_io_bundle_path_cstr(void);
int mb_h_io_regex_check_pattern(const char *pattern, unsigned options,
                                char *err, size_t errlen);

/* Wave 3 per-module registration (H-owned implementation files). */
void *mb_h_io_register_value(void);
void *mb_h_io_register_index_set(void);
void *mb_h_io_register_date_formatter(void);
void *mb_h_io_register_number_formatter(void);
void *mb_h_io_register_locale(void);
void *mb_h_io_register_timezone(void);
void *mb_h_io_register_calendar(void);
void *mb_h_io_register_date_components(void);
void *mb_h_io_register_process_info(void);
void *mb_h_io_register_file_handle(void);
void *mb_h_io_register_timer(void);
void mb_h_io_register_nsrunloop_additions(void);
void *mb_h_io_register_url_request(void);
void *mb_h_io_register_mutable_url_request(void);
void *mb_h_io_register_url_response(void);
void *mb_h_io_register_http_url_response(void);
void *mb_h_io_register_url_session(void);
void *mb_h_io_register_url_session_task(void);
void *mb_h_io_keyed_register_archiver(void);
void *mb_h_io_keyed_register_unarchiver(void);

/* Wave 3 internal accessors (implemented in ns_value.c /
 * ns_index_set.c; used by the keyed archiver and formatters). */
int mb_h_io_is_value(void *obj);
int mb_h_io_value_get(void *obj, const uint8_t **bytes, size_t *size,
                      const char **type);
void *mb_h_io_value_new_raw(const char *type, const uint8_t *bytes,
                            size_t size);
int mb_h_io_value_type_size(const char *type, size_t *size_out);
int mb_h_io_is_indexset(void *obj);
/* ranges points to count pairs of {location, length} (uint64_t). */
int mb_h_io_indexset_ranges(void *obj, const uint64_t **ranges,
                            size_t *count);
void *mb_h_io_indexset_new(const uint64_t *ranges, size_t count);

/* Wave 3 civil-date, locale and timezone helpers shared by formatters
 * and NSCalendar (ns_calendar.c / ns_locale.c / ns_timezone.c). */
int64_t mb_h_io_days_from_civil(int y, unsigned m, unsigned d);
void mb_h_io_civil_from_days(int64_t days, int *y, unsigned *m, unsigned *d);
int mb_h_io_days_in_month(int y, unsigned m);
int mb_h_io_weekday_from_days(int64_t days);
void *mb_h_io_locale_with_identifier(const char *identifier);
const char *mb_h_io_locale_decimal_separator(void *locale);
const char *mb_h_io_locale_grouping_separator(void *locale);
int mb_h_io_timezone_offset(void *tz, long *offset_out);

/* Add selectors to an existing host class through the ns_file_manager.c
 * wrapper (keeps the private objc_internal.h host-class path isolated);
 * schedule an NSTimer on the current run loop's default mode. */
void mb_h_io_add_methods(void *cls, int is_meta, const void *methods);
int mb_h_io_timer_schedule(void *timer);
#endif

#ifdef __cplusplus
}
#endif

#endif /* MB_FOUNDATION_IO_H */
