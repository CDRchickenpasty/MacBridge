/*
 * objc_categories.c — parse __objc_catlist and attach category methods to
 * the target class (instance methods) and metaclass (class methods).
 *
 * Categories attach after the class's own methods (category methods
 * override base methods); a single global sequence counter orders
 * categories across images so later categories win over earlier ones.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

typedef struct {
    const char *name;
    mb_class_t *cls;
    void *instance_methods;
    void *class_methods;
    void *protocols;
    void *properties;
    void *class_properties;
    uint32_t size;
    uint32_t reserved;
} mb_category_t;

static int g_category_seq;

int mb_objc_attach_categories_at(uint64_t addr, uint64_t count) {
    if (!addr && count) return -1;
    for (uint64_t i = 0; i < count; i++) {
        mb_category_t *cat = *(mb_category_t *const *)(uintptr_t)(addr + i * 8);
        if (!cat || !cat->cls) continue;
        g_category_seq++;
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objc: category %s -> %s im=%p cm=%p\n",
                    cat->name ? cat->name : "?",
                    cat->cls ? class_getName(cat->cls) : "?",
                    cat->instance_methods, cat->class_methods);
        mb_class_info_t *ci = mb_objc_register_info(cat->cls);
        if (ci && cat->instance_methods)
            mb_objc_parse_method_list(ci, cat->instance_methods, 1, 1,
                                      g_category_seq);
        if (cat->cls->isa) {
            mb_class_info_t *mi = mb_objc_register_info(cat->cls->isa);
            if (mi && cat->class_methods)
                mb_objc_parse_method_list(mi, cat->class_methods, 1, 1,
                                          g_category_seq);
        }
        if (cat->protocols) mb_objc_register_protocols(cat->protocols);
    }
    return 0;
}

int mb_objc_attach_categories(void) {
    void *img = mb_objc_bootstrap_image();
    uint64_t addr = 0, count = 0;
    if (mb_objc_catlist(img, img, &addr, &count) != 0) return 0;
    if (!addr || !count) return 0;
    return mb_objc_attach_categories_at(addr, count);
}
