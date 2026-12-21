/*
 * objc_invocation.c — NSMethodSignature and NSInvocation (agent C, Wave 3).
 *
 * DC3.2 (b) supported-argument-type subset: clang method type encodings
 * ("v24@0:8i16i20") are parsed for the return type, frame size and each
 * argument; NSInvocation invokes the target with up to four integer /
 * pointer / object arguments (argument indices 2..5; 0 = self, 1 = _cmd)
 * and captures the x0 (integer/pointer/object) or v0 (double, no-argument
 * methods) return.  A guest target's method is entered through the ARM64
 * guest-call bridge; a host target's host IMP is called directly; a class
 * target invokes a class method on its metaclass.
 *
 * Documented gaps: struct/float/double arguments, struct returns
 * (>16 bytes / HFA), object return-value retention, >4 user arguments and
 * methodSignatureForSelector: for property accessors that have no method.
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
    uint64_t args[4];
    int arg_set[4];
    int nargs;
    uint64_t ret;
    int ret_set;
    int retain_args;
    int retained_target;
    int retained_mask;
} mb_inv_t;

static void *mb_inv_sig_obj(void *sig_obj) { return sig_obj; }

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
    return (u64)mb_objc_type_size(o->sig->ret[0]);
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
        if ((inv->retained_mask & (1 << i)) && inv->args[i])
            objc_release((void *)(uintptr_t)inv->args[i]);
    }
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
static size_t mb_inv_arg_size(mb_inv_t *inv, long idx) {
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    if (!so || !so->sig || idx < 0 || idx + 1 >= so->sig->nargs) return 0;
    const char *enc = so->sig->args[idx + 1];
    if (!enc || !*enc) return 0;
    size_t sz = mb_objc_type_size(enc[0]);
    return sz ? sz : 8;
}
static u64 ni_setArgumentAtIndex(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *src = P(a2);
    long idx = (long)a3;
    if (!inv || !src || idx < 2 || idx >= 6) return 0;
    size_t sz = mb_inv_arg_size(inv, idx);
    if (sz == 0) sz = 8;
    if (sz > 8) sz = 8;
    uint64_t v = 0;
    memcpy(&v, src, sz);
    int slot = (int)(idx - 2);
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    const char *enc = (so && so->sig && idx + 1 < so->sig->nargs)
                          ? so->sig->args[idx + 1] : "";
    if (inv->retain_args && enc && enc[0] == '@') {
        void *nv = (void *)(uintptr_t)v;
        if (nv) { objc_retain(nv); }
        if ((inv->retained_mask & (1 << slot)) && inv->args[slot])
            objc_release((void *)(uintptr_t)inv->args[slot]);
        inv->retained_mask |= (1 << slot);
    }
    inv->args[slot] = v;
    inv->arg_set[slot] = 1;
    return 0;
}
static u64 ni_getArgumentAtIndex(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *dst = P(a2);
    long idx = (long)a3;
    if (!inv || !dst || idx < 2 || idx >= 6) return 0;
    size_t sz = mb_inv_arg_size(inv, idx);
    if (sz == 0) sz = 8;
    if (sz > 8) sz = 8;
    uint64_t v = inv->args[idx - 2];
    memcpy(dst, &v, sz);
    return 0;
}
static u64 ni_setReturnValue(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *src = P(a2);
    if (!inv || !src) return 0;
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    size_t sz = 8;
    if (so && so->sig && so->sig->ret && so->sig->ret[0]) {
        size_t t = mb_objc_type_size(so->sig->ret[0]);
        if (t) sz = t;
    }
    if (sz > 8) sz = 8;
    uint64_t v = 0;
    memcpy(&v, src, sz);
    inv->ret = v;
    inv->ret_set = 1;
    return 0;
}
static u64 ni_getReturnValue(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_inv_t *inv = mb_inv_for(P(self));
    void *dst = P(a2);
    if (!inv || !dst) return 0;
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    size_t sz = 8;
    if (so && so->sig && so->sig->ret && so->sig->ret[0]) {
        size_t t = mb_objc_type_size(so->sig->ret[0]);
        if (t) sz = t;
    }
    if (sz > 8) sz = 8;
    memcpy(dst, &inv->ret, sz);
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
        mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
        for (int i = 0; i < 4; i++) {
            if (!inv->arg_set[i] || !inv->args[i]) continue;
            if (!so || !so->sig || i + 3 >= so->sig->nargs) continue;
            const char *enc = so->sig->args[i + 3];
            if (enc && enc[0] == '@') {
                objc_retain((void *)(uintptr_t)inv->args[i]);
                inv->retained_mask |= (1 << i);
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
static void mb_inv_do_invoke(mb_inv_t *inv) {
    if (!inv || !inv->target || !inv->sel) return;
    mb_class_t *cls = *(mb_class_t **)inv->target;
    if (!cls) return;
    mb_class_t *start = mb_objc_is_meta_class(cls) ? cls : cls;
    const char *name = (const char *)inv->sel;
    mb_method_entry_t *m = mb_objc_lookup_method_entry(start, name);
    if (!m || m->imp_kind == MB_IMP_NONE || m->imp_kind == MB_IMP_HOOK)
        return;
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (!mb_objc_call_entry(m->imp, m->imp_kind, U(inv->target), U(inv->sel),
                            inv->args[0], inv->args[1], inv->args[2],
                            inv->args[3], 0, &r))
        return;
    mb_msig_obj_t *so = (mb_msig_obj_t *)inv->sig_obj;
    char rt = (so && so->sig && so->sig->ret) ? so->sig->ret[0] : 'v';
    if (rt == 'd') {
        uint64_t bits = 0;
        memcpy(&bits, &r.v0, sizeof(bits));
        inv->ret = bits;
    } else if (rt == 'f') {
        float f = (float)r.v0;
        uint32_t bits = 0;
        memcpy(&bits, &f, sizeof(bits));
        inv->ret = bits;
    } else {
        inv->ret = r.x0;
    }
    inv->ret_set = 1;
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
    if (bits_out) *bits_out = inv->ret;
    return inv->ret_set ? 1 : 0;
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
