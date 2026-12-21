/*
 * objc_protocol.c — Objective-C protocol runtime types (agent C, DC-E4 a).
 *
 * clang emits protocol_t structs into __objc_protolist (and class
 * baseProtocols lists / _OBJC_PROTOCOL_$_Name symbols) with the Apple
 * ObjC 2 layout in mb_objc_protocol.h.  Registration gives each protocol
 * the host Protocol class as isa, is idempotent, and recursively registers
 * adopted protocols.  Conformance checks walk the adopted-protocol graph
 * (protocol_conformsToProtocol, protocol_isEqual by name) and the
 * superclass chain's ro->baseProtocols (class_conformsToProtocol).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

#define MB_PROTOCOL_MAX 512
static mb_protocol_t *g_protocols[MB_PROTOCOL_MAX];
static int g_nprotocols;
static mb_class_t *g_protocol_class;

/* Name accessor: the plain protocol name (demangledName when the struct
 * carries it, else the mangledName field clang fills with the plain name). */
static const char *mb_proto_name(const mb_protocol_t *p) {
    if (!p) return NULL;
    if (p->size >= 88 && p->demangledName && p->demangledName[0])
        return p->demangledName;
    return p->mangledName;
}

static int mb_proto_registered(const mb_protocol_t *p) {
    for (int i = 0; i < g_nprotocols; i++)
        if (g_protocols[i] == p) return 1;
    return 0;
}

int mb_objc_protocols_init(void) {
    if (g_protocol_class) return 0;
    g_protocol_class = mb_objc_host_class_create(
        "Protocol", mb_foundation_nsobject_class(), 8, NULL);
    return g_protocol_class ? 0 : -1;
}

void *mb_objc_register_protocol(void *proto_v) {
    mb_protocol_t *p = (mb_protocol_t *)proto_v;
    if (!p) return NULL;
    if (!g_protocol_class) mb_objc_protocols_init();
    if (mb_proto_registered(p)) return p;
    if (g_nprotocols >= MB_PROTOCOL_MAX) return p;
    p->isa = (void *)g_protocol_class;
    g_protocols[g_nprotocols++] = p;
    if (p->protocols && p->protocols->count <= 256) {
        for (uintptr_t i = 0; i < p->protocols->count; i++) {
            void *adopted = p->protocols->list[i];
            if (adopted) mb_objc_register_protocol(adopted);
        }
    }
    return p;
}

int mb_objc_register_protocols(void *protolist) {
    mb_protocol_list_t *pl = (mb_protocol_list_t *)protolist;
    if (!pl) return 0;
    if (pl->count > 256) return -1;
    for (uintptr_t i = 0; i < pl->count; i++)
        if (pl->list[i]) mb_objc_register_protocol(pl->list[i]);
    return 0;
}

long mb_objc_protocol_count(void) { return (long)g_nprotocols; }

void *mb_objc_protocol_named(const char *name) {
    if (!name) return NULL;
    const char *n = name;
    static const char prefix[] = "_OBJC_PROTOCOL_$_";
    if (strncmp(n, prefix, sizeof(prefix) - 1) == 0) n += sizeof(prefix) - 1;
    for (int i = 0; i < g_nprotocols; i++) {
        const char *pn = mb_proto_name(g_protocols[i]);
        if (pn && strcmp(pn, n) == 0) return g_protocols[i];
        const char *mn = g_protocols[i]->mangledName;
        if (mn && strcmp(mn, n) == 0) return g_protocols[i];
    }
    return NULL;
}

void *objc_getProtocol(const char *name) {
    if (!name) return NULL;
    return mb_objc_protocol_named(name);
}

const char *protocol_getName(void *proto) {
    return mb_proto_name((const mb_protocol_t *)proto);
}

int protocol_isEqual(void *pa, void *pb) {
    if (pa == pb) return 1;
    if (!pa || !pb) return 0;
    const char *na = mb_proto_name((const mb_protocol_t *)pa);
    const char *nb = mb_proto_name((const mb_protocol_t *)pb);
    return na && nb && strcmp(na, nb) == 0;
}

int protocol_conformsToProtocol(void *proto_v, void *other_v) {
    mb_protocol_t *a = (mb_protocol_t *)proto_v;
    mb_protocol_t *b = (mb_protocol_t *)other_v;
    if (!a || !b) return 0;
    if (protocol_isEqual(a, b)) return 1;
    /* Breadth-first walk of adopted protocols, bounded and cycle-safe. */
    mb_protocol_t *queue[256];
    int head = 0, tail = 0;
    queue[tail++] = a;
    mb_protocol_t *seen[256];
    int nseen = 0;
    seen[nseen++] = a;
    while (head < tail) {
        mb_protocol_t *p = queue[head++];
        if (!p->protocols || p->protocols->count > 256) continue;
        for (uintptr_t i = 0; i < p->protocols->count; i++) {
            mb_protocol_t *q = (mb_protocol_t *)p->protocols->list[i];
            if (!q) continue;
            if (protocol_isEqual(q, b)) return 1;
            int dup = 0;
            for (int j = 0; j < nseen; j++)
                if (seen[j] == q) { dup = 1; break; }
            if (dup) continue;
            if (nseen >= 256 || tail >= 256) continue;
            seen[nseen++] = q;
            queue[tail++] = q;
        }
    }
    return 0;
}

int class_conformsToProtocol(void *cls_v, void *proto_v) {
    if (!cls_v || !proto_v) return 0;
    mb_class_t *c = (mb_class_t *)cls_v;
    for (int depth = 0; c && depth < 256; c = c->superclass, depth++) {
        mb_class_ro_t *ro = mb_objc_class_ro(c);
        if (!ro || !ro->baseProtocols) continue;
        mb_protocol_list_t *pl = (mb_protocol_list_t *)ro->baseProtocols;
        if (pl->count > 256) continue;
        for (uintptr_t i = 0; i < pl->count; i++) {
            void *q = pl->list[i];
            if (!q) continue;
            if (protocol_isEqual(q, proto_v) ||
                protocol_conformsToProtocol(q, proto_v))
                return 1;
        }
    }
    return 0;
}

int object_conformsToProtocol(void *obj, void *proto) {
    if (!obj || !proto) return 0;
    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls) return 0;
    /* A class object conforms through its class (its isa is a metaclass). */
    if (mb_objc_is_meta_class(cls))
        return class_conformsToProtocol(obj, proto);
    return class_conformsToProtocol(cls, proto);
}

/* Locate a method description in a protocol method_list_t (big or small
 * relative, same encoding as a class method list). */
static int mb_proto_find_method(const void *ml, const char *sel_name,
                                void **name_out, const char **types_out) {
    if (!ml || !sel_name) return 0;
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
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        const unsigned char *e = base + 8 + (size_t)i * entsize;
        const char *name = NULL;
        const char *types = NULL;
        if (small) {
            int32_t rn = 0, rt = 0;
            memcpy(&rn, e, 4);
            memcpy(&rt, e + 4, 4);
            if (flags & MB_ML_DIRECT_FLAG) {
                name = (const char *)(uintptr_t)((intptr_t)e + rn);
            } else {
                const char *slot = (const char *)(uintptr_t)(
                    (intptr_t)e + rn);
                name = slot ? *(const char *const *)slot : NULL;
            }
            types = (const char *)(uintptr_t)((intptr_t)(e + 4) + rt);
        } else {
            void *name_v = NULL, *types_v = NULL;
            memcpy(&name_v, e, 8);
            memcpy(&types_v, e + 8, 8);
            name = (const char *)name_v;
            types = (const char *)types_v;
        }
        if (name && strcmp(name, sel_name) == 0) {
            if (name_out) *name_out = (void *)mb_objc_intern_sel(name);
            if (types_out) *types_out = types;
            return 1;
        }
    }
    return 0;
}

mb_objc_method_desc_t protocol_getMethodDescription(void *proto, void *sel,
                                                     int isRequired,
                                                     int isInstance) {
    mb_objc_method_desc_t d;
    d.name = NULL;
    d.types = NULL;
    const mb_protocol_t *p = (const mb_protocol_t *)proto;
    if (!p || !sel) return d;
    void *ml = NULL;
    if (isInstance)
        ml = isRequired ? p->instanceMethods : p->optionalInstanceMethods;
    else
        ml = isRequired ? p->classMethods : p->optionalClassMethods;
    mb_proto_find_method(ml, (const char *)sel, &d.name, &d.types);
    return d;
}
