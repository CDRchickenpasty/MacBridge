/*
 * mb_objc_protocol.h — Objective-C protocol runtime types (agent C, DC-E4 a).
 *
 * Clang emits protocol_t objects into __objc_protolist (and the
 * _OBJC_PROTOCOL_$_Name symbols) with the Apple ObjC 2 layout below.  The
 * runtime registers them (mb_objc_register_protocol), gives them a Protocol
 * class as isa, and answers conformance and method-description queries.
 */
#ifndef MB_OBJC_PROTOCOL_H
#define MB_OBJC_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

typedef struct mb_protocol_list {
    uintptr_t count;
    void *list[];           /* protocol_t * adopted protocols */
} mb_protocol_list_t;

typedef struct mb_objc_method_desc {
    void *name;             /* SEL */
    const char *types;
} mb_objc_method_desc_t;

/* Layout matching clang's emitted protocol_t (verified in the T1 inventory). */
typedef struct mb_protocol {
    void *isa;                       /* Protocol class (set by the runtime) */
    const char *mangledName;
    mb_protocol_list_t *protocols;   /* adopted protocols */
    void *instanceMethods;           /* method_list_t * (required) */
    void *classMethods;              /* method_list_t * (required) */
    void *optionalInstanceMethods;   /* method_list_t * */
    void *optionalClassMethods;      /* method_list_t * */
    void *instanceProperties;        /* property_list_t * */
    uint32_t size;
    uint32_t flags;
    const char **extendedMethodTypes;
    const char *demangledName;
    void *classProperties;           /* property_list_t * */
} mb_protocol_t;

/* Runtime API (Apple protocol.h names). */
void *objc_getProtocol(const char *name);
const char *protocol_getName(void *proto);
int protocol_conformsToProtocol(void *proto, void *other);
int protocol_isEqual(void *proto, void *other);
int class_conformsToProtocol(void *cls, void *proto);
int object_conformsToProtocol(void *obj, void *proto);
/* Returns the { SEL name; const char *types } struct.  The name is delivered
 * in x0; the types word (x1) is a documented gap of the single-x0 shim-call
 * return path. */
mb_objc_method_desc_t protocol_getMethodDescription(void *proto, void *sel,
                                                     int isRequired,
                                                     int isInstance);

/* Registration (called by mb_objc_register_image; idempotent per protocol). */
void *mb_objc_register_protocol(void *proto);
void *mb_objc_protocol_named(const char *name);
void *mb_objc_protocol_class(void);
int mb_objc_protocols_init(void);

#endif
