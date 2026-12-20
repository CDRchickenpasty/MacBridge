/*
 * objc_methods.c — method list parsing (big and small relative method
 * lists), method lookup and method introspection.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

typedef struct {
    uint32_t entsizeAndFlags;
    uint32_t count;
} mb_method_list_raw_t;

int mb_objc_parse_method_list(mb_class_info_t *info, const void *ml,
                              int guest, int category, int seq) {
    if (!info || !ml) return -1;
    const unsigned char *base = (const unsigned char *)ml;
    uint32_t eflags = 0, count = 0;
    memcpy(&eflags, base, 4);
    memcpy(&count, base + 4, 4);
    uint32_t entsize = eflags & 0x0000fffcU;
    uint32_t flags = eflags & MB_ML_FLAG_MASK;
    int small = (flags & MB_ML_SMALL_FLAG) != 0;
    if (small && entsize == 0) entsize = 12;
    if (!small && entsize == 0) entsize = 24;
    if (count > 4096 || entsize < (small ? 12u : 24u) || entsize > 256)
        return -1;
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "objc: methods %s flags=%08x entsize=%u count=%u small=%d\n",
                info->name ? info->name : "?", eflags, entsize, count, small);
    for (uint32_t i = 0; i < count; i++) {
        const unsigned char *e = base + 8 + (size_t)i * entsize;
        const char *name = NULL;
        const char *types = NULL;
        void *imp = NULL;
        if (small) {
            int32_t rn = 0, rt = 0, ri = 0;
            memcpy(&rn, e, 4);
            memcpy(&rt, e + 4, 4);
            memcpy(&ri, e + 8, 4);
            const unsigned char *name_field = e;
            const unsigned char *types_field = e + 4;
            const unsigned char *imp_field = e + 8;
            if (flags & MB_ML_DIRECT_FLAG) {
                name = (const char *)(uintptr_t)((intptr_t)name_field + rn);
            } else {
                const char *slot = (const char *)(uintptr_t)(
                    (intptr_t)name_field + rn);
                name = slot ? *(const char *const *)slot : NULL;
            }
            types = (const char *)(uintptr_t)((intptr_t)types_field + rt);
            imp = (void *)(uintptr_t)((intptr_t)imp_field + ri);
        } else {
            void *name_v = NULL, *types_v = NULL, *imp_v = NULL;
            memcpy(&name_v, e, 8);
            memcpy(&types_v, e + 8, 8);
            memcpy(&imp_v, e + 16, 8);
            name = (const char *)name_v;
            types = (const char *)types_v;
            imp = imp_v;
        }
        if (!name) continue;
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "objc:  method %s types=%s\n", name,
                    types ? types : "(null)");
        mb_objc_info_add_method(info, name, types, imp,
                                guest ? MB_IMP_GUEST : MB_IMP_HOST_NORMAL,
                                category, seq);
    }
    return 0;
}

mb_method_entry_t *mb_objc_lookup_method_entry(mb_class_t *start,
                                               const char *sel_name) {
    if (!start || !sel_name) return NULL;
    const char *sel = mb_objc_intern_sel(sel_name);
    int guard = 0;
    for (mb_class_t *c = start; c && guard < 512; c = c->superclass, guard++) {
        mb_class_info_t *info = mb_objc_register_info(c);
        if (!info) continue;
        for (mb_method_entry_t *e = info->methods; e; e = e->next) {
            if (e->name == sel || strcmp(e->name, sel_name) == 0)
                return e;
        }
    }
    return NULL;
}

void *class_getInstanceMethod(void *cls, void *sel) {
    if (!cls || !sel) return NULL;
    return mb_objc_lookup_method_entry((mb_class_t *)cls, (const char *)sel);
}

void *class_getClassMethod(void *cls, void *sel) {
    if (!cls || !sel) return NULL;
    mb_class_t *c = (mb_class_t *)cls;
    return mb_objc_lookup_method_entry(c->isa ? c->isa : c, (const char *)sel);
}

void *class_getMethodImplementation(void *cls, void *sel) {
    mb_method_entry_t *m = (mb_method_entry_t *)class_getInstanceMethod(cls, sel);
    return m ? m->imp : NULL;
}

int object_respondsToSelector(void *obj, void *sel) {
    if (!obj || !sel) return 0;
    mb_class_t *cls = *(mb_class_t **)obj;
    mb_class_t *start = mb_objc_is_meta_class(cls) ? cls : cls;
    return mb_objc_lookup_method_entry(start, (const char *)sel) != NULL;
}

const char *method_getTypeEncoding(void *method) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    return m ? m->types : NULL;
}

void *method_getName(void *method) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    return m ? (void *)m->name : NULL;
}

void *method_getImplementation(void *method) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    return m ? m->imp : NULL;
}
