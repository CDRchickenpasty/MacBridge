/*
 * objc_categories.c — parse __objc_catlist and attach category methods to
 * the target class (instance methods) and metaclass (class methods).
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

int mb_objc_attach_categories(void) {
    void *img = NULL;
    extern void *mb_objc_bootstrap_image(void);
    img = mb_objc_bootstrap_image();
    if (!img) return 0;
    uint64_t addr = 0, size = 0;
    if (mb_objc_find_macho_section(img, "__DATA", "__objc_catlist",
                                   &addr, &size) != 0 &&
        mb_objc_find_macho_section(img, "__DATA_CONST", "__objc_catlist",
                                   &addr, &size) != 0)
        return 0;
    int seq = 0;
    for (uint64_t off = 0; off + 8 <= size; off += 8) {
        mb_category_t *cat = *(mb_category_t **)(uintptr_t)(addr + off);
        if (!cat || !cat->cls) continue;
        seq++;
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objc: category %s -> %s im=%p cm=%p\n",
                    cat->name ? cat->name : "?",
                    cat->cls ? class_getName(cat->cls) : "?",
                    cat->instance_methods, cat->class_methods);
        mb_class_info_t *ci = mb_objc_register_info(cat->cls);
        if (ci && cat->instance_methods)
            mb_objc_parse_method_list(ci, cat->instance_methods, 1, 1, seq);
        if (cat->cls->isa) {
            mb_class_info_t *mi = mb_objc_register_info(cat->cls->isa);
            if (mi && cat->class_methods)
                mb_objc_parse_method_list(mi, cat->class_methods, 1, 1, seq);
        }
    }
    return 0;
}
