/*
 * ns_foundation_classes.c — idempotent Foundation class registration hook.
 *
 * Agent C's foundation_init.c already creates every in-scope Foundation
 * class pair through mb_objc_host_class_create(); this hook calls the
 * runtime's mb_objc_register_info() for each class/metaclass so the class
 * registry is explicitly populated (no duplicate class pair, no C edit).
 */
#define _GNU_SOURCE
#include <stdio.h>

#include "../mb_objc_class_bridge.h"
#include "../mb_objc.h"
#include "../mb_foundation.h"
#include "../objc_internal.h"

static const char *const g_foundation_class_names[] = {
    "NSObject", "NSString", "NSConstantString", "NSArray", "NSConstantArray",
    "NSMutableArray", "NSDictionary", "NSConstantDictionary",
    "NSMutableDictionary", "NSNumber", "NSConstantIntegerNumber",
    "NSConstantFloatNumber", "NSConstantDoubleNumber", "NSData",
    "NSException", "NSError", "NSThread", "NSRunLoop", NULL
};

int mb_objc_register_foundation_classes(void) {
    mb_objc_runtime_init();  /* runs mb_foundation_init() once */
    for (size_t i = 0; g_foundation_class_names[i]; i++) {
        const char *name = g_foundation_class_names[i];
        void *cls = objc_getClass(name);
        if (!cls) {
            fprintf(stderr, "mb-objc-bridge: Foundation class %s missing\n",
                    name);
            return 0;
        }
        mb_objc_register_info((mb_class_t *)cls);
        void *meta = objc_getMetaClass(name);
        if (meta) mb_objc_register_info((mb_class_t *)meta);
    }
    return 1;
}
