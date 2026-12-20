/*
 * cf_bplist.c — bplist00 binary property list parser for MacBridge.
 *
 * Agent D (T4). Bounds-checked parser: trailer/offset-table validation,
 * per-object bounds, an object cache (shared references keep identity),
 * cycle detection and a nesting-depth limit. Supported objects are listed in
 * mb_cf.h. On any error the parser returns NULL and reports a specific
 * message (mb_cf_last_error()); it never returns a partially built tree.
 */
#define _GNU_SOURCE
#define MB_CF_IMPL
#include "../mb_cf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MB_BPLIST_MAX_DEPTH 64

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t offset_table;
    size_t offset_int_size;
    size_t object_ref_size;
    uint64_t num_objects;
    uint64_t top_object;
    CFTypeRef *cache;
    uint8_t *state;      /* 0 = unvisited, 1 = parsing, 2 = parsed */
    int depth;
    char *err;
    size_t errlen;
    int failed;
} bplist_parser_t;

static void bp_fail(bplist_parser_t *p, const char *fmt, ...) {
    if (!p->failed) {
        va_list ap;
        va_start(ap, fmt);
        if (p->err && p->errlen) vsnprintf(p->err, p->errlen, fmt, ap);
        va_end(ap);
        p->failed = 1;
    }
}

static uint64_t read_be(const uint8_t *p, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) v = (v << 8) | p[i];
    return v;
}

static int read_count(bplist_parser_t *p, size_t *pos, uint8_t info,
                      uint64_t *out) {
    if (info != 0xF) {
        *out = info;
        return 0;
    }
    if (*pos >= p->len) { bp_fail(p, "truncated extended count"); return -1; }
    uint8_t marker = p->buf[*pos];
    if ((marker >> 4) != 0x1) {
        bp_fail(p, "extended count marker 0x%02x is not an integer", marker);
        return -1;
    }
    uint8_t nfield = (uint8_t)(marker & 0xF);
    if (nfield > 3) { bp_fail(p, "extended count width %u unsupported", nfield); return -1; }
    size_t n = (size_t)1 << nfield;
    (*pos)++;
    if (*pos + n > p->len) { bp_fail(p, "truncated extended count value"); return -1; }
    *out = read_be(p->buf + *pos, n);
    *pos += n;
    return 0;
}

static int parse_object(bplist_parser_t *p, size_t off, CFTypeRef *out);
static CFTypeRef parse_ref(bplist_parser_t *p, uint64_t ref);

static int parse_object(bplist_parser_t *p, size_t off, CFTypeRef *out) {
    if (off >= p->len || off >= p->offset_table) {
        bp_fail(p, "object offset %zu outside object area", off);
        return -1;
    }
    uint8_t marker = p->buf[off];
    uint8_t type = (uint8_t)(marker >> 4);
    uint8_t info = (uint8_t)(marker & 0xF);
    size_t pos = off + 1;

    switch (type) {
        case 0x0: {
            if (info == 0x8) { *out = CFRetain(kCFBooleanFalse); return 0; }
            if (info == 0x9) { *out = CFRetain(kCFBooleanTrue); return 0; }
            if (info == 0xF) { bp_fail(p, "fill marker referenced as an object"); return -1; }
            if (info == 0x0) { bp_fail(p, "null object is not supported"); return -1; }
            bp_fail(p, "unknown singleton marker 0x%02x", marker);
            return -1;
        }
        case 0x1: {
            if (info > 3) { bp_fail(p, "integer width %u unsupported", info); return -1; }
            size_t n = (size_t)1 << info;
            if (pos + n > p->len || pos + n > p->offset_table) {
                bp_fail(p, "truncated integer at offset %zu", off);
                return -1;
            }
            int64_t v;
            if (n == 8) {
                uint64_t u = read_be(p->buf + pos, 8);
                memcpy(&v, &u, sizeof(v));
            } else {
                v = (int64_t)read_be(p->buf + pos, n);
            }
            CFNumberRef num = CFNumberCreate(NULL, kCFNumberSInt64Type, &v);
            if (!num) { bp_fail(p, "cannot create integer object"); return -1; }
            *out = num;
            return 0;
        }
        case 0x2: {
            if (info != 2 && info != 3) { bp_fail(p, "real width %u unsupported", info); return -1; }
            size_t n = info == 2 ? 4 : 8;
            if (pos + n > p->len || pos + n > p->offset_table) {
                bp_fail(p, "truncated real at offset %zu", off);
                return -1;
            }
            double d;
            if (info == 2) {
                uint32_t bits = (uint32_t)read_be(p->buf + pos, 4);
                float f;
                memcpy(&f, &bits, sizeof(f));
                d = (double)f;
            } else {
                uint64_t bits = read_be(p->buf + pos, 8);
                memcpy(&d, &bits, sizeof(d));
            }
            CFNumberRef num = CFNumberCreate(NULL, kCFNumberFloat64Type, &d);
            if (!num) { bp_fail(p, "cannot create real object"); return -1; }
            *out = num;
            return 0;
        }
        case 0x3: {
            if (info != 3 || pos + 8 > p->len || pos + 8 > p->offset_table) {
                bp_fail(p, "invalid date at offset %zu", off);
                return -1;
            }
            uint64_t bits = read_be(p->buf + pos, 8);
            double d;
            memcpy(&d, &bits, sizeof(d));
            CFDateRef date = CFDateCreate(NULL, (CFAbsoluteTime)d);
            if (!date) { bp_fail(p, "cannot create date object"); return -1; }
            *out = date;
            return 0;
        }
        case 0x4: {
            uint64_t count = 0;
            if (read_count(p, &pos, info, &count) != 0) return -1;
            if (count > p->len || pos + (size_t)count > p->len ||
                pos + (size_t)count > p->offset_table) {
                bp_fail(p, "data length %llu out of bounds",
                        (unsigned long long)count);
                return -1;
            }
            CFDataRef d = CFDataCreate(NULL, p->buf + pos, (CFIndex)count);
            if (!d) { bp_fail(p, "cannot create data object"); return -1; }
            *out = d;
            return 0;
        }
        case 0x5: {
            uint64_t count = 0;
            if (read_count(p, &pos, info, &count) != 0) return -1;
            if (count > p->len || pos + (size_t)count > p->len ||
                pos + (size_t)count > p->offset_table) {
                bp_fail(p, "ASCII string length %llu out of bounds",
                        (unsigned long long)count);
                return -1;
            }
            for (size_t i = 0; i < (size_t)count; i++)
                if (p->buf[pos + i] >= 0x80) {
                    bp_fail(p, "non-ASCII byte in ASCII string at offset %zu", off);
                    return -1;
                }
            CFStringRef s = CFStringCreateWithBytes(NULL, p->buf + pos,
                                                    (CFIndex)count,
                                                    kCFStringEncodingASCII, 0);
            if (!s) { bp_fail(p, "cannot create ASCII string object"); return -1; }
            *out = s;
            return 0;
        }
        case 0x6: {
            uint64_t units = 0;
            if (read_count(p, &pos, info, &units) != 0) return -1;
            if (units > p->len / 2) {
                bp_fail(p, "UTF-16 string length %llu out of bounds",
                        (unsigned long long)units);
                return -1;
            }
            size_t nbytes = (size_t)units * 2;
            if (pos + nbytes > p->len || pos + nbytes > p->offset_table) {
                bp_fail(p, "truncated UTF-16 string at offset %zu", off);
                return -1;
            }
            CFStringRef s = CFStringCreateWithBytes(NULL, p->buf + pos,
                                                    (CFIndex)nbytes,
                                                    kCFStringEncodingUTF16BE, 0);
            if (!s) { bp_fail(p, "cannot create UTF-16 string object"); return -1; }
            *out = s;
            return 0;
        }
        case 0x7: {
            uint64_t count = 0;
            if (read_count(p, &pos, info, &count) != 0) return -1;
            if (count > p->len || pos + (size_t)count > p->len ||
                pos + (size_t)count > p->offset_table) {
                bp_fail(p, "UTF-8 string length %llu out of bounds",
                        (unsigned long long)count);
                return -1;
            }
            CFStringRef s = CFStringCreateWithBytes(NULL, p->buf + pos,
                                                    (CFIndex)count,
                                                    kCFStringEncodingUTF8, 0);
            if (!s) { bp_fail(p, "cannot create UTF-8 string object"); return -1; }
            *out = s;
            return 0;
        }
        case 0x8: {
            if (info > 7) { bp_fail(p, "UID width %u unsupported", info); return -1; }
            size_t n = (size_t)info + 1;
            if (pos + n > p->len || pos + n > p->offset_table) {
                bp_fail(p, "truncated UID at offset %zu", off);
                return -1;
            }
            int64_t v = (int64_t)read_be(p->buf + pos, n);
            CFNumberRef num = CFNumberCreate(NULL, kCFNumberSInt64Type, &v);
            if (!num) { bp_fail(p, "cannot create UID object"); return -1; }
            *out = num;
            return 0;
        }
        case 0xA:
        case 0xB:
        case 0xC: {
            uint64_t count = 0;
            if (read_count(p, &pos, info, &count) != 0) return -1;
            if (count > p->len || count > (uint64_t)1 << 20) {
                bp_fail(p, "array count %llu too large", (unsigned long long)count);
                return -1;
            }
            size_t refs_bytes = (size_t)count * p->object_ref_size;
            if (pos + refs_bytes > p->len || pos + refs_bytes > p->offset_table) {
                bp_fail(p, "truncated array refs at offset %zu", off);
                return -1;
            }
            const void **values = NULL;
            if (count) {
                values = (const void **)calloc((size_t)count, sizeof(void *));
                if (!values) { bp_fail(p, "out of memory"); return -1; }
            }
            for (size_t i = 0; i < (size_t)count; i++) {
                uint64_t ref = read_be(p->buf + pos + i * p->object_ref_size,
                                       p->object_ref_size);
                CFTypeRef v = parse_ref(p, ref);
                if (!v) {
                    for (size_t k = 0; k < i; k++) CFRelease(values[k]);
                    free(values);
                    return -1;
                }
                values[i] = v;
            }
            CFArrayRef arr = CFArrayCreate(NULL, values, (CFIndex)count,
                                            &kCFTypeArrayCallBacks);
            for (size_t i = 0; i < (size_t)count; i++) CFRelease(values[i]);
            free(values);
            if (!arr) { bp_fail(p, "cannot create array object"); return -1; }
            *out = arr;
            return 0;
        }
        case 0xD: {
            uint64_t count = 0;
            if (read_count(p, &pos, info, &count) != 0) return -1;
            if (count > p->len || count > (uint64_t)1 << 20) {
                bp_fail(p, "dictionary count %llu too large",
                        (unsigned long long)count);
                return -1;
            }
            size_t per = p->object_ref_size;
            if (count > (size_t)-1 / 2 / (per ? per : 1)) {
                bp_fail(p, "dictionary refs overflow");
                return -1;
            }
            size_t refs_bytes = (size_t)count * per * 2;
            if (pos + refs_bytes > p->len || pos + refs_bytes > p->offset_table) {
                bp_fail(p, "truncated dictionary refs at offset %zu", off);
                return -1;
            }
            const void **keys = NULL, **values = NULL;
            if (count) {
                keys = (const void **)calloc((size_t)count, sizeof(void *));
                values = (const void **)calloc((size_t)count, sizeof(void *));
                if (!keys || !values) {
                    free(keys);
                    free(values);
                    bp_fail(p, "out of memory");
                    return -1;
                }
            }
            size_t nk = 0, nv = 0;
            for (size_t i = 0; i < (size_t)count; i++) {
                uint64_t ref = read_be(p->buf + pos + i * per, per);
                CFTypeRef k = parse_ref(p, ref);
                if (!k) goto dict_fail;
                keys[i] = k;
                nk++;
            }
            for (size_t i = 0; i < (size_t)count; i++) {
                uint64_t ref = read_be(p->buf + pos + ((size_t)count + i) * per, per);
                CFTypeRef v = parse_ref(p, ref);
                if (!v) goto dict_fail;
                values[i] = v;
                nv++;
            }
            {
                CFDictionaryRef dict = CFDictionaryCreate(NULL, keys, values,
                                                           (CFIndex)count,
                                                           &kCFTypeDictionaryKeyCallBacks,
                                                           &kCFTypeDictionaryValueCallBacks);
                for (size_t i = 0; i < nk; i++) CFRelease(keys[i]);
                for (size_t i = 0; i < nv; i++) CFRelease(values[i]);
                free(keys);
                free(values);
                if (!dict) { bp_fail(p, "cannot create dictionary object"); return -1; }
                *out = dict;
                return 0;
            }
dict_fail:
            for (size_t i = 0; i < nk; i++) CFRelease(keys[i]);
            for (size_t i = 0; i < nv; i++) CFRelease(values[i]);
            free(keys);
            free(values);
            return -1;
        }
        default:
            bp_fail(p, "unknown object marker 0x%02x at offset %zu", marker, off);
            return -1;
    }
}

static CFTypeRef parse_ref(bplist_parser_t *p, uint64_t ref) {
    if (p->failed) return NULL;
    if (ref >= p->num_objects) {
        bp_fail(p, "object reference %llu out of range (%llu objects)",
                (unsigned long long)ref, (unsigned long long)p->num_objects);
        return NULL;
    }
    size_t idx = (size_t)ref;
    if (p->state[idx] == 2) return CFRetain(p->cache[idx]);
    if (p->state[idx] == 1) {
        bp_fail(p, "cyclic object reference %llu", (unsigned long long)ref);
        return NULL;
    }
    if (p->depth >= MB_BPLIST_MAX_DEPTH) {
        bp_fail(p, "nesting depth exceeds %d", MB_BPLIST_MAX_DEPTH);
        return NULL;
    }
    size_t off_pos = p->offset_table + idx * p->offset_int_size;
    if (off_pos + p->offset_int_size > p->len) {
        bp_fail(p, "offset table entry %zu out of bounds", idx);
        return NULL;
    }
    uint64_t off = read_be(p->buf + off_pos, p->offset_int_size);
    if (off >= p->offset_table || off >= p->len) {
        bp_fail(p, "object %zu offset %llu out of bounds",
                idx, (unsigned long long)off);
        return NULL;
    }
    p->state[idx] = 1;
    p->depth++;
    CFTypeRef obj = NULL;
    int rc = parse_object(p, (size_t)off, &obj);
    p->depth--;
    if (rc != 0) {
        p->state[idx] = 0;
        return NULL;
    }
    p->cache[idx] = obj;
    p->state[idx] = 2;
    return CFRetain(obj);
}

static int parse_root(bplist_parser_t *p, CFTypeRef *root) {
    if (p->len < 40) { bp_fail(p, "file too short for bplist00"); return -1; }
    if (memcmp(p->buf, "bplist00", 8) != 0) {
        bp_fail(p, "not a bplist00 payload (XML or other format is unsupported)");
        return -1;
    }
    const uint8_t *tr = p->buf + p->len - 32;
    p->offset_int_size = tr[6];
    p->object_ref_size = tr[7];
    p->num_objects = read_be(tr + 8, 8);
    p->top_object = read_be(tr + 16, 8);
    p->offset_table = (size_t)read_be(tr + 24, 8);
    if (p->offset_int_size < 1 || p->offset_int_size > 8) {
        bp_fail(p, "invalid offset int size %zu", p->offset_int_size);
        return -1;
    }
    if (p->object_ref_size < 1 || p->object_ref_size > 8) {
        bp_fail(p, "invalid object ref size %zu", p->object_ref_size);
        return -1;
    }
    if (p->num_objects == 0) { bp_fail(p, "zero objects"); return -1; }
    if (p->num_objects > (uint64_t)1 << 24) {
        bp_fail(p, "too many objects (%llu)", (unsigned long long)p->num_objects);
        return -1;
    }
    if (p->top_object >= p->num_objects) {
        bp_fail(p, "top object %llu out of range",
                (unsigned long long)p->top_object);
        return -1;
    }
    if (p->offset_table > p->len || p->offset_table < 8) {
        bp_fail(p, "offset table offset %zu out of bounds", p->offset_table);
        return -1;
    }
    size_t table_bytes;
    if (p->num_objects > (uint64_t)SIZE_MAX / p->offset_int_size) {
        bp_fail(p, "offset table size overflow");
        return -1;
    }
    table_bytes = (size_t)p->num_objects * p->offset_int_size;
    if (p->offset_table + table_bytes > p->len) {
        bp_fail(p, "offset table extends past end of file");
        return -1;
    }
    p->cache = (CFTypeRef *)calloc((size_t)p->num_objects, sizeof(CFTypeRef));
    p->state = (uint8_t *)calloc((size_t)p->num_objects, 1);
    if (!p->cache || !p->state) { bp_fail(p, "out of memory"); return -1; }
    CFTypeRef top = parse_ref(p, p->top_object);
    if (!top) return -1;
    *root = top;
    return 0;
}

CFTypeRef mb_cf_bplist_parse(const uint8_t *bytes, size_t len,
                             char *err, size_t errlen) {
    bplist_parser_t p;
    memset(&p, 0, sizeof(p));
    p.buf = bytes;
    p.len = len;
    p.err = err;
    p.errlen = errlen;
    if (!bytes && len) {
        if (err && errlen) snprintf(err, errlen, "NULL bplist bytes");
        return NULL;
    }
    CFTypeRef root = NULL;
    int rc = parse_root(&p, &root);
    if (p.cache) {
        for (size_t i = 0; i < (size_t)p.num_objects; i++)
            if (p.state && p.state[i] == 2 && p.cache[i]) CFRelease(p.cache[i]);
    }
    free(p.cache);
    free(p.state);
    if (rc != 0) {
        if (root) CFRelease(root);
        if (err && errlen && !err[0])
            snprintf(err, errlen, "invalid bplist00");
        return NULL;
    }
    return root;
}

CFTypeRef CFBinaryPListCreate(CFAllocatorRef allocator, const UInt8 *bytes,
                              size_t length) {
    (void)allocator;
    char err[256] = {0};
    CFTypeRef root = mb_cf_bplist_parse(bytes, length, err, sizeof(err));
    if (!root)
        mb_cf_set_error("%s", err[0] ? err : "invalid bplist00");
    return root;
}

CFPropertyListRef CFPropertyListCreateWithData(CFAllocatorRef allocator,
                                               CFDataRef data,
                                               CFOptionFlags options,
                                               CFPropertyListFormat *format,
                                               CFErrorRef *error) {
    (void)allocator;
    (void)options;
    if (error) *error = NULL;
    struct __CFData *d = (struct __CFData *)(uintptr_t)data;
    if (!d || CFGetTypeID(data) != CFDataGetTypeID()) {
        mb_cf_set_error("CFPropertyListCreateWithData: not a CFData");
        return NULL;
    }
    CFTypeRef root = CFBinaryPListCreate(NULL, d->bytes, d->len);
    if (root && format) *format = kCFPropertyListBinaryFormat_v1_0;
    return root;
}
