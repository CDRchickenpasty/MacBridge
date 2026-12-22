/*
 * mb_objc_fastenum.h — NSFastEnumeration for the MacBridge ObjC runtime.
 *
 * Clang lowers `for (id x in coll)` into a call to
 *   - (NSUInteger)countByEnumeratingWithState:(NSFastEnumerationState *)state
 *                                     objects:(id *)buffer
 *                                       count:(NSUInteger)len;
 * and reads itemsPtr[i] (and *mutationsPtr) from guest memory.  NSArray
 * (including NSMutableArray, NSConstantArray and the __NSCFArray cluster
 * class) enumerates its elements and NSDictionary enumerates its keys.
 * Each batch's items are copied into the guest bump arena (itemsPtr must
 * be guest-visible) and mutationsPtr points at a guest-arena zero word.
 *
 * Documented gaps (not silent): mutation during enumeration is not
 * detected (mutationsPtr stays 0 and objc_enumerationMutation is a no-op),
 * the caller-supplied `buffer` is not used, and NSFastEnumeration is not
 * implemented for NSSet/NSOrderedSet (not in the Foundation subset).
 */
#ifndef MB_OBJC_FASTENUM_H
#define MB_OBJC_FASTENUM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Matches the NSFastEnumerationState struct declared to clang in guest
 * test headers (id is a pointer). */
typedef struct {
    unsigned long state;
    void **itemsPtr;
    unsigned long *mutationsPtr;
    unsigned long extra[5];
} mb_nsfastenum_state_t;

/* Host method tables registered on NSArray and NSDictionary by
 * mb_foundation_init(). */
struct mb_host_method;
const struct mb_host_method *mb_fastenum_array_methods(void);
const struct mb_host_method *mb_fastenum_dictionary_methods(void);

/* Runtime symbol resolved by the lookup (clang calls it when it detects a
 * mutation): a no-op in this subset. */
void objc_enumerationMutation(void *obj);

#ifdef __cplusplus
}
#endif

#endif /* MB_OBJC_FASTENUM_H */
