/*
 * mb_objc_kvc.h — Key-Value Coding (KVC) for the MacBridge ObjC runtime.
 *
 * NSObject implements the NSKeyValueCoding methods as host methods:
 *   - valueForKey: / setValue:forKey:
 *   - valueForKeyPath: / setValue:forKeyPath:   (dotted key paths)
 *   - valueForUndefinedKey: / setValue:forUndefinedKey:
 *   - setNilValueForKey:
 *   - dictionaryWithValuesForKeys: / setValuesForKeysWithDictionary:
 *   + accessInstanceVariablesDirectly           (default YES)
 *
 * Accessor search order for <Key> (the key with its first letter
 * capitalised): get<Key>, <key>, is<Key>, _get<Key>, then (when
 * +accessInstanceVariablesDirectly is YES) the ivars _<key>, _is<key>,
 * <key>, is<key>; otherwise valueForUndefinedKey: is sent.
 * Setter search order: set<Key>:, then the same ivars; otherwise
 * setValue:forUndefinedKey: is sent.  A scalar accessor receives the
 * unboxed NSNumber (a nil value with a scalar setter sends
 * setNilValueForKey:); scalar getters are boxed in NSNumber.  An object
 * ivar written through KVC retains the new value and releases the old one.
 * A nil intermediate in a key path yields nil.
 *
 * Documented gaps (not silent): undefined keys return nil (Apple raises
 * NSUndefinedKeyException), setNilValueForKey: is a no-op (Apple raises),
 * collection operators (@count, @sum, ...), mutableArrayValueForKey: and
 * struct/pointer NSValue boxing are not implemented.
 */
#ifndef MB_OBJC_KVC_H
#define MB_OBJC_KVC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* C entry points (same path as the NSObject methods).  get returns an
 * autoreleased value (or nil); set returns 1 when the key was handled. */
void *mb_objc_kvc_get(void *obj, const char *key);
int mb_objc_kvc_set(void *obj, const char *key, void *value);
void *mb_objc_kvc_get_path(void *obj, const char *key_path);
int mb_objc_kvc_set_path(void *obj, const char *key_path, void *value);

#ifdef __cplusplus
}
#endif

#endif /* MB_OBJC_KVC_H */
