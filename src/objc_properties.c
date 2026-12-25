/*
 * objc_properties.c — @property runtime support (agent C, DC-E3 a):
 * ivar list lookup, property_list_t parsing, accessor synthesis for
 * properties without compiler-emitted methods (e.g. @dynamic), the
 * objc_getProperty/objc_setProperty runtime entry points and property
 * introspection (class_getProperty, class_copyPropertyList,
 * property_getName/Attributes, class_getClassProperty).
 *
 * Synthesis runs during class registration (mb_objc_property_synthesize),
 * so synthesized accessors are installed before the first message send /
 * +initialize.  Attributes parsed: T R C & W N D G<getter> S<setter>
 * V<ivar>.  The ivar is looked up by V or the default `_<name>`; without a
 * matching ivar the property is not synthesized (normal nil/0 lookup).
 * Accessor dispatch is keyed by (class, selector) in a small table and
 * walks the receiver class chain; strong/copy/weak/atomic semantics follow
 * ARC: getters return a retained +0 (autoreleased) value, setters retain
 * or copy the new value before releasing the old one, atomic forms
 * serialize through a dedicated mutex (never nesting the runtime mutex in
 * the reverse order).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

/* ------------------------------------------------------------------ ivars */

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

/* -------------------------------------------------------------- property_t */

typedef struct {
    const char *name;
    const char *attributes;
} mb_property_t;

static int mb_prop_list(const void *pl, uint32_t *entsize_out,
                        uint32_t *count_out) {
    if (!pl) return -1;
    uint32_t raw = 0, count = 0;
    memcpy(&raw, pl, 4);
    memcpy(&count, (const unsigned char *)pl + 4, 4);
    uint32_t entsize = raw & 0x0000fffcU;
    if (entsize < sizeof(mb_property_t) || entsize > 256 || count > 4096)
        return -1;
    if (entsize_out) *entsize_out = entsize;
    if (count_out) *count_out = count;
    return 0;
}

static const unsigned char *mb_prop_entry(const void *pl, uint32_t entsize,
                                           uint32_t i) {
    return (const unsigned char *)pl + 8 + (size_t)i * entsize;
}

static int mb_prop_at(const void *pl, uint32_t entsize, uint32_t i,
                      const char **name, const char **attr) {
    const unsigned char *e = mb_prop_entry(pl, entsize, i);
    void *n = NULL, *a = NULL;
    memcpy(&n, e, sizeof(n));
    memcpy(&a, e + sizeof(void *), sizeof(a));
    if (name) *name = (const char *)n;
    if (attr) *attr = (const char *)a;
    return (n && a) ? 0 : -1;
}

static void *mb_prop_find_own(mb_class_t *cls, const char *name) {
    if (!cls || !name) return NULL;
    mb_class_ro_t *ro = mb_objc_class_ro(cls);
    if (!ro) return NULL;
    const void *pl = ro->baseProperties;
    uint32_t es = 0, count = 0;
    if (mb_prop_list(pl, &es, &count) != 0) return NULL;
    for (uint32_t i = 0; i < count; i++) {
        const char *pn = NULL, *pa = NULL;
        if (mb_prop_at(pl, es, i, &pn, &pa) != 0) continue;
        if (strcmp(pn, name) == 0)
            return (void *)(uintptr_t)mb_prop_entry(pl, es, i);
    }
    return NULL;
}

void *class_getProperty(void *cls_v, const char *name) {
    if (!cls_v || !name) return NULL;
    return mb_prop_find_own((mb_class_t *)cls_v, name);
}

void *class_getClassProperty(void *cls_v, const char *name) {
    if (!cls_v || !name) return NULL;
    mb_class_t *c = (mb_class_t *)cls_v;
    mb_class_t *meta = c->isa;
    if (!meta) return NULL;
    return mb_prop_find_own(meta, name);
}

void **class_copyPropertyList(void *cls_v, unsigned int *out_count) {
    if (out_count) *out_count = 0;
    mb_class_t *c = (mb_class_t *)cls_v;
    if (!c) return NULL;
    mb_class_ro_t *ro = mb_objc_class_ro(c);
    const void *pl = ro ? ro->baseProperties : NULL;
    uint32_t es = 0, count = 0;
    if (mb_prop_list(pl, &es, &count) != 0 || count == 0) return NULL;
    /* The returned array is read (and freed) by guest code, so it lives in
     * the guest arena; the shim free() skips arena pointers. */
    void **arr = (void **)mb_objc_guest_alloc((size_t)count * sizeof(void *));
    if (!arr) return NULL;
    unsigned int n = 0;
    for (uint32_t i = 0; i < count; i++) {
        const char *pn = NULL, *pa = NULL;
        if (mb_prop_at(pl, es, i, &pn, &pa) == 0)
            arr[n++] = (void *)(uintptr_t)mb_prop_entry(pl, es, i);
    }
    if (out_count) *out_count = n;
    return arr;
}

const char *property_getName(void *prop) {
    if (!prop) return NULL;
    void *n = NULL;
    memcpy(&n, prop, sizeof(n));
    return (const char *)n;
}

const char *property_getAttributes(void *prop) {
    if (!prop) return NULL;
    void *a = NULL;
    memcpy(&a, (const unsigned char *)prop + sizeof(void *), sizeof(a));
    return (const char *)a;
}

/* ------------------------------------------------------- accessor runtime */

#if defined(MB_OBJC_HAVE_THREADS)
static mb_pthread_mutex_t g_prop_mutex;
static mb_pthread_once_t g_prop_once = MB_PTHREAD_ONCE_INIT;
static void mb_prop_mutex_init_once(void) {
    mb_pthread_mutex_init(&g_prop_mutex, NULL);
}
static void mb_prop_lock(void) {
    mb_pthread_once(&g_prop_once, mb_prop_mutex_init_once);
    mb_pthread_mutex_lock(&g_prop_mutex);
}
static void mb_prop_unlock(void) { mb_pthread_mutex_unlock(&g_prop_mutex); }
#else
static void mb_prop_lock(void) { }
static void mb_prop_unlock(void) { }
#endif

static void *mb_prop_read_slot(void *self, long offset) {
    void *v = NULL;
    memcpy(&v, (unsigned char *)self + offset, sizeof(v));
    return v;
}

static void mb_prop_write_slot(void *self, long offset, void *v) {
    memcpy((unsigned char *)self + offset, &v, sizeof(v));
}

void *objc_getProperty(void *self, void *sel, long offset, int atomic) {
    (void)sel;
    if (!self) return NULL;
    void *v = NULL;
    if (atomic) {
        mb_prop_lock();
        v = mb_prop_read_slot(self, offset);
        if (v) objc_retain(v);
        mb_prop_unlock();
    } else {
        v = mb_prop_read_slot(self, offset);
        if (v) objc_retain(v);
    }
    return v ? objc_autoreleaseReturnValue(v) : NULL;
}

void *objc_getProperty_nonatomic(void *self, void *sel, long offset) {
    return objc_getProperty(self, sel, offset, 0);
}

void *objc_getProperty_nonatomic_copy(void *self, void *sel, long offset) {
    return objc_getProperty(self, sel, offset, 0);
}

void objc_setProperty(void *self, void *sel, void *newValue, long offset,
                      int atomic, int shouldCopy) {
    (void)sel;
    if (!self) return;
    void *newv = NULL;
    if (newValue)
        newv = shouldCopy ? mb_objc_copy_value(newValue) : objc_retain(newValue);
    void *old = NULL;
    if (atomic) {
        mb_prop_lock();
        old = mb_prop_read_slot(self, offset);
        mb_prop_write_slot(self, offset, newv);
        mb_prop_unlock();
    } else {
        old = mb_prop_read_slot(self, offset);
        mb_prop_write_slot(self, offset, newv);
    }
    if (old) objc_release(old);
}

void objc_setProperty_atomic(void *self, void *sel, void *newValue,
                             long offset) {
    objc_setProperty(self, sel, newValue, offset, 1, 0);
}

void objc_setProperty_atomic_copy(void *self, void *sel, void *newValue,
                                  long offset) {
    objc_setProperty(self, sel, newValue, offset, 1, 1);
}

void objc_setProperty_nonatomic(void *self, void *sel, void *newValue,
                                long offset) {
    objc_setProperty(self, sel, newValue, offset, 0, 0);
}

void objc_setProperty_nonatomic_copy(void *self, void *sel, void *newValue,
                                     long offset) {
    objc_setProperty(self, sel, newValue, offset, 0, 1);
}

/* Copy semantics for property/associated-object COPY policy: blocks use
 * _Block_copy; otherwise the object's `copy` method runs when it is a host
 * IMP (NSString/NSMutableString etc.); guest copy IMPs fall back to a
 * retain (documented gap: the engine cannot re-enter a guest IMP here). */
void *mb_objc_copy_value(void *obj) {
    if (!obj) return NULL;
    if (mb_blocks_is_block(obj)) return mb_blocks_retain(obj);
    mb_class_t *cls = NULL;
    memcpy(&cls, obj, sizeof(cls));
    if (!cls) return objc_retain(obj);
    mb_method_entry_t *m = mb_objc_lookup_method_entry(cls, "copy");
    if (m && (m->imp_kind == MB_IMP_HOST_NORMAL ||
              m->imp_kind == MB_IMP_HOST_DOUBLE ||
              m->imp_kind == MB_IMP_HOST_FLOAT)) {
        typedef uint64_t (*fn2_t)(uint64_t, uint64_t);
        fn2_t fn;
        memcpy(&fn, &m->imp, sizeof(fn));
        uint64_t r = fn((uint64_t)(uintptr_t)obj,
                        (uint64_t)(uintptr_t)m->name);
        return (void *)(uintptr_t)r;
    }
    return objc_retain(obj);
}

/* ------------------------------------------------------- property synthesis */

#define MB_PROP_SYNTH_MAX 4096
#define MB_PROP_F_COPY    1
#define MB_PROP_F_WEAK    2
#define MB_PROP_F_ATOMIC  4
#define MB_PROP_F_STRONG  8

typedef struct {
    mb_class_t *owner;     /* class or metaclass the accessor belongs to */
    const char *getter;    /* interned selector name */
    const char *setter;    /* interned selector name, NULL when readonly */
    long offset;
    char type;             /* type encoding first char */
    int flags;
    int size;              /* ivar size in bytes (composite return slot) */
    int hfa;               /* HFA doubles (2 CGPoint/CGSize, 4 CGRect, 0) */
    char *enc;             /* composite type encoding, NULL for basics */
} mb_prop_synth_t;

static mb_prop_synth_t g_synth[MB_PROP_SYNTH_MAX];
static int g_nsynth;

static int mb_prop_type_size(char t, int *is_obj) {
    if (is_obj) *is_obj = 0;
    switch (t) {
    case '@': if (is_obj) *is_obj = 1; return 8;
    case '#': case ':': case '*': case '^': return 8;
    case 'c': case 'C': case 'B': return 1;
    case 's': case 'S': return 2;
    case 'i': case 'I': return 4;
    case 'l': case 'L': case 'q': case 'Q': return 8;
    case 'f': return 4;
    case 'd': return 8;
    default: return 0;    /* struct/union/array/vector: not synthesized */
    }
}

/* Skip one complete type encoding (qualifiers, quotes, nested aggregates). */
static const char *mb_prop_skip_enc(const char *p) {
    while (*p && strchr("rnNoORV", *p)) p++;
    if (!*p) return p;
    if (*p == '^') { p++; return mb_prop_skip_enc(p); }
    if (*p == '@') {
        p++;
        if (*p == '?') return p + 1;
        if (*p == '"') { p++; while (*p && *p != '"') p++; if (*p) p++; }
        return p;
    }
    if (*p == '{' || *p == '(' || *p == '[') {
        char open = *p;
        char close = open == '{' ? '}' : (open == '(' ? ')' : ']');
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p++;
                while (*p && *p != '"') p++;
                if (*p) p++;
                continue;
            }
            if (*p == open) depth++;
            else if (*p == close) {
                depth--;
                p++;
                if (depth == 0) break;
                continue;
            }
            p++;
        }
        return p;
    }
    if (*p == 'b') {
        p++;
        while (*p >= '0' && *p <= '9') p++;
        return p;
    }
    return p + 1;
}

static int mb_prop_basic_enc(char t, int *size, int *align, int *fp) {
    if (fp) *fp = 0;
    switch (t) {
    case '@': case '#': case ':': case '*': case '^':
        *size = 8; *align = 8; return 1;
    case 'c': case 'C': case 'B':
        *size = 1; *align = 1; return 1;
    case 's': case 'S':
        *size = 2; *align = 2; return 1;
    case 'i': case 'I':
        *size = 4; *align = 4; return 1;
    case 'l': case 'L': case 'q': case 'Q':
        *size = 8; *align = 8; return 1;
    case 'f': *size = 4; *align = 4; if (fp) *fp = 1; return 1;
    case 'd': *size = 8; *align = 8; if (fp) *fp = 1; return 1;
    default: return 0;
    }
}

/* Layout of a {struct} or (union) type encoding: basic integer/pointer
 * fields only (FP/HFA flagged; arrays/vectors fail). */
static int mb_prop_composite_layout(const char *p, int *size, int *align,
                                    int *fp) {
    if (!p || (*p != '{' && *p != '(')) return 0;
    char open = *p;
    char close = open == '{' ? '}' : ')';
    p++;
    while (*p && *p != '=' && *p != close) p++;
    if (*p == '=') p++;
    int off = 0, maxsz = 0, maxal = 1, hasfp = 0;
    while (*p && *p != close) {
        if (*p == '"') {
            p++;
            while (*p && *p != '"') p++;
            if (*p) p++;
            continue;
        }
        const char *q = p;
        while (*q && strchr("rnNoORV", *q)) q++;
        int sz = 0, al = 1, f = 0, ok = 0;
        if (*q == '{' || *q == '(')
            ok = mb_prop_composite_layout(q, &sz, &al, &f);
        else if (*q != '[')
            ok = mb_prop_basic_enc(*q, &sz, &al, &f);
        if (!ok) return 0;
        p = mb_prop_skip_enc(p);
        if (f) hasfp = 1;
        if (open == '{') {
            off = (off + al - 1) & ~(al - 1);
            off += sz;
        } else if (sz > maxsz) {
            maxsz = sz;
        }
        if (al > maxal) maxal = al;
    }
    if (!*p) return 0;
    p++;
    while (*p >= '0' && *p <= '9') p++;
    *size = (open == '{') ? off : maxsz;
    *align = maxal;
    *fp = hasfp;
    return 1;
}

/* DC4.1 (a): the geometry HFA struct encodings clang emits for
 * CGPoint/CGSize (two doubles, returned in d0/d1) and CGRect (four
 * doubles, returned in d0..d3).  Other HFA structs are not synthesized.
 * The body is scanned for doubles only (quoted field names and nested
 * {Name=...} composites are accepted); any other field rejects the
 * struct. */
static int mb_prop_hfa_count(const char *p) {
    int n = 0;
    while (*p && *p != '}') {
        char c = *p;
        if (c == '"') {
            p++;
            while (*p && *p != '"') p++;
            if (*p) p++;
            continue;
        }
        if (c == 'd') { n++; p++; continue; }
        if (c == '{') {
            p++;
            while (*p && *p != '=' && *p != '}') p++;
            if (*p == '=') p++;
            int sub = mb_prop_hfa_count(p);
            if (sub < 0) return -1;
            n += sub;
            while (*p && *p != '}') p++;
            if (*p) p++;
            continue;
        }
        if (c == 'r' || c == 'n' || c == 'N' || c == 'o' || c == 'O' ||
            c == 'R' || c == 'V') { p++; continue; }
        if (c >= '0' && c <= '9') { p++; continue; }
        return -1;
    }
    return n;
}

static int mb_prop_hfa_doubles(const char *enc) {
    if (!enc || *enc != '{') return 0;
    const char *p = enc + 1;
    const char *start = p;
    while (*p && *p != '=' && *p != '}') p++;
    size_t n = (size_t)(p - start);
    int want = 0;
    if (n == 7 && strncmp(start, "CGPoint", 7) == 0) want = 2;
    else if (n == 6 && strncmp(start, "CGSize", 6) == 0) want = 2;
    else if (n == 6 && strncmp(start, "CGRect", 6) == 0) want = 4;
    else return 0;
    if (*p != '=') return 0;
    if (mb_prop_hfa_count(p + 1) != want) return 0;
    return want;
}

static const char *mb_prop_getter_types(char t) {
    switch (t) {
    case '@': case '#': case ':': case '*': case '^': return "@16@0:8";
    case 'c': case 'C': case 'B': return "c16@0:8";
    case 's': case 'S': return "s16@0:8";
    case 'i': case 'I': return "i16@0:8";
    case 'l': case 'L': case 'q': case 'Q': return "q16@0:8";
    case 'f': return "f16@0:8";
    case 'd': return "d16@0:8";
    default: return NULL;
    }
}

static const char *mb_prop_setter_types(char t) {
    switch (t) {
    case '@': case '#': case ':': case '*': case '^': return "v24@0:8@16";
    case 'c': case 'C': case 'B': return "v24@0:8c16";
    case 's': case 'S': return "v24@0:8s16";
    case 'i': case 'I': return "v24@0:8i16";
    case 'l': case 'L': case 'q': case 'Q': return "v24@0:8q16";
    case 'f': return "v24@0:8f16";
    case 'd': return "v24@0:8d16";
    default: return NULL;
    }
}

static mb_prop_synth_t *mb_prop_synth_find(void *self, const char *sel,
                                           int setter) {
    if (!self || !sel) return NULL;
    mb_class_t *c = NULL;
    memcpy(&c, self, sizeof(c));
    for (int depth = 0; c && depth < 256; c = c->superclass, depth++) {
        for (int i = 0; i < g_nsynth; i++) {
            mb_prop_synth_t *e = &g_synth[i];
            if (e->owner != c) continue;
            const char *name = setter ? e->setter : e->getter;
            if (name && strcmp(name, sel) == 0) return e;
        }
    }
    return NULL;
}

static uint64_t mb_prop_get_dispatch(uint64_t self_u, uint64_t sel_u,
                                     uint64_t a2, uint64_t a3, uint64_t a4,
                                     uint64_t a5) {
    (void)a2; (void)a3; (void)a4; (void)a5;
    void *self = (void *)(uintptr_t)self_u;
    mb_prop_synth_t *e = mb_prop_synth_find(
        self, sel_u ? (const char *)(uintptr_t)sel_u : NULL, 0);
    if (!e) return 0;
    const unsigned char *p = (const unsigned char *)self + e->offset;
    switch (e->type) {
    case '@': case '#': case ':': case '*': case '^': {
        void *v = NULL;
        if (e->flags & MB_PROP_F_WEAK) {
            v = objc_loadWeakRetained((void **)(uintptr_t)p);
        } else if (e->flags & (MB_PROP_F_STRONG | MB_PROP_F_COPY)) {
            if (e->flags & MB_PROP_F_ATOMIC) {
                mb_prop_lock();
                memcpy(&v, p, sizeof(v));
                if (v) objc_retain(v);
                mb_prop_unlock();
            } else {
                memcpy(&v, p, sizeof(v));
                if (v) objc_retain(v);
            }
        } else {
            memcpy(&v, p, sizeof(v));
        }
        if (!v) return 0;
        if (e->flags & (MB_PROP_F_STRONG | MB_PROP_F_COPY | MB_PROP_F_WEAK))
            return (uint64_t)(uintptr_t)objc_autoreleaseReturnValue(v);
        return (uint64_t)(uintptr_t)v;
    }
    case 'c': { signed char v = 0; memcpy(&v, p, 1); return (uint64_t)(int64_t)v; }
    case 'C': case 'B': { unsigned char v = 0; memcpy(&v, p, 1); return v; }
    case 's': { short v = 0; memcpy(&v, p, 2); return (uint64_t)(int64_t)v; }
    case 'S': { unsigned short v = 0; memcpy(&v, p, 2); return v; }
    case 'i': { int32_t v = 0; memcpy(&v, p, 4); return (uint64_t)(int64_t)v; }
    case 'I': { uint32_t v = 0; memcpy(&v, p, 4); return v; }
    case 'l': case 'q': { int64_t v = 0; memcpy(&v, p, 8); return (uint64_t)v; }
    case 'L': case 'Q': { uint64_t v = 0; memcpy(&v, p, 8); return v; }
    case 'f': { uint32_t bits = 0; memcpy(&bits, p, 4); return bits; }
    case 'd': { uint64_t bits = 0; memcpy(&bits, p, 8); return bits; }
    default: return 0;
    }
}

static uint64_t mb_prop_set_dispatch(uint64_t self_u, uint64_t sel_u,
                                     uint64_t value, uint64_t a3, uint64_t a4,
                                     uint64_t a5) {
    (void)a4; (void)a5;
    void *self = (void *)(uintptr_t)self_u;
    mb_prop_synth_t *e = mb_prop_synth_find(
        self, sel_u ? (const char *)(uintptr_t)sel_u : NULL, 1);
    if (!e) return 0;
    unsigned char *p = (unsigned char *)self + e->offset;
    switch (e->type) {
    case '@': case '#': case ':': case '*': case '^': {
        void *nv = (void *)(uintptr_t)value;
        if (e->flags & MB_PROP_F_WEAK) {
            if (e->flags & MB_PROP_F_ATOMIC) {
                mb_prop_lock();
                objc_storeWeak((void **)(uintptr_t)p, nv);
                mb_prop_unlock();
            } else {
                objc_storeWeak((void **)(uintptr_t)p, nv);
            }
            return 0;
        }
        if (!(e->flags & (MB_PROP_F_STRONG | MB_PROP_F_COPY))) {
            memcpy(p, &nv, sizeof(nv));     /* assign */
            return 0;
        }
        if (nv)
            nv = (e->flags & MB_PROP_F_COPY) ? mb_objc_copy_value(nv)
                                             : objc_retain(nv);
        void *old = NULL;
        if (e->flags & MB_PROP_F_ATOMIC) {
            mb_prop_lock();
            memcpy(&old, p, sizeof(old));
            memcpy(p, &nv, sizeof(nv));
            mb_prop_unlock();
        } else {
            memcpy(&old, p, sizeof(old));
            memcpy(p, &nv, sizeof(nv));
        }
        if (old) objc_release(old);
        return 0;
    }
    case 'c': case 'C': case 'B': {
        unsigned char v = (unsigned char)value;
        memcpy(p, &v, 1);
        return 0;
    }
    case 's': case 'S': {
        unsigned short v = (unsigned short)value;
        memcpy(p, &v, 2);
        return 0;
    }
    case 'i': case 'I': {
        uint32_t v = (uint32_t)value;
        memcpy(p, &v, 4);
        return 0;
    }
    case 'l': case 'q': case 'L': case 'Q': {
        uint64_t v = value;
        memcpy(p, &v, 8);
        return 0;
    }
    case 'f': {
        /* float/double arguments arrive in the guest FP snapshot d0..d7 */
        const mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
        uint64_t raw = 0;
        if (fp) memcpy(&raw, &fp->d[0], sizeof(raw));
        uint32_t bits = (uint32_t)raw;
        memcpy(p, &bits, 4);
        return 0;
    }
    case 'd': {
        const mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
        uint64_t bits = 0;
        if (fp) memcpy(&bits, &fp->d[0], sizeof(bits));
        memcpy(p, &bits, 8);
        return 0;
    }
    case '{': case '(': {
        if (e->hfa) {
            /* HFA geometry setter (DC4.1 a): the objc_msgSend stub stored
             * the caller's d0..d7 into the guest FP snapshot before the
             * host IMP, so the doubles arrive in fp->d[0..e->hfa-1]. */
            const mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
            int n = e->hfa;
            if (n > 4) n = 4;
            for (int i = 0; i < n; i++) {
                double dv = fp ? fp->d[i] : 0.0;
                memcpy(p + (size_t)i * 8, &dv, 8);
            }
            return 0;
        }
        uint64_t words[2] = { value, a3 };
        size_t n = (size_t)e->size;
        if (n > 16) n = 16;
        memcpy(p, words, n);
        return 0;
    }
    default:
        return 0;
    }
}

/* Skip a property type encoding starting just after 'T': quoted class
 * names and nested struct/union/array encodings may contain commas. */
static const char *mb_prop_skip_type(const char *p) {
    int depth = 0, in_quote = 0;
    while (*p) {
        char c = *p;
        if (in_quote) {
            if (c == '"') in_quote = 0;
            p++;
            continue;
        }
        if (c == '"') { in_quote = 1; p++; continue; }
        if (c == '{' || c == '(' || c == '[') { depth++; p++; continue; }
        if (c == '}' || c == ')' || c == ']') {
            if (depth > 0) depth--;
            p++;
            continue;
        }
        if (c == ',' && depth == 0) break;
        p++;
    }
    return p;
}

static void mb_prop_copy_name(char *dst, size_t cap, const char *src,
                              size_t len) {
    if (cap == 0) return;
    if (len >= cap) len = cap - 1;
    if (len) memcpy(dst, src, len);
    dst[len] = '\0';
}

void mb_objc_property_synthesize(mb_class_info_t *info) {
    if (!info || info->host || !info->ro) return;
    const void *pl = info->ro->baseProperties;
    uint32_t es = 0, count = 0;
    if (mb_prop_list(pl, &es, &count) != 0) return;
    mb_class_t *owner = info->cls;
    mb_class_t *ivar_cls = owner;
    if (info->is_meta) {
        ivar_cls = mb_objc_meta_owner(owner);
        if (!ivar_cls) return;
    }
    for (uint32_t pi = 0; pi < count; pi++) {
        const char *pname = NULL, *attr = NULL;
        if (mb_prop_at(pl, es, pi, &pname, &attr) != 0) continue;
        if (!attr || attr[0] != 'T') continue;
        char tch = attr[1];
        int is_obj = 0;
        int size = 0;
        int composite = 0;
        int hfa = 0;
        const char *cenc = NULL;
        size_t cenc_len = 0;
        if (tch == '{' || tch == '(') {
            hfa = mb_prop_hfa_doubles(attr + 1);
            if (hfa) {
                size = hfa * 8;
                composite = 1;
                cenc = attr + 1;
                cenc_len = (size_t)(mb_prop_skip_enc(attr + 1) - (attr + 1));
            } else {
                int sz = 0, al = 1, fp = 0;
                int lok = mb_prop_composite_layout(attr + 1, &sz, &al, &fp);
                if (getenv("MB_OBJC_DEBUG"))
                    fprintf(stderr, "objcdbg prop %s attr=%s layout=%d sz=%d al=%d fp=%d\n",
                            pname, attr, lok, sz, al, fp);
                if (!lok) continue;
                if (sz <= 0 || sz > 16 || fp) continue; /* other HFA / >16 bytes: gap */
                size = sz;
                composite = 1;
                cenc = attr + 1;
                cenc_len = (size_t)(mb_prop_skip_enc(attr + 1) - (attr + 1));
            }
        } else {
            size = mb_prop_type_size(tch, &is_obj);
            if (size <= 0) continue;
        }

        int readonly = 0, copy = 0, strong = 0, weak = 0, nonatomic = 0;
        char gbuf[256], sbuf[256], vbuf[256];
        gbuf[0] = sbuf[0] = vbuf[0] = '\0';
        const char *p = mb_prop_skip_type(attr + 1);
        while (*p) {
            if (*p == ',') { p++; continue; }
            char c = *p++;
            switch (c) {
            case 'R': readonly = 1; break;
            case 'C': copy = 1; break;
            case '&': strong = 1; break;
            case 'W': weak = 1; break;
            case 'N': nonatomic = 1; break;
            case 'D': break; /* @dynamic: synthesize when methods absent */
            case 'G': case 'S': case 'V': {
                const char *st = p;
                while (*p && *p != ',') p++;
                char *dst = c == 'G' ? gbuf : (c == 'S' ? sbuf : vbuf);
                mb_prop_copy_name(dst, sizeof(gbuf), st, (size_t)(p - st));
                break;
            }
            default: break;
            }
        }

        const char *getter = gbuf[0] ? gbuf : pname;
        char setter[300];
        setter[0] = '\0';
        if (!readonly) {
            if (sbuf[0]) {
                mb_prop_copy_name(setter, sizeof(setter), sbuf, strlen(sbuf));
            } else {
                size_t nl = strlen(pname);
                if (nl + 6 >= sizeof(setter)) continue;
                setter[0] = 's'; setter[1] = 'e'; setter[2] = 't';
                for (size_t i = 0; i < nl; i++) {
                    char ch = pname[i];
                    if (i == 0 && ch >= 'a' && ch <= 'z')
                        ch = (char)(ch - 'a' + 'A');
                    setter[3 + i] = ch;
                }
                setter[3 + nl] = ':';
                setter[4 + nl] = '\0';
            }
        }
        char ivname[300];
        if (vbuf[0]) {
            mb_prop_copy_name(ivname, sizeof(ivname), vbuf, strlen(vbuf));
        } else {
            size_t nl = strlen(pname);
            if (nl + 2 >= sizeof(ivname)) continue;
            ivname[0] = '_';
            memcpy(ivname + 1, pname, nl);
            ivname[nl + 1] = '\0';
        }
        void *iv = mb_objc_ivar_list_find(ivar_cls, ivname);
        if (!iv) continue;   /* no matching ivar: not synthesized */
        long off = mb_objc_ivar_offset(iv);
        if (off < 0) continue;

        int pflags = 0;
        if (copy) pflags |= MB_PROP_F_COPY;
        else if (weak) pflags |= MB_PROP_F_WEAK;
        else if (strong) pflags |= MB_PROP_F_STRONG;
        if (!nonatomic) pflags |= MB_PROP_F_ATOMIC;
        if (!is_obj) pflags &= ~(MB_PROP_F_COPY | MB_PROP_F_WEAK |
                                 MB_PROP_F_STRONG);

        int have_getter = mb_objc_find_own_method(owner, getter) != NULL;
        int have_setter = !readonly &&
                          mb_objc_find_own_method(owner, setter) != NULL;
        if (have_getter && have_setter) continue;

        if (g_nsynth >= MB_PROP_SYNTH_MAX) continue;
        mb_prop_synth_t *e = &g_synth[g_nsynth];
        e->owner = owner;
        e->getter = mb_objc_intern_sel(getter);
        e->setter = (!readonly && setter[0]) ? mb_objc_intern_sel(setter)
                                             : NULL;
        e->offset = off;
        e->type = tch;
        e->flags = pflags;
        e->size = size;
        e->hfa = hfa;
        e->enc = NULL;
        if (composite && cenc && cenc_len) {
            e->enc = (char *)malloc(cenc_len + 1);
            if (e->enc) {
                memcpy(e->enc, cenc, cenc_len);
                e->enc[cenc_len] = '\0';
            }
        }
        g_nsynth++;

        if (!have_getter) {
            if (composite) {
                void *tramp = hfa ? mb_objc_hfa_get_trampoline()
                                  : mb_objc_struct_get_trampoline();
                if (getenv("MB_OBJC_DEBUG"))
                    fprintf(stderr, "objcdbg prop %s getter=%s enc=%s tramp=%p hfa=%d have=%d/%d\n",
                            pname, getter, e->enc ? e->enc : "(null)", tramp,
                            hfa, have_getter, have_setter);
                if (tramp && e->enc) {
                    size_t n = strlen(e->enc) + 32;
                    char *gt = (char *)malloc(n);
                    if (gt) {
                        snprintf(gt, n, "%s24@0:8", e->enc);
                        mb_objc_info_add_method(info, e->getter, gt, tramp,
                                                MB_IMP_GUEST, 0, 0);
                    }
                }
            } else {
                const char *gtypes = mb_prop_getter_types(tch);
                if (gtypes) {
                    int kind = tch == 'd' ? MB_IMP_HOST_DOUBLE
                             : tch == 'f' ? MB_IMP_HOST_FLOAT
                                          : MB_IMP_HOST_NORMAL;
                    mb_objc_info_add_method(info, e->getter, gtypes,
                                            (void *)mb_prop_get_dispatch, kind,
                                            0, 0);
                }
            }
        }
        if (!have_setter) {
            if (composite) {
                if (e->setter && e->enc) {
                    size_t n = strlen(e->enc) + 40;
                    char *st = (char *)malloc(n);
                    if (st) {
                        snprintf(st, n, "v32@0:8%s16", e->enc);
                        mb_objc_info_add_method(info, e->setter, st,
                                                (void *)mb_prop_set_dispatch,
                                                MB_IMP_HOST_NORMAL, 0, 0);
                    }
                }
            } else {
                const char *stypes = mb_prop_setter_types(tch);
                if (stypes && e->setter)
                    mb_objc_info_add_method(info, e->setter, stypes,
                                            (void *)mb_prop_set_dispatch,
                                            MB_IMP_HOST_NORMAL, 0, 0);
            }
        }
    }
}

const char *mb_objc_ivar_type_encoding(void *ivar) {
    mb_ivar_t *iv = (mb_ivar_t *)ivar;
    return iv ? iv->type : NULL;
}

/* Host helper called by the struct getter trampoline (objc_guest_call.c):
 * copy the composite ivar into a 16-byte guest-arena slot whose address is
 * returned so the trampoline can return its two words in x0/x1. */
void *mb_objc_prop_struct_get(void *self, void *sel) {
    mb_prop_synth_t *e = mb_prop_synth_find(
        self, sel ? (const char *)sel : NULL, 0);
    if (!e || !e->size) return NULL;
    unsigned char *slot = (unsigned char *)mb_objc_guest_alloc(16);
    if (!slot) return NULL;
    memset(slot, 0, 16);
    size_t n = (size_t)e->size;
    if (n > 16) n = 16;
    memcpy(slot, (const unsigned char *)self + e->offset, n);
    return slot;
}

/* Host helper called by the HFA getter trampoline (objc_guest_call.c):
 * copy the HFA geometry ivar (up to 4 doubles) into a 32-byte guest-arena
 * slot whose address is returned; the trampoline loads d0..d3 from it. */
void *mb_objc_prop_hfa_get(void *self, void *sel) {
    mb_prop_synth_t *e = mb_prop_synth_find(
        self, sel ? (const char *)sel : NULL, 0);
    if (!e || !e->hfa) return NULL;
    unsigned char *slot = (unsigned char *)mb_objc_guest_alloc(32);
    if (!slot) return NULL;
    memset(slot, 0, 32);
    size_t n = (size_t)e->hfa * 8;
    if (n > 32) n = 32;
    memcpy(slot, (const unsigned char *)self + e->offset, n);
    return slot;
}

void mb_objc_properties_init(void) { }
