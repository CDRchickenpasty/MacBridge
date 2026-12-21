/*
 * objc_kvc.c — Key-Value Coding for the MacBridge ObjC runtime
 * (agent C, Wave 3).
 *
 * NSObject gets valueForKey:/setValue:forKey:, valueForKeyPath:/
 * setValue:forKeyPath:, valueForUndefinedKey:/setValue:forUndefinedKey:,
 * setNilValueForKey:, dictionaryWithValuesForKeys:/
 * setValuesForKeysWithDictionary: and +accessInstanceVariablesDirectly.
 *
 * Getter search: get<Key>, <key>, is<Key>, _get<Key>, then (when
 * +accessInstanceVariablesDirectly is YES) ivars _<key>, _is<key>,
 * <key>, is<key>; otherwise valueForUndefinedKey: (default returns nil).
 * Setter search: set<Key>:, then the same ivars; otherwise
 * setValue:forUndefinedKey: (default no-op).  Scalar accessors get the
 * unboxed NSNumber / boxed NSNumber values; an object ivar write retains
 * the new value and releases the old one.  Documented gaps: undefined
 * keys return nil (Apple raises), setNilValueForKey: is a no-op by
 * default, collection operators and mutableArrayValueForKey: and
 * struct/pointer NSValue boxing are not implemented.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_kvc.h"
#include "mb_objc_invocation.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5

/* ------------------------------------------------------------- utilities */

static void mb_kvc_cap(char *dst, size_t cap, const char *key) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    for (; key[i] && i + 1 < cap; i++) {
        char c = key[i];
        if (i == 0 && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        dst[i] = c;
    }
    dst[i] = '\0';
}

static const char *mb_kvc_key_cstr(void *key) {
    if (!key) return NULL;
    if (mb_nsstring_is_obj(key)) return mb_nsstring_cstr(key, NULL);
    return (const char *)key;
}

static char mb_kvc_ret_char(const char *types) {
    const char *t = types;
    if (!t) return 0;
    while (*t == 'r' || *t == 'n' || *t == 'N' || *t == 'o' || *t == 'O' ||
           *t == 'R' || *t == 'V')
        t++;
    return *t;
}

static int64_t mb_kvc_sign_extend(uint64_t v, char t) {
    switch (t) {
    case 'c': return (int64_t)(int8_t)v;
    case 'C': case 'B': return (int64_t)(uint8_t)v;
    case 's': return (int64_t)(int16_t)v;
    case 'S': return (int64_t)(uint16_t)v;
    case 'i': return (int64_t)(int32_t)v;
    case 'I': return (int64_t)(uint32_t)v;
    default: return (int64_t)v;
    }
}

static int mb_kvc_type_size(char t, int *is_obj) {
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
    default: return 0;
    }
}

/* Box a scalar in an NSNumber via the NSNumber class factory methods
 * (host IMPs: numberWithLongLong: / numberWithDouble:). */
static void *mb_kvc_box_int(int64_t v) {
    void *cls = (void *)mb_foundation_nsnumber_class();
    if (!cls) return NULL;
    mb_class_t *meta = *(mb_class_t **)cls;
    const char *sname = mb_objc_intern_sel("numberWithLongLong:");
    mb_method_entry_t *m = mb_objc_lookup_method_entry(meta, sname);
    if (!m) return NULL;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(m->imp, m->imp_kind, U(cls), U(sname),
                            (uint64_t)v, 0, 0, 0, 0, &r))
        return NULL;
    return P(r.x0);
}

static void *mb_kvc_box_double(double d) {
    void *cls = (void *)mb_foundation_nsnumber_class();
    if (!cls) return NULL;
    mb_class_t *meta = *(mb_class_t **)cls;
    const char *sname = mb_objc_intern_sel("numberWithDouble:");
    mb_method_entry_t *m = mb_objc_lookup_method_entry(meta, sname);
    if (!m) return NULL;
    mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
    if (fp) fp->d[0] = d;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(m->imp, m->imp_kind, U(cls), U(sname), 0, 0, 0,
                            0, 0, &r))
        return NULL;
    return P(r.x0);
}

static void *mb_kvc_box_value(uint64_t raw, char t) {
    if (t == 'd' || t == 'f') {
        double d = 0.0;
        if (t == 'd') memcpy(&d, &raw, sizeof(d));
        else {
            uint32_t bits = (uint32_t)raw;
            float f = 0.0f;
            memcpy(&f, &bits, sizeof(f));
            d = (double)f;
        }
        return mb_kvc_box_double(d);
    }
    return mb_kvc_box_int(mb_kvc_sign_extend(raw, t));
}

static int mb_kvc_number_int(void *value, int64_t *out) {
    if (out) *out = 0;
    if (!value) return 0;
    mb_objc_call_result_t r;
    if (!mb_objc_send_result(value, sel_registerName("longLongValue"), 0, 0, 0,
                             0, &r) || !r.ok)
        return 0;
    if (out) *out = (int64_t)r.x0;
    return 1;
}

static int mb_kvc_number_double(void *value, double *out) {
    if (out) *out = 0.0;
    if (!value) return 0;
    mb_objc_call_result_t r;
    if (!mb_objc_send_result(value, sel_registerName("doubleValue"), 0, 0, 0,
                             0, &r) || !r.ok)
        return 0;
    if (out) *out = r.v0;
    return 1;
}

static int mb_kvc_ivar_access_directly(void *obj) {
    if (!obj) return 1;
    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls || !cls->isa) return 1;
    const char *sname = mb_objc_intern_sel("accessInstanceVariablesDirectly");
    mb_method_entry_t *m = mb_objc_lookup_method_entry(cls->isa, sname);
    if (!m || m->imp_kind == MB_IMP_NONE || m->imp_kind == MB_IMP_HOOK)
        return 1;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(m->imp, m->imp_kind, U(cls), U(sname), 0, 0, 0, 0,
                            0, &r))
        return 1;
    return r.x0 ? 1 : 0;
}

static u64 mb_kvc_send_undefined(void *obj, const char *selname, void *a2,
                                  void *a3) {
    if (!obj) return 0;
    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls) return 0;
    const char *sname = mb_objc_intern_sel(selname);
    mb_method_entry_t *m = mb_objc_lookup_method_entry(cls, sname);
    if (!m || m->imp_kind == MB_IMP_NONE || m->imp_kind == MB_IMP_HOOK)
        return 0;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(m->imp, m->imp_kind, U(obj), U(sname),
                            U(a2), U(a3), 0, 0, 0, &r))
        return 0;
    return r.x0;
}

/* --------------------------------------------------------------- getter */

static int mb_kvc_try_getter(void *obj, const char *name, void **out) {
    mb_class_t *cls = *(mb_class_t **)obj;
    const char *sname = mb_objc_intern_sel(name);
    mb_method_entry_t *m = mb_objc_lookup_method_entry(cls, sname);
    if (!m || m->imp_kind == MB_IMP_NONE || m->imp_kind == MB_IMP_HOOK)
        return 0;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(m->imp, m->imp_kind, U(obj), U(sname), 0, 0, 0, 0,
                            0, &r))
        return 0;
    char t = mb_kvc_ret_char(m->types);
    if (t == '@' || t == '#' || t == ':') {
        *out = P(r.x0);
        return 1;
    }
    if (t == 'd') {
        *out = mb_kvc_box_double(r.v0);
        return 1;
    }
    if (t == 'f') {
        double dv = r.v0;
        if (m->imp_kind == MB_IMP_GUEST) {
            /* guest float returns use s0 (low 32 bits of the captured d0) */
            uint64_t bits = 0;
            memcpy(&bits, &r.v0, sizeof(bits));
            uint32_t fb = (uint32_t)bits;
            float f = 0.0f;
            memcpy(&f, &fb, sizeof(f));
            dv = (double)f;
        }
        *out = mb_kvc_box_double(dv);
        return 1;
    }
    if (t == 'v' || t == 0) {
        *out = NULL;
        return 1;
    }
    *out = mb_kvc_box_value(r.x0, t);
    return 1;
}

void *mb_objc_kvc_get(void *obj, const char *key) {
    if (!obj || !key || !*key) return NULL;
    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls) return NULL;
    char cap[256];
    mb_kvc_cap(cap, sizeof(cap), key);
    char buf[300];
    void *out = NULL;
    snprintf(buf, sizeof(buf), "get%s", cap);
    if (mb_kvc_try_getter(obj, buf, &out)) return out;
    if (mb_kvc_try_getter(obj, key, &out)) return out;
    snprintf(buf, sizeof(buf), "is%s", cap);
    if (mb_kvc_try_getter(obj, buf, &out)) return out;
    snprintf(buf, sizeof(buf), "_get%s", cap);
    if (mb_kvc_try_getter(obj, buf, &out)) return out;
    if (mb_kvc_ivar_access_directly(obj)) {
        void *iv = NULL;
        snprintf(buf, sizeof(buf), "_%s", key);
        if ((iv = mb_objc_ivar_list_find(cls, buf)) == NULL) {
            snprintf(buf, sizeof(buf), "_is%s", cap);
            iv = mb_objc_ivar_list_find(cls, buf);
        }
        if (!iv) {
            iv = mb_objc_ivar_list_find(cls, key);
            if (!iv) {
                snprintf(buf, sizeof(buf), "is%s", cap);
                iv = mb_objc_ivar_list_find(cls, buf);
            }
        }
        if (iv) {
            long off = mb_objc_ivar_offset(iv);
            const char *enc = mb_objc_ivar_type_encoding(iv);
            char t = enc ? enc[0] : 0;
            int is_obj = 0;
            int size = mb_kvc_type_size(t, &is_obj);
            if (off >= 0 && size > 0) {
                if (is_obj) {
                    void *v = NULL;
                    memcpy(&v, (char *)obj + off, sizeof(v));
                    return v;
                }
                uint64_t raw = 0;
                memcpy(&raw, (char *)obj + off, (size_t)size);
                return mb_kvc_box_value(raw, t);
            }
        }
    }
    return P(mb_kvc_send_undefined(obj, "valueForUndefinedKey:",
                                   P(mb_nsstring_from_cstr(key)), NULL));
}

void *mb_objc_kvc_get_path(void *obj, const char *key_path) {
    if (!obj || !key_path || !*key_path) return NULL;
    char buf[512];
    size_t n = strlen(key_path);
    if (n >= sizeof(buf)) return NULL;
    memcpy(buf, key_path, n + 1);
    void *cur = obj;
    char *p = buf;
    while (p && *p) {
        char *dot = strchr(p, '.');
        if (dot) *dot = '\0';
        if (!cur) return NULL;
        cur = mb_objc_kvc_get(cur, p);
        if (!dot) break;
        p = dot + 1;
    }
    return cur;
}

/* --------------------------------------------------------------- setter */

static int mb_kvc_try_setter(void *obj, const char *name, void *value) {
    mb_class_t *cls = *(mb_class_t **)obj;
    const char *sname = mb_objc_intern_sel(name);
    mb_method_entry_t *m = mb_objc_lookup_method_entry(cls, sname);
    if (!m || m->imp_kind == MB_IMP_NONE || m->imp_kind == MB_IMP_HOOK)
        return 0;
    char at = mb_objc_type_char_at(m->types, 3);
    uint64_t a2 = 0, d0 = 0;
    double dv = 0.0;
    if (at == '@' || at == '#' || at == ':') {
        a2 = U(value);
    } else if (at == 'd' || at == 'f') {
        if (!value) return 0;   /* caller handles nil for scalars */
        if (!mb_kvc_number_double(value, &dv)) return 0;
        if (at == 'f') {
            float f = (float)dv;
            uint32_t bits = 0;
            memcpy(&bits, &f, sizeof(bits));
            memcpy(&d0, &bits, sizeof(d0));
            double d = (double)f;
            mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
            if (fp) fp->d[0] = d;
        } else {
            memcpy(&d0, &dv, sizeof(d0));
            mb_fp_snapshot_t *fp = mb_objc_fp_snapshot();
            if (fp) fp->d[0] = dv;
        }
    } else if (at) {
        int64_t iv = 0;
        if (!mb_kvc_number_int(value, &iv)) return 0;
        a2 = (uint64_t)iv;
    } else {
        a2 = U(value);
    }
    mb_objc_call_result_t r;
    return mb_objc_call_entry(m->imp, m->imp_kind, U(obj), U(sname), a2, 0, 0,
                              0, d0, &r);
}

int mb_objc_kvc_set(void *obj, const char *key, void *value) {
    if (!obj || !key || !*key) return 0;
    mb_class_t *cls = *(mb_class_t **)obj;
    if (!cls) return 0;
    char cap[256];
    mb_kvc_cap(cap, sizeof(cap), key);
    char buf[300];
    snprintf(buf, sizeof(buf), "set%s:", cap);
    /* scalar setter with a nil value goes to setNilValueForKey: */
    int have_setter = mb_objc_lookup_method_entry(cls,
                                                   mb_objc_intern_sel(buf)) != NULL;
    if (have_setter) {
        if (!value) {
            mb_method_entry_t *m = mb_objc_lookup_method_entry(
                cls, mb_objc_intern_sel(buf));
            char at = m ? mb_objc_type_char_at(m->types, 3) : 0;
            if (at && at != '@' && at != '#' && at != ':') {
                return (int)mb_kvc_send_undefined(obj, "setNilValueForKey:",
                                                  P(mb_nsstring_from_cstr(key)),
                                                  NULL);
            }
        } else if (!mb_kvc_try_setter(obj, buf, value)) {
            /* fall through to ivars / undefined */
        } else {
            return 1;
        }
    }
    if (mb_kvc_ivar_access_directly(obj)) {
        void *iv = NULL;
        snprintf(buf, sizeof(buf), "_%s", key);
        if ((iv = mb_objc_ivar_list_find(cls, buf)) == NULL) {
            snprintf(buf, sizeof(buf), "_is%s", cap);
            iv = mb_objc_ivar_list_find(cls, buf);
        }
        if (!iv) {
            iv = mb_objc_ivar_list_find(cls, key);
            if (!iv) {
                snprintf(buf, sizeof(buf), "is%s", cap);
                iv = mb_objc_ivar_list_find(cls, buf);
            }
        }
        if (iv) {
            long off = mb_objc_ivar_offset(iv);
            const char *enc = mb_objc_ivar_type_encoding(iv);
            char t = enc ? enc[0] : 0;
            int is_obj = 0;
            int size = mb_kvc_type_size(t, &is_obj);
            if (off >= 0 && size > 0) {
                if (is_obj) {
                    void *old = NULL;
                    memcpy(&old, (char *)obj + off, sizeof(old));
                    memcpy((char *)obj + off, &value, sizeof(value));
                    if (value) objc_retain(value);
                    if (old && old != value) objc_release(old);
                    return 1;
                }
                if (!value) {
                    return (int)mb_kvc_send_undefined(
                        obj, "setNilValueForKey:",
                        P(mb_nsstring_from_cstr(key)), NULL);
                }
                uint64_t raw = 0;
                if (t == 'd' || t == 'f') {
                    double dv = 0.0;
                    if (!mb_kvc_number_double(value, &dv)) return 1;
                    if (t == 'f') {
                        float f = (float)dv;
                        uint32_t bits = 0;
                        memcpy(&bits, &f, sizeof(bits));
                        memcpy((char *)obj + off, &bits, 4);
                    } else {
                        memcpy((char *)obj + off, &dv, 8);
                    }
                    return 1;
                }
                int64_t ivv = 0;
                if (!mb_kvc_number_int(value, &ivv)) return 1;
                raw = (uint64_t)ivv;
                memcpy((char *)obj + off, &raw, (size_t)size);
                return 1;
            }
        }
    }
    mb_kvc_send_undefined(obj, "setValue:forUndefinedKey:",
                          P(mb_nsstring_from_cstr(key)), value);
    return 1;
}

int mb_objc_kvc_set_path(void *obj, const char *key_path, void *value) {
    if (!obj || !key_path || !*key_path) return 0;
    char buf[512];
    size_t n = strlen(key_path);
    if (n >= sizeof(buf)) return 0;
    memcpy(buf, key_path, n + 1);
    char *last = strrchr(buf, '.');
    if (!last) return mb_objc_kvc_set(obj, buf, value);
    *last = '\0';
    void *target = mb_objc_kvc_get_path(obj, buf);
    if (!target) return 0;
    return mb_objc_kvc_set(target, last + 1, value);
}

/* -------------------------------------------------------- NSObject methods */

static u64 kv_valueForKey(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    const char *key = mb_kvc_key_cstr(P(a2));
    if (!key) return 0;
    return U(mb_objc_kvc_get(P(self), key));
}
static u64 kv_setValueForKey(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    const char *key = mb_kvc_key_cstr(P(a2));
    if (!key) return 0;
    mb_objc_kvc_set(P(self), key, P(a3));
    return 0;
}
static u64 kv_valueForKeyPath(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    const char *key = mb_kvc_key_cstr(P(a2));
    if (!key) return 0;
    return U(mb_objc_kvc_get_path(P(self), key));
}
static u64 kv_setValueForKeyPath(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    const char *key = mb_kvc_key_cstr(P(a2));
    if (!key) return 0;
    mb_objc_kvc_set_path(P(self), key, P(a3));
    return 0;
}
static u64 kv_valueForUndefinedKey(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}
static u64 kv_setValueForUndefinedKey(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}
static u64 kv_setNilValueForKey(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}
static u64 kv_accessInstanceVariablesDirectly(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return 1;
}
static u64 kv_dictionaryWithValuesForKeys(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *arr = P(a2);
    if (!arr) return 0;
    void *mdcls = mb_foundation_class_named("NSMutableDictionary");
    if (!mdcls) return 0;
    mb_class_t *meta = *(mb_class_t **)mdcls;
    const char *dsel = mb_objc_intern_sel("dictionary");
    mb_method_entry_t *dm = mb_objc_lookup_method_entry(meta, dsel);
    if (!dm) return 0;
    mb_objc_call_result_t r;
    if (!mb_objc_call_entry(dm->imp, dm->imp_kind, U(mdcls), U(dsel), 0, 0, 0,
                            0, 0, &r) || !r.ok)
        return 0;
    void *dict = P(r.x0);
    if (!dict) return 0;
    mb_objc_send_result(arr, sel_registerName("count"), 0, 0, 0, 0, &r);
    uint64_t n = r.x0;
    if (n > 4096) n = 4096;
    for (uint64_t i = 0; i < n; i++) {
        mb_objc_send_result(arr, sel_registerName("objectAtIndex:"), i, 0, 0, 0,
                            &r);
        void *key = P(r.x0);
        const char *kc = mb_kvc_key_cstr(key);
        if (!kc) continue;
        void *v = mb_objc_kvc_get(P(self), kc);
        mb_objc_send_result(dict, sel_registerName("setObject:forKey:"), U(v),
                            U(key), 0, 0, &r);
    }
    return U(dict);
}
typedef struct {
    mb_class_t *isa;
    uint64_t hashOptions;
    uint64_t count;
    void **keys;
    void **objects;
} mb_kvc_dict_layout_t;
static u64 kv_setValuesForKeysWithDictionary(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    void *dict = P(a2);
    if (!dict) return 0;
    mb_kvc_dict_layout_t *d = (mb_kvc_dict_layout_t *)dict;
    if (!d->keys || !d->objects) return 0;
    uint64_t n = d->count;
    if (n > 4096) n = 4096;
    for (uint64_t i = 0; i < n; i++) {
        const char *kc = mb_kvc_key_cstr(d->keys[i]);
        if (!kc) continue;
        mb_objc_kvc_set(P(self), kc, d->objects[i]);
    }
    return 0;
}

const mb_host_method_t *mb_objc_kvc_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"valueForKey:", "@24@0:8@16", (void *)kv_valueForKey},
        {"setValue:forKey:", "v32@0:8@16@24", (void *)kv_setValueForKey},
        {"valueForKeyPath:", "@24@0:8@16", (void *)kv_valueForKeyPath},
        {"setValue:forKeyPath:", "v32@0:8@16@24",
         (void *)kv_setValueForKeyPath},
        {"valueForUndefinedKey:", "@24@0:8@16", (void *)kv_valueForUndefinedKey},
        {"setValue:forUndefinedKey:", "v32@0:8@16@24",
         (void *)kv_setValueForUndefinedKey},
        {"setNilValueForKey:", "v24@0:8@16", (void *)kv_setNilValueForKey},
        {"dictionaryWithValuesForKeys:", "@24@0:8@16",
         (void *)kv_dictionaryWithValuesForKeys},
        {"setValuesForKeysWithDictionary:", "v24@0:8@16",
         (void *)kv_setValuesForKeysWithDictionary},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_objc_kvc_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"accessInstanceVariablesDirectly", "c16@0:8",
         (void *)kv_accessInstanceVariablesDirectly},
        {NULL, NULL, NULL}
    };
    return m;
}
