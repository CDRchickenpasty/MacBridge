/*
 * objc_invocation.c — NSMethodSignature and NSInvocation (agent C;
 * Wave 3 DC3.2 b, Wave 4 DC4.3 a).
 *
 * DC4.3 (a) supported argument/return types: clang method type encodings
 * ("v24@0:8i16i20", "d32@0:8d16d24", "v24@0:8{CGPoint=dd}16",
 * "{CGRect={CGPoint=dd}{CGSize=dd}}32@0:8{CGRect=...}16") are parsed for
 * the return type, frame size and each argument; NSInvocation invokes the
 * target with up to four user arguments (argument indices 2..5; 0 = self,
 * 1 = _cmd):
 *   - integer / pointer / object arguments (one GP register each),
 *   - <=16-byte non-HFA struct arguments (two GP registers),
 *   - double / float arguments (FP registers d0..) and geometry HFA
 *     arguments (CGPoint/CGSize: two, CGRect: four FP registers).
 * The return is captured the same way: x0 (integer/pointer/object),
 * x0/x1 (16-byte struct), v0 (double/float) or v0..v1/v0..v3 (HFA).
 * A guest target runs through the ARM64 guest-call bridge, which passes
 * d0..d3 and captures v0..v3; a host target is a runtime host method
 * (ARGS6 ABI): GP arguments go in x2..x5, FP arguments are placed in the
 * guest FP snapshot (d[0..3]) the host method reads, and the return is
 * read from x0 by the method's IMP kind (HOST_DOUBLE/HOST_FLOAT bits in
 * x0, HOST_NORMAL integer/pointer; a 16-byte struct return uses the C
 * x0/x1 ABI).  An object return is retained by the invocation until it
 * is destroyed (object return retention).  A class target invokes a
 * class method on its metaclass.
 *
 * Documented gaps (not silent): host targets support FP arguments only
 * through the guest FP snapshot and do not capture HFA returns;
 * arguments >16 bytes and non-HFA structs larger than 16 bytes; more than
 * four user arguments; >8-byte floats (long double); return-value
 * retention for struct fields; methodSignatureForSelector: for property
 * accessors that have no method entry.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_invocation.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5

/* ------------------------------------------------------- type encodings */

static const char *mb_inv_skip_qual(const char *p) {
    while (*p && strchr("rnNoORV", *p)) p++;
    return p;
}

/* Skip one complete type encoding (qualifiers, pointer/aggregate, quoted
 * class names); stops before the trailing offset/frame digits. */
static const char *mb_inv_skip_one(const char *p) {
    p = mb_inv_skip_qual(p);
    if (!*p) return p;
    if (*p == '^') {
        p++;
        return mb_inv_skip_one(p);
    }
    if (*p == '@') {
        p++;
        if (*p == '?') return p + 1;
        if (*p == '"') {
            p++;
            while (*p && *p != '"') p++;
            if (*p) p++;
        }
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

static const char *mb_inv_skip_digits(const char *p) {
    while (*p >= '0' && *p <= '9') p++;
    return p;
}

/* slot 0 = return type, 1 = self, 2 = _cmd, 3 = first user argument... */
static const char *mb_inv_slot(const char *types, int slot) {
    if (!types) return NULL;
    const char *p = mb_inv_skip_one(types);
    p = mb_inv_skip_digits(p);
    if (slot == 0) return types;
    int cur = 1;
    while (*p) {
        const char *start = p;
        p = mb_inv_skip_one(p);
        if (p == start) break;
        if (cur == slot) return start;
        cur++;
        p = mb_inv_skip_digits(p);
    }
    return NULL;
}

int mb_objc_type_encoding_at(const char *types, int index, char *dst,
                             size_t cap) {
    if (!dst || cap == 0) return -1;
    dst[0] = '\0';
    const char *s = mb_inv_slot(types, index);
    if (!s) return -1;
    const char *e = mb_inv_skip_one(s);
    size_t n = (size_t)(e - s);
    if (n + 1 > cap) {
        if (cap > 1) {
            memcpy(dst, s, cap - 1);
            dst[cap - 1] = '\0';
        }
        return -1;
    }
    memcpy(dst, s, n);
    dst[n] = '\0';
    return 0;
}

char mb_objc_type_char_at(const char *types, int index) {
    const char *s = mb_inv_slot(types, index);
    if (!s) return 0;
    s = mb_inv_skip_qual(s);
    return *s;
}

size_t mb_objc_type_size(char t) {
    switch (t) {
    case '@': case '#': case ':': case '*': case '^': return 8;
    case 'c': case 'C': case 'B': return 1;
    case 's': case 'S': return 2;
    case 'i': case 'I': return 4;
    case 'l': case 'L': case 'q': case 'Q': return 8;
    case 'f': return 4;
    case 'd': return 8;
    default: return 0;
    }
}

/* Wave 4 argument classes: GP (integer/pointer/object), double, float,
 * a <=16-byte non-HFA struct (two GP words), or a geometry HFA
 * (CGPoint/CGSize: two doubles; CGRect: four doubles). */
#define MB_ARG_GP 0
#define MB_ARG_DOUBLE 1
#define MB_ARG_FLOAT 2
#define MB_ARG_STRUCT 3
#define MB_ARG_HFA2 4
#define MB_ARG_HFA4 5

static int mb_inv_arg_class(const char *enc) {
    if (!enc || !*enc) return MB_ARG_GP;
    const char *p = mb_inv_skip_qual(enc);
    if (*p == 'd') return MB_ARG_DOUBLE;
    if (*p == 'f') return MB_ARG_FLOAT;
    if (*p == '{') {
        const char *t = p + 1;
        const char *e = t;
        while (*e && *e != '=' && *e != '}') e++;
        size_t n = (size_t)(e - t);
        if (n == 7 && strncmp(t, "CGPoint", 7) == 0) return MB_ARG_HFA2;
        if (n == 6 && strncmp(t, "CGSize", 6) == 0) return MB_ARG_HFA2;
        if (n == 6 && strncmp(t, "CGRect", 6) == 0) return MB_ARG_HFA4;
        return MB_ARG_STRUCT;
    }
    return MB_ARG_GP;
}

/* Byte size of an encoding for argument/return copying (max 32: HFA4). */
static size_t mb_inv_enc_bytes(const char *enc) {
    int k = mb_inv_arg_class(enc);
    switch (k) {
    case MB_ARG_DOUBLE: return 8;
    case MB_ARG_FLOAT: return 4;
    case MB_ARG_STRUCT: return 16;
    case MB_ARG_HFA2: return 16;
    case MB_ARG_HFA4: return 32;
    default: break;
    }
    const char *p = mb_inv_skip_qual(enc ? enc : "");
    size_t sz = mb_objc_type_size(*p);
    return sz ? sz : 8;
}

/* ---------------------------------------------------- NSMethodSignature */

typedef struct {
    char *types;
    char *ret;
    char **args;      /* argument encodings, index 0 = self */
    int nargs;
    unsigned long frame;
} mb_msig_t;

typedef struct {
    mb_class_t *isa;
    mb_msig_t *sig;
} mb_msig_obj_t;

typedef struct {
    mb_class_t *isa;
    void *inv;         /* mb_inv_t * */
} mb_inv_obj_t;

typedef struct {
    void *sig_obj;     /* NSMethodSignature object (retained) */
    void *target;
    void *sel;
    unsigned char abuf[4][32]; /* raw argument bytes (max 32: HFA4) */
    int aset[4];
    int nargs;
    unsigned char rbuf[32];    /* raw return bytes (max 32: HFA4) */
    int rset;
    int retain_args;
    int retained_target;
    int retained_mask;
    void *ret_obj;             /* retained object return (type '@') */
} mb_inv_t;

static void mb_msig_free(mb_msig_t *s) {
    if (!s) return;
    free(s->types);
    free(s->ret);
    if (s->args) {
        for (int i = 0; i < s->nargs; i++) free(s->args[i]);
        free(s->args);
    }
    free(s);
}

/* Parse a clang method type encoding into a signature structure. */
static mb_msig_t *mb_msig_parse(const char *types) {
    if (!types || !*types) return NULL;
    mb_msig_t *s = (mb_msig_t *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->types = strdup(types);
    if (!s->types) { free(s); return NULL; }
    const char *p = mb_inv_skip_one(types);
    const char *d = p;
    p = mb_inv_skip_digits(p);
    s->frame = (unsigned long)strtoul(d, NULL, 10);
    const char *rs = mb_inv_skip_one(types);
    size_t rn = (size_t)(rs - types);
    s->ret = (char *)malloc(rn + 1);
    if (!s->ret) { mb_msig_free(s); return NULL; }
    memcpy(s->ret, types, rn);
    s->ret[rn] = '\0';
    int cap = 8;
    s->args = (char **)calloc((size_t)cap, sizeof(char *));
    if (!s->args) { mb_msig_free(s); return NULL; }
    while (*p) {
        const char *start = p;
        p = mb_inv_skip_one(p);
        if (p == start) break;
        size_t n = (size_t)(p - start);
        if (s->nargs >= cap) {
            cap *= 2;
            char **na = (char **)realloc(s->args, (size_t)cap * sizeof(char *));
            if (!na) { mb_msig_free(s); return NULL; }
            s->args = na;
        }
        char *e = (char *)malloc(n + 1);
        if (!e) { mb_msig_free(s); return NULL; }
        memcpy(e, start, n);
        e[n] = '\0';
        s->args[s->nargs++] = e;
        p = mb_inv_skip_digits(p);
    }
    return s;
}

void *mb_objc_method_signature_with_types(const char *types) {
    mb_class_t *cls = mb_foundation_nsmethodsignature_class();
    if (!cls) return NULL;
    mb_msig_t *sig = mb_msig_parse(types);
    if (!sig) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) { mb_msig_free(sig); return NULL; }
    ((mb_msig_obj_t *)obj)->sig = sig;
    return objc_autorelease(obj);
}

static u64 ms_class_signature(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    return U(mb_objc_method_signature_with_types((const char *)P(a2)));
}

static u64 ms_numberOfArguments(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_msig_obj_t *o = (mb_msig_obj_t *)P(self);
    if (!o || !o->sig) return 0;
    return (u64)o->sig->nargs;
}
static u64 ms_methodReturnType(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_msig_obj_t *o = (mb_msig_obj_t *)P(self);
    if (!o || !o->sig || !o->sig->ret) return 0;
    return U(o->sig->ret);
}
static u64 ms_methodReturnLength(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_msig_obj_t *o = (mb_msig_obj_t *)P(self);
    if (!o || !o->sig || !o->sig->ret) return 0;
    return (u64)mb_inv_enc_bytes(o->sig->ret);
}
static u64 ms_frameLength(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_msig_obj_t *o = (mb_msig_obj_t *)P(self);
    return o && o->sig ? (u64)o->sig->frame : 0;
}
static u64 ms_getArgumentTypeAtIndex(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_msig_obj_t *o = (mb_msig_obj_t *)P(self);
    if (!o || !o->sig) return 0;
    long idx = (long)a2;
    if (idx < 0 || idx >= o->sig->nargs) return 0;
    return U(o->sig->args[idx]);
}

static const mb_host_method_t *mb_msig_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"numberOfArguments", "Q16@0:8", (void *)ms_numberOfArguments},
        {"methodReturnType", "*16@0:8", (void *)ms_methodReturnType},
        {"methodReturnLength", "Q16@0:8", (void *)ms_methodReturnLength},
        {"frameLength", "Q16@0:8", (void *)ms_frameLength},
        {"getArgumentTypeAtIndex:", "*24@0:8Q16",
         (void *)ms_getArgumentTypeAtIndex},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *mb_msig_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"signatureWithObjCTypes:", "@24@0:8*16", (void *)ms_class_signature},
        {NULL, NULL, NULL}
    };
    return m;
}

/* --------------------------------------------------------- NSInvocation */

static void mb_inv_free(mb_inv_t *inv) {
    if (!inv) return;
    if (inv->retained_target && inv->target) objc_release(inv->target);
    for (int i = 0; i < 4; i++) {
        if (inv->retained_mask & (1 << i)) {
            void *v = NULL;
            memcpy(&v, inv->abuf[i], sizeof(v));
            if (v) objc_release(v);
        }
    }
    if (inv->ret_obj) objc_release(inv->ret_obj);
    if (inv->sig_obj) objc_release(inv->sig_obj);
    free(inv);
}

void *mb_objc_invocation_with_signature(void *signature) {
    mb_class_t *cls = mb_foundation_nsinvocation_class();
    if (!cls || !signature) return NULL;
    mb_msig_obj_t *so = (mb_msig_obj_t *)signature;
    if (!so->sig) return NULL;
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return NULL;
    mb_inv_t *inv = (mb_inv_t *)calloc(1, sizeof(*inv));
    if (!inv) { objc_release(obj); return NULL; }
    inv->sig_obj = objc_retain(signature);
    inv->nargs = so->sig->nargs - 2;
    if (inv->nargs < 0) inv->nargs = 0;
    if (inv->nargs > 4) inv->nargs = 4;
    ((mb_inv_obj_t *)obj)->inv = inv;
    return obj;
}

static mb_inv_t *mb_inv_for(void *self) {
    mb_inv_obj_t *o = (mb_inv_obj_t *)self;
    return o ? (mb_inv_t *)o->inv : NULL;
}

static u64 ni_class_invocationWithMethodSignature(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    void *inv = mb_objc_invocation_with_signature(P(a2));
    return U(inv ? objc_autorelease(inv) : NULL);
}
static u64 ni_setTarget(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    if (!inv) return 0;
    if (inv->retained_target && inv->target) objc_release(inv->target);
    inv->retained_target = 0;
    inv->target = P(a2);
    if (inv->retain_args && inv->target) {
        objc_retain(inv->target);
        inv->retained_target = 1;
    }
    return 0;
}
static u64 ni_target(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    return inv ? U(inv->target) : 0;
}
static u64 ni_setSelector(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    if (inv) inv->sel = P(a2);
    return 0;
}
static u64 ni_selector(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    return inv ? U(inv->sel) : 0;
}
static u64 ni_methodSignature(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    return inv ? U(inv->sig_obj) : 0;
}

/* Encoding of user argument index idx (2..5) or NULL. */
static const char *mb_inv_arg_enc(mb_inv_t *inv, long idx) {
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    if (!so || !so->sig || idx < 2 || idx >= so->sig->nargs) return NULL;
    return so->sig->args[idx];
}

static u64 ni_setArgumentAtIndex(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *src = P(a2);
    long idx = (long)a3;
    if (!inv || !src || idx < 2 || idx >= 6) return 0;
    const char *enc = mb_inv_arg_enc(inv, idx);
    size_t sz = enc ? mb_inv_enc_bytes(enc) : 8;
    if (sz > 32) sz = 32;
    int slot = (int)(idx - 2);
    if (inv->retain_args && enc && mb_inv_skip_qual(enc)[0] == '@') {
        void *nv = NULL;
        memcpy(&nv, src, sizeof(nv));
        if (nv) objc_retain(nv);
        if (inv->retained_mask & (1 << slot)) {
            void *old = NULL;
            memcpy(&old, inv->abuf[slot], sizeof(old));
            if (old) objc_release(old);
        }
        inv->retained_mask |= (1 << slot);
    }
    memset(inv->abuf[slot], 0, 32);
    memcpy(inv->abuf[slot], src, sz);
    inv->aset[slot] = 1;
    return 0;
}
static u64 ni_getArgumentAtIndex(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *dst = P(a2);
    long idx = (long)a3;
    if (!inv || !dst || idx < 2 || idx >= 6) return 0;
    const char *enc = mb_inv_arg_enc(inv, idx);
    size_t sz = enc ? mb_inv_enc_bytes(enc) : 8;
    if (sz > 32) sz = 32;
    memcpy(dst, inv->abuf[idx - 2], sz);
    return 0;
}
static u64 ni_setReturnValue(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *src = P(a2);
    if (!inv || !src) return 0;
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    size_t sz = 8;
    if (so && so->sig && so->sig->ret) sz = mb_inv_enc_bytes(so->sig->ret);
    if (sz > 32) sz = 32;
    memset(inv->rbuf, 0, 32);
    memcpy(inv->rbuf, src, sz);
    inv->rset = 1;
    return 0;
}
static u64 ni_getReturnValue(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *dst = P(a2);
    if (!inv || !dst) return 0;
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    size_t sz = 8;
    if (so && so->sig && so->sig->ret) sz = mb_inv_enc_bytes(so->sig->ret);
    if (sz > 32) sz = 32;
    memcpy(dst, inv->rbuf, sz);
    return 0;
}
static u64 ni_retainArguments(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    if (!inv) return 0;
    if (!inv->retain_args) {
        inv->retain_args = 1;
        if (inv->target && !inv->retained_target) {
            objc_retain(inv->target);
            inv->retained_target = 1;
        }
        for (int i = 0; i < 4; i++) {
            if (!inv->aset[i]) continue;
            const char *enc = mb_inv_arg_enc(inv, i + 2);
            if (enc && mb_inv_skip_qual(enc)[0] == '@') {
                void *v = NULL;
                memcpy(&v, inv->abuf[i], sizeof(v));
                if (v) {
                    objc_retain(v);
                    inv->retained_mask |= (1 << i);
                }
            }
        }
    }
    return 0;
}
static u64 ni_argumentsRetained(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    return inv && inv->retain_args ? 1 : 0;
}

/* Call a runtime host method (u64(self, sel, a2..a5) ABI). */
static uint64_t mb_inv_host_call(void *imp, uint64_t self, uint64_t sel,
                                  uint64_t a2, uint64_t a3, uint64_t a4,
                                  uint64_t a5) {
    typedef uint64_t (*fn6_t)(uint64_t, uint64_t, uint64_t, uint64_t,
                               uint64_t, uint64_t);
    fn6_t fn;
    memcpy(&fn, &imp, sizeof(fn));
    return fn(self, sel, a2, a3, a4, a5);
}

typedef struct { uint64_t a, b; } mb_inv_pair_t;

static void mb_inv_do_invoke(mb_inv_t *inv) {
    if (!inv || !inv->target || !inv->sel) return;
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    if (!so || !so->sig) return;
    mb_msig_t *sig = so->sig;
    mb_class_t *cls = *(mb_class_t **)inv->target;
    if (!cls) return;
    mb_class_t *start = mb_objc_is_meta_class(cls) ? cls : cls;
    const char *name = (const char *)inv->sel;
    mb_method_entry_t *m = mb_objc_lookup_method_entry(start, name);
    if (!m || m->imp_kind == MB_IMP_NONE || m->imp_kind == MB_IMP_HOOK)
        return;

    uint64_t gp[4] = { 0, 0, 0, 0 };   /* x2..x5 */
    uint64_t fp[4] = { 0, 0, 0, 0 };   /* d0..d3 bit patterns */
    int gi = 0, fi = 0;
    int nuser = sig->nargs - 2;
    if (nuser < 0) nuser = 0;
    if (nuser > 4) nuser = 4;
    for (int i = 0; i < nuser; i++) {
        const char *enc = sig->args[i + 2];
        int k = mb_inv_arg_class(enc);
        if (k == MB_ARG_DOUBLE) {
            if (fi >= 4) return;
            uint64_t bits = 0;
            memcpy(&bits, inv->abuf[i], 8);
            fp[fi++] = bits;
        } else if (k == MB_ARG_FLOAT) {
            if (fi >= 4) return;
            uint64_t bits = 0;
            memcpy(&bits, inv->abuf[i], 4);
            fp[fi++] = bits;   /* float bits occupy the low 32 bits of vN */
        } else if (k == MB_ARG_HFA2 || k == MB_ARG_HFA4) {
            int nd = (k == MB_ARG_HFA4) ? 4 : 2;
            if (fi + nd > 4) return;
            for (int j = 0; j < nd; j++) {
                uint64_t bits = 0;
                memcpy(&bits, inv->abuf[i] + (size_t)j * 8, 8);
                fp[fi++] = bits;
            }
        } else if (k == MB_ARG_STRUCT) {
            if (gi + 2 > 4) return;
            memcpy(&gp[gi], inv->abuf[i], 8);
            memcpy(&gp[gi + 1], inv->abuf[i] + 8, 8);
            gi += 2;
        } else {
            if (gi + 1 > 4) return;
            uint64_t v = 0;
            memcpy(&v, inv->abuf[i], 8);
            gp[gi++] = v;
        }
    }

    int rk = mb_inv_arg_class(sig->ret);
    int ret_is_obj = mb_inv_skip_qual(sig->ret ? sig->ret : "")[0] == '@';
    memset(inv->rbuf, 0, sizeof(inv->rbuf));
    inv->rset = 0;

    if (m->imp_kind == MB_IMP_GUEST) {
        uint64_t g6[6] = { U(inv->target), U(inv->sel), gp[0], gp[1], gp[2],
                           gp[3] };
        mb_objc_call_result_t r;
        memset(&r, 0, sizeof(r));
        if (!mb_objc_guest_call_v((uint64_t)(uintptr_t)m->imp, g6, fp, &r))
            return;
        if (rk == MB_ARG_DOUBLE) {
            memcpy(inv->rbuf, &r.v[0], 8);
        } else if (rk == MB_ARG_FLOAT) {
            /* a guest float return leaves the float bits in the low 32 bits
             * of v0; r.v[0] holds the raw 64-bit register pattern, so take
             * those bits instead of a double cast */
            uint64_t bits = 0;
            memcpy(&bits, &r.v[0], sizeof(bits));
            uint32_t fb = (uint32_t)bits;
            float f = 0.0f;
            memcpy(&f, &fb, sizeof(f));
            memcpy(inv->rbuf, &f, 4);
        } else if (rk == MB_ARG_STRUCT) {
            memcpy(inv->rbuf, &r.x0, 8);
            memcpy(inv->rbuf + 8, &r.x1, 8);
        } else if (rk == MB_ARG_HFA2 || rk == MB_ARG_HFA4) {
            int nd = (rk == MB_ARG_HFA4) ? 4 : 2;
            for (int j = 0; j < nd; j++)
                memcpy(inv->rbuf + (size_t)j * 8, &r.v[j], 8);
        } else {
            memcpy(inv->rbuf, &r.x0, 8);
        }
        inv->rset = 1;
    } else {
        /* Host target: runtime host-method ABI.  FP arguments are placed
         * in the guest FP snapshot the host methods read; the return is
         * read from x0 by the method's IMP kind (HOST_DOUBLE/HOST_FLOAT
         * return the double/float bits in x0). */
        if (fi > 0) {
            mb_fp_snapshot_t *fps = mb_objc_fp_snapshot();
            if (fps) {
                for (int i = 0; i < fi; i++) {
                    uint64_t bits = fp[i];
                    memcpy(&fps->d[i], &bits, sizeof(bits));
                }
            }
        }
        if (rk == MB_ARG_HFA2 || rk == MB_ARG_HFA4) {
            /* host target HFA returns are a documented gap */
            return;
        }
        if (rk == MB_ARG_STRUCT && m->imp_kind == MB_IMP_HOST_NORMAL) {
            typedef mb_inv_pair_t (*fn6s_t)(uint64_t, uint64_t, uint64_t,
                                            uint64_t, uint64_t, uint64_t);
            fn6s_t fn;
            memcpy(&fn, &m->imp, sizeof(fn));
            mb_inv_pair_t pr = fn(U(inv->target), U(inv->sel), gp[0], gp[1],
                                  gp[2], gp[3]);
            memcpy(inv->rbuf, &pr.a, 8);
            memcpy(inv->rbuf + 8, &pr.b, 8);
            inv->rset = 1;
        } else {
            uint64_t x0 = mb_inv_host_call(m->imp, U(inv->target),
                                           U(inv->sel), gp[0], gp[1], gp[2],
                                           gp[3]);
            if (m->imp_kind == MB_IMP_HOST_FLOAT) {
                uint32_t fb = (uint32_t)x0;
                memcpy(inv->rbuf, &fb, 4);
            } else if (rk == MB_ARG_FLOAT) {
                uint32_t fb = (uint32_t)x0;
                memcpy(inv->rbuf, &fb, 4);
            } else {
                /* integer/pointer/object, HOST_DOUBLE bits and the
                 * NORMAL-kind double convention all live in x0 */
                memcpy(inv->rbuf, &x0, 8);
            }
            inv->rset = 1;
        }
    }

    /* Object return retention (DC4.3 a): an object returned by the
     * invoked method is retained by the invocation until it is destroyed. */
    if (ret_is_obj) {
        void *obj = NULL;
        memcpy(&obj, inv->rbuf, sizeof(obj));
        if (obj) {
            objc_retain(obj);
            if (inv->ret_obj && inv->ret_obj != obj) objc_release(inv->ret_obj);
            inv->ret_obj = obj;
        }
    }
}

static u64 ni_invoke(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    mb_inv_do_invoke(mb_inv_for(P(self)));
    return 0;
}
static u64 ni_invokeWithTarget(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    if (!inv) return 0;
    void *target = P(a2);
    if (inv->retained_target && inv->target) objc_release(inv->target);
    inv->retained_target = 0;
    inv->target = target;
    if (inv->retain_args && target) {
        objc_retain(target);
        inv->retained_target = 1;
    }
    mb_inv_do_invoke(inv);
    return 0;
}

const mb_host_method_t *mb_objc_invocation_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"setTarget:", "v24@0:8@16", (void *)ni_setTarget},
        {"target", "@16@0:8", (void *)ni_target},
        {"setSelector:", "v24@0:8:16", (void *)ni_setSelector},
        {"selector", ":16@0:8", (void *)ni_selector},
        {"setArgument:atIndex:", "v32@0:8^v16q24",
         (void *)ni_setArgumentAtIndex},
        {"getArgument:atIndex:", "v32@0:8^v16q24",
         (void *)ni_getArgumentAtIndex},
        {"setReturnValue:", "v24@0:8^v16", (void *)ni_setReturnValue},
        {"getReturnValue:", "v24@0:8^v16", (void *)ni_getReturnValue},
        {"invoke", "v16@0:8", (void *)ni_invoke},
        {"invokeWithTarget:", "v24@0:8@16", (void *)ni_invokeWithTarget},
        {"retainArguments", "v16@0:8", (void *)ni_retainArguments},
        {"argumentsRetained", "c16@0:8", (void *)ni_argumentsRetained},
        {"methodSignature", "@16@0:8", (void *)ni_methodSignature},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *mb_inv_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"invocationWithMethodSignature:", "@24@0:8@16",
         (void *)ni_class_invocationWithMethodSignature},
        {NULL, NULL, NULL}
    };
    return m;
}

/* ------------------------------------- NSObject signature/perform methods */

void *mb_objc_method_signature_for_object(void *obj, void *sel) {
    if (!obj || !sel) return NULL;
    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls) return NULL;
    mb_class_t *start = mb_objc_is_meta_class(cls) ? cls : cls;
    mb_method_entry_t *m =
        mb_objc_lookup_method_entry(start, (const char *)sel);
    if (!m || !m->types || !*m->types) return NULL;
    return mb_objc_method_signature_with_types(m->types);
}

static u64 nb_methodSignatureForSelector(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return U(mb_objc_method_signature_for_object(P(self), P(a2)));
}

static u64 nb_class_instanceMethodSignatureForSelector(ARGS6) {
    (void)self; (void)sel; (void)a3; (void)a4; (void)a5;
    void *cls = P(self);
    if (!cls || !a2) return 0;
    mb_class_t *c = (mb_class_t *)cls;
    mb_class_t *start = mb_objc_is_meta_class(c) ? c : c;
    mb_method_entry_t *m =
        mb_objc_lookup_method_entry(start, (const char *)P(a2));
    if (!m || !m->types || !*m->types) return 0;
    return U(mb_objc_method_signature_with_types(m->types));
}

int mb_objc_perform_selector(void *target, void *sel, uint64_t a2,
                             uint64_t a3, uint64_t *ret) {
    mb_objc_call_result_t r;
    if (!mb_objc_send_result(target, sel, a2, a3, 0, 0, &r)) return 0;
    if (ret) *ret = r.x0;
    return 1;
}

static u64 nb_performSelector(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    uint64_t r = 0;
    mb_objc_perform_selector(P(self), P(a2), 0, 0, &r);
    return r;
}
static u64 nb_performSelector1(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    uint64_t r = 0;
    mb_objc_perform_selector(P(self), P(a2), a3, 0, &r);
    return r;
}
static u64 nb_performSelector2(ARGS6) {
    (void)sel; (void)a5;
    uint64_t r = 0;
    mb_objc_perform_selector(P(self), P(a2), a3, a4, &r);
    return r;
}

const mb_host_method_t *mb_objc_invocation_nsobject_methods(void) {
    static const mb_host_method_t m[] = {
        {"methodSignatureForSelector:", "@24@0:8:16",
         (void *)nb_methodSignatureForSelector},
        {"performSelector:", "@24@0:8:16", (void *)nb_performSelector},
        {"performSelector:withObject:", "@32@0:8:16@24",
         (void *)nb_performSelector1},
        {"performSelector:withObject:withObject:", "@40@0:8:16@24@32",
         (void *)nb_performSelector2},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_objc_invocation_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"instanceMethodSignatureForSelector:", "@24@0:8:16",
         (void *)nb_class_instanceMethodSignatureForSelector},
        {NULL, NULL, NULL}
    };
    return m;
}

static mb_class_t *g_nsmethodsignature_cls;
static mb_class_t *g_nsinvocation_cls;

void mb_objc_invocation_init(void) {
    static int done;
    if (done) return;
    done = 1;
    mb_class_t *nsobject = mb_foundation_nsobject_class();
    mb_class_t *sig = mb_objc_host_class_create("NSMethodSignature", nsobject,
                                                 16,
                                                 mb_msig_instance_methods());
    if (sig)
        mb_objc_host_add_methods(sig, 1, mb_msig_class_methods());
    mb_class_t *inv = mb_objc_host_class_create("NSInvocation", nsobject, 16,
                                                 mb_objc_invocation_instance_methods());
    if (inv)
        mb_objc_host_add_methods(inv, 1, mb_inv_class_methods());
    g_nsmethodsignature_cls = sig;
    g_nsinvocation_cls = inv;
}

mb_class_t *mb_foundation_nsmethodsignature_class(void) {
    if (!g_nsmethodsignature_cls) mb_objc_invocation_init();
    return g_nsmethodsignature_cls;
}

mb_class_t *mb_foundation_nsinvocation_class(void) {
    if (!g_nsinvocation_cls) mb_objc_invocation_init();
    return g_nsinvocation_cls;
}

int mb_objc_is_invocation_object(void *obj) {
    if (!obj) return 0;
    mb_class_t *cls = mb_foundation_nsinvocation_class();
    if (!cls) return 0;
    mb_class_t *c = *(mb_class_t **)obj;
    for (int i = 0; c && i < 256; i++, c = c->superclass)
        if (c == cls) return 1;
    return 0;
}

int mb_objc_is_method_signature_object(void *obj) {
    if (!obj) return 0;
    mb_class_t *cls = mb_foundation_nsmethodsignature_class();
    if (!cls) return 0;
    mb_class_t *c = *(mb_class_t **)obj;
    for (int i = 0; c && i < 256; i++, c = c->superclass)
        if (c == cls) return 1;
    return 0;
}

int mb_objc_invocation_get_return_bits(void *inv_obj, uint64_t *bits_out) {
    mb_inv_t *inv = mb_inv_for(inv_obj);
    if (!inv) return 0;
    if (bits_out) {
        uint64_t bits = 0;
        memcpy(&bits, inv->rbuf, sizeof(bits));
        *bits_out = bits;
    }
    return inv->rset ? 1 : 0;
}

void mb_objc_invocation_object_cleanup(void *obj) {
    if (!obj || !mb_objc_is_invocation_object(obj)) return;
    mb_inv_obj_t *o = (mb_inv_obj_t *)obj;
    mb_inv_t *inv = (mb_inv_t *)o->inv;
    o->inv = NULL;
    mb_inv_free(inv);
}

/* Method-signature objects are not freed through the refcount destroy path
 * for host classes other than Foundation's cleanup hook; register the
 * signature cleanup through the same dispatch (foundation_init.c checks
 * mb_objc_is_method_signature_object). */
void mb_objc_method_signature_cleanup(void *obj) {
    if (!obj || !mb_objc_is_method_signature_object(obj)) return;
    mb_msig_obj_t *o = (mb_msig_obj_t *)obj;
    mb_msig_t *sig = o->sig;
    o->sig = NULL;
    mb_msig_free(sig);
}
