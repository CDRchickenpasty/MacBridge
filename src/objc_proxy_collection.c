/*
 * objc_proxy_collection.c — collection KVO: count observation for
 * NSMutableArray / NSMutableDictionary (agent C, Wave 4, DC4.2 a).
 *
 * The collection mutation methods (nscollections.c: addObject:,
 * removeLastObject, setObject:forKey: for a new key, removeObjectForKey:)
 * call mb_objc_kvo_collection_will_change(obj) before and
 * mb_objc_kvo_collection_did_change(obj, old) after the mutation.  When
 * an observer watches "count" on the collection object, the helper
 * captures the old count through KVC (boxed NSNumber), sends the Prior
 * notifications (Prior option), and after the mutation captures the new
 * count and sends the did-change notifications with Old/New counts.
 * Without observers the helper returns NULL immediately (fast path: no
 * KVC, no allocation).
 *
 * The observation itself is the normal KVO registration: the object's
 * isa switches to the NSKVONotifying_<Class> proxy wrapper (whose
 * -class reports the public class) and the observer is stored in the
 * KVO observer table.
 *
 * Documented boundaries (not silent): only the "count" key of
 * NSMutableArray / NSMutableDictionary triggers automatic
 * notifications (element-level changes would need Insertion/Removal/
 * Replacement kinds and NSKeyValueChangeIndexesKey, and
 * mutableArrayValueForKey:/objectsAtIndexes are not implemented); other
 * keys on a collection get no automatic notifications (collections have
 * no setters for the automatic setter KVO); immutable NSArray /
 * NSDictionary can be observed for "count" but never change.
 */
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_kvc.h"

/* Called before a collection mutation.  Returns the old count (boxed
 * NSNumber, autoreleased) when observers watch "count" on obj, else
 * NULL (unobserved fast path). */
void *mb_objc_kvo_collection_will_change(void *obj) {
    if (!obj) return NULL;
    if (!mb_objc_kvo_has_observer(obj, "count")) return NULL;
    void *oldv = mb_objc_kvc_get(obj, "count");
    (void)mb_objc_kvo_change_begin(obj, "count", oldv);
    return oldv;
}

/* Called after the mutation with the value returned by
 * mb_objc_kvo_collection_will_change (NULL when unobserved). */
void mb_objc_kvo_collection_did_change(void *obj, void *oldv) {
    if (!obj || !oldv) return;
    if (!mb_objc_kvo_has_observer(obj, "count")) return;
    void *newv = mb_objc_kvc_get(obj, "count");
    mb_objc_kvo_change_end(obj, "count", oldv, newv);
}
