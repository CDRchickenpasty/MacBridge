/*
 * mb_objc_bridge.h — toll-free bridging between Foundation objects and
 * CoreFoundation objects (agent C, DC3.3).
 *
 * DC3.3 (a'): the Foundation classes are Objective-C objects (isa at
 * offset 0, clang NSConstantString layout for literals), while D's
 * CoreFoundation objects start with the mb_cf_header_t magic/kind header
 * and are not Objective-C objects.  CFGetTypeID()/CFString* therefore
 * cannot be applied directly to an NSString/NSArray/NSDictionary/NSNumber/
 * NSData object; the bridge owns the conversion and caches identity:
 *
 *   mb_objc_bridge_get_type_id(obj) returns CFStringGetTypeID() /
 *     CFArrayGetTypeID() / CFDictionaryGetTypeID() / CFNumberGetTypeID() /
 *     CFDataGetTypeID() for the corresponding class cluster object (an
 *     NSString subclass, including NSConstantString and __NSCFString, maps
 *     to the string type ID etc.), CFGetTypeID(obj) for a real CF object,
 *     and 0 otherwise.
 *   mb_objc_bridge_ns_to_cf(obj) returns a CF object created with D's
 *     CFStringCreateWithCString / CFArrayCreate / CFDictionaryCreate /
 *     CFNumberCreate / CFDataCreate.  The bridge owns the +1 reference and
 *     returns it borrowed; repeated calls for the same NS object return
 *     the same CF pointer (cached) and the CF object is CFRelease'd when
 *     the NS object is destroyed.
 *   mb_objc_bridge_cf_to_ns(cf) returns an autoreleased NS object from the
 *     class cluster; a CF object previously returned by ns_to_cf maps back
 *     to the original NS object (identity), and a CF object created first
 *     is wrapped once (repeated calls return the same NS wrapper until it
 *     is destroyed).
 *
 * Class clusters: the concrete classes __NSCFString / __NSCFArray /
 * __NSCFDictionary / __NSCFNumber / __NSCFData are registered as
 * subclasses of NSString / NSArray / NSDictionary / NSNumber / NSData;
 * the Foundation factories return them, NSConstantString subclasses
 * __NSCFString, and the constant collection/number classes subclass the
 * matching __NSCF class, so object_getClass reports the concrete class
 * while isKindOfClass: works through the public class.
 *
 * Documented gaps (not silent): calling CFGetTypeID()/CFString* directly
 * on an NS object sees no CF header (use the bridge conversion); mutable
 * Foundation classes are not cluster subclasses; CFBoolean/CFURL/CFDate
 * are not bridged.
 */
#ifndef MB_OBJC_BRIDGE_H
#define MB_OBJC_BRIDGE_H

#include <stdint.h>
#include "mb_cf.h"

#ifdef __cplusplus
extern "C" {
#endif

CFTypeID mb_objc_bridge_get_type_id(const void *obj);
int mb_objc_bridge_is_cf(const void *obj);
CFTypeRef mb_objc_bridge_ns_to_cf(void *obj);
void *mb_objc_bridge_cf_to_ns(CFTypeRef cf);
/* CFDictionary -> NSDictionary with a caller key list (D's public
 * CFDictionary API has no key enumeration): looks up each key with
 * CFDictionaryGetValueIfPresent and converts the key and value through
 * the bridge cache.  Returns the same NS object when the dictionary came
 * from mb_objc_bridge_ns_to_cf (cache identity). */
void *mb_objc_bridge_cf_dictionary_to_ns(const void *cf,
                                         const void *const *keys,
                                         unsigned long nkeys);
/* Value of the immortal CFBoolean singletons (kCFBooleanTrue/kCFBooleanFalse)
 * without a guest load of D's host .data symbols. */
const void *mb_objc_bridge_cf_boolean(int value);
/* CFDate double absolute time exchanged as a bit pattern (the CF shim ABI
 * is integer-only). */
const void *mb_objc_bridge_cf_date_create_bits(uint64_t bits);
int mb_objc_bridge_cf_date_bits(const void *cf, uint64_t *bits_out);
/* Called from the object destroy path: releases the cached CF object and
 * drops the reverse entry. */
void mb_objc_bridge_object_cleanup(void *obj);

#ifdef __cplusplus
}
#endif

#endif /* MB_OBJC_BRIDGE_H */
