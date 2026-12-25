/*
 * nsstring.c — immutable NSString, NSConstantString support and the
 * printf-like formatter used by stringWithFormat: and NSLog.
 *
 * Object layout (24 bytes): { Class isa; char *utf8; uint32_t length; }.
 * This matches clang's -fno-constant-cfstrings NSConstantString object.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>

#include "../objc_internal.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

typedef struct {
    mb_class_t *isa;
    char *utf8;
    uint32_t length;
    uint32_t pad;
} mb_string_t;

/* Apple clang's -fconstant-cfstrings literals use the 32-byte
 * __CFConstantString layout {isa; uint32_t flags; pad; const char *str;
 * long length} whose isa is bound to the NSConstantString class object,
 * while -fno-constant-cfstrings literals and the runtime's dynamic
 * strings use the 24-byte NSConstantString layout {isa; char *utf8;
 * uint32_t length}.  The field at +8 is a pointer (>= 0x10000) in the
 * NSConstantString layout and a small flags word in the CF layout. */
static int mb_string_is_cf_layout(const void *str) {
    uint64_t w = 0;
    memcpy(&w, (const char *)str + 8, sizeof(w));
    return w != 0 && w < 0x10000;
}

const char *mb_nsstring_cstr(void *str, size_t *len_out) {
    if (!str) { if (len_out) *len_out = 0; return "(null)"; }
    mb_string_t *s = (mb_string_t *)str;
    if (mb_string_is_cf_layout(str)) {
        const char *cstr = NULL;
        uint64_t clen = 0;
        memcpy(&cstr, (const char *)str + 16, sizeof(cstr));
        memcpy(&clen, (const char *)str + 24, sizeof(clen));
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "nsstrdbg obj=%p cfstr=%p len=%llu\n", str,
                    (const void *)cstr, (unsigned long long)clen);
        if (len_out) *len_out = (size_t)clen;
        return cstr ? cstr : "";
    }
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "nsstrdbg obj=%p utf8=%p len=%u\n", str,
                (void *)s->utf8, s->length);
    if (len_out) *len_out = s->length;
    return s->utf8 ? s->utf8 : "";
}

void *mb_nsstring_new_owned(char *buf, size_t len, size_t cap) {
    (void)cap;
    mb_class_t *cls = mb_foundation_nscfstring_class();
    if (!cls) cls = mb_foundation_nsstring_class();
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) { free(buf); return NULL; }
    char *g = (char *)mb_objc_guest_alloc(len + 1);
    if (!g) { free(buf); objc_release(obj); return NULL; }
    if (buf && len) memcpy(g, buf, len);
    g[len] = '\0';
    free(buf);
    mb_string_t *s = (mb_string_t *)obj;
    s->utf8 = g;
    s->length = (uint32_t)len;
    return obj;
}

void *mb_nsstring_from_bytes(const char *bytes, size_t len) {
    char *buf = (char *)malloc(len + 1);
    if (!buf) return NULL;
    if (bytes && len) memcpy(buf, bytes, len);
    buf[len] = '\0';
    void *obj = mb_nsstring_new_owned(buf, len, len + 1);
    return obj ? objc_autorelease(obj) : NULL;
}

void *mb_nsstring_from_cstr(const char *s) {
    if (!s) s = "";
    return mb_nsstring_from_bytes(s, strlen(s));
}

void mb_nsstring_cleanup(void *obj) {
    if (!obj) return;
    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls) return;
    /* Constant strings point into __TEXT and must not be freed.  The
     * cluster class of dynamic strings is __NSCFString; NSConstantString
     * subclasses it. */
    mb_class_t *ccls = mb_foundation_class_named("NSConstantString");
    if (cls != NULL && (cls == ccls || cls->superclass == NULL)) {
        mb_string_t *s = (mb_string_t *)obj;
        /* Buffers are allocated from the guest stack arena; nothing to free
         * from the host heap. NSConstantString instances are untracked. */
        s->utf8 = NULL;
        s->length = 0;
    }
}

int mb_nsstring_object_equal(void *a, void *b) {
    if (a == b) return 1;
    size_t la = 0, lb = 0;
    const char *sa = mb_nsstring_cstr(a, &la);
    const char *sb = mb_nsstring_cstr(b, &lb);
    if (!sa || !sb || la != lb) return 0;
    return memcmp(sa, sb, la) == 0;
}

/* ------------------------------------------------------------------ formatter */

typedef struct {
    char *buf;
    size_t len, cap;
} mb_sbuf_t;

static int mb_sb_reserve(mb_sbuf_t *b, size_t add) {
    if (b->len + add + 1 <= b->cap) return 0;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->len + add + 1) cap *= 2;
    char *n = (char *)realloc(b->buf, cap);
    if (!n) return -1;
    b->buf = n;
    b->cap = cap;
    return 0;
}

static void mb_sb_add(mb_sbuf_t *b, const char *s, size_t n) {
    if (!s || mb_sb_reserve(b, n) != 0) return;
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = '\0';
}

/* Argument source for the formatter: separate integer/FP register files
 * (dispatch without a captured caller SP) or unified 8-byte stack slots
 * (Apple's ARM64 variadic ABI at the caller SP). */
typedef struct {
    uint64_t *iregs;
    int niregs;
    int iidx;
    const mb_fp_snapshot_t *fp;
    int fidx;
    const uint64_t *slots;
    int sidx;
} mb_fmt_args_t;

static uint64_t mb_next_int(mb_fmt_args_t *a) {
    if (a->slots) return a->slots[a->sidx++];
    if (a->iregs && a->iidx < a->niregs) return a->iregs[a->iidx++];
    a->iidx++;
    return 0;
}

static double mb_next_fp(mb_fmt_args_t *a) {
    double d = 0.0;
    if (a->slots) {
        uint64_t bits = a->slots[a->sidx++];
        memcpy(&d, &bits, sizeof(d));
        return d;
    }
    if (a->fp && a->fidx < 8) d = a->fp->d[a->fidx];
    a->fidx++;
    return d;
}

static void mb_append_snprintf(mb_sbuf_t *b, const char *conv, long long v,
                               unsigned long long uv, int is_unsigned,
                               double dv, int is_float, const char *sp) {
    char tmp[512];
    int n = 0;
    if (is_float) n = snprintf(tmp, sizeof(tmp), conv, dv);
    else if (is_unsigned) n = snprintf(tmp, sizeof(tmp), conv, uv);
    else n = snprintf(tmp, sizeof(tmp), conv, v);
    if (sp) {
        /* not used */
        (void)sp;
    }
    if (n > 0) {
        size_t m = (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1;
        mb_sb_add(b, tmp, m);
    }
}

static char *mb_format_build_core(const char *fmt, uint64_t *iregs, int niregs,
                                  const mb_fp_snapshot_t *fp,
                                  const uint64_t *slots, size_t *out_len) {
    mb_sbuf_t b = {0};
    if (!fmt) fmt = "";
    mb_fmt_args_t a;
    memset(&a, 0, sizeof(a));
    a.iregs = iregs;
    a.niregs = niregs;
    a.fp = fp;
    a.slots = slots;
    for (size_t i = 0; fmt[i]; ) {
        if (fmt[i] != '%') {
            size_t j = i;
            while (fmt[j] && fmt[j] != '%') j++;
            mb_sb_add(&b, fmt + i, j - i);
            i = j;
            continue;
        }
        size_t start = i++;
        if (fmt[i] == '%') {
            mb_sb_add(&b, "%", 1);
            i++;
            continue;
        }
        char conv[64];
        size_t ci = 0;
        conv[ci++] = '%';
        while (fmt[i] && strchr("-+ 0#", fmt[i]) && ci + 2 < sizeof(conv))
            conv[ci++] = fmt[i++];
        if (fmt[i] == '*') {
            int w = (int)(int32_t)mb_next_int(&a);
            ci += (size_t)snprintf(conv + ci, sizeof(conv) - ci, "%d", w);
            i++;
        } else {
            while (fmt[i] >= '0' && fmt[i] <= '9' && ci + 2 < sizeof(conv))
                conv[ci++] = fmt[i++];
        }
        if (fmt[i] == '.') {
            if (ci + 2 < sizeof(conv)) conv[ci++] = fmt[i++];
            if (fmt[i] == '*') {
                int p = (int)(int32_t)mb_next_int(&a);
                ci += (size_t)snprintf(conv + ci, sizeof(conv) - ci, "%d", p);
                i++;
            } else {
                while (fmt[i] >= '0' && fmt[i] <= '9' && ci + 2 < sizeof(conv))
                    conv[ci++] = fmt[i++];
            }
        }
        int len_mod = 0; /* 0 none, 1 l, 2 ll, 3 z/t, 4 h */
        if (fmt[i] == 'l') {
            len_mod = 1; i++;
            if (fmt[i] == 'l') { len_mod = 2; i++; }
        } else if (fmt[i] == 'z' || fmt[i] == 't' || fmt[i] == 'j') {
            len_mod = 2; i++;
        } else if (fmt[i] == 'h') {
            len_mod = 4; i++;
            if (fmt[i] == 'h') i++;
        }
        char spec = fmt[i] ? fmt[i++] : '\0';
        if (spec == '\0') {
            (void)start;
            break;
        }
        if (spec == '@') {
            uint64_t v = mb_next_int(&a);
            void *desc = mb_objc_object_description(P(v));
            if (!desc) { mb_sb_add(&b, "(null)", 6); continue; }
            size_t dl = 0;
            const char *ds = mb_nsstring_cstr(desc, &dl);
            mb_sb_add(&b, ds, dl);
        } else if (spec == 's') {
            const char *s = (const char *)P(mb_next_int(&a));
            if (!s) s = "(null)";
            /* honor a simple .precision limit if present (not required for
             * the basic surface, ignored). */
            mb_sb_add(&b, s, strlen(s));
        } else if (spec == 'c') {
            char c = (char)mb_next_int(&a);
            mb_sb_add(&b, &c, 1);
        } else if (spec == 'd' || spec == 'i') {
            long long v = (long long)(int64_t)mb_next_int(&a);
            if (len_mod == 4) v = (long long)(short)v;
            conv[ci++] = 'l'; conv[ci++] = 'l'; conv[ci++] = 'd';
            conv[ci] = '\0';
            mb_append_snprintf(&b, conv, v, 0, 0, 0.0, 0, NULL);
        } else if (spec == 'u' || spec == 'x' || spec == 'X' || spec == 'o') {
            unsigned long long v = mb_next_int(&a);
            conv[ci++] = 'l'; conv[ci++] = 'l'; conv[ci++] = spec;
            conv[ci] = '\0';
            mb_append_snprintf(&b, conv, 0, v, 1, 0.0, 0, NULL);
        } else if (strchr("fFeEgGaA", spec)) {
            double v = mb_next_fp(&a);
            conv[ci++] = spec; conv[ci] = '\0';
            mb_append_snprintf(&b, conv, 0, 0, 0, v, 1, NULL);
        } else if (spec == 'p') {
            void *v = P(mb_next_int(&a));
            conv[ci++] = 'p'; conv[ci] = '\0';
            char tmp[64];
            int n = snprintf(tmp, sizeof(tmp), conv, v);
            if (n > 0) mb_sb_add(&b, tmp, (size_t)n);
        } else if (spec == 'D') {
            (void)start;
        } else {
            mb_sb_add(&b, fmt + start, i - start);
        }
    }
    if (!b.buf) { b.buf = (char *)calloc(1, 1); }
    if (out_len) *out_len = b.len;
    return b.buf;
}

char *mb_format_build(const char *fmt, uint64_t *iregs, int niregs,
                      const mb_fp_snapshot_t *fp, size_t *out_len) {
    return mb_format_build_core(fmt, iregs, niregs, fp, NULL, out_len);
}

char *mb_format_build_slots(const char *fmt, uint64_t sp, size_t *out_len) {
    if (!sp) return mb_format_build_core(fmt, NULL, 0, NULL, NULL, out_len);
    return mb_format_build_core(fmt, NULL, 0, NULL,
                                (const uint64_t *)(uintptr_t)sp, out_len);
}

void *mb_nsstring_format_slots_owned(const char *fmt, uint64_t sp) {
    size_t len = 0;
    char *buf = mb_format_build_slots(fmt, sp, &len);
    if (!buf) return NULL;
    return mb_nsstring_new_owned(buf, len, len + 1);
}

void *mb_nsstring_format_owned(const char *fmt, uint64_t *iregs, int niregs,
                               const mb_fp_snapshot_t *fp) {
    size_t len = 0;
    char *buf = mb_format_build(fmt, iregs, niregs, fp, &len);
    if (!buf) return NULL;
    return mb_nsstring_new_owned(buf, len, len + 1);
}

void *mb_nsstring_format_from_regs(const char *fmt, uint64_t *iregs, int niregs,
                                   const mb_fp_snapshot_t *fp) {
    void *s = mb_nsstring_format_owned(fmt, iregs, niregs, fp);
    if (getenv("MB_OBJC_DEBUG") && s) {
        size_t l = 0;
        const char *cs = mb_nsstring_cstr(s, &l);
        fprintf(stderr, "nsfmtdbg niregs=%d len=%zu str='%s'\n",
                niregs, l, cs ? cs : "(null)");
    }
    return s ? objc_autorelease(s) : NULL;
}

/* ------------------------------------------------------------------ methods */

static u64 ns_length(ARGS6) {
    UNUSED6;
    size_t l = 0;
    mb_nsstring_cstr(P(self), &l);
    return (u64)l;
}
static u64 ns_utf8(ARGS6) {
    UNUSED6;
    size_t l = 0;
    return U(mb_nsstring_cstr(P(self), &l));
}
static u64 ns_isEqualToString(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other || !mb_nsstring_is_obj(other)) return 0;
    return (u64)mb_nsstring_object_equal(P(self), other);
}
static u64 ns_isEqual(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    return (u64)mb_objc_objects_equal(P(self), P(a2));
}
static u64 ns_description(ARGS6) { UNUSED6; return self; }
static u64 ns_append(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    size_t la = 0, lb = 0;
    const char *sa = mb_nsstring_cstr(P(self), &la);
    void *other = P(a2);
    if (!other || !mb_nsstring_is_obj(other)) other = NULL;
    const char *sb = other ? mb_nsstring_cstr(other, &lb) : "";
    char *buf = (char *)malloc(la + lb + 1);
    if (!buf) return 0;
    memcpy(buf, sa, la);
    if (lb) memcpy(buf + la, sb, lb);
    buf[la + lb] = '\0';
    void *r = mb_nsstring_new_owned(buf, la + lb, la + lb + 1);
    return U(r ? objc_autorelease(r) : NULL);
}

static u64 ns_class_string(ARGS6) {
    UNUSED6;
    return U(mb_nsstring_from_cstr(""));
}
static u64 ns_class_withUTF8String(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    const char *cstr = (const char *)P(a2);
    if (!cstr) return 0;
    return U(mb_nsstring_from_cstr(cstr));
}
static u64 ns_class_withString(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *other = P(a2);
    if (!other || !mb_nsstring_is_obj(other))
        return U(mb_nsstring_from_cstr(""));
    size_t l = 0;
    const char *s = mb_nsstring_cstr(other, &l);
    return U(mb_nsstring_from_bytes(s, l));
}
static u64 ns_class_withFormat(ARGS6) {
    (void)sel;
    const char *fmt = NULL;
    void *fmt_obj = P(a2);
    if (fmt_obj && mb_nsstring_is_obj(fmt_obj)) {
        fmt = mb_nsstring_cstr(fmt_obj, NULL);
    } else {
        fmt = (const char *)P(a2);
    }
    /* Apple's ARM64 variadic ABI passes variadic arguments on the guest
     * stack (8-byte slots) at the caller's SP; the dispatch stub publishes
     * that SP through its scratch struct.  In slot mode every conversion
     * (including %f) reads its own 8-byte slot; fall back to x3..x5 and the
     * FP snapshot only when no stack pointer was captured. */
    uint64_t vsp = mb_objc_vararg_stack();
    if (vsp) {
        if (getenv("MB_OBJC_DEBUG"))
            fprintf(stderr, "nsfmtdbg fmt=%s vsp=%llx slots\n",
                    fmt ? fmt : "(null)", (unsigned long long)vsp);
        void *s = mb_nsstring_format_slots_owned(fmt ? fmt : "", vsp);
        return U(s ? objc_autorelease(s) : NULL);
    }
    uint64_t iregs[4] = { a3, a4, a5, 0 };
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "nsfmtdbg fmt=%s regs a0=%llx a1=%llx a2=%llx\n",
                fmt ? fmt : "(null)",
                (unsigned long long)iregs[0], (unsigned long long)iregs[1],
                (unsigned long long)iregs[2]);
    return U(mb_nsstring_format_from_regs(fmt ? fmt : "",
                                          iregs, 4, mb_objc_fp_snapshot()));
}

const mb_host_method_t *mb_nsstring_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"length", "Q16@0:8", (void *)ns_length},
        {"UTF8String", "*16@0:8", (void *)ns_utf8},
        {"isEqualToString:", "c24@0:8@16", (void *)ns_isEqualToString},
        {"isEqual:", "c24@0:8@16", (void *)ns_isEqual},
        {"description", "@16@0:8", (void *)ns_description},
        {"stringByAppendingString:", "@24@0:8@16", (void *)ns_append},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsstring_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"string", "@16@0:8", (void *)ns_class_string},
        {"stringWithUTF8String:", "@24@0:8*16", (void *)ns_class_withUTF8String},
        {"stringWithString:", "@24@0:8@16", (void *)ns_class_withString},
        {"stringWithFormat:", "@24@0:8@16", (void *)ns_class_withFormat},
        {NULL, NULL, NULL}
    };
    return m;
}
