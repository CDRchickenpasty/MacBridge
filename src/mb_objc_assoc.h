/*
 * mb_objc_assoc.h — associated objects (agent C).
 *
 * objc_setAssociatedObject / objc_getAssociatedObject /
 * objc_removeAssociatedObjects keyed by (object, key).  Values follow the
 * objc_AssociationPolicy retain/copy/assign semantics; the table is
 * serialised with the runtime mutex and entries are dropped when the
 * object is destroyed.
 */
#ifndef MB_OBJC_ASSOC_H
#define MB_OBJC_ASSOC_H

#include <stdint.h>

/* objc_AssociationPolicy values (objc/runtime.h). */
enum {
    MB_OBJC_ASSOCIATION_ASSIGN = 0,
    MB_OBJC_ASSOCIATION_RETAIN_NONATOMIC = 1,
    MB_OBJC_ASSOCIATION_COPY_NONATOMIC = 3,
    MB_OBJC_ASSOCIATION_RETAIN = 0x301,
    MB_OBJC_ASSOCIATION_COPY = 0x303
};

void objc_setAssociatedObject(void *object, const void *key, void *value,
                              int policy);
void *objc_getAssociatedObject(void *object, const void *key);
void objc_removeAssociatedObjects(void *object);

/* Called from the runtime object cleanup path. */
void mb_objc_assoc_remove_all(void *object);

#endif
