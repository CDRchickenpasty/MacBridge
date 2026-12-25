/*
 * cf_string.c — CoreFoundation base objects, CFString, CFData, CFURL,
 * CFNumber, CFBoolean, CFDate and the CF shim lookup/dispatch table.
 *
 * Agent D (T4/T5). Opaque handles from mb_cf.h map onto the structs declared
 * under MB_CF_IMPL in mb_cf.h. All "Create"/"Copy" functions return +1
 * (caller releases with CFRelease); accessors return borrowed values.
 */
#define _GNU_SOURCE
#define MB_CF_IMPL
#include "../mb_cf.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---------------------------------------------------------------- errors */

static char g_cf_error[512];

void mb_cf_set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_cf_error, sizeof(g_cf_error), fmt, ap);
    va_end(ap);
}

const char *mb_cf_last_error(void) {
    return g_cf_error;
}

/* ---------------------------------------------------------------- refcount/type */

static mb_cf_header_t *hdr_of(const void *cf) {
    if (!cf) return NULL;
    mb_cf_header_t *h = (mb_cf_header_t *)(uintptr_t)cf;
    if (h->magic != MB_CF_MAGIC) return NULL;
    return h;
}

static void *cf_alloc(uint32_t kind, size_t size) {
    mb_cf_header_t *h = (mb_cf_header_t *)calloc(1, size);
    if (!h) return NULL;
    h->magic = MB_CF_MAGIC;
    h->kind = kind;
    h->refcount = 1;
    h->flags = 0;
    return h;
}

void *mb_cf_alloc(uint32_t kind, size_t size) {
    return cf_alloc(kind, size);
}

CFTypeID CFGetTypeID(CFTypeRef cf) {
    mb_cf_header_t *h = hdr_of(cf);
    return h ? (CFTypeID)h->kind : 0;
}

CFTypeRef CFRetain(CFTypeRef cf) {
    mb_cf_header_t *h = hdr_of(cf);
    if (!h) return cf;
    if (!(h->flags & MB_CF_FLAG_IMMORTAL))
        __atomic_add_fetch(&h->refcount, 1, __ATOMIC_RELAXED);
    return cf;
}

void CFRelease(CFTypeRef cf) {
    mb_cf_header_t *h = hdr_of(cf);
    if (!h) return;
    if (h->flags & MB_CF_FLAG_IMMORTAL) return;
    if (__atomic_sub_fetch(&h->refcount, 1, __ATOMIC_ACQ_REL) != 0) return;
    switch (h->kind) {
        case MB_CF_KIND_STRING: {
            struct __CFString *s = (struct __CFString *)(void *)cf;
            free(s->utf8);
            free(s);
            break;
        }
        case MB_CF_KIND_ARRAY:
            mb_cf_array_free((struct __CFArray *)(void *)cf);
            break;
        case MB_CF_KIND_DICTIONARY:
            mb_cf_dictionary_free((struct __CFDictionary *)(void *)cf);
            break;
        case MB_CF_KIND_NUMBER:
        case MB_CF_KIND_BOOLEAN:
        case MB_CF_KIND_DATA:
        case MB_CF_KIND_URL:
        case MB_CF_KIND_DATE:
            if (h->kind == MB_CF_KIND_DATA)
                free(((struct __CFData *)(void *)cf)->bytes);
            if (h->kind == MB_CF_KIND_URL)
                free(((struct __CFURL *)(void *)cf)->path);
            free((void *)cf);
            break;
        case MB_CF_KIND_BUNDLE:
            mb_cf_bundle_free((struct __CFBundle *)(void *)cf);
            break;
        case MB_CF_KIND_SOURCE:
            mb_cf_source_free((void *)cf);
            break;
        case MB_CF_KIND_TIMER:
            mb_cf_timer_free((void *)cf);
            break;
        case MB_CF_KIND_RUNLOOP:
            mb_cf_runloop_free((void *)cf);
            break;
        default:
            free((void *)cf);
            break;
    }
}

static CFHashCode hash_bytes(const char *p, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)p[i];
        h *= 1099511628211ULL;
    }
    return (CFHashCode)h;
}

CFHashCode CFHash(CFTypeRef cf) {
    mb_cf_header_t *h = hdr_of(cf);
    if (!h) return 0;
    switch (h->kind) {
        case MB_CF_KIND_STRING: {
            struct __CFString *s = (struct __CFString *)(void *)cf;
            return hash_bytes(s->utf8, s->utf8_len);
        }
        case MB_CF_KIND_DATA: {
            struct __CFData *d = (struct __CFData *)(void *)cf;
            return hash_bytes(d->bytes ? (const char *)d->bytes : "", d->len);
        }
        case MB_CF_KIND_NUMBER: {
            struct __CFNumber *n = (struct __CFNumber *)(void *)cf;
            uint64_t v = n->is_float ? (uint64_t)n->d : (uint64_t)n->i;
            return (CFHashCode)(v ^ (v >> 32));
        }
        case MB_CF_KIND_BOOLEAN:
            return (CFHashCode)(((struct __CFBoolean *)(void *)cf)->value ? 1 : 0);
        case MB_CF_KIND_DATE: {
            struct __CFDate *d = (struct __CFDate *)(void *)cf;
            uint64_t v;
            memcpy(&v, &d->at, sizeof(v));
            return (CFHashCode)(v ^ (v >> 32));
        }
        default:
            return (CFHashCode)((uintptr_t)cf >> 4);
    }
}

static Boolean equal_cb(const void *a, const void *b) {
    return CFEqual(a, b);
}

static CFHashCode hash_cb(const void *a) {
    return CFHash(a);
}

static const void *retain_cb(CFAllocatorRef allocator, const void *value) {
    (void)allocator;
    return CFRetain(value);
}

static void release_cb(CFAllocatorRef allocator, const void *value) {
    (void)allocator;
    CFRelease(value);
}

const CFArrayCallBacks kCFTypeArrayCallBacks = {
    0, retain_cb, release_cb, NULL, equal_cb
};

const CFDictionaryKeyCallBacks kCFTypeDictionaryKeyCallBacks = {
    0, retain_cb, release_cb, NULL, equal_cb, hash_cb
};

const CFDictionaryValueCallBacks kCFTypeDictionaryValueCallBacks = {
    0, retain_cb, release_cb, NULL, equal_cb
};

Boolean CFEqual(CFTypeRef cf1, CFTypeRef cf2) {
    if (cf1 == cf2) return 1;
    mb_cf_header_t *a = hdr_of(cf1);
    mb_cf_header_t *b = hdr_of(cf2);
    if (!a || !b || a->kind != b->kind) return 0;
    switch (a->kind) {
        case MB_CF_KIND_STRING: {
            struct __CFString *s1 = (struct __CFString *)(void *)cf1;
            struct __CFString *s2 = (struct __CFString *)(void *)cf2;
            return s1->utf8_len == s2->utf8_len &&
                   memcmp(s1->utf8, s2->utf8, s1->utf8_len) == 0;
        }
        case MB_CF_KIND_DATA: {
            struct __CFData *d1 = (struct __CFData *)(void *)cf1;
            struct __CFData *d2 = (struct __CFData *)(void *)cf2;
            if (d1->len != d2->len) return 0;
            return d1->len == 0 || memcmp(d1->bytes, d2->bytes, d1->len) == 0;
        }
        case MB_CF_KIND_NUMBER: {
            struct __CFNumber *n1 = (struct __CFNumber *)(void *)cf1;
            struct __CFNumber *n2 = (struct __CFNumber *)(void *)cf2;
            if (n1->is_float || n2->is_float)
                return (n1->is_float ? n1->d : (double)n1->i) ==
                       (n2->is_float ? n2->d : (double)n2->i);
            return n1->i == n2->i;
        }
        case MB_CF_KIND_BOOLEAN:
            return ((struct __CFBoolean *)(void *)cf1)->value ==
                   ((struct __CFBoolean *)(void *)cf2)->value;
        case MB_CF_KIND_DATE:
            return ((struct __CFDate *)(void *)cf1)->at ==
                   ((struct __CFDate *)(void *)cf2)->at;
        case MB_CF_KIND_URL: {
            struct __CFURL *u1 = (struct __CFURL *)(void *)cf1;
            struct __CFURL *u2 = (struct __CFURL *)(void *)cf2;
            return u1->path_len == u2->path_len &&
                   memcmp(u1->path, u2->path, u1->path_len) == 0;
        }
        case MB_CF_KIND_ARRAY: {
            struct __CFArray *a1 = (struct __CFArray *)(void *)cf1;
            struct __CFArray *a2 = (struct __CFArray *)(void *)cf2;
            if (a1->count != a2->count) return 0;
            for (CFIndex i = 0; i < a1->count; i++) {
                const void *x = a1->values[i], *y = a2->values[i];
                if (a1->has_callbacks) {
                    if (a1->callbacks.equal) {
                        if (!a1->callbacks.equal(x, y)) return 0;
                    } else if (x != y) return 0;
                } else if (x != y) {
                    return 0;
                }
            }
            return 1;
        }
        case MB_CF_KIND_DICTIONARY: {
            struct __CFDictionary *d1 = (struct __CFDictionary *)(void *)cf1;
            struct __CFDictionary *d2 = (struct __CFDictionary *)(void *)cf2;
            if (d1->count != d2->count) return 0;
            for (CFIndex i = 0; i < d1->count; i++) {
                const void *v2 = NULL;
                if (!CFDictionaryGetValueIfPresent((CFDictionaryRef)cf2,
                                                   d1->keys[i], &v2))
                    return 0;
                if (d1->has_value_callbacks && d1->value_callbacks.equal) {
                    if (!d1->value_callbacks.equal(d1->values[i], v2)) return 0;
                } else if (d1->values[i] != v2) {
                    return 0;
                }
            }
            return 1;
        }
        default:
            return 0;
    }
}

/* ---------------------------------------------------------------- UTF-8 helpers */

/* Validate UTF-8 and count UTF-16 code units. Returns 0 on malformed input. */
static int utf8_check(const uint8_t *s, size_t n, size_t *utf16_units) {
    size_t i = 0, units = 0;
    while (i < n) {
        uint8_t c = s[i];
        uint32_t cp;
        size_t need;
        if (c < 0x80) {
            cp = c; need = 0;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F; need = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F; need = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07; need = 3;
        } else {
            return 0;
        }
        if (need == 0) {
            i++;
        } else {
            if (i + need >= n) return 0;
            for (size_t k = 1; k <= need; k++) {
                uint8_t cc = s[i + k];
                if ((cc & 0xC0) != 0x80) return 0;
                cp = (cp << 6) | (uint32_t)(cc & 0x3F);
            }
            i += need + 1;
        }
        if (need == 1 && cp < 0x80) return 0;
        if (need == 2 && cp < 0x800) return 0;
        if (need == 3 && cp < 0x10000) return 0;
        if (cp > 0x10FFFF) return 0;
        if (cp >= 0xD800 && cp <= 0xDFFF) return 0;
        units += (cp > 0xFFFF) ? 2 : 1;
    }
    if (utf16_units) *utf16_units = units;
    return 1;
}

static size_t utf8_to_utf16be(const char *s, size_t n, uint8_t *out, size_t cap) {
    size_t i = 0, o = 0;
    while (i < n) {
        uint8_t c = (uint8_t)s[i];
        uint32_t cp;
        size_t need;
        if (c < 0x80) { cp = c; need = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; need = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; need = 2; }
        else { cp = c & 0x07; need = 3; }
        for (size_t k = 1; k <= need; k++)
            cp = (cp << 6) | (uint32_t)((uint8_t)s[i + k] & 0x3F);
        i += need + 1;
        if (cp > 0xFFFF) {
            uint32_t v = cp - 0x10000;
            uint16_t hi = (uint16_t)(0xD800 | (v >> 10));
            uint16_t lo = (uint16_t)(0xDC00 | (v & 0x3FF));
            if (cap >= 4) {
                out[o] = (uint8_t)(hi >> 8); out[o + 1] = (uint8_t)hi;
                out[o + 2] = (uint8_t)(lo >> 8); out[o + 3] = (uint8_t)lo;
            }
            o += 4;
        } else {
            uint16_t u = (uint16_t)cp;
            if (cap >= 2) {
                out[o] = (uint8_t)(u >> 8);
                out[o + 1] = (uint8_t)u;
            }
            o += 2;
        }
    }
    return o;
}

static char *utf16be_to_utf8(const uint8_t *bytes, size_t units, size_t *out_len) {
    size_t i = 0;
    size_t cap = units * 3 + 1;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    size_t o = 0;
    while (i < units) {
        uint16_t u = (uint16_t)(((uint16_t)bytes[i * 2] << 8) | bytes[i * 2 + 1]);
        i++;
        uint32_t cp;
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i >= units) { free(out); return NULL; }
            uint16_t v = (uint16_t)(((uint16_t)bytes[i * 2] << 8) | bytes[i * 2 + 1]);
            if (v < 0xDC00 || v > 0xDFFF) { free(out); return NULL; }
            i++;
            cp = 0x10000 + (((uint32_t)(u - 0xD800) << 10) | (uint32_t)(v - 0xDC00));
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            free(out);
            return NULL;
        } else {
            cp = u;
        }
        if (cp < 0x80) {
            out[o++] = (char)cp;
        } else if (cp < 0x800) {
            out[o++] = (char)(0xC0 | (cp >> 6));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out[o++] = (char)(0xE0 | (cp >> 12));
            out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        } else {
            out[o++] = (char)(0xF0 | (cp >> 18));
            out[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
            out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (cp & 0x3F));
        }
    }
    out[o] = '\0';
    if (out_len) *out_len = o;
    return out;
}

/* ---------------------------------------------------------------- CFString */

static CFStringRef string_take_utf8(char *utf8, size_t len, size_t units) {
    if (!utf8) return NULL;
    struct __CFString *s = (struct __CFString *)cf_alloc(MB_CF_KIND_STRING, sizeof(*s));
    if (!s) { free(utf8); return NULL; }
    s->utf8 = utf8;
    s->utf8_len = len;
    s->utf16_len = units;
    return s;
}

static CFStringRef string_from_utf8_copy(const char *s, size_t len) {
    size_t units = 0;
    if (!utf8_check((const uint8_t *)s, len, &units)) {
        mb_cf_set_error("invalid UTF-8");
        return NULL;
    }
    char *p = (char *)malloc(len + 1);
    if (!p) { mb_cf_set_error("out of memory"); return NULL; }
    memcpy(p, s, len);
    p[len] = '\0';
    return string_take_utf8(p, len, units);
}

CFStringRef CFStringCreateWithBytes(CFAllocatorRef allocator, const UInt8 *bytes,
                                    CFIndex numBytes, CFStringEncoding encoding,
                                    Boolean isExternalRepresentation) {
    (void)allocator;
    if (numBytes < 0) { mb_cf_set_error("negative byte length"); return NULL; }
    size_t len = (size_t)numBytes;
    if (!bytes && len) { mb_cf_set_error("NULL bytes with non-zero length"); return NULL; }
    if (encoding == kCFStringEncodingASCII) {
        for (size_t i = 0; i < len; i++)
            if (bytes[i] >= 0x80) {
                mb_cf_set_error("non-ASCII byte 0x%02x in ASCII string", bytes[i]);
                return NULL;
            }
        return string_from_utf8_copy((const char *)bytes, len);
    }
    if (encoding == kCFStringEncodingUTF8) {
        size_t off = 0;
        if (isExternalRepresentation && len >= 3 &&
            bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
            off = 3;
        return string_from_utf8_copy((const char *)bytes + off, len - off);
    }
    if (encoding == kCFStringEncodingMacRoman) {
        for (size_t i = 0; i < len; i++)
            if (bytes[i] >= 0x80) {
                mb_cf_set_error("MacRoman high bytes are not supported");
                return NULL;
            }
        return string_from_utf8_copy((const char *)bytes, len);
    }
    if (encoding == kCFStringEncodingUTF16BE || encoding == kCFStringEncodingUTF16LE ||
        encoding == kCFStringEncodingUTF16) {
        if (len & 1) { mb_cf_set_error("odd UTF-16 byte length"); return NULL; }
        size_t units = len / 2;
        size_t off = 0;
        int be = (encoding != kCFStringEncodingUTF16LE);
        if (isExternalRepresentation && units > 0) {
            uint16_t bom = (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
            if (bom == 0xFEFF) { off = 1; be = 1; }
            else if (bom == 0xFFFE) { off = 1; be = 0; }
        }
        size_t n = units - off;
        uint8_t *tmp = (uint8_t *)malloc(n * 2 + 1);
        if (!tmp) { mb_cf_set_error("out of memory"); return NULL; }
        for (size_t i = 0; i < n; i++) {
            uint16_t u;
            if (be) u = (uint16_t)(((uint16_t)bytes[(i + off) * 2] << 8) |
                                   bytes[(i + off) * 2 + 1]);
            else u = (uint16_t)(((uint16_t)bytes[(i + off) * 2 + 1] << 8) |
                                bytes[(i + off) * 2]);
            tmp[i * 2] = (uint8_t)(u >> 8);
            tmp[i * 2 + 1] = (uint8_t)u;
        }
        size_t out_len = 0;
        char *utf8 = utf16be_to_utf8(tmp, n, &out_len);
        free(tmp);
        if (!utf8) { mb_cf_set_error("malformed UTF-16 string"); return NULL; }
        return string_take_utf8(utf8, out_len, n);
    }
    mb_cf_set_error("unsupported CFStringEncoding 0x%lx", (unsigned long)encoding);
    return NULL;
}

CFStringRef CFStringCreateWithCString(CFAllocatorRef allocator, const char *cStr,
                                      CFStringEncoding encoding) {
    if (!cStr) { mb_cf_set_error("NULL C string"); return NULL; }
    if (encoding == kCFStringEncodingASCII || encoding == kCFStringEncodingUTF8 ||
        encoding == kCFStringEncodingMacRoman)
        return CFStringCreateWithBytes(allocator, (const UInt8 *)cStr,
                                       (CFIndex)strlen(cStr), encoding, 0);
    if (encoding == kCFStringEncodingUTF16BE || encoding == kCFStringEncodingUTF16LE ||
        encoding == kCFStringEncodingUTF16) {
        int be = (encoding != kCFStringEncodingUTF16LE);
        size_t units = 0;
        for (;;) {
            uint16_t u;
            if (be) u = (uint16_t)(((uint16_t)(uint8_t)cStr[units * 2] << 8) |
                                   (uint8_t)cStr[units * 2 + 1]);
            else u = (uint16_t)(((uint16_t)(uint8_t)cStr[units * 2 + 1] << 8) |
                                (uint8_t)cStr[units * 2]);
            if (u == 0) break;
            units++;
            if (units > 0x100000) { mb_cf_set_error("unterminated UTF-16 C string"); return NULL; }
        }
        return CFStringCreateWithBytes(allocator, (const UInt8 *)cStr,
                                       (CFIndex)(units * 2), encoding, 0);
    }
    mb_cf_set_error("unsupported CFStringEncoding 0x%lx", (unsigned long)encoding);
    return NULL;
}

CFStringRef CFStringCreateCopy(CFAllocatorRef allocator, CFStringRef theString) {
    (void)allocator;
    struct __CFString *s = (struct __CFString *)(uintptr_t)theString;
    if (!s || CFGetTypeID(theString) != CFStringGetTypeID()) {
        mb_cf_set_error("CFStringCreateCopy: not a CFString");
        return NULL;
    }
    return string_from_utf8_copy(s->utf8, s->utf8_len);
}

CFIndex CFStringGetLength(CFStringRef theString) {
    struct __CFString *s = (struct __CFString *)(uintptr_t)theString;
    if (!s || CFGetTypeID(theString) != CFStringGetTypeID()) return 0;
    return (CFIndex)s->utf16_len;
}

Boolean CFStringGetCString(CFStringRef theString, char *buffer,
                           CFIndex bufferSize, CFStringEncoding encoding) {
    struct __CFString *s = (struct __CFString *)(uintptr_t)theString;
    if (!s || CFGetTypeID(theString) != CFStringGetTypeID()) return 0;
    if (!buffer || bufferSize <= 0) return 0;
    if (encoding == kCFStringEncodingUTF8 || encoding == kCFStringEncodingASCII ||
        encoding == kCFStringEncodingMacRoman) {
        if (encoding != kCFStringEncodingUTF8) {
            for (size_t i = 0; i < s->utf8_len; i++)
                if ((unsigned char)s->utf8[i] >= 0x80) return 0;
        }
        if ((size_t)bufferSize < s->utf8_len + 1) return 0;
        memcpy(buffer, s->utf8, s->utf8_len);
        buffer[s->utf8_len] = '\0';
        return 1;
    }
    if (encoding == kCFStringEncodingUTF16BE || encoding == kCFStringEncodingUTF16LE ||
        encoding == kCFStringEncodingUTF16) {
        size_t need = (s->utf16_len + 1) * 2;
        if ((size_t)bufferSize < need) return 0;
        uint8_t *tmp = (uint8_t *)malloc(s->utf16_len * 2 + 1);
        if (!tmp) return 0;
        size_t n = utf8_to_utf16be(s->utf8, s->utf8_len, tmp, s->utf16_len * 2);
        int be = (encoding != kCFStringEncodingUTF16LE);
        for (size_t i = 0; i < n; i += 2) {
            uint8_t hi = tmp[i], lo = tmp[i + 1];
            buffer[i] = (char)(be ? hi : lo);
            buffer[i + 1] = (char)(be ? lo : hi);
        }
        buffer[n] = '\0';
        buffer[n + 1] = '\0';
        free(tmp);
        return n == s->utf16_len * 2;
    }
    return 0;
}

const char *CFStringGetCStringPtr(CFStringRef theString, CFStringEncoding encoding) {
    struct __CFString *s = (struct __CFString *)(uintptr_t)theString;
    if (!s || CFGetTypeID(theString) != CFStringGetTypeID()) return NULL;
    if (encoding == kCFStringEncodingUTF8) return s->utf8;
    if (encoding == kCFStringEncodingASCII || encoding == kCFStringEncodingMacRoman) {
        for (size_t i = 0; i < s->utf8_len; i++)
            if ((unsigned char)s->utf8[i] >= 0x80) return NULL;
        return s->utf8;
    }
    return NULL;
}

CFComparisonResult CFStringCompare(CFStringRef string1, CFStringRef string2,
                                   CFOptionFlags compareOptions) {
    struct __CFString *a = (struct __CFString *)(uintptr_t)string1;
    struct __CFString *b = (struct __CFString *)(uintptr_t)string2;
    if (!a || !b || CFGetTypeID(string1) != CFStringGetTypeID() ||
        CFGetTypeID(string2) != CFStringGetTypeID())
        return kCFCompareEqualTo;
    size_t n = a->utf8_len < b->utf8_len ? a->utf8_len : b->utf8_len;
    int ci = (compareOptions & kCFCompareCaseInsensitive) != 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char x = (unsigned char)a->utf8[i];
        unsigned char y = (unsigned char)b->utf8[i];
        if (ci) {
            if (x >= 'A' && x <= 'Z') x = (unsigned char)(x - 'A' + 'a');
            if (y >= 'A' && y <= 'Z') y = (unsigned char)(y - 'A' + 'a');
        }
        if (x != y) return x < y ? kCFCompareLessThan : kCFCompareGreaterThan;
    }
    if (a->utf8_len == b->utf8_len) return kCFCompareEqualTo;
    return a->utf8_len < b->utf8_len ? kCFCompareLessThan : kCFCompareGreaterThan;
}

CFStringRef CFStringCreateWithFormat(CFAllocatorRef allocator, CFStringRef format, ...) {
    struct __CFString *f = (struct __CFString *)(uintptr_t)format;
    if (!f || CFGetTypeID(format) != CFStringGetTypeID()) {
        mb_cf_set_error("CFStringCreateWithFormat: format is not a CFString");
        return NULL;
    }
    va_list ap, ap2;
    va_start(ap, format);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, f->utf8, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); mb_cf_set_error("format failure"); return NULL; }
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { va_end(ap2); mb_cf_set_error("out of memory"); return NULL; }
    vsnprintf(buf, (size_t)n + 1, f->utf8, ap2);
    va_end(ap2);
    CFStringRef s = CFStringCreateWithCString(allocator, buf, kCFStringEncodingUTF8);
    free(buf);
    return s;
}

CFTypeID CFStringGetTypeID(void) { return MB_CF_KIND_STRING; }

const char *mb_cf_string_utf8(CFStringRef s, size_t *len_out) {
    struct __CFString *str = (struct __CFString *)(uintptr_t)s;
    if (!str || CFGetTypeID(s) != CFStringGetTypeID()) return NULL;
    if (len_out) *len_out = str->utf8_len;
    return str->utf8;
}

/* ---------------------------------------------------------------- CFData */

CFDataRef CFDataCreate(CFAllocatorRef allocator, const UInt8 *bytes, CFIndex length) {
    (void)allocator;
    if (length < 0) { mb_cf_set_error("CFDataCreate: negative length"); return NULL; }
    if (length > 0 && !bytes) { mb_cf_set_error("CFDataCreate: NULL bytes"); return NULL; }
    struct __CFData *d = (struct __CFData *)cf_alloc(MB_CF_KIND_DATA, sizeof(*d));
    if (!d) { mb_cf_set_error("out of memory"); return NULL; }
    d->len = (size_t)length;
    if (d->len) {
        d->bytes = (uint8_t *)malloc(d->len);
        if (!d->bytes) { free(d); mb_cf_set_error("out of memory"); return NULL; }
        memcpy(d->bytes, bytes, d->len);
    }
    return d;
}

CFDataRef CFDataCreateCopy(CFAllocatorRef allocator, CFDataRef theData) {
    struct __CFData *d = (struct __CFData *)(uintptr_t)theData;
    if (!d || CFGetTypeID(theData) != CFDataGetTypeID()) {
        mb_cf_set_error("CFDataCreateCopy: not a CFData");
        return NULL;
    }
    return CFDataCreate(allocator, d->bytes, (CFIndex)d->len);
}

CFIndex CFDataGetLength(CFDataRef theData) {
    struct __CFData *d = (struct __CFData *)(uintptr_t)theData;
    if (!d || CFGetTypeID(theData) != CFDataGetTypeID()) return 0;
    return (CFIndex)d->len;
}

const UInt8 *CFDataGetBytePtr(CFDataRef theData) {
    struct __CFData *d = (struct __CFData *)(uintptr_t)theData;
    if (!d || CFGetTypeID(theData) != CFDataGetTypeID()) return NULL;
    return d->bytes;
}

CFTypeID CFDataGetTypeID(void) { return MB_CF_KIND_DATA; }

/* ---------------------------------------------------------------- CFURL */

static CFURLRef url_from_path(const char *path, size_t len, int is_dir) {
    if (!path) { mb_cf_set_error("NULL URL path"); return NULL; }
    for (size_t i = 0; i < len; i++)
        if (path[i] == '\0') { mb_cf_set_error("embedded NUL in URL path"); return NULL; }
    struct __CFURL *u = (struct __CFURL *)cf_alloc(MB_CF_KIND_URL, sizeof(*u));
    if (!u) { mb_cf_set_error("out of memory"); return NULL; }
    u->path = (char *)malloc(len + 1);
    if (!u->path) { free(u); mb_cf_set_error("out of memory"); return NULL; }
    memcpy(u->path, path, len);
    u->path[len] = '\0';
    u->path_len = len;
    u->is_dir = is_dir ? 1 : 0;
    return u;
}

CFURLRef CFURLCreateFromFileSystemRepresentation(CFAllocatorRef allocator,
                                                  const UInt8 *path,
                                                  CFIndex pathLength,
                                                  Boolean isDirectory) {
    (void)allocator;
    if (!path || pathLength < 0) { mb_cf_set_error("invalid URL path"); return NULL; }
    size_t len = (size_t)pathLength;
    while (len > 0 && path[len - 1] == 0) len--;
    return url_from_path((const char *)path, len, isDirectory ? 1 : 0);
}

Boolean CFURLGetFileSystemRepresentation(CFURLRef url, Boolean resolveAgainstBase,
                                         UInt8 *buffer, CFIndex maxBufLen) {
    (void)resolveAgainstBase;
    struct __CFURL *u = (struct __CFURL *)(uintptr_t)url;
    if (!u || CFGetTypeID(url) != CFURLGetTypeID()) return 0;
    if (!buffer || maxBufLen <= 0 || (size_t)maxBufLen < u->path_len + 1) return 0;
    memcpy(buffer, u->path, u->path_len);
    buffer[u->path_len] = 0;
    return 1;
}

CFURLRef CFURLCreateWithFileSystemPath(CFAllocatorRef allocator, CFStringRef filePath,
                                        CFURLPathStyle pathStyle, Boolean isDirectory) {
    (void)pathStyle;
    size_t len = 0;
    const char *p = mb_cf_string_utf8(filePath, &len);
    if (!p) { mb_cf_set_error("CFURLCreateWithFileSystemPath: not a CFString"); return NULL; }
    return url_from_path(p, len, isDirectory ? 1 : 0);
}

CFStringRef CFURLCopyFileSystemPath(CFURLRef url, CFURLPathStyle pathStyle) {
    (void)pathStyle;
    struct __CFURL *u = (struct __CFURL *)(uintptr_t)url;
    if (!u || CFGetTypeID(url) != CFURLGetTypeID()) {
        mb_cf_set_error("CFURLCopyFileSystemPath: not a CFURL");
        return NULL;
    }
    return CFStringCreateWithCString(NULL, u->path, kCFStringEncodingUTF8);
}

CFStringRef CFURLCopyPath(CFURLRef url) {
    return CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
}

CFTypeID CFURLGetTypeID(void) { return MB_CF_KIND_URL; }

/* ---------------------------------------------------------------- CFNumber */

CFNumberRef CFNumberCreate(CFAllocatorRef allocator, CFNumberType theType,
                           const void *valuePtr) {
    (void)allocator;
    if (!valuePtr) { mb_cf_set_error("CFNumberCreate: NULL value"); return NULL; }
    struct __CFNumber *n = (struct __CFNumber *)cf_alloc(MB_CF_KIND_NUMBER, sizeof(*n));
    if (!n) { mb_cf_set_error("out of memory"); return NULL; }
    switch (theType) {
        case kCFNumberSInt8Type: n->i = *(const int8_t *)valuePtr; break;
        case kCFNumberSInt16Type: n->i = *(const int16_t *)valuePtr; break;
        case kCFNumberSInt32Type: n->i = *(const int32_t *)valuePtr; break;
        case kCFNumberSInt64Type: n->i = *(const int64_t *)valuePtr; break;
        case kCFNumberCharType: n->i = *(const char *)valuePtr; break;
        case kCFNumberShortType: n->i = *(const short *)valuePtr; break;
        case kCFNumberIntType: n->i = *(const int *)valuePtr; break;
        case kCFNumberLongType: n->i = *(const long *)valuePtr; break;
        case kCFNumberLongLongType: n->i = *(const long long *)valuePtr; break;
        case kCFNumberCFIndexType: n->i = (int64_t)*(const CFIndex *)valuePtr; break;
        case kCFNumberNSIntegerType: n->i = (int64_t)*(const long *)valuePtr; break;
        case kCFNumberFloat32Type: n->is_float = 1; n->d = (double)*(const float *)valuePtr; break;
        case kCFNumberFloat64Type: n->is_float = 1; n->d = *(const double *)valuePtr; break;
        case kCFNumberFloatType: n->is_float = 1; n->d = (double)*(const float *)valuePtr; break;
        case kCFNumberDoubleType: n->is_float = 1; n->d = *(const double *)valuePtr; break;
        case kCFNumberCGFloatType: n->is_float = 1; n->d = *(const double *)valuePtr; break;
        default:
            free(n);
            mb_cf_set_error("CFNumberCreate: unsupported type %ld", (long)theType);
            return NULL;
    }
    return n;
}

Boolean CFNumberGetValue(CFNumberRef number, CFNumberType theType, void *valuePtr) {
    struct __CFNumber *n = (struct __CFNumber *)(uintptr_t)number;
    if (!n || CFGetTypeID(number) != CFNumberGetTypeID() || !valuePtr) return 0;
    double dv = n->is_float ? n->d : (double)n->i;
    int64_t iv = n->is_float ? (int64_t)n->d : n->i;
    switch (theType) {
        case kCFNumberSInt8Type: *(int8_t *)valuePtr = (int8_t)iv; break;
        case kCFNumberSInt16Type: *(int16_t *)valuePtr = (int16_t)iv; break;
        case kCFNumberSInt32Type: *(int32_t *)valuePtr = (int32_t)iv; break;
        case kCFNumberSInt64Type: *(int64_t *)valuePtr = iv; break;
        case kCFNumberCharType: *(char *)valuePtr = (char)iv; break;
        case kCFNumberShortType: *(short *)valuePtr = (short)iv; break;
        case kCFNumberIntType: *(int *)valuePtr = (int)iv; break;
        case kCFNumberLongType: *(long *)valuePtr = (long)iv; break;
        case kCFNumberLongLongType: *(long long *)valuePtr = (long long)iv; break;
        case kCFNumberCFIndexType: *(CFIndex *)valuePtr = (CFIndex)iv; break;
        case kCFNumberNSIntegerType: *(long *)valuePtr = (long)iv; break;
        case kCFNumberFloat32Type: *(float *)valuePtr = (float)dv; break;
        case kCFNumberFloat64Type: *(double *)valuePtr = dv; break;
        case kCFNumberFloatType: *(float *)valuePtr = (float)dv; break;
        case kCFNumberDoubleType: *(double *)valuePtr = dv; break;
        case kCFNumberCGFloatType: *(double *)valuePtr = dv; break;
        default: return 0;
    }
    return 1;
}

CFNumberType CFNumberGetType(CFNumberRef number) {
    struct __CFNumber *n = (struct __CFNumber *)(uintptr_t)number;
    if (!n || CFGetTypeID(number) != CFNumberGetTypeID()) return kCFNumberSInt64Type;
    return n->is_float ? kCFNumberFloat64Type : kCFNumberSInt64Type;
}

CFTypeID CFNumberGetTypeID(void) { return MB_CF_KIND_NUMBER; }

/* ---------------------------------------------------------------- CFBoolean */

static struct __CFBoolean g_true = {
    { MB_CF_MAGIC, MB_CF_KIND_BOOLEAN, 0x40000000U, MB_CF_FLAG_IMMORTAL }, 1
};
static struct __CFBoolean g_false = {
    { MB_CF_MAGIC, MB_CF_KIND_BOOLEAN, 0x40000000U, MB_CF_FLAG_IMMORTAL }, 0
};

const CFBooleanRef kCFBooleanTrue = &g_true;
const CFBooleanRef kCFBooleanFalse = &g_false;

Boolean CFBooleanGetValue(CFBooleanRef boolean) {
    struct __CFBoolean *b = (struct __CFBoolean *)(uintptr_t)boolean;
    if (!b || CFGetTypeID(boolean) != CFBooleanGetTypeID()) return 0;
    return b->value ? 1 : 0;
}

CFTypeID CFBooleanGetTypeID(void) { return MB_CF_KIND_BOOLEAN; }

/* ---------------------------------------------------------------- CFDate */

CFDateRef CFDateCreate(CFAllocatorRef allocator, CFAbsoluteTime at) {
    (void)allocator;
    struct __CFDate *d = (struct __CFDate *)cf_alloc(MB_CF_KIND_DATE, sizeof(*d));
    if (!d) { mb_cf_set_error("out of memory"); return NULL; }
    d->at = at;
    return d;
}

CFAbsoluteTime CFDateGetAbsoluteTime(CFDateRef theDate) {
    struct __CFDate *d = (struct __CFDate *)(uintptr_t)theDate;
    if (!d || CFGetTypeID(theDate) != CFDateGetTypeID()) return 0.0;
    return d->at;
}

CFTypeID CFDateGetTypeID(void) { return MB_CF_KIND_DATE; }

/* ---------------------------------------------------------------- shim dispatch */

typedef struct {
    const char *name;
    void *ptr;
    int is_data;
} cf_shim_entry_t;

/* ld64.lld -undefined dynamic_lookup emits dyld_stub_binder for lazy stubs.
 * mb_link_image pre-binds the lazy bind stream, so the stub helper should not
 * be called; this documented fallback satisfies the import and fails loudly
 * if it is. */
static void mb_dyld_stub_binder(void) {
    mb_cf_set_error("dyld_stub_binder called unexpectedly");
    fprintf(stderr, "mb-loader: dyld_stub_binder called unexpectedly\n");
    abort();
}

#define CF_F(n) { "_" #n, (void *)(uintptr_t)&n, 0 }
#define CF_D(n) { "_" #n, (void *)(uintptr_t)&n, 1 }

static const cf_shim_entry_t g_cf_shims[] = {
    { "_dyld_stub_binder", (void *)(uintptr_t)&mb_dyld_stub_binder, 0 },
    { "dyld_stub_binder", (void *)(uintptr_t)&mb_dyld_stub_binder, 0 },
    CF_F(CFGetTypeID), CF_F(CFRetain), CF_F(CFRelease), CF_F(CFEqual), CF_F(CFHash),

    CF_F(CFStringCreateWithCString), CF_F(CFStringCreateWithBytes),
    CF_F(CFStringCreateCopy), CF_F(CFStringGetLength), CF_F(CFStringGetCString),
    CF_F(CFStringGetCStringPtr), CF_F(CFStringCompare),
    CF_F(CFStringCreateWithFormat), CF_F(CFStringGetTypeID),

    CF_F(CFArrayCreate), CF_F(CFArrayCreateCopy), CF_F(CFArrayGetCount),
    CF_F(CFArrayGetValueAtIndex), CF_F(CFArrayGetTypeID), CF_D(kCFTypeArrayCallBacks),

    CF_F(CFDictionaryCreate), CF_F(CFDictionaryCreateCopy), CF_F(CFDictionaryGetCount),
    CF_F(CFDictionaryGetValue), CF_F(CFDictionaryGetValueIfPresent),
    CF_F(CFDictionaryContainsKey), CF_F(CFDictionaryGetTypeID),
    CF_D(kCFTypeDictionaryKeyCallBacks), CF_D(kCFTypeDictionaryValueCallBacks),

    CF_F(CFNumberCreate), CF_F(CFNumberGetValue), CF_F(CFNumberGetType),
    CF_F(CFNumberGetTypeID), CF_F(CFBooleanGetValue), CF_F(CFBooleanGetTypeID),
    CF_D(kCFBooleanTrue), CF_D(kCFBooleanFalse), CF_F(CFDateCreate),
    CF_F(CFDateGetAbsoluteTime), CF_F(CFDateGetTypeID),

    CF_F(CFDataCreate), CF_F(CFDataCreateCopy), CF_F(CFDataGetLength),
    CF_F(CFDataGetBytePtr), CF_F(CFDataGetTypeID),
    CF_F(CFURLCreateFromFileSystemRepresentation), CF_F(CFURLGetFileSystemRepresentation),
    CF_F(CFURLCreateWithFileSystemPath), CF_F(CFURLCopyFileSystemPath),
    CF_F(CFURLCopyPath), CF_F(CFURLGetTypeID),

    CF_F(CFBinaryPListCreate), CF_F(CFPropertyListCreateWithData),
    CF_F(CFBundleCreate), CF_F(CFBundleGetMainBundle),
    CF_F(CFBundleGetExecutableName), CF_F(CFBundleGetValueForInfoDictionaryKey),
    CF_F(CFBundleGetIdentifier), CF_F(CFBundleGetTypeID), CF_F(mb_cf_bundle_set_main),

    CF_F(CFRunLoopGetCurrent), CF_F(CFRunLoopGetMain), CF_F(CFRunLoopRun),
    CF_F(CFRunLoopRunInMode), CF_F(CFRunLoopStop), CF_F(CFRunLoopWakeUp),
    CF_F(CFRunLoopIsWaiting), CF_F(CFRunLoopSourceCreate), CF_F(CFRunLoopAddSource),
    CF_F(CFRunLoopRemoveSource), CF_F(CFRunLoopSourceSignal),
    CF_F(CFRunLoopSourceInvalidate), CF_F(CFRunLoopSourceIsValid),
    CF_F(CFRunLoopTimerCreate), CF_F(CFRunLoopAddTimer),
    CF_F(CFRunLoopRemoveTimer), CF_F(CFRunLoopTimerInvalidate),
    CF_F(CFRunLoopTimerIsValid), CF_F(CFAbsoluteTimeGetCurrent),
    CF_D(kCFRunLoopDefaultMode), CF_D(kCFRunLoopCommonModes),
    CF_F(mb_cf_runloop_add_fd), CF_F(mb_cf_runloop_remove_fd),
    CF_F(mb_cf_runloop_test_source_arm),
    CF_F(mb_cf_runloop_test_source_fires),
    CF_F(mb_cf_last_error)
};

void *mb_cf_shim_lookup(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(g_cf_shims) / sizeof(g_cf_shims[0]); i++)
        if (strcmp(g_cf_shims[i].name, name) == 0) return g_cf_shims[i].ptr;
    return NULL;
}

static uint64_t cf_generic_call(void *fn, const uint64_t a[6]) {
    typedef uint64_t (*generic_fn)(uint64_t, uint64_t, uint64_t,
                                   uint64_t, uint64_t, uint64_t);
    generic_fn f;
    memcpy(&f, &fn, sizeof(f));
    return f(a[0], a[1], a[2], a[3], a[4], a[5]);
}

int mb_cf_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (!fn || !args || !ret) return 0;
    for (size_t i = 0; i < sizeof(g_cf_shims) / sizeof(g_cf_shims[0]); i++) {
        if (g_cf_shims[i].is_data || g_cf_shims[i].ptr != fn) continue;
        if (fn == (void *)(uintptr_t)&CFStringCreateWithFormat) {
            typedef CFStringRef (*fmt_fn)(CFAllocatorRef, CFStringRef, ...);
            fmt_fn f;
            memcpy(&f, &fn, sizeof(f));
            *ret = (uint64_t)(uintptr_t)f((CFAllocatorRef)(uintptr_t)args[0],
                                          (CFStringRef)(uintptr_t)args[1],
                                          args[2], args[3], args[4], args[5]);
            return 1;
        }
        *ret = cf_generic_call(fn, args);
        return 1;
    }
    return 0;
}
