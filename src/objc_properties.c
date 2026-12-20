/*
 * objc_properties.c — ivar list lookup and runtime ivar access.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

typedef struct {
    int32_t *offset;
    const char *name;
    const char *type;
    uint32_t alignment_raw;
    uint32_t size;
} mb_ivar_t;

typedef struct {
    uint32_t entsize;
    uint32_t count;
    mb_ivar_t ivars[];
} mb_ivar_list_t;

void mb_objc_properties_init(void) { }

static mb_ivar_t *mb_ivar_in_class(mb_class_t *cls, const char *name) {
    mb_class_ro_t *ro = mb_objc_class_ro(cls);
    if (!ro || !ro->ivars) return NULL;
    mb_ivar_list_t *list = (mb_ivar_list_t *)ro->ivars;
    if (list->entsize < sizeof(mb_ivar_t) || list->count > 4096) return NULL;
    for (uint32_t i = 0; i < list->count; i++) {
        mb_ivar_t *iv = &list->ivars[i];
        if (iv->name && strcmp(iv->name, name) == 0) return iv;
    }
    return NULL;
}

void *mb_objc_ivar_list_find(mb_class_t *cls, const char *name) {
    if (!cls || !name) return NULL;
    int guard = 0;
    for (mb_class_t *c = cls; c && guard < 512; c = c->superclass, guard++) {
        mb_ivar_t *iv = mb_ivar_in_class(c, name);
        if (iv) return iv;
    }
    return NULL;
}

void *class_getInstanceVariable(void *cls, const char *name) {
    return mb_objc_ivar_list_find((mb_class_t *)cls, name);
}

long mb_objc_ivar_offset(void *ivar) {
    mb_ivar_t *iv = (mb_ivar_t *)ivar;
    if (!iv || !iv->offset) return 0;
    return (long)*(iv->offset);
}

void *object_getIvar(void *obj, void *ivar) {
    if (!obj || !ivar) return NULL;
    long off = mb_objc_ivar_offset(ivar);
    if (off < 0) return NULL;
    void *v = NULL;
    memcpy(&v, (char *)obj + off, sizeof(v));
    return v;
}

void object_setIvar(void *obj, void *ivar, void *value) {
    if (!obj || !ivar) return;
    long off = mb_objc_ivar_offset(ivar);
    if (off < 0) return;
    memcpy((char *)obj + off, &value, sizeof(value));
}
