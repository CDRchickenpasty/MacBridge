/*
 * xpc_message.c — XPC object model and binary serialization (agent I).
 *
 * Scope (DI-E2): string, int64, data, array and dictionary objects only.
 * There is no null/bool/double/uuid object, no XPC_TYPE_* reflection, and no
 * error objects; a NULL event marks a connection that failed to establish or
 * a send failure.  Containers retain their elements; getters are borrowed.
 * Refcounts are atomic; container contents belong to the thread that owns
 * the object (the standard XPC hand-off rule).
 *
 * Wire encoding: see "Object encoding" in src/mb_xpc.h.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <limits.h>
#include <sys/mman.h>

#include "../mb_xpc.h"
#include "../macho.h"
#include "../dyld.h"

#define MB_XPC_ARENA_SIZE (4u * 1024u * 1024u)
static uint8_t *g_arena;
static size_t g_arena_size;
static size_t g_arena_used;
static int g_arena_attached;

/* Guest code may dereference strings/data returned by the getters; the
 * interpreter's mem_ok() only accepts image/stack addresses.  Attach a
 * dedicated RW arena as an image segment and bump-allocate guest-visible
 * buffers there.  Without an attached image (host unit tests) buffers fall
 * back to malloc and are freed normally. */
void mb_xpc_arena_attach(void *link_ctx) {
    if (g_arena_attached) return;
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)link_ctx;
    if (!ctx || !ctx->img) return;
    if (!g_arena) {
        void *p = mmap(NULL, MB_XPC_ARENA_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return;
        g_arena = (uint8_t *)p;
        g_arena_size = MB_XPC_ARENA_SIZE;
        g_arena_used = 0;
    }
    mb_image_t *img = ctx->img;
    mb_seg_map_t *segs = (mb_seg_map_t *)realloc(
        img->segs, (img->nsegs + 1) * sizeof(*segs));
    if (!segs) return;
    img->segs = segs;
    mb_seg_map_t *s = &segs[img->nsegs];
    memset(s, 0, sizeof(*s));
    memcpy(s->segname, "__MB_XPC", 9);
    s->vmaddr = (uint64_t)(uintptr_t)g_arena;
    s->vmsize = g_arena_size;
    s->maxprot = 3;
    s->initprot = 3;
    s->mapped = 1;
    img->nsegs++;
    g_arena_attached = 1;
}

static int arena_owns(const void *p) {
    if (!g_arena || !g_arena_attached || !p) return 0;
    const uint8_t *b = (const uint8_t *)p;
    return b >= g_arena && b < g_arena + g_arena_size;
}

static void *guest_alloc(size_t n) {
    if (!g_arena || !g_arena_attached) return malloc(n);
    size_t aligned = (n + 15u) & ~(size_t)15u;
    if (aligned == 0) aligned = 16;
    size_t off = __atomic_fetch_add(&g_arena_used, aligned, __ATOMIC_RELAXED);
    if (off > g_arena_size || aligned > g_arena_size - off) return NULL;
    return g_arena + off;
}

static void guest_free(void *p) {
    if (p && !arena_owns(p)) free(p);
}

#define MB_XPC_TAG_INT64       0x01u
#define MB_XPC_TAG_STRING      0x02u
#define MB_XPC_TAG_DATA        0x03u
#define MB_XPC_TAG_ARRAY       0x04u
#define MB_XPC_TAG_DICTIONARY  0x05u

enum {
    MB_XPC_T_STRING = 1,
    MB_XPC_T_INT64,
    MB_XPC_T_DATA,
    MB_XPC_T_ARRAY,
    MB_XPC_T_DICTIONARY,
    MB_XPC_T_CONNECTION,
};

typedef struct {
    struct mb_xpc_object base;
    char *s;
    size_t len;
} mb_xpc_string_t;

typedef struct {
    struct mb_xpc_object base;
    int64_t value;
} mb_xpc_int64_t;

typedef struct {
    struct mb_xpc_object base;
    uint8_t *bytes;
    size_t len;
} mb_xpc_data_t;

typedef struct {
    struct mb_xpc_object base;
    xpc_object_t *items;
    size_t count;
    size_t cap;
} mb_xpc_array_t;

typedef struct {
    char *key;
    xpc_object_t value;
} mb_xpc_dict_entry_t;

typedef struct {
    struct mb_xpc_object base;
    mb_xpc_dict_entry_t *entries;
    size_t count;
    size_t cap;
} mb_xpc_dict_t;

static void (*g_release_hook)(xpc_object_t);

void mb_xpc_set_release_hook(void (*hook)(xpc_object_t)) {
    g_release_hook = hook;
}

static void seterr(char *err, size_t errlen, const char *msg) {
    if (err && errlen) snprintf(err, errlen, "%s", msg);
}

static int obj_type(const void *obj) {
    if (!obj) return 0;
    const struct mb_xpc_object *o = (const struct mb_xpc_object *)obj;
    if (o->magic != MB_XPC_OBJ_MAGIC) return 0;
    return (int)o->type;
}

static void *obj_alloc(uint32_t type, size_t size) {
    struct mb_xpc_object *o = (struct mb_xpc_object *)calloc(1, size);
    if (!o) return NULL;
    o->magic = MB_XPC_OBJ_MAGIC;
    o->type = type;
    o->refcount = 1;
    return o;
}

/* --------------------------------------------------------------- creators */

xpc_object_t xpc_string_create(const char *string) {
    if (!string) return NULL;
    size_t len = strlen(string);
    if (len > MB_XPC_MAX_MESSAGE) return NULL;
    mb_xpc_string_t *s = (mb_xpc_string_t *)obj_alloc(MB_XPC_T_STRING,
                                                      sizeof(*s));
    if (!s) return NULL;
    s->s = (char *)guest_alloc(len + 1);
    if (!s->s) {
        s->base.magic = 0;
        free(s);
        return NULL;
    }
    memcpy(s->s, string, len);
    s->s[len] = '\0';
    s->len = len;
    return (xpc_object_t)&s->base;
}

xpc_object_t xpc_int64_create(int64_t value) {
    mb_xpc_int64_t *n = (mb_xpc_int64_t *)obj_alloc(MB_XPC_T_INT64,
                                                    sizeof(*n));
    if (!n) return NULL;
    n->value = value;
    return (xpc_object_t)&n->base;
}

xpc_object_t xpc_data_create(const void *bytes, size_t length) {
    if (length > MB_XPC_MAX_MESSAGE) return NULL;
    if (length > 0 && !bytes) return NULL;
    mb_xpc_data_t *d = (mb_xpc_data_t *)obj_alloc(MB_XPC_T_DATA, sizeof(*d));
    if (!d) return NULL;
    if (length > 0) {
        d->bytes = (uint8_t *)guest_alloc(length);
        if (!d->bytes) {
            d->base.magic = 0;
            free(d);
            return NULL;
        }
        memcpy(d->bytes, bytes, length);
    }
    d->len = length;
    return (xpc_object_t)&d->base;
}

static int array_grow(mb_xpc_array_t *a) {
    if (a->count < a->cap) return 0;
    size_t ncap = a->cap ? a->cap * 2 : 8;
    if (ncap > MB_XPC_MAX_ELEMENTS) ncap = MB_XPC_MAX_ELEMENTS;
    if (ncap <= a->cap) return -1;
    xpc_object_t *items = (xpc_object_t *)realloc(a->items,
                                                  ncap * sizeof(*items));
    if (!items) return -1;
    a->items = items;
    a->cap = ncap;
    return 0;
}

xpc_object_t xpc_array_create(const xpc_object_t *objects, size_t count) {
    if (count > MB_XPC_MAX_ELEMENTS) return NULL;
    if (count > 0 && !objects) return NULL;
    mb_xpc_array_t *a = (mb_xpc_array_t *)obj_alloc(MB_XPC_T_ARRAY,
                                                    sizeof(*a));
    if (!a) return NULL;
    for (size_t i = 0; i < count; i++) {
        if (!objects[i] || obj_type(objects[i]) == 0) {
            xpc_release((xpc_object_t)&a->base);
            return NULL;
        }
        if (array_grow(a) != 0) {
            xpc_release((xpc_object_t)&a->base);
            return NULL;
        }
        a->items[a->count++] = xpc_retain(objects[i]);
    }
    return (xpc_object_t)&a->base;
}

static void array_append_internal(mb_xpc_array_t *a, xpc_object_t value) {
    if (array_grow(a) != 0) return;
    a->items[a->count++] = xpc_retain(value);
}

void xpc_array_append(xpc_object_t array, xpc_object_t value) {
    if (obj_type(array) != MB_XPC_T_ARRAY || !value) return;
    if (obj_type(value) == 0) return;
    array_append_internal((mb_xpc_array_t *)array, value);
}

void xpc_array_append_value(xpc_object_t array, xpc_object_t value) {
    xpc_array_append(array, value);
}

size_t xpc_array_get_count(xpc_object_t array) {
    if (obj_type(array) != MB_XPC_T_ARRAY) return 0;
    return ((mb_xpc_array_t *)array)->count;
}

xpc_object_t xpc_array_get_value(xpc_object_t array, size_t index) {
    if (obj_type(array) != MB_XPC_T_ARRAY) return NULL;
    mb_xpc_array_t *a = (mb_xpc_array_t *)array;
    if (index >= a->count) return NULL;
    return a->items[index];
}

const char *xpc_array_get_string(xpc_object_t array, size_t index) {
    xpc_object_t v = xpc_array_get_value(array, index);
    if (obj_type(v) != MB_XPC_T_STRING) return NULL;
    return ((mb_xpc_string_t *)v)->s;
}

/* ---------------------------------------------------------- dictionaries */

xpc_object_t xpc_dictionary_create(const char * const *keys,
                                   const xpc_object_t *values, size_t count) {
    if (count > MB_XPC_MAX_ELEMENTS) return NULL;
    if (count > 0 && (!keys || !values)) return NULL;
    mb_xpc_dict_t *d = (mb_xpc_dict_t *)obj_alloc(MB_XPC_T_DICTIONARY,
                                                  sizeof(*d));
    if (!d) return NULL;
    for (size_t i = 0; i < count; i++) {
        if (!keys[i] || !values[i] || obj_type(values[i]) == 0) {
            xpc_release((xpc_object_t)&d->base);
            return NULL;
        }
        if (d->count == d->cap) {
            size_t ncap = d->cap ? d->cap * 2 : 8;
            if (ncap > MB_XPC_MAX_ELEMENTS) ncap = MB_XPC_MAX_ELEMENTS;
            mb_xpc_dict_entry_t *e =
                (mb_xpc_dict_entry_t *)realloc(d->entries,
                                               ncap * sizeof(*e));
            if (!e) {
                xpc_release((xpc_object_t)&d->base);
                return NULL;
            }
            d->entries = e;
            d->cap = ncap;
        }
        char *k = strdup(keys[i]);
        if (!k) {
            xpc_release((xpc_object_t)&d->base);
            return NULL;
        }
        d->entries[d->count].key = k;
        d->entries[d->count].value = xpc_retain(values[i]);
        d->count++;
    }
    return (xpc_object_t)&d->base;
}

static int dict_find(mb_xpc_dict_t *d, const char *key) {
    for (size_t i = 0; i < d->count; i++)
        if (strcmp(d->entries[i].key, key) == 0) return (int)i;
    return -1;
}

/* Takes ownership of one reference on `value` (NULL removes the key). */
static int dict_set(mb_xpc_dict_t *d, const char *key, xpc_object_t value) {
    int at = dict_find(d, key);
    if (at >= 0) {
        xpc_release(d->entries[at].value);
        if (!value) {
            free(d->entries[at].key);
            d->entries[at] = d->entries[d->count - 1];
            d->count--;
            return 0;
        }
        d->entries[at].value = value;
        return 0;
    }
    if (!value) return 0;
    if (d->count >= MB_XPC_MAX_ELEMENTS) {
        xpc_release(value);
        return -1;
    }
    if (d->count == d->cap) {
        size_t ncap = d->cap ? d->cap * 2 : 8;
        if (ncap > MB_XPC_MAX_ELEMENTS) ncap = MB_XPC_MAX_ELEMENTS;
        mb_xpc_dict_entry_t *e =
            (mb_xpc_dict_entry_t *)realloc(d->entries, ncap * sizeof(*e));
        if (!e) {
            xpc_release(value);
            return -1;
        }
        d->entries = e;
        d->cap = ncap;
    }
    char *k = strdup(key);
    if (!k) {
        xpc_release(value);
        return -1;
    }
    d->entries[d->count].key = k;
    d->entries[d->count].value = value;
    d->count++;
    return 0;
}

void xpc_dictionary_set_string(xpc_object_t dictionary, const char *key,
                               const char *string) {
    if (obj_type(dictionary) != MB_XPC_T_DICTIONARY || !key || !string)
        return;
    xpc_object_t v = xpc_string_create(string);
    if (v) (void)dict_set((mb_xpc_dict_t *)dictionary, key, v);
}

void xpc_dictionary_set_int64(xpc_object_t dictionary, const char *key,
                              int64_t value) {
    if (obj_type(dictionary) != MB_XPC_T_DICTIONARY || !key) return;
    xpc_object_t v = xpc_int64_create(value);
    if (v) (void)dict_set((mb_xpc_dict_t *)dictionary, key, v);
}

void xpc_dictionary_set_data(xpc_object_t dictionary, const char *key,
                             const void *bytes, size_t length) {
    if (obj_type(dictionary) != MB_XPC_T_DICTIONARY || !key) return;
    if (length > 0 && !bytes) return;
    xpc_object_t v = xpc_data_create(bytes, length);
    if (v) (void)dict_set((mb_xpc_dict_t *)dictionary, key, v);
}

void xpc_dictionary_set_array(xpc_object_t dictionary, const char *key,
                              xpc_object_t array) {
    if (obj_type(dictionary) != MB_XPC_T_DICTIONARY || !key) return;
    if (!array) {
        (void)dict_set((mb_xpc_dict_t *)dictionary, key, NULL);
        return;
    }
    if (obj_type(array) != MB_XPC_T_ARRAY) return;
    (void)dict_set((mb_xpc_dict_t *)dictionary, key, xpc_retain(array));
}

static xpc_object_t dict_get(xpc_object_t dictionary, const char *key) {
    if (obj_type(dictionary) != MB_XPC_T_DICTIONARY || !key) return NULL;
    mb_xpc_dict_t *d = (mb_xpc_dict_t *)dictionary;
    int at = dict_find(d, key);
    return at >= 0 ? d->entries[at].value : NULL;
}

const char *xpc_dictionary_get_string(xpc_object_t dictionary,
                                      const char *key) {
    xpc_object_t v = dict_get(dictionary, key);
    if (obj_type(v) != MB_XPC_T_STRING) return NULL;
    return ((mb_xpc_string_t *)v)->s;
}

int64_t xpc_dictionary_get_int64(xpc_object_t dictionary, const char *key) {
    xpc_object_t v = dict_get(dictionary, key);
    if (obj_type(v) != MB_XPC_T_INT64) return 0;
    return ((mb_xpc_int64_t *)v)->value;
}

const void *xpc_dictionary_get_data(xpc_object_t dictionary, const char *key,
                                    size_t *length) {
    if (length) *length = 0;
    xpc_object_t v = dict_get(dictionary, key);
    if (obj_type(v) != MB_XPC_T_DATA) return NULL;
    mb_xpc_data_t *d = (mb_xpc_data_t *)v;
    if (length) *length = d->len;
    return d->bytes;
}

xpc_object_t xpc_dictionary_get_array(xpc_object_t dictionary,
                                      const char *key) {
    xpc_object_t v = dict_get(dictionary, key);
    if (obj_type(v) != MB_XPC_T_ARRAY) return NULL;
    return v;
}

/* ------------------------------------------------------ retain / release */

xpc_object_t xpc_retain(xpc_object_t object) {
    if (!object) return NULL;
    struct mb_xpc_object *o = (struct mb_xpc_object *)object;
    if (o->magic != MB_XPC_OBJ_MAGIC) return NULL;
    __atomic_add_fetch(&o->refcount, 1, __ATOMIC_RELAXED);
    return object;
}

static void obj_free(xpc_object_t object) {
    struct mb_xpc_object *o = (struct mb_xpc_object *)object;
    switch (o->type) {
    case MB_XPC_T_STRING: {
        mb_xpc_string_t *s = (mb_xpc_string_t *)o;
        guest_free(s->s);
        break;
    }
    case MB_XPC_T_INT64:
        break;
    case MB_XPC_T_DATA: {
        mb_xpc_data_t *d = (mb_xpc_data_t *)o;
        guest_free(d->bytes);
        break;
    }
    case MB_XPC_T_ARRAY: {
        mb_xpc_array_t *a = (mb_xpc_array_t *)o;
        for (size_t i = 0; i < a->count; i++) xpc_release(a->items[i]);
        free(a->items);
        break;
    }
    case MB_XPC_T_DICTIONARY: {
        mb_xpc_dict_t *d = (mb_xpc_dict_t *)o;
        for (size_t i = 0; i < d->count; i++) {
            free(d->entries[i].key);
            xpc_release(d->entries[i].value);
        }
        free(d->entries);
        break;
    }
    default:
        break;
    }
    o->magic = 0;
    free(o);
}

static void obj_release(xpc_object_t object) {
    if (!object) return;
    struct mb_xpc_object *o = (struct mb_xpc_object *)object;
    if (o->magic != MB_XPC_OBJ_MAGIC) return;
    if (__atomic_sub_fetch(&o->refcount, 1, __ATOMIC_ACQ_REL) != 0) return;
    if (o->type == MB_XPC_T_CONNECTION) {
        if (g_release_hook) g_release_hook(object);
        else {
            o->magic = 0;
            free(o);
        }
        return;
    }
    obj_free(object);
}

void xpc_release(xpc_object_t object) {
    obj_release(object);
}

void xpc_object_release(xpc_object_t object) {
    obj_release(object);
}

/* ---------------------------------------------------------- serialization */

static int mb_xpc_buf_put(mb_xpc_buf_t *b, const void *p, size_t n) {
    if (n > MB_XPC_MAX_MESSAGE || b->len > MB_XPC_MAX_MESSAGE - n) return -1;
    if (b->len + n > b->cap) {
        size_t ncap = b->cap ? b->cap : 64;
        while (ncap < b->len + n) {
            if (ncap > MB_XPC_MAX_MESSAGE / 2) { ncap = MB_XPC_MAX_MESSAGE; break; }
            ncap *= 2;
        }
        if (ncap < b->len + n) return -1;
        uint8_t *nd = (uint8_t *)realloc(b->data, ncap);
        if (!nd) return -1;
        b->data = nd;
        b->cap = ncap;
    }
    memcpy(b->data + b->len, p, n);
    b->len += n;
    return 0;
}

static int buf_put_u8(mb_xpc_buf_t *b, uint8_t v) {
    return mb_xpc_buf_put(b, &v, 1);
}

static int buf_put_u32(mb_xpc_buf_t *b, uint32_t v) {
    uint8_t p[4];
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
    return mb_xpc_buf_put(b, p, sizeof(p));
}

static int buf_put_u64(mb_xpc_buf_t *b, uint64_t v) {
    uint8_t p[8];
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (56 - 8 * i));
    return mb_xpc_buf_put(b, p, sizeof(p));
}

void mb_xpc_buf_free(mb_xpc_buf_t *buf) {
    if (!buf) return;
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

static int encode_value(xpc_object_t object, mb_xpc_buf_t *out, unsigned depth,
                        char *err, size_t errlen) {
    int type = obj_type(object);
    if (type == 0) {
        seterr(err, errlen, "encode: invalid object");
        return MB_XPC_ERR;
    }
    if (depth > MB_XPC_MAX_DEPTH) {
        seterr(err, errlen, "encode: nesting depth exceeded");
        return MB_XPC_ERR;
    }
    switch (type) {
    case MB_XPC_T_INT64: {
        mb_xpc_int64_t *n = (mb_xpc_int64_t *)object;
        if (buf_put_u8(out, MB_XPC_TAG_INT64) != 0 ||
            buf_put_u64(out, (uint64_t)n->value) != 0) goto oom;
        return MB_XPC_OK;
    }
    case MB_XPC_T_STRING: {
        mb_xpc_string_t *s = (mb_xpc_string_t *)object;
        if (s->len > UINT32_MAX) {
            seterr(err, errlen, "encode: string too long");
            return MB_XPC_ERR;
        }
        if (buf_put_u8(out, MB_XPC_TAG_STRING) != 0 ||
            buf_put_u32(out, (uint32_t)s->len) != 0 ||
            mb_xpc_buf_put(out, s->s, s->len) != 0) goto oom;
        return MB_XPC_OK;
    }
    case MB_XPC_T_DATA: {
        mb_xpc_data_t *d = (mb_xpc_data_t *)object;
        if (d->len > UINT32_MAX) {
            seterr(err, errlen, "encode: data too long");
            return MB_XPC_ERR;
        }
        if (buf_put_u8(out, MB_XPC_TAG_DATA) != 0 ||
            buf_put_u32(out, (uint32_t)d->len) != 0 ||
            (d->len && mb_xpc_buf_put(out, d->bytes, d->len) != 0)) goto oom;
        return MB_XPC_OK;
    }
    case MB_XPC_T_ARRAY: {
        mb_xpc_array_t *a = (mb_xpc_array_t *)object;
        if (a->count > MB_XPC_MAX_ELEMENTS ||
            a->count > UINT32_MAX) {
            seterr(err, errlen, "encode: array too large");
            return MB_XPC_ERR;
        }
        if (buf_put_u8(out, MB_XPC_TAG_ARRAY) != 0 ||
            buf_put_u32(out, (uint32_t)a->count) != 0) goto oom;
        for (size_t i = 0; i < a->count; i++)
            if (encode_value(a->items[i], out, depth + 1, err, errlen) != MB_XPC_OK)
                return MB_XPC_ERR;
        return MB_XPC_OK;
    }
    case MB_XPC_T_DICTIONARY: {
        mb_xpc_dict_t *d = (mb_xpc_dict_t *)object;
        if (d->count > MB_XPC_MAX_ELEMENTS ||
            d->count > UINT32_MAX) {
            seterr(err, errlen, "encode: dictionary too large");
            return MB_XPC_ERR;
        }
        if (buf_put_u8(out, MB_XPC_TAG_DICTIONARY) != 0 ||
            buf_put_u32(out, (uint32_t)d->count) != 0) goto oom;
        for (size_t i = 0; i < d->count; i++) {
            size_t klen = strlen(d->entries[i].key);
            if (klen > UINT32_MAX) {
                seterr(err, errlen, "encode: dictionary key too long");
                return MB_XPC_ERR;
            }
            if (buf_put_u8(out, MB_XPC_TAG_STRING) != 0 ||
                buf_put_u32(out, (uint32_t)klen) != 0 ||
                mb_xpc_buf_put(out, d->entries[i].key, klen) != 0) goto oom;
            if (encode_value(d->entries[i].value, out, depth + 1,
                             err, errlen) != MB_XPC_OK)
                return MB_XPC_ERR;
        }
        return MB_XPC_OK;
    }
    default:
        seterr(err, errlen, "encode: unsupported object type");
        return MB_XPC_ERR;
    }
oom:
    seterr(err, errlen, "encode: object exceeds the 1 MiB message limit");
    return MB_XPC_ERR;
}

int mb_xpc_object_encode(xpc_object_t object, mb_xpc_buf_t *out,
                         char *err, size_t errlen) {
    if (!out) {
        seterr(err, errlen, "encode: NULL output buffer");
        return MB_XPC_ERR;
    }
    return encode_value(object, out, 0, err, errlen);
}

typedef struct {
    const uint8_t *p;
    size_t len;
    size_t pos;
} reader_t;

static int read_u8(reader_t *r, uint8_t *v) {
    if (r->len - r->pos < 1) return -1;
    *v = r->p[r->pos++];
    return 0;
}

static int read_u32(reader_t *r, uint32_t *v) {
    if (r->len - r->pos < 4) return -1;
    const uint8_t *p = r->p + r->pos;
    *v = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    r->pos += 4;
    return 0;
}

static int read_u64(reader_t *r, uint64_t *v) {
    if (r->len - r->pos < 8) return -1;
    const uint8_t *p = r->p + r->pos;
    uint64_t x = 0;
    for (int i = 0; i < 8; i++) x = (x << 8) | p[i];
    *v = x;
    r->pos += 8;
    return 0;
}

static xpc_object_t decode_value(reader_t *r, unsigned depth,
                                 char *err, size_t errlen) {
    if (depth > MB_XPC_MAX_DEPTH) {
        seterr(err, errlen, "decode: nesting depth exceeded");
        return NULL;
    }
    uint8_t tag = 0;
    if (read_u8(r, &tag) != 0) {
        seterr(err, errlen, "decode: truncated tag");
        return NULL;
    }
    switch (tag) {
    case MB_XPC_TAG_INT64: {
        uint64_t u = 0;
        if (read_u64(r, &u) != 0) {
            seterr(err, errlen, "decode: truncated int64");
            return NULL;
        }
        return xpc_int64_create((int64_t)u);
    }
    case MB_XPC_TAG_STRING: {
        uint32_t n = 0;
        if (read_u32(r, &n) != 0 || (size_t)n > r->len - r->pos ||
            n > MB_XPC_MAX_MESSAGE) {
            seterr(err, errlen, "decode: invalid string length");
            return NULL;
        }
        mb_xpc_string_t *s = (mb_xpc_string_t *)obj_alloc(MB_XPC_T_STRING,
                                                          sizeof(*s));
        if (!s) {
            seterr(err, errlen, "decode: out of memory");
            return NULL;
        }
        s->s = (char *)guest_alloc((size_t)n + 1);
        if (!s->s) {
            s->base.magic = 0;
            free(s);
            seterr(err, errlen, "decode: out of memory");
            return NULL;
        }
        memcpy(s->s, r->p + r->pos, n);
        s->s[n] = '\0';
        s->len = n;
        r->pos += n;
        return (xpc_object_t)&s->base;
    }
    case MB_XPC_TAG_DATA: {
        uint32_t n = 0;
        if (read_u32(r, &n) != 0 || (size_t)n > r->len - r->pos ||
            n > MB_XPC_MAX_MESSAGE) {
            seterr(err, errlen, "decode: invalid data length");
            return NULL;
        }
        xpc_object_t d = xpc_data_create(r->p + r->pos, n);
        if (!d) {
            seterr(err, errlen, "decode: out of memory");
            return NULL;
        }
        r->pos += n;
        return d;
    }
    case MB_XPC_TAG_ARRAY: {
        uint32_t n = 0;
        if (read_u32(r, &n) != 0 || n > MB_XPC_MAX_ELEMENTS ||
            (size_t)n > r->len - r->pos) {
            seterr(err, errlen, "decode: invalid array count");
            return NULL;
        }
        mb_xpc_array_t *a = (mb_xpc_array_t *)obj_alloc(MB_XPC_T_ARRAY,
                                                        sizeof(*a));
        if (!a) {
            seterr(err, errlen, "decode: out of memory");
            return NULL;
        }
        for (uint32_t i = 0; i < n; i++) {
            xpc_object_t v = decode_value(r, depth + 1, err, errlen);
            if (!v) {
                xpc_release((xpc_object_t)&a->base);
                return NULL;
            }
            if (array_grow(a) != 0) {
                xpc_release(v);
                xpc_release((xpc_object_t)&a->base);
                seterr(err, errlen, "decode: array too large");
                return NULL;
            }
            a->items[a->count++] = v; /* takes the decode's reference */
        }
        return (xpc_object_t)&a->base;
    }
    case MB_XPC_TAG_DICTIONARY: {
        uint32_t n = 0;
        if (read_u32(r, &n) != 0 || n > MB_XPC_MAX_ELEMENTS ||
            (size_t)n > r->len - r->pos) {
            seterr(err, errlen, "decode: invalid dictionary count");
            return NULL;
        }
        mb_xpc_dict_t *d = (mb_xpc_dict_t *)obj_alloc(MB_XPC_T_DICTIONARY,
                                                      sizeof(*d));
        if (!d) {
            seterr(err, errlen, "decode: out of memory");
            return NULL;
        }
        for (uint32_t i = 0; i < n; i++) {
            xpc_object_t kobj = decode_value(r, depth + 1, err, errlen);
            if (!kobj) {
                xpc_release((xpc_object_t)&d->base);
                return NULL;
            }
            if (obj_type(kobj) != MB_XPC_T_STRING) {
                xpc_release(kobj);
                xpc_release((xpc_object_t)&d->base);
                seterr(err, errlen, "decode: dictionary key is not a string");
                return NULL;
            }
            xpc_object_t v = decode_value(r, depth + 1, err, errlen);
            if (!v) {
                xpc_release(kobj);
                xpc_release((xpc_object_t)&d->base);
                return NULL;
            }
            const char *key = ((mb_xpc_string_t *)kobj)->s;
            if (dict_set(d, key, v) != 0) {
                xpc_release(kobj);
                xpc_release((xpc_object_t)&d->base);
                seterr(err, errlen, "decode: dictionary insertion failed");
                return NULL;
            }
            xpc_release(kobj);
        }
        return (xpc_object_t)&d->base;
    }
    default:
        seterr(err, errlen, "decode: unknown object tag");
        return NULL;
    }
}

xpc_object_t mb_xpc_object_decode(const uint8_t *data, size_t len,
                                  char *err, size_t errlen) {
    if (!data || len == 0) {
        seterr(err, errlen, "decode: empty payload");
        return NULL;
    }
    reader_t r;
    r.p = data;
    r.len = len;
    r.pos = 0;
    xpc_object_t obj = decode_value(&r, 0, err, errlen);
    if (!obj) return NULL;
    if (r.pos != r.len) {
        xpc_release(obj);
        seterr(err, errlen, "decode: trailing bytes after object");
        return NULL;
    }
    return obj;
}
