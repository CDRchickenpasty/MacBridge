/*
 * ns_keyed_unarchiver.c — NSKeyedUnarchiver class and keyed archive
 * graph decoder for MacBridge (agent H, Wave 3).
 *
 * Decodes the bplist00 keyed archive graph parsed by ns_keyed_archiver.c:
 * Foundation classes decode natively; custom classes with an
 * initWithCoder: method are instantiated and decoded (host directly,
 * guest through mb_foundation_io_call_guest); class dicts without
 * initWithCoder: decode to an NSMutableDictionary with "$classname"
 * plus the decoded keys (the agent D nib-loader contract).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"
#define MB_KEYED_ARCHIVER_IMPL
#include "../mb_keyed_archiver.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define DEC_MAX_CTX 16
#define DEC_MAX_ALLOWED 16
#define DEC_MAX_DEPTH 256
#define DEC_MAX_CLASSMAP 64
#define DEC_CLASS_NAME 128

typedef struct {
    mb_h_io_bnode_t *tree;
    mb_h_io_bnode_t *objects;
    mb_h_io_bnode_t *top;
    void *coder;
    void **cache;
    size_t cache_n;
    mb_h_io_bnode_t *ctx[DEC_MAX_CTX];
    int nctx;
    int failed;
    int finished;
    int requires_secure;
    void *allowed[DEC_MAX_ALLOWED];
    size_t nallowed;
    int has_allowed;
} dec_state_t;

typedef struct {
    mb_class_t *isa;
    dec_state_t *st;
} dec_obj_t;

static mb_class_t *g_unarchiver_cls;

static struct {
    char name[DEC_CLASS_NAME];
    void *cls;
    int used;
} g_classmap[DEC_MAX_CLASSMAP];

static void dec_fail_line(dec_state_t *s, int line) {
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "decfail line %d\n", line);
    if (s) s->failed = 1;
}
#define dec_fail(s) dec_fail_line((s), __LINE__)

static dec_state_t *dec_state_of(void *obj, int create) {
    if (!obj) return NULL;
    dec_obj_t *o = (dec_obj_t *)obj;
    if (o->st) return o->st;
    if (!create) return NULL;
    dec_state_t *s = (dec_state_t *)mb_objc_guest_alloc(sizeof(*s));
    if (!s) return NULL;
    s->coder = obj;
    o->st = s;
    return s;
}

static void *dec_resolve_class(const char *name) {
    if (!name || !*name) return NULL;
    for (int i = 0; i < DEC_MAX_CLASSMAP; i++) {
        if (g_classmap[i].used) {
            if (strcmp(g_classmap[i].name, name) == 0) return g_classmap[i].cls;
            continue;
        }
    }
    return objc_getClass(name);
}

/* ------------------------------------------------ bnode decode helpers */

static void *dec_ref(dec_state_t *s, uint64_t uid, int depth);

static void *dec_value_node(dec_state_t *s, mb_h_io_bnode_t *n, int depth) {
    if (!s || !n) return NULL;
    if (n->kind == MB_BN_UID) return dec_ref(s, n->uid, depth + 1);
    return mb_h_io_bnode_to_foundation(n, depth + 1);
}

static mb_h_io_bnode_t *dec_current(dec_state_t *s) {
    if (!s || s->nctx <= 0) return NULL;
    return s->ctx[s->nctx - 1];
}

static char *dec_escape_key(const char *k, size_t len, size_t *out_len) {
    char *out = (char *)malloc(len + 2);
    if (!out) return NULL;
    if (len && k[0] == '$') {
        out[0] = '$';
        memcpy(out + 1, k, len);
        out[len + 1] = 0;
        *out_len = len + 1;
    } else {
        if (len) memcpy(out, k, len);
        out[len] = 0;
        *out_len = len;
    }
    return out;
}

static mb_h_io_bnode_t *dec_raw_for_key(dec_state_t *s, void *key_obj) {
    if (!s || s->failed || s->finished) return NULL;
    if (!key_obj || !mb_nsstring_is_obj(key_obj)) return NULL;
    size_t klen = 0;
    const char *k = mb_h_io_nsstring_cstr(key_obj, &klen);
    if (!k) return NULL;
    size_t elen = 0;
    char *ek = dec_escape_key(k, klen, &elen);
    if (!ek) return NULL;
    mb_h_io_bnode_t *d = dec_current(s);
    mb_h_io_bnode_t *v = mb_h_io_bnode_dict_get(d, ek);
    free(ek);
    return v;
}

static int dec_class_name(dec_state_t *s, uint64_t cuid, char *out,
                          size_t outcap) {
    if (!s || !s->objects || cuid >= s->objects->count) return 0;
    mb_h_io_bnode_t *info = s->objects->items[cuid];
    if (!info || info->kind != MB_BN_DICT) return 0;
    mb_h_io_bnode_t *cn = mb_h_io_bnode_dict_get(info, "$classname");
    if ((!cn || cn->kind != MB_BN_STRING)) {
        mb_h_io_bnode_t *cs = mb_h_io_bnode_dict_get(info, "$classes");
        if (cs && (cs->kind == MB_BN_ARRAY || cs->kind == MB_BN_SET) &&
            cs->count > 0 && cs->items[0] &&
            cs->items[0]->kind == MB_BN_STRING)
            cn = cs->items[0];
    }
    if (!cn || cn->kind != MB_BN_STRING || cn->len >= outcap) return 0;
    memcpy(out, cn->bytes, cn->len);
    out[cn->len] = 0;
    return 1;
}

static int dec_is_allowed(dec_state_t *s, void *obj) {
    if (!s || !obj || !s->has_allowed) return 1;
    void *c = object_getClass(obj);
    int guard = 0;
    while (c && guard++ < 64) {
        for (size_t i = 0; i < s->nallowed; i++)
            if (s->allowed[i] == c) return 1;
        void *next = class_getSuperclass(c);
        if (next == c) break;
        c = next;
    }
    return 0;
}

static void *dec_make_string(const mb_h_io_bnode_t *n, int mutable) {
    if (!n || n->kind != MB_BN_STRING) return NULL;
    if (!mutable) return mb_h_io_string_len((const char *)n->bytes, n->len);
    void *base = mb_h_io_string_len((const char *)n->bytes, n->len);
    if (!base) return NULL;
    void *mc = (void *)mb_foundation_nsmutablestring_class();
    if (!mc) return base;
    void *r = (void *)(uintptr_t)mb_h_io_call_class(
        (void *)mc, "stringWithString:", U(base), 0, 0, 0);
    return r ? r : base;
}

static void *dec_value_dict(dec_state_t *s, mb_h_io_bnode_t *node) {
    const uint8_t *bytes = NULL;
    size_t size = 0;
    const char *type = NULL;
    mb_h_io_bnode_t *sp = mb_h_io_bnode_dict_get(node, "NS.special");
    if (sp && sp->kind == MB_BN_INT) {
        long spv = (long)sp->i;
        const char *key = NULL;
        const char *t = NULL;
        double vals[4] = {0, 0, 0, 0};
        int nvals = 0;
        if (spv == 1) { key = "NS.pointval"; t = "{CGPoint=dd}"; nvals = 2; }
        else if (spv == 2) { key = "NS.sizeval"; t = "{CGSize=dd}"; nvals = 2; }
        else if (spv == 3) {
            key = "NS.rectval";
            t = "{CGRect={CGPoint=dd}{CGSize=dd}}";
            nvals = 4;
        } else {
            return NULL;
        }
        mb_h_io_bnode_t *sv = mb_h_io_bnode_dict_get(node, key);
        if (!sv || sv->kind != MB_BN_STRING) return NULL;
        char text[256];
        if (sv->len >= sizeof(text)) return NULL;
        memcpy(text, sv->bytes, sv->len);
        text[sv->len] = 0;
        const char *p = text;
        for (int i = 0; i < nvals; i++) {
            while (*p && (*p == '{' || *p == '}' || *p == ' ' || *p == ',' ||
                          *p == '\t'))
                p++;
            char *end = NULL;
            vals[i] = strtod(p, &end);
            if (end == p) return NULL;
            p = end;
        }
        while (*p && (*p == '}' || *p == ' ' || *p == ',' || *p == '\t')) p++;
        if (*p) return NULL;
        uint8_t raw[32];
        memcpy(raw, vals, (size_t)nvals * sizeof(double));
        return mb_h_io_value_new_raw(t, raw, (size_t)nvals * sizeof(double));
    }
    mb_h_io_bnode_t *vn = mb_h_io_bnode_dict_get(node, "NS.value");
    mb_h_io_bnode_t *tn = mb_h_io_bnode_dict_get(node, "NS.objCType");
    if (!vn || !tn || vn->kind != MB_BN_DATA || tn->kind != MB_BN_STRING)
        return NULL;
    if (tn->len >= 128) return NULL;
    char tbuf[128];
    memcpy(tbuf, tn->bytes, tn->len);
    tbuf[tn->len] = 0;
    bytes = vn->bytes;
    size = vn->len;
    type = tbuf;
    return mb_h_io_value_new_raw(type, bytes, size);
}

static void *dec_indexset_dict(mb_h_io_bnode_t *node) {
    mb_h_io_bnode_t *rc = mb_h_io_bnode_dict_get(node, "NSRangeCount");
    long count = 0;
    if (rc && rc->kind == MB_BN_INT) count = (long)rc->i;
    if (count < 0 || count > (1 << 20)) return NULL;
    if (count == 0) {
        void *cls = NSIndexSet_class();
        if (!cls) return NULL;
        return (void *)(uintptr_t)mb_h_io_call_class(cls, "indexSet", 0, 0, 0, 0);
    }
    uint64_t *ranges = (uint64_t *)calloc((size_t)count * 2, sizeof(uint64_t));
    if (!ranges) return NULL;
    int ok = 1;
    if (count == 1) {
        mb_h_io_bnode_t *lo = mb_h_io_bnode_dict_get(node, "NSLocation");
        mb_h_io_bnode_t *ln = mb_h_io_bnode_dict_get(node, "NSLength");
        if (!lo || !ln || lo->kind != MB_BN_INT || ln->kind != MB_BN_INT) ok = 0;
        else { ranges[0] = (uint64_t)lo->i; ranges[1] = (uint64_t)ln->i; }
    } else {
        mb_h_io_bnode_t *rd = mb_h_io_bnode_dict_get(node, "NSRangeData");
        if (!rd || rd->kind != MB_BN_DATA) ok = 0;
        else {
            size_t pos = 0, got = 0;
            while (pos < rd->len && got < (size_t)count * 2) {
                uint64_t v = 0;
                int shift = 0;
                for (;;) {
                    if (pos >= rd->len || shift > 63) { ok = 0; break; }
                    uint8_t b = rd->bytes[pos++];
                    v |= ((uint64_t)(b & 0x7F)) << shift;
                    if (!(b & 0x80)) break;
                    shift += 7;
                }
                if (!ok) break;
                ranges[got++] = v;
            }
            if (ok && (got != (size_t)count * 2 || pos != rd->len)) ok = 0;
        }
    }
    if (!ok) { free(ranges); return NULL; }
    void *r = mb_h_io_indexset_new(ranges, (size_t)count);
    free(ranges);
    return r;
}

static void *dec_fallback_dict(dec_state_t *s, uint64_t uid,
                               mb_h_io_bnode_t *node, const char *cname,
                               int depth) {
    void *md = mb_h_io_mutable_dict_new();
    if (!md) { dec_fail(s); return NULL; }
    if (s->cache_n > uid) s->cache[uid] = md;
    objc_autorelease(md);
    for (size_t i = 0; i < node->nkeys; i++) {
        mb_h_io_bnode_t *k = node->keys[i];
        if (!k || k->kind != MB_BN_STRING) { dec_fail(s); return NULL; }
        if (k->len == 6 && memcmp(k->bytes, "$class", 6) == 0) continue;
        size_t kl = k->len;
        const uint8_t *kb = k->bytes;
        if (kl >= 2 && kb[0] == '$' && kb[1] == '$') { kb++; kl--; }
        void *key = mb_h_io_string_len((const char *)kb, kl);
        if (!key) { dec_fail(s); return NULL; }
        void *val = dec_value_node(s, node->vals[i], depth + 1);
        if (s->failed) return NULL;
        if (!val) continue;
        mb_h_io_dict_set(md, key, val);
    }
    void *cn = mb_h_io_string(cname);
    if (cn) mb_h_io_dict_set(md, mb_h_io_string("$classname"), cn);
    return md;
}

static int dec_class_supports_secure(void *cls) {
    void *sel = sel_registerName("supportsSecureCoding");
    if (!cls || !sel) return 0;
    void *m = class_getClassMethod(cls, sel);
    if (!m) return 0;
    void *imp = method_getImplementation(m);
    if (!imp) return 0;
    if (mb_objc_is_host_class((mb_class_t *)cls))
        return mb_h_io_invoke(imp, cls, sel, 0, 0, 0, 0) ? 1 : 0;
    uint64_t r = 0;
    if (!mb_h_io_guest_call((uint64_t)(uintptr_t)imp, U(cls), U(sel), 0, 0,
                            &r))
        return 0;
    return r ? 1 : 0;
}

static void *dec_custom(dec_state_t *s, uint64_t uid, mb_h_io_bnode_t *node,
                        const char *cname, int depth) {
    /* Nested custom classes only have to support secure coding when
     * requiresSecureCoding is set; explicit class/call checks happen in
     * decodeObjectOfClass(es):forKey: and the +unarchived root entry
     * points. */
    void *cls = dec_resolve_class(cname);
    if (!cls) return dec_fallback_dict(s, uid, node, cname, depth);
    void *sel = sel_registerName("initWithCoder:");
    void *m = sel ? class_getInstanceMethod(cls, sel) : NULL;
    if (!m) return dec_fallback_dict(s, uid, node, cname, depth);
    if (s->requires_secure) {
        if (!dec_class_supports_secure(cls)) {
            dec_fail(s);
            return NULL;
        }
    }
    if (s->nctx >= DEC_MAX_CTX) { dec_fail(s); return NULL; }
    void *inst = class_createInstance(cls, 0);
    if (!inst) { dec_fail(s); return NULL; }
    s->ctx[s->nctx++] = node;
    void *imp = method_getImplementation(m);
    void *res = NULL;
    if (!imp) {
        dec_fail(s);
    } else if (mb_objc_is_host_class((mb_class_t *)cls)) {
        uint64_t r = mb_h_io_invoke(imp, inst, sel, U(s->coder), 0, 0, 0);
        res = P(r);
    } else {
        uint64_t r = 0;
        if (mb_h_io_guest_call((uint64_t)(uintptr_t)imp, U(inst), U(sel),
                                U(s->coder), 0, &r))
            res = P(r);
        else
            dec_fail(s);
    }
    s->nctx--;
    if (s->failed || !res) { dec_fail(s); return NULL; }
    if (s->cache_n > uid) s->cache[uid] = res;
    objc_autorelease(res);
    return res;
}

static void *dec_ref(dec_state_t *s, uint64_t uid, int depth) {
    if (!s || s->failed) return NULL;
    if (uid == 0) return NULL;
    if (depth > DEC_MAX_DEPTH) { dec_fail(s); return NULL; }
    if (!s->objects || uid >= s->objects->count) { dec_fail(s); return NULL; }
    if (s->cache && s->cache_n > uid && s->cache[uid]) return s->cache[uid];
    mb_h_io_bnode_t *node = s->objects->items[uid];
    if (!node) { dec_fail(s); return NULL; }
    if (node->kind == MB_BN_STRING || node->kind == MB_BN_INT ||
        node->kind == MB_BN_BOOL || node->kind == MB_BN_REAL ||
        node->kind == MB_BN_DATE || node->kind == MB_BN_DATA ||
        node->kind == MB_BN_NULL) {
        void *o = mb_h_io_bnode_to_foundation(node, depth);
        if (!o) dec_fail(s);
        if (o && s->cache_n > uid) s->cache[uid] = o;
        return o;
    }
    if (node->kind != MB_BN_DICT) { dec_fail(s); return NULL; }
    mb_h_io_bnode_t *cr = mb_h_io_bnode_dict_get(node, "$class");
    if (!cr || cr->kind != MB_BN_UID) { dec_fail(s); return NULL; }
    char cname[DEC_CLASS_NAME];
    if (!dec_class_name(s, cr->uid, cname, sizeof(cname))) {
        dec_fail(s);
        return NULL;
    }
    if (strcmp(cname, "NSArray") == 0 || strcmp(cname, "NSMutableArray") == 0) {
        mb_h_io_bnode_t *arr = mb_h_io_bnode_dict_get(node, "NS.objects");
        if (!arr || arr->kind != MB_BN_ARRAY) { dec_fail(s); return NULL; }
        void *ma = mb_h_io_mutable_array_new();
        if (!ma) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = ma;
        objc_autorelease(ma);
        for (size_t i = 0; i < arr->count; i++) {
            mb_h_io_bnode_t *it = arr->items[i];
            if (!it || it->kind != MB_BN_UID) { dec_fail(s); return NULL; }
            void *o = dec_ref(s, it->uid, depth + 1);
            if (s->failed) return NULL;
            if (o) mb_h_io_call_instance(ma, "addObject:", U(o), 0, 0, 0);
        }
        return ma;
    }
    if (strcmp(cname, "NSDictionary") == 0 ||
        strcmp(cname, "NSMutableDictionary") == 0) {
        mb_h_io_bnode_t *ks = mb_h_io_bnode_dict_get(node, "NS.keys");
        mb_h_io_bnode_t *vs = mb_h_io_bnode_dict_get(node, "NS.objects");
        if (!ks || !vs || ks->kind != MB_BN_ARRAY || vs->kind != MB_BN_ARRAY ||
            ks->count != vs->count) { dec_fail(s); return NULL; }
        void *md = mb_h_io_mutable_dict_new();
        if (!md) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = md;
        objc_autorelease(md);
        for (size_t i = 0; i < ks->count; i++) {
            mb_h_io_bnode_t *kn = ks->items[i];
            mb_h_io_bnode_t *vn = vs->items[i];
            if (!kn || kn->kind != MB_BN_UID || !vn || vn->kind != MB_BN_UID) {
                dec_fail(s);
                return NULL;
            }
            void *k = dec_ref(s, kn->uid, depth + 1);
            void *v = dec_ref(s, vn->uid, depth + 1);
            if (s->failed) return NULL;
            if (k && v) mb_h_io_dict_set(md, k, v);
        }
        return md;
    }
    if (strcmp(cname, "NSString") == 0 || strcmp(cname, "NSMutableString") == 0) {
        mb_h_io_bnode_t *sn = mb_h_io_bnode_dict_get(node, "NS.string");
        if (!sn || sn->kind != MB_BN_STRING) { dec_fail(s); return NULL; }
        void *str = dec_make_string(sn, strcmp(cname, "NSMutableString") == 0);
        if (!str) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = str;
        return str;
    }
    if (strcmp(cname, "NSData") == 0 || strcmp(cname, "NSMutableData") == 0) {
        mb_h_io_bnode_t *dn = mb_h_io_bnode_dict_get(node, "NS.data");
        if (!dn || dn->kind != MB_BN_DATA) { dec_fail(s); return NULL; }
        void *d = mb_h_io_data(dn->bytes, dn->len);
        if (!d) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = d;
        return d;
    }
    if (strcmp(cname, "NSNumber") == 0) {
        mb_h_io_bnode_t *nn = mb_h_io_bnode_dict_get(node, "NS.number");
        if (!nn) { dec_fail(s); return NULL; }
        void *o = mb_h_io_bnode_to_foundation(nn, depth + 1);
        if (!o) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = o;
        return o;
    }
    if (strcmp(cname, "NSDate") == 0) {
        mb_h_io_bnode_t *tn = mb_h_io_bnode_dict_get(node, "NS.time");
        if (!tn || tn->kind != MB_BN_REAL) { dec_fail(s); return NULL; }
        void *d = mb_h_io_nsdate_new(tn->d + 978307200.0);
        if (!d) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = d;
        return d;
    }
    if (strcmp(cname, "NSNull") == 0) {
        void *n = mb_h_io_nsnull();
        if (!n) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = n;
        return n;
    }
    if (strcmp(cname, "NSValue") == 0) {
        void *v = dec_value_dict(s, node);
        if (!v) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = v;
        return v;
    }
    if (strcmp(cname, "NSIndexSet") == 0 ||
        strcmp(cname, "NSMutableIndexSet") == 0) {
        void *ix = dec_indexset_dict(node);
        if (!ix) { dec_fail(s); return NULL; }
        if (s->cache_n > uid) s->cache[uid] = ix;
        return ix;
    }
    return dec_custom(s, uid, node, cname, depth);
}

static int dec_open_tree(dec_state_t *s, const uint8_t *bytes, size_t len,
                         void **errp) {
    mb_h_io_bnode_t *root = NULL;
    if (!mb_h_io_bplist_parse_tree(bytes, len, &root, errp)) return 0;
    if (!root || root->kind != MB_BN_DICT) {
        mb_h_io_bplist_tree_free(root);
        mb_h_io_set_error((void *)errp, 3840,
                          "keyed archive root is not a dictionary");
        return 0;
    }
    mb_h_io_bnode_t *ar = mb_h_io_bnode_dict_get(root, "$archiver");
    mb_h_io_bnode_t *ver = mb_h_io_bnode_dict_get(root, "$version");
    mb_h_io_bnode_t *top = mb_h_io_bnode_dict_get(root, "$top");
    mb_h_io_bnode_t *objs = mb_h_io_bnode_dict_get(root, "$objects");
    if (!ar || ar->kind != MB_BN_STRING || ar->len != 15 ||
        memcmp(ar->bytes, "NSKeyedArchiver", 15) != 0) {
        mb_h_io_bplist_tree_free(root);
        mb_h_io_set_error((void *)errp, 3840, "unknown keyed archive class");
        return 0;
    }
    if (!ver || ver->kind != MB_BN_INT || ver->i != 100000) {
        mb_h_io_bplist_tree_free(root);
        mb_h_io_set_error((void *)errp, 3840, "unknown keyed archive version");
        return 0;
    }
    if (!top || top->kind != MB_BN_DICT || !objs ||
        objs->kind != MB_BN_ARRAY || objs->count == 0) {
        mb_h_io_bplist_tree_free(root);
        mb_h_io_set_error((void *)errp, 3840, "missing keyed archive tables");
        return 0;
    }
    if (!objs->items[0] || objs->items[0]->kind != MB_BN_STRING ||
        objs->items[0]->len != 5 ||
        memcmp(objs->items[0]->bytes, "$null", 5) != 0) {
        mb_h_io_bplist_tree_free(root);
        mb_h_io_set_error((void *)errp, 3840, "keyed archive $objects has no $null");
        return 0;
    }
    s->tree = root;
    s->top = top;
    s->objects = objs;
    s->ctx[0] = top;
    s->nctx = 1;
    s->cache = (void **)calloc(objs->count, sizeof(void *));
    if (!s->cache) {
        mb_h_io_bplist_tree_free(root);
        s->tree = NULL;
        mb_h_io_set_error((void *)errp, 3840, "out of memory");
        return 0;
    }
    s->cache_n = objs->count;
    return 1;
}

static void dec_close(dec_state_t *s) {
    if (!s || s->finished) return;
    s->finished = 1;
    free(s->cache);
    s->cache = NULL;
    s->cache_n = 0;
    mb_h_io_bplist_tree_free(s->tree);
    s->tree = NULL;
    s->objects = NULL;
    s->top = NULL;
    s->nctx = 0;
}

static void *dec_root_value(dec_state_t *s, int depth) {
    if (!s || !s->top) return NULL;
    mb_h_io_bnode_t *rv = mb_h_io_bnode_dict_get(s->top, "root");
    if (rv) return dec_value_node(s, rv, depth);
    if (s->top->nkeys == 1) return dec_value_node(s, s->top->vals[0], depth);
    return NULL;
}

/* ------------------------------------------------------ NSKeyedUnarchiver */

static u64 dec_init_reading(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 1);
    if (!s) return 0;
    const uint8_t *bytes = NULL;
    size_t len = 0;
    if (!mb_h_io_data_get(P(a2), &bytes, &len) || !bytes || len == 0)
        return 0;
    if (!dec_open_tree(s, bytes, len, NULL)) return 0;
    return self;
}

static u64 dec_decode_object_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->failed || s->finished) return 0;
    mb_h_io_bnode_t *v = dec_raw_for_key(s, P(a2));
    if (!v) return 0;
    void *o = dec_value_node(s, v, 0);
    if (s->failed || !o) return 0;
    if (!dec_is_allowed(s, o)) return 0;
    return U(o);
}

static u64 dec_contains_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->finished) return 0;
    return dec_raw_for_key(s, P(a2)) ? 1 : 0;
}

static u64 dec_bool_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->failed || s->finished) return 0;
    mb_h_io_bnode_t *n = dec_raw_for_key(s, P(a2));
    if (!n) return 0;
    if (n->kind == MB_BN_INT || n->kind == MB_BN_BOOL) return n->i != 0;
    if (n->kind == MB_BN_REAL) return n->d != 0.0;
    void *o = dec_value_node(s, n, 0);
    if (!o || !mb_nsnumber_is_obj(o)) return 0;
    return mb_h_io_call_instance(o, "boolValue", 0, 0, 0, 0) ? 1 : 0;
}

static long long dec_int64_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->failed || s->finished) return 0;
    mb_h_io_bnode_t *n = dec_raw_for_key(s, P(a2));
    if (!n) return 0;
    if (n->kind == MB_BN_INT || n->kind == MB_BN_BOOL) return n->i;
    if (n->kind == MB_BN_REAL) return (long long)n->d;
    void *o = dec_value_node(s, n, 0);
    if (!o || !mb_nsnumber_is_obj(o)) return 0;
    return (long long)mb_h_io_call_instance(o, "longLongValue", 0, 0, 0, 0);
}

static u64 dec_int_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return (u64)(int64_t)(int32_t)dec_int64_key(self, sel, a2, a3, a4, a5);
}

static u64 dec_float_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->failed || s->finished) return 0;
    mb_h_io_bnode_t *n = dec_raw_for_key(s, P(a2));
    if (!n) return 0;
    double d = 0.0;
    if (n->kind == MB_BN_INT || n->kind == MB_BN_BOOL) d = (double)n->i;
    else if (n->kind == MB_BN_REAL) d = n->d;
    else {
        void *o = dec_value_node(s, n, 0);
        if (!o || !mb_nsnumber_is_obj(o)) return 0;
        d = mb_nsnumber_double_value(o);
    }
    float f = (float)d;
    uint32_t bits = 0;
    memcpy(&bits, &f, sizeof(bits));
    return bits;
}

static u64 dec_double_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->failed || s->finished) return 0;
    mb_h_io_bnode_t *n = dec_raw_for_key(s, P(a2));
    if (!n) return 0;
    double d = 0.0;
    if (n->kind == MB_BN_INT || n->kind == MB_BN_BOOL) d = (double)n->i;
    else if (n->kind == MB_BN_REAL) d = n->d;
    else {
        void *o = dec_value_node(s, n, 0);
        if (!o || !mb_nsnumber_is_obj(o)) return 0;
        d = mb_nsnumber_double_value(o);
    }
    uint64_t bits = 0;
    memcpy(&bits, &d, sizeof(bits));
    return bits;
}

static u64 dec_integer_key(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return (u64)dec_int64_key(self, sel, a2, a3, a4, a5);
}

static u64 dec_bytes_key(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (a3) *(uint64_t *)(uintptr_t)a3 = 0;
    if (!s || s->failed || s->finished) return 0;
    mb_h_io_bnode_t *n = dec_raw_for_key(s, P(a2));
    if (!n) return 0;
    if (n->kind == MB_BN_DATA) {
        void *g = mb_objc_guest_alloc(n->len + 1);
        if (!g) return 0;
        if (n->len) memcpy(g, n->bytes, n->len);
        if (a3) *(uint64_t *)(uintptr_t)a3 = n->len;
        return U(g);
    }
    void *o = dec_value_node(s, n, 0);
    if (!o || !mb_nsdata_is_obj(o)) return 0;
    const uint8_t *b = NULL;
    size_t len = 0;
    if (!mb_h_io_data_get(o, &b, &len)) return 0;
    if (a3) *(uint64_t *)(uintptr_t)a3 = len;
    return U(b);
}

static u64 dec_object_of_class(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->failed || s->finished) return 0;
    s->allowed[0] = P(a2);
    s->nallowed = 1;
    s->has_allowed = 1;
    mb_h_io_bnode_t *v = dec_raw_for_key(s, P(a3));
    void *o = v ? dec_value_node(s, v, 0) : NULL;
    int ok = o && !s->failed && dec_is_allowed(s, o);
    s->has_allowed = 0;
    s->nallowed = 0;
    return ok ? U(o) : 0;
}

static u64 dec_object_of_classes(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (!s || s->failed || s->finished) return 0;
    void **items = NULL;
    size_t count = 0;
    if (a2 && mb_h_io_array_get(P(a2), &items, &count)) {
        if (count > DEC_MAX_ALLOWED) count = DEC_MAX_ALLOWED;
        for (size_t i = 0; i < count; i++) s->allowed[i] = items ? items[i] : NULL;
        s->nallowed = count;
        s->has_allowed = 1;
    } else {
        s->nallowed = 0;
        s->has_allowed = 1;
    }
    mb_h_io_bnode_t *v = dec_raw_for_key(s, P(a3));
    void *o = v ? dec_value_node(s, v, 0) : NULL;
    int ok = o && !s->failed && dec_is_allowed(s, o);
    s->has_allowed = 0;
    s->nallowed = 0;
    return ok ? U(o) : 0;
}

static u64 dec_set_secure(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 1);
    if (s) s->requires_secure = a2 ? 1 : 0;
    return 0;
}

static u64 dec_get_secure(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    return s && s->requires_secure ? 1 : 0;
}

static u64 dec_finish(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    dec_state_t *s = dec_state_of(P(self), 0);
    if (s) dec_close(s);
    return 0;
}

static u64 dec_allows_keyed(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return 1;
}

static void *dec_new_for_data(void *cls, void *data) {
    void *u = mb_objc_alloc_raw((mb_class_t *)cls, 0);
    if (!u) return NULL;
    u64 r = dec_init_reading(U(u), 0, U(data), 0, 0, 0);
    if (!r) return NULL;
    return u;
}

static u64 dec_class_unarchive_data(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_unarchiver_cls;
    void *u = dec_new_for_data(cls, P(a2));
    if (!u) return 0;
    dec_state_t *s = dec_state_of(u, 0);
    if (!s) return 0;
    void *root = dec_root_value(s, 0);
    dec_close(s);
    return U(root);
}

static u64 dec_class_unarchived_obj(ARGS6) {
    (void)sel; (void)a5;
    mb_h_io_clear_error((void *)(uintptr_t)a4);
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_unarchiver_cls;
    void *u = dec_new_for_data(cls, P(a3));
    if (!u) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 4864,
                          "invalid keyed archive data");
        return 0;
    }
    dec_state_t *s = dec_state_of(u, 0);
    if (!s) return 0;
    s->requires_secure = 1;
    s->allowed[0] = P(a2);
    s->nallowed = 1;
    s->has_allowed = 1;
    void *root = dec_root_value(s, 0);
    int ok = root && !s->failed && dec_is_allowed(s, root);
    s->has_allowed = 0;
    s->nallowed = 0;
    if (s->failed || !root) {
        dec_close(s);
        mb_h_io_set_error((void *)(uintptr_t)a4, 4864,
                          "keyed archive decode failed");
        return 0;
    }
    dec_close(s);
    if (!ok) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 4864,
                          "root object is not an allowed class");
        return 0;
    }
    return U(root);
}

static u64 dec_class_unarchived_classes(ARGS6) {
    (void)sel; (void)a5;
    mb_h_io_clear_error((void *)(uintptr_t)a4);
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_unarchiver_cls;
    void *u = dec_new_for_data(cls, P(a3));
    if (!u) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 4864,
                          "invalid keyed archive data");
        return 0;
    }
    dec_state_t *s = dec_state_of(u, 0);
    if (!s) return 0;
    s->requires_secure = 1;
    void **items = NULL;
    size_t count = 0;
    if (a2 && mb_h_io_array_get(P(a2), &items, &count)) {
        if (count > DEC_MAX_ALLOWED) count = DEC_MAX_ALLOWED;
        for (size_t i = 0; i < count; i++) s->allowed[i] = items ? items[i] : NULL;
        s->nallowed = count;
        s->has_allowed = 1;
    }
    void *root = dec_root_value(s, 0);
    int ok = root && !s->failed && dec_is_allowed(s, root);
    s->has_allowed = 0;
    s->nallowed = 0;
    if (s->failed || !root) {
        dec_close(s);
        mb_h_io_set_error((void *)(uintptr_t)a4, 4864,
                          "keyed archive decode failed");
        return 0;
    }
    dec_close(s);
    if (!ok) {
        mb_h_io_set_error((void *)(uintptr_t)a4, 4864,
                          "root object is not an allowed class");
        return 0;
    }
    return U(root);
}

static u64 dec_class_set_class(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    if (!a3 || !mb_nsstring_is_obj(P(a3))) return 0;
    size_t len = 0;
    const char *name = mb_h_io_nsstring_cstr(P(a3), &len);
    if (!name) return 0;
    if (len >= DEC_CLASS_NAME) return 0;
    for (int i = 0; i < DEC_MAX_CLASSMAP; i++) {
        if (g_classmap[i].used && strcmp(g_classmap[i].name, name) == 0) {
            if (P(a2) == NULL) {
                g_classmap[i].used = 0;
                g_classmap[i].name[0] = 0;
                g_classmap[i].cls = NULL;
            } else {
                g_classmap[i].cls = P(a2);
            }
            return 0;
        }
    }
    if (!a2) return 0;
    for (int i = 0; i < DEC_MAX_CLASSMAP; i++) {
        if (!g_classmap[i].used) {
            snprintf(g_classmap[i].name, DEC_CLASS_NAME, "%s", name);
            g_classmap[i].cls = P(a2);
            g_classmap[i].used = 1;
            break;
        }
    }
    return 0;
}

static u64 dec_class_get_class(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    if (!a2 || !mb_nsstring_is_obj(P(a2))) return 0;
    size_t len = 0;
    const char *name = mb_h_io_nsstring_cstr(P(a2), &len);
    if (!name) return 0;
    for (int i = 0; i < DEC_MAX_CLASSMAP; i++)
        if (g_classmap[i].used && strcmp(g_classmap[i].name, name) == 0)
            return U(g_classmap[i].cls);
    return 0;
}

static const mb_host_method_t *unarchiver_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"initForReadingWithData:", "@24@0:8@16", (void *)dec_init_reading},
        {"decodeObjectForKey:", "@24@0:8@16", (void *)dec_decode_object_key},
        {"containsValueForKey:", "c24@0:8@16", (void *)dec_contains_key},
        {"decodeBoolForKey:", "c24@0:8@16", (void *)dec_bool_key},
        {"decodeInt32ForKey:", "i24@0:8@16", (void *)dec_int_key},
        {"decodeInt64ForKey:", "q24@0:8@16", (void *)dec_int64_key},
        {"decodeFloatForKey:", "f24@0:8@16", (void *)dec_float_key},
        {"decodeDoubleForKey:", "d24@0:8@16", (void *)dec_double_key},
        {"decodeIntegerForKey:", "q24@0:8@16", (void *)dec_integer_key},
        {"decodeBytesForKey:returnedLength:", "*32@0:8@16^Q24",
         (void *)dec_bytes_key},
        {"decodeObjectOfClass:forKey:", "@32@0:8#16@24",
         (void *)dec_object_of_class},
        {"decodeObjectOfClasses:forKey:", "@32@0:8@16@24",
         (void *)dec_object_of_classes},
        {"setRequiresSecureCoding:", "v20@0:8c16", (void *)dec_set_secure},
        {"requiresSecureCoding", "c16@0:8", (void *)dec_get_secure},
        {"finishDecoding", "v16@0:8", (void *)dec_finish},
        {"allowsKeyedCoding", "c16@0:8", (void *)dec_allows_keyed},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *unarchiver_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"unarchiveObjectWithData:", "@24@0:8@16",
         (void *)dec_class_unarchive_data},
        {"unarchivedObjectOfClass:fromData:error:", "@40@0:8#16@24^@32",
         (void *)dec_class_unarchived_obj},
        {"unarchivedObjectOfClasses:fromData:error:", "@40@0:8@16@24^@32",
         (void *)dec_class_unarchived_classes},
        {"setClass:forClassName:", "v32@0:8#16@24",
         (void *)dec_class_set_class},
        {"classForClassName:", "#24@0:8@16", (void *)dec_class_get_class},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_keyed_register_unarchiver(void) {
    if (g_unarchiver_cls) return g_unarchiver_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_unarchiver_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSKeyedUnarchiver", (void *)super, 16,
        unarchiver_instance_methods(), unarchiver_class_methods());
    return g_unarchiver_cls;
}

void *NSKeyedUnarchiver_class(void) {
    return (void *)mb_h_io_keyed_register_unarchiver();
}

int mb_fio_keyed_archive_available(void) {
    return NSKeyedUnarchiver_class() != NULL ? 1 : 0;
}

void *mb_h_io_keyed_unarchive_root(const uint8_t *bytes, size_t len,
                                   void **errp) {
    if (errp) *errp = NULL;
    if (!bytes || len == 0) {
        mb_h_io_set_error((void *)errp, 3840, "empty keyed archive data");
        return NULL;
    }
    dec_state_t *s = (dec_state_t *)mb_objc_guest_alloc(sizeof(*s));
    if (!s) {
        mb_h_io_set_error((void *)errp, 3840, "out of memory");
        return NULL;
    }
    if (!dec_open_tree(s, bytes, len, errp)) return NULL;
    void *root = dec_root_value(s, 0);
    if (s->failed) {
        dec_close(s);
        mb_h_io_set_error((void *)errp, 3840, "keyed archive decode failed");
        return NULL;
    }
    dec_close(s);
    return root;
}

static void dec_free_top_arrays(void **keys, void **objects) {
    if (keys && !mb_objc_guest_ptr(keys)) free(keys);
    if (objects && !mb_objc_guest_ptr(objects)) free(objects);
}

int mb_fio_keyed_unarchive_top(const uint8_t *bytes, size_t len,
                               void ***out_keys, void ***out_objects,
                               size_t *out_count, void **errp) {
    if (out_keys) *out_keys = NULL;
    if (out_objects) *out_objects = NULL;
    if (out_count) *out_count = 0;
    if (errp) *errp = NULL;
    if (!out_keys || !out_objects || !out_count || !bytes || len == 0) {
        mb_h_io_set_error((void *)errp, 3840,
                          "invalid keyed top-level arguments");
        return 0;
    }
    dec_state_t *s = (dec_state_t *)mb_objc_guest_alloc(sizeof(*s));
    if (!s) {
        mb_h_io_set_error((void *)errp, 3840, "out of memory");
        return 0;
    }
    if (!dec_open_tree(s, bytes, len, errp)) return 0;
    size_t n = s->top->nkeys;
    void **keys = NULL, **objs = NULL;
    if (n) {
        /* Guest-visible arrays so test/guest callers can read them under
         * the interpreter's address checks. */
        keys = (void **)mb_objc_guest_alloc(n * sizeof(void *));
        objs = (void **)mb_objc_guest_alloc(n * sizeof(void *));
        if (!keys || !objs) {
            dec_free_top_arrays(keys, objs);
            dec_close(s);
            mb_h_io_set_error((void *)errp, 3840, "out of memory");
            return 0;
        }
    }
    size_t got = 0;
    for (size_t i = 0; i < n; i++) {
        mb_h_io_bnode_t *kn = s->top->keys[i];
        if (!kn || kn->kind != MB_BN_STRING) { dec_fail(s); break; }
        const uint8_t *kb = kn->bytes;
        size_t kl = kn->len;
        if (kl >= 2 && kb[0] == '$' && kb[1] == '$') { kb++; kl--; }
        void *k = mb_h_io_string_len((const char *)kb, kl);
        void *v = dec_value_node(s, s->top->vals[i], 0);
        if (!k || s->failed) { dec_fail(s); break; }
        keys[got] = objc_retain(k);
        if (v) objs[got] = objc_retain(v);
        got++;
    }
    if (s->failed || got != n) {
        for (size_t i = 0; i < got; i++) {
            if (keys[i]) objc_release(keys[i]);
            if (objs[i]) objc_release(objs[i]);
        }
        dec_free_top_arrays(keys, objs);
        dec_close(s);
        mb_h_io_set_error((void *)errp, 3840, "keyed archive decode failed");
        return 0;
    }
    dec_close(s);
    *out_keys = keys;
    *out_objects = objs;
    *out_count = n;
    return 1;
}

void mb_fio_keyed_free_top(void **keys, void **objects, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (keys && keys[i]) objc_release(keys[i]);
        if (objects && objects[i]) objc_release(objects[i]);
    }
    dec_free_top_arrays(keys, objects);
}
