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
 * On success returns 1 and fills out_keys (guest-arena array of +1
 * NSString keys), out_objects (guest-arena array of +1 decoded
 * objects) and out_count; count may be 0 with NULL arrays for an empty
 * $top.  The arrays live in the guest arena so guest code can read
 * them under the interpreter's address checks.  On failure returns 0
 * and, when errp is non-NULL, stores an NSError * in *errp.  Free
 * with mb_fio_keyed_free_top(). */
int mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
                               void ***out_keys, void ***out_objects,
                               size_t *out_count, void **errp);
void mb_fio_keyed_free_top(void **keys, void **objects, size_t count);

#ifdef MB_KEYED_ARCHIVER_IMPL
/* Implementation-only declarations (T4-T8). */

void *mb_h_io_keyed_register_archiver(void);
void *mb_h_io_keyed_register_unarchiver(void);

/* Raw bplist00 object tree shared by the keyed archiver/unarchiver and
 * ns_plist.c.  BN_DATE d is NSDate epoch seconds (Unix), i.e. the bplist
 * CFAbsoluteTime plus 978307200 (the writer subtracts it again). */
enum {
    MB_BN_NULL = 0, MB_BN_BOOL, MB_BN_INT, MB_BN_REAL, MB_BN_DATE,
    MB_BN_DATA, MB_BN_STRING, MB_BN_ARRAY, MB_BN_SET, MB_BN_DICT,
    MB_BN_UID
};

typedef struct mb_h_io_bnode {
    int kind;
    int is_bool;
    int64_t i;
    double d;
    uint64_t uid;
    uint8_t *bytes;   /* owned malloc for STRING (UTF-8) / DATA */
    size_t len;
    struct mb_h_io_bnode **items;  /* ARRAY / SET children */
    size_t count;
    struct mb_h_io_bnode **keys;   /* DICT keys / values */
    struct mb_h_io_bnode **vals;
    size_t nkeys;
} mb_h_io_bnode_t;

int mb_h_io_bplist_parse_tree(const uint8_t *bytes, size_t len,
                              mb_h_io_bnode_t **out_root, void **errp);
void mb_h_io_bplist_tree_free(mb_h_io_bnode_t *node);
void *mb_h_io_bplist_parse_foundation(const uint8_t *bytes, size_t len,
                                      void **errp);
mb_h_io_bnode_t *mb_h_io_bnode_new(int kind);
mb_h_io_bnode_t *mb_h_io_bnode_dict_get(const mb_h_io_bnode_t *dict,
                                        const char *key);
void mb_h_io_bnode_dict_add(mb_h_io_bnode_t *dict, mb_h_io_bnode_t *key,
                            mb_h_io_bnode_t *val);
void *mb_h_io_bnode_to_foundation(const mb_h_io_bnode_t *node, int depth);

/* Guest ARM64 callback re-entry (full x0..x3, captures x0). */
int mb_h_io_guest_call(uint64_t fn, uint64_t x0, uint64_t x1, uint64_t x2,
                       uint64_t x3, uint64_t *ret_out);

/* Shared archive encode helpers. */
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
