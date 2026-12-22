/*
 * objc_swizzle.c — runtime method replacement and introspection
 * (agent C, Wave 3, DC3.7 a).
 *
 * class_addMethod / class_replaceMethod / method_setImplementation /
 * method_exchangeImplementations mutate the runtime's method entries;
 * class_getInstanceMethod / class_getClassMethod /
 * class_getMethodImplementation / method_getTypeEncoding /
 * method_getName expose them.  A new IMP is classified as a guest IMP
 * when its address lies in an executable segment of the main image;
 * otherwise the IMP kind comes from the type encoding (host normal /
 * double / float).  object_setClass switches the object's isa.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_invocation.h"

void *class_getMethodImplementation_stret(void *cls, void *sel) {
    return class_getMethodImplementation(cls, sel);
}

int class_addMethod(void *cls, void *sel, void *imp, const char *types) {
    if (!cls || !sel || !imp) return 0;
    mb_class_t *c = (mb_class_t *)cls;
    mb_class_info_t *info = mb_objc_register_info(c);
    if (!info) return 0;
    const char *name = (const char *)sel;
    if (mb_objc_info_find_method(info, name)) return 0;
    int kind = mb_objc_imp_kind_for(imp, types);
    mb_objc_info_add_method(info, name, types ? types : "", imp, kind, 0, 0);
    return 1;
}

void *class_replaceMethod(void *cls, void *sel, void *imp, const char *types) {
    if (!cls || !sel || !imp) return NULL;
    mb_class_t *c = (mb_class_t *)cls;
    mb_class_info_t *info = mb_objc_register_info(c);
    if (!info) return NULL;
    const char *name = (const char *)sel;
    mb_method_entry_t *e = mb_objc_info_find_method(info, name);
    if (e) {
        void *old = e->imp;
        e->imp = imp;
        e->imp_kind = mb_objc_imp_kind_for(imp, types ? types : e->types);
        return old;
    }
    int kind = mb_objc_imp_kind_for(imp, types);
    mb_objc_info_add_method(info, name, types ? types : "", imp, kind, 0, 0);
    return NULL;
}

void *method_setImplementation(void *method, void *imp) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    if (!m || !imp) return m ? m->imp : NULL;
    void *old = m->imp;
    m->imp = imp;
    m->imp_kind = mb_objc_imp_kind_for(imp, m->types);
    return old;
}

void method_exchangeImplementations(void *m1, void *m2) {
    mb_method_entry_t *a = (mb_method_entry_t *)m1;
    mb_method_entry_t *b = (mb_method_entry_t *)m2;
    if (!a || !b) return;
    void *ti = a->imp;
    int tk = a->imp_kind;
    a->imp = b->imp;
    a->imp_kind = b->imp_kind;
    b->imp = ti;
    b->imp_kind = tk;
}

unsigned method_getNumberOfArguments(void *method) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    if (!m || !m->types) return 0;
    unsigned n = 0;
    for (int i = 1; i < 64; i++) {
        char buf[8];
        if (mb_objc_type_encoding_at(m->types, i, buf, sizeof(buf)) != 0)
            break;
        n++;
    }
    return n;
}

void method_getArgumentType(void *method, unsigned index, char *dst,
                            size_t dst_len) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    if (!dst || dst_len == 0) return;
    dst[0] = '\0';
    if (!m || !m->types) return;
    (void)mb_objc_type_encoding_at(m->types, (int)index + 1, dst, dst_len);
}

void method_getReturnType(void *method, char *dst, size_t dst_len) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    if (!dst || dst_len == 0) return;
    dst[0] = '\0';
    if (!m || !m->types) return;
    (void)mb_objc_type_encoding_at(m->types, 0, dst, dst_len);
}

char *method_copyArgumentType(void *method, unsigned index) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    if (!m || !m->types) return NULL;
    char buf[128];
    if (mb_objc_type_encoding_at(m->types, (int)index + 1, buf,
                                 sizeof(buf)) != 0)
        return NULL;
    char *r = (char *)malloc(strlen(buf) + 1);
    if (r) strcpy(r, buf);
    return r;
}

char *method_copyReturnType(void *method) {
    mb_method_entry_t *m = (mb_method_entry_t *)method;
    if (!m || !m->types) return NULL;
    char buf[128];
    if (mb_objc_type_encoding_at(m->types, 0, buf, sizeof(buf)) != 0)
        return NULL;
    char *r = (char *)malloc(strlen(buf) + 1);
    if (r) strcpy(r, buf);
    return r;
}

void *object_setClass(void *obj, void *cls) {
    if (!obj) return NULL;
    mb_class_t *old = *(mb_class_t **)obj;
    *(mb_class_t **)obj = (mb_class_t *)cls;
    return old;
}
