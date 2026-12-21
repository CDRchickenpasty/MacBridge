/*
 * mb_keyed_archiver.h — NSKeyedArchiver / NSKeyedUnarchiver and the
 * keyed archive graph helpers for MacBridge (agent H, Wave 3).
 *
 * Contract owner: agent H.  Status (T3): published interface; the
 * implementation lands in T4 (src/foundation/ns_keyed_archiver.c and
 * src/foundation/ns_keyed_unarchiver.c) after owner signoff on DH3.1
 * and DH3.7.
 *
 * Format (DH3.1 / section 2.4 of tests/programs/agent-h/WAVE3_DESIGN.md):
 * Apple keyed archive binary property list (bplist00) with
 *   $version = 100000, $archiver = "NSKeyedArchiver",
 *   $top = { key: UID }, $objects = ["$null", ...].
 * Object references are bplist UIDs; class references are $class UIDs
 * whose class-info dict has $classname and $classes.  Strings,
 * NSNumber, NSDate and NSData are inline; containers use NS.objects /
 * NS.keys.  H owns its own bplist00 reader so UIDs and null are
 * preserved (agent D's public parser maps UIDs to NSNumber and rejects
 * null).
 *
 * Agent D nib-loader contract (DH3.7):
 *  - mb_fio_keyed_archive_available() returns 1 after
 *    mb_foundation_io_init() registered NSKeyedUnarchiver and the C
 *    entry points below (D's mb_appkit_nib_available() can return it
 *    behind __has_include("mb_keyed_archiver.h")).
 *  - mb_fio_keyed_unarchive_top() decodes a whole keyed archive and
 *    returns the $top keys (NSString *), decoded values and count.
 *    Foundation classes decode natively (NSString/NSMutableString,
 *    NSArray/NSMutableArray, NSDictionary/NSMutableDictionary, NSData,
 *    NSNumber, NSDate, NSNull, NSValue, NSIndexSet).  A class dict for
 *    a class without -initWithCoder: (all AppKit template classes)
 *    decodes as an NSMutableDictionary holding every decoded key plus
 *    "$classname" (NSString) and no $class entry; D walks that dict
 *    and builds its AppKit objects.  H does not know AppKit classes.
 *  - Returned keys and objects are +1; free with
 *    mb_fio_keyed_free_top(keys, objects, count).
 *  - No AppKit call and no nib claim: D's mb_nib_load_named/path own
 *    nib loading.  Parse errors return 0 with an NSError * in *errp
 *    (NSCocoaErrorDomain 3840, when errp is non-NULL).
 *
 * ABI: host IMPs take self/sel in x0/x1 and at most four user
 * arguments in the next x registers; guest-visible bytes live in the
 * guest arena (mb_objc_guest_alloc).  Guest custom NSCoding methods
 * are re-entered with mb_foundation_io_call_guest() (declared in
 * mb_foundation_io.h; link context installed by main.c through
 * tests/programs/agent-h/apply_registration.py).
 */
#ifndef MB_KEYED_ARCHIVER_H
#define MB_KEYED_ARCHIVER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- classes */

extern void *NSKeyedArchiver_class(void);
extern void *NSKeyedUnarchiver_class(void);

/* 1 when the keyed archive classes and C helpers are registered (after
 * mb_foundation_io_init()); 0 before T4 is merged. */
int mb_fio_keyed_archive_available(void);

/* --------------------------------------------------- D nib-loader helpers */

/* Decode every $top entry of a bplist00 keyed archive.
 * On success returns 1 and fills out_keys (malloc'd array of +1 NSString
 * keys), out_objects (malloc'd array of +1 decoded objects) and
 * out_count; count may be 0 with NULL arrays for an empty $top.
 * On failure returns 0 and, when errp is non-NULL, stores an NSError *
 * in *errp.  Free with mb_fio_keyed_free_top(). */
int mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
                               void ***out_keys, void ***out_objects,
                               size_t *out_count, void **errp);
void mb_fio_keyed_free_top(void **keys, void **objects, size_t count);

#ifdef MB_KEYED_ARCHIVER_IMPL
/* Implementation-only declarations (T4-T8). */

void *mb_h_io_keyed_register_archiver(void);
void *mb_h_io_keyed_register_unarchiver(void);

/* Shared bplist00/keyed graph helpers used by ns_keyed_archiver.c,
 * ns_keyed_unarchiver.c and (for null/UID) ns_plist.c. */
int mb_h_io_keyed_is_archive_bytes(const uint8_t *bytes, size_t len);
void *mb_h_io_keyed_unarchive_root(const uint8_t *bytes, size_t len,
                                   void **errp);
int mb_h_io_keyed_archive_root(const void *root, uint8_t **out_bytes,
                               size_t *out_len, void **errp);
#endif

#ifdef __cplusplus
}
#endif

#endif /* MB_KEYED_ARCHIVER_H */
