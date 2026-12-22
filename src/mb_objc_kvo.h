/*
 * mb_objc_kvo.h — Key-Value Observing (KVO) for the MacBridge ObjC runtime.
 *
 * DC3.1 (b) minimal subset: observation of a single key, automatic KVO on
 * property setters through one per-class NSKVONotifying_<Class> subclass
 * (the observed object's isa is switched and -class reports the original
 * class), change dictionaries with NSKeyValueChangeKindKey and the old/new
 * keys, and the New/Old/Initial/Prior options.
 *
 * NSObject host methods:
 *   addObserver:forKeyPath:options:context:
 *   removeObserver:forKeyPath:
 *   removeObserver:forKeyPath:context:
 * Observers answer observeValueForKeyPath:ofObject:change:context:.
 *
 * The change dictionary keys are NSString * const data symbols exported to
 * guest binaries (Mach-O names carry the leading underscore):
 *   _NSKeyValueChangeKindKey, _NSKeyValueChangeNewKey,
 *   _NSKeyValueChangeOldKey, _NSKeyValueChangeIndexesKey,
 *   _NSKeyValueChangeNotificationIsPriorKey
 * Each resolves to the address of an NSString * slot created lazily on
 * first lookup; the strings compare equal with the guest's key constants.
 *
 * Documented gaps (not silent): collection KVO (Insertion/Removal/
 * Replacement notifications and NSKeyValueChangeIndexesKey) is not
 * generated; key paths with dots are matched as one key (no nested key
 * path observation); observers are not retained (remove them before they
 * are destroyed); KVO on a direct ivar write without a setter needs manual
 * will/didChangeValueForKey:; dependent keys and class properties are not
 * observed, and floating-point property setter arguments rely on the
 * captured caller FP snapshot.
 */
#ifndef MB_OBJC_KVO_H
#define MB_OBJC_KVO_H

#ifdef __cplusplus
extern "C" {
#endif

/* NSKeyValueObservingOptions (bitmask). */
#define MBKeyValueObservingOptionNew     0x01
#define MBKeyValueObservingOptionOld     0x02
#define MBKeyValueObservingOptionInitial 0x04
#define MBKeyValueObservingOptionPrior   0x08

/* NSKeyValueChange values (NSNumber in NSKeyValueChangeKindKey). */
#define MBKeyValueChangeSetting     1
#define MBKeyValueChangeInsertion   2
#define MBKeyValueChangeRemoval     3
#define MBKeyValueChangeReplacement 4

/* C entry points (same path as the NSObject methods). */
void mb_objc_kvo_add_observer(void *obj, void *observer, const char *key_path,
                              unsigned long options, void *context);
void mb_objc_kvo_remove_observer(void *obj, void *observer,
                                 const char *key_path, const void *context,
                                 int match_context);
/* Called from the object destroy path before the object memory is freed. */
void mb_objc_kvo_object_cleanup(void *obj);
/* Exported change-key NSString objects (created lazily by the symbol
 * lookup): "NSKeyValueChangeKindKey", "NSKeyValueChangeNewKey",
 * "NSKeyValueChangeOldKey", "NSKeyValueChangeIndexesKey",
 * "NSKeyValueChangeNotificationIsPriorKey", plus "NSKeyValueChange". */
void *mb_objc_kvo_change_key(const char *name);
/* The KVO notification selector and the change-key symbols table (used by
 * the runtime's symbol lookup). */
void *mb_objc_kvo_lookup_symbol(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* MB_OBJC_KVO_H */
