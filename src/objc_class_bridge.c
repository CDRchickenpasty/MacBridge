/*
 * objc_class_bridge.c — D-owned class registration bridge to agent C's
 * Objective-C runtime (main 045fc0d).
 *
 * Uses the runtime's class-pair APIs and internal method tables; no A/B/C
 * file is edited.  Foundation classes are re-registered idempotently
 * (C's foundation_init.c already created them); AppKit classes are created
 * with objc_allocateClassPair + per-method add + objc_registerClassPair.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mb_objc_class_bridge.h"
#include "mb_objc.h"
#include "objc_internal.h"

static int imp_kind_for_types(const char *types) {
    if (!types) return MB_IMP_HOST_NORMAL;
    while (*types == 'r' || *types == 'n' || *types == 'N' ||
           *types == 'o' || *types == 'O' || *types == 'R' || *types == 'V')
        types++;
    while (*types >= '0' && *types <= '9') types++;
    if (*types == 'd') return MB_IMP_HOST_DOUBLE;
    if (*types == 'f') return MB_IMP_HOST_FLOAT;
    return MB_IMP_HOST_NORMAL;
}

void *mb_objc_class_bridge_class_named(const char *name) {
    if (!name) return NULL;
    mb_objc_register_foundation_classes();
    mb_objc_register_appkit_classes();
    return objc_getClass(name);
}

void *mb_objc_class_bridge_lookup_symbol(const char *name) {
    if (!name) return NULL;
    static const char class_prefix[] = "_OBJC_CLASS_$_";
    static const char meta_prefix[] = "_OBJC_METACLASS_$_";
    int meta = 0;
    const char *cname = NULL;
    if (strncmp(name, class_prefix, sizeof(class_prefix) - 1) == 0) {
        cname = name + sizeof(class_prefix) - 1;
    } else if (strncmp(name, meta_prefix, sizeof(meta_prefix) - 1) == 0) {
        cname = name + sizeof(meta_prefix) - 1;
        meta = 1;
    } else {
        return NULL;
    }
    mb_objc_register_foundation_classes();
    mb_objc_register_appkit_classes();
    mb_class_t *cls = (mb_class_t *)mb_foundation_class_named(cname);
    if (!cls) cls = (mb_class_t *)objc_getClass(cname);
    if (!cls) return NULL;
    if (!meta) return cls;
    return cls->isa ? (void *)cls->isa : NULL;
}

int mb_objc_class_bridge_add_method(void *cls, const char *selector,
                                    const char *types, void *imp,
                                    int is_class_method) {
    if (!cls || !selector || !selector[0] || !imp) return 0;
    mb_objc_runtime_init();
    mb_class_t *c = (mb_class_t *)cls;
    mb_class_t *target = is_class_method && c->isa ? c->isa : c;
    mb_class_info_t *info = mb_objc_register_info(target);
    if (!info) return 0;
    if (mb_objc_info_find_method(info, selector)) return 1;
    mb_objc_info_add_method(info, selector, types ? types : "", imp,
                            imp_kind_for_types(types), 0, 0);
    return mb_objc_info_find_method(info, selector) != NULL;
}

int mb_objc_class_bridge_add_methods(void *cls,
                                     const mb_objc_class_method_t *methods,
                                     size_t count, int is_class_method) {
    if (!cls || (!methods && count)) return 0;
    for (size_t i = 0; i < count; i++) {
        if (!methods[i].selector || !methods[i].imp) {
            fprintf(stderr, "mb-objc-bridge: null method entry %zu on %s\n",
                    i, class_getName(cls));
            return 0;
        }
        if (!mb_objc_class_bridge_add_method(cls, methods[i].selector,
                                             methods[i].types,
                                             methods[i].imp,
                                             is_class_method)) {
            fprintf(stderr, "mb-objc-bridge: cannot add -%s to %s\n",
                    methods[i].selector, class_getName(cls));
            return 0;
        }
    }
    return 1;
}

void *mb_objc_class_bridge_create_class(const char *name,
                                        const char *super_name,
                                        size_t instance_extra) {
    if (!name || !name[0] || !super_name || !super_name[0]) return NULL;
    mb_objc_register_foundation_classes();
    void *super = objc_getClass(super_name);
    if (!super) {
        fprintf(stderr, "mb-objc-bridge: superclass %s for %s not found\n",
                super_name, name);
        return NULL;
    }
    void *existing = objc_getClass(name);
    if (existing) return existing;
    void *cls = objc_allocateClassPair(super, name, instance_extra);
    if (!cls) {
        fprintf(stderr, "mb-objc-bridge: objc_allocateClassPair(%s, %s) failed\n",
                name, super_name);
        return NULL;
    }
    objc_registerClassPair(cls);
    return cls;
}

int mb_objc_class_bridge_ready(void) {
    return objc_getClass("NSObject") != NULL &&
           objc_getClass("NSApplication") != NULL &&
           objc_getClass("NSWindow") != NULL &&
           objc_getClass("NSTextField") != NULL;
}
