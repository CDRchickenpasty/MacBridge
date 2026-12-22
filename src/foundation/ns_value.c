/*
 * ns_value.c — NSValue (raw bytes + ObjC type encoding) and the small
 * ObjC type-size walker used to size geometry values (agent H, Wave 3).
 *
 * Supported encodings: scalar/pointer types and structs/arrays of them
 * (AAPCS64 natural alignment).  The type string and bytes live in the
 * guest arena.  Keyed archiving of NSValue lives in ns_keyed_archiver.c
 * (NS.special point/size/rect strings, NS.value/NS.objCType generic).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define VAL_MAX_TYPE 4096
#define VAL_MAX_SIZE (64u * 1024u)

typedef struct {
    mb_class_t *isa;
    char *type;
    uint8_t *bytes;
    uint64_t size;
} val_obj_t;

static mb_class_t *g_value_cls;

static const char *val_skip_qual(const char *p) {
    while (*p == 'r' || *p == 'n' || *p == 'N' || *p == 'o' ||
           *p == 'O' || *p == 'R' || *p == 'V')
        p++;
    return p;
}

static int val_parse_type(const char **pp, size_t *size, size_t *align,
                          int depth);

static int val_parse_struct(const char **pp, size_t *size, size_t *align,
                            int depth) {
    const char *p = *pp; /* points at '{' */
    p++;
    while (*p && *p != '=' && *p != '}') p++;
    if (*p == '}') { *pp = p + 1; *size = 0; *align = 1; return 0; }
    if (*p != '=') return -1;
    p++;
    size_t off = 0, maxa = 1, count = 0;
    while (*p && *p != '}') {
        while (*p == '"') {
            p++;
            while (*p && *p != '"') p++;
            if (*p != '"') return -1;
            p++;
        }
        while (*p >= '0' && *p <= '9') p++;
        size_t fs = 0, fa = 1;
        if (val_parse_type(&p, &fs, &fa, depth + 1) != 0) return -1;
        if (fa < 1) fa = 1;
        if (off % fa) off += fa - (off % fa);
        if (fs > VAL_MAX_SIZE || off > VAL_MAX_SIZE - fs) return -1;
        off += fs;
        if (fa > maxa) maxa = fa;
        count++;
    }
    if (*p != '}') return -1;
    p++;
    if (off % maxa) off += maxa - (off % maxa);
    *pp = p;
    *size = off;
    *align = maxa;
    (void)count;
    return 0;
}

static int val_parse_type(const char **pp, size_t *size, size_t *align,
                          int depth) {
    if (!pp || !*pp || depth > 32) return -1;
    const char *p = val_skip_qual(*pp);
    if (!*p) return -1;
    char c = *p;
    if (c == 'c' || c == 'C' || c == 'B') { *size = 1; *align = 1; p++; }
    else if (c == 's' || c == 'S') { *size = 2; *align = 2; p++; }
    else if (c == 'i' || c == 'I' || c == 'f') { *size = 4; *align = 4; p++; }
    else if (c == 'l' || c == 'L' || c == 'q' || c == 'Q' || c == 'd' ||
             c == '@' || c == '#' || c == ':' || c == '*') {
        *size = 8; *align = 8; p++;
    } else if (c == '?') {
        *size = 8; *align = 8; p++;
    } else if (c == '^') {
        p++;
        const char *q = p;
        size_t s2 = 0, a2 = 1;
        if (*q && *q != '}' && *q != ')' && *q != ']') {
            if (val_parse_type(&q, &s2, &a2, depth + 1) != 0) {
                while (*q && *q != '}' && *q != ')' && *q != ']') q++;
            }
            p = q;
            (void)s2;
            (void)a2;
        }
        *size = 8; *align = 8;
    } else if (c == '{') {
        if (val_parse_struct(&p, size, align, depth) != 0) return -1;
    } else if (c == '[') {
        p++;
        uint64_t n = 0;
        if (!(*p >= '0' && *p <= '9')) return -1;
        while (*p >= '0' && *p <= '9') {
            n = n * 10 + (uint64_t)(*p - '0');
            if (n > VAL_MAX_SIZE) return -1;
            p++;
        }
        size_t es = 0, ea = 1;
        if (val_parse_type(&p, &es, &ea, depth + 1) != 0) return -1;
        if (*p != ']') return -1;
        p++;
        if (es && n > VAL_MAX_SIZE / es) return -1;
        *size = es * (size_t)n;
        *align = ea < 1 ? 1 : ea;
    } else if (c == '(') {
        p++;
        size_t maxs = 0, maxa = 1;
        while (*p && *p != ')') {
            size_t fs = 0, fa = 1;
            if (val_parse_type(&p, &fs, &fa, depth + 1) != 0) return -1;
            if (fs > maxs) maxs = fs;
            if (fa > maxa) maxa = fa;
        }
        if (*p != ')') return -1;
        p++;
        if (maxs % maxa) maxs += maxa - (maxs % maxa);
        *size = maxs;
        *align = maxa;
    } else if (c == 'v') {
        *size = 0; *align = 1; p++;
    } else {
        return -1;
    }
    *pp = p;
    return 0;
}

int mb_h_io_value_type_size(const char *type, size_t *size_out) {
    if (size_out) *size_out = 0;
    if (!type) return 0;
    if (strlen(type) > VAL_MAX_TYPE) return 0;
    const char *p = type;
    size_t size = 0, align = 1;
    if (val_parse_type(&p, &size, &align, 0) != 0) return 0;
    p = val_skip_qual(p);
    if (*p) return 0;
    if (size > VAL_MAX_SIZE) return 0;
    if (size_out) *size_out = size;
    return 1;
}

static mb_class_t *val_cls(void) {
    if (!g_value_cls) mb_h_io_register_value();
    return g_value_cls;
}

int mb_h_io_is_value(void *obj) {
    if (!obj || !val_cls()) return 0;
    return object_getClass(obj) == (void *)g_value_cls ? 1 : 0;
}

int mb_h_io_value_get(void *obj, const uint8_t **bytes, size_t *size,
                      const char **type) {
    if (!obj || !mb_h_io_is_value(obj)) return 0;
    val_obj_t *v = (val_obj_t *)obj;
    if (bytes) *bytes = v->bytes;
    if (size) *size = (size_t)v->size;
    if (type) *type = v->type;
    return 1;
}

void *mb_h_io_value_new_raw(const char *type, const uint8_t *bytes,
                            size_t size) {
    if (!type) return NULL;
    size_t want = 0;
    if (!mb_h_io_value_type_size(type, &want)) return NULL;
    if (want != size || want > VAL_MAX_SIZE) return NULL;
    mb_class_t *cls = val_cls();
    if (!cls) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    val_obj_t *v = (val_obj_t *)obj;
    size_t tlen = strlen(type);
    char *g = (char *)mb_objc_guest_alloc(tlen + 1);
    if (!g) { objc_release(obj); return NULL; }
    memcpy(g, type, tlen + 1);
    v->type = g;
    size_t cap = want ? want : 1;
    uint8_t *b = (uint8_t *)mb_objc_guest_alloc(cap);
    if (!b) { objc_release(obj); return NULL; }
    if (want && bytes) memcpy(b, bytes, want);
    v->bytes = b;
    v->size = want;
    return objc_autorelease(obj);
}

static u64 val_value_with_bytes(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    const char *type = (const char *)(uintptr_t)a3;
    if (!a2 || !type) return 0;
    size_t size = 0;
    if (!mb_h_io_value_type_size(type, &size)) return 0;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = val_cls();
    if (!cls) return 0;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return 0;
    val_obj_t *v = (val_obj_t *)obj;
    size_t tlen = strlen(type);
    char *g = (char *)mb_objc_guest_alloc(tlen + 1);
    if (!g) { objc_release(obj); return 0; }
    memcpy(g, type, tlen + 1);
    v->type = g;
    uint8_t *b = (uint8_t *)mb_objc_guest_alloc(size ? size : 1);
    if (!b) { objc_release(obj); return 0; }
    if (size) memcpy(b, (const void *)(uintptr_t)a2, size);
    v->bytes = b;
    v->size = size;
    return U(objc_autorelease(obj));
}

static u64 val_value_with_pointer(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    uint64_t p = a2;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = val_cls();
    if (!cls) return 0;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return 0;
    val_obj_t *v = (val_obj_t *)obj;
    char *g = (char *)mb_objc_guest_alloc(4);
    if (!g) { objc_release(obj); return 0; }
    memcpy(g, "^v", 3);
    v->type = g;
    uint8_t *b = (uint8_t *)mb_objc_guest_alloc(8);
    if (!b) { objc_release(obj); return 0; }
    memcpy(b, &p, 8);
    v->bytes = b;
    v->size = 8;
    return U(objc_autorelease(obj));
}

static u64 val_value_with_range(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    uint64_t range[2];
    range[0] = a2;
    range[1] = a3;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = val_cls();
    if (!cls) return 0;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return 0;
    val_obj_t *v = (val_obj_t *)obj;
    const char *t = "{_NSRange=QQ}";
    size_t tlen = strlen(t);
    char *g = (char *)mb_objc_guest_alloc(tlen + 1);
    if (!g) { objc_release(obj); return 0; }
    memcpy(g, t, tlen + 1);
    v->type = g;
    uint8_t *b = (uint8_t *)mb_objc_guest_alloc(16);
    if (!b) { objc_release(obj); return 0; }
    memcpy(b, range, 16);
    v->bytes = b;
    v->size = 16;
    return U(objc_autorelease(obj));
}

static u64 val_get_value(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    val_obj_t *v = (val_obj_t *)P(self);
    void *dst = P(a2);
    if (!v || !dst || object_getClass(P(self)) != (void *)val_cls()) return 0;
    if (v->size && v->bytes) memcpy(dst, v->bytes, (size_t)v->size);
    return 0;
}

static u64 val_objc_type(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    val_obj_t *v = (val_obj_t *)P(self);
    if (!v || object_getClass(P(self)) != (void *)val_cls()) return 0;
    return U(v->type ? v->type : "");
}

static u64 val_pointer_value(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    val_obj_t *v = (val_obj_t *)P(self);
    if (!v || !v->bytes || v->size < 8 || !v->type) return 0;
    if (v->type[0] != '^' && v->type[0] != '*') return 0;
    uint64_t p = 0;
    memcpy(&p, v->bytes, 8);
    return p;
}

static u64 val_is_equal(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other) return 0;
    if (other == P(self)) return 1;
    if (!mb_h_io_is_value(other)) return 0;
    val_obj_t *a = (val_obj_t *)P(self), *b = (val_obj_t *)other;
    if (!a->type || !b->type || strcmp(a->type, b->type) != 0) return 0;
    if (a->size != b->size) return 0;
    if (a->size == 0) return 1;
    return memcmp(a->bytes, b->bytes, (size_t)a->size) == 0 ? 1 : 0;
}

static const mb_host_method_t *value_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"getValue:", "v24@0:8^v16", (void *)val_get_value},
        {"objCType", "*16@0:8", (void *)val_objc_type},
        {"pointerValue", "*16@0:8", (void *)val_pointer_value},
        {"isEqual:", "c24@0:8@16", (void *)val_is_equal},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *value_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"valueWithBytes:objCType:", "@32@0:8*16*24",
         (void *)val_value_with_bytes},
        {"valueWithPointer:", "@24@0:8*16", (void *)val_value_with_pointer},
        {"valueWithRange:", "@40@0:8QQ16", (void *)val_value_with_range},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_register_value(void) {
    if (g_value_cls) return g_value_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_value_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSValue", (void *)super, 32, value_instance_methods(),
        value_class_methods());
    return g_value_cls;
}

void *NSValue_class(void) {
    return (void *)mb_h_io_register_value();
}
