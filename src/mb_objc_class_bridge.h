/*
 * mb_objc_class_bridge.h — D-owned bridge between the C AppKit/Foundation
 * implementations and agent C's Objective-C runtime (main 045fc0d).
 *
 * Registration is idempotent and must run before ObjC class symbols are
 * resolved by the loader (mb_objc_lookup_symbol) and before an ObjC guest
 * calls objc_msgSend.  Classes are created with the runtime's
 * objc_allocateClassPair/objc_registerClassPair (DD-E1 a); Foundation
 * classes already created by C's foundation_init.c are re-registered
 * idempotently through mb_objc_register_info (no duplicate class pair).
 *
 * No public runtime header is modified: mb_objc.h on 045fc0d exports
 * objc_allocateClassPair/objc_registerClassPair/sel_registerName but not
 * class_addMethod; the bridge calls mb_objc_register_info() /
 * mb_objc_info_add_method() from objc_internal.h for method addition
 * (reported as a C-side registration note in OBJC_COCOA_DESIGN.md).
 */
#ifndef MB_OBJC_CLASS_BRIDGE_H
#define MB_OBJC_CLASS_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One method definition for the runtime API registration path.
 * `selector` has no leading underscore; `types` is the ObjC type encoding
 * (its first non-qualifier character selects the host IMP return kind:
 * '@'/'#'/'^' for pointers, 'v' for void, 'q'/'Q'/'i'/'c' for integers,
 * 'd'/'f' for FP returns). */
typedef struct {
    const char *selector;
    const char *types;
    void *imp;              /* C function address (host IMP) */
} mb_objc_class_method_t;

/* Idempotent init hooks (also called lazily by the lookup helpers below).
 * mb_objc_register_foundation_classes: ensures every in-scope Foundation
 *   class is registered with the runtime (calls mb_objc_runtime_init and
 *   mb_objc_register_info; C already created the class pairs).
 * mb_objc_register_appkit_classes: creates + registers NSResponder,
 *   NSEvent, NSView, NSTextField, NSWindow, NSApplication via
 *   objc_allocateClassPair + per-method add + objc_registerClassPair.
 * Both return 1 on success, 0 on failure (never silent). */
int mb_objc_register_foundation_classes(void);
int mb_objc_register_appkit_classes(void);

/* Class/metaclass lookup for the loader's shim tables.
 * Handles `_OBJC_CLASS_$_<Name>` and `_OBJC_METACLASS_$_<Name>` for every
 * in-scope Foundation and AppKit class (and returns NULL for anything
 * else).  Registers the class sets lazily before answering. */
void *mb_objc_class_bridge_lookup_symbol(const char *name);
void *mb_objc_class_bridge_class_named(const char *name);

/* Thin wrapper over the runtime's method table: adds an instance or
 * class method (is_class_method != 0 -> metaclass) to an existing class
 * pair.  Returns 1 on success, 0 on failure.  `selector` has no leading
 * underscore; the selector is interned by the runtime. */
int mb_objc_class_bridge_add_method(void *cls, const char *selector,
                                    const char *types, void *imp,
                                    int is_class_method);

/* Create a class pair with a superclass (by name; must already be
 * registered) and register it with the runtime.  `instance_extra` is the
 * extra instance size beyond the superclass (wrapper fields).
 * Returns the class pointer or NULL; never duplicates an existing name. */
void *mb_objc_class_bridge_create_class(const char *name,
                                        const char *super_name,
                                        size_t instance_extra);
int mb_objc_class_bridge_add_methods(void *cls,
                                     const mb_objc_class_method_t *methods,
                                     size_t count, int is_class_method);

/* Readiness probe: 1 after both registration hooks completed. */
int mb_objc_class_bridge_ready(void);

#ifdef __cplusplus
}
#endif

#endif /* MB_OBJC_CLASS_BRIDGE_H */
