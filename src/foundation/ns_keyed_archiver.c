/*
 * ns_keyed_archiver.c — bplist00 reader/writer, keyed archive encoder,
 * NSKeyedArchiver class, guest re-entry trampoline and the bplist00
 * Foundation parser shared with ns_plist.c (agent H, Wave 3).
 *
 * Format: Apple keyed archive bplist00 ($version 100000, $archiver
 * "NSKeyedArchiver", $top, $objects with "$null" at index 0, UIDs as
 * object references, $class/$classname/$classes class dicts).  The raw
 * bnode date value is NSDate epoch seconds; the bplist writer subtracts
 * 978307200 (CFAbsoluteTime) and the reader adds it back.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <math.h>
#include <sys/mman.h>

#include "../objc_internal.h"
#define MB_FOUNDATION_IO_IMPL
#include "../mb_foundation_io.h"
#define MB_KEYED_ARCHIVER_IMPL
#include "../mb_keyed_archiver.h"
#include "../arm64.h"
#include "../macho.h"
#include "../dyld.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

#define BPL_MAX_DEPTH 256
#define BPL_MAX_OBJECTS (1u << 20)
#define BPL_MAX_BYTES (64u * 1024u * 1024u)
#define BPL_MAX_STRING (16u * 1024u * 1024u)

/* ------------------------------------------------------- guest re-entry */

static void *g_link_ctx;

void mb_foundation_io_set_link_ctx(void *link_ctx) { g_link_ctx = link_ctx; }

/* Guest ARM64 trampoline: call x16 with x0..x5, store x0 into *x17
 * (the result slot) and return to MB_SHIM_RETURN_PC.  Same opcode
 * sequence as agent D's IMP-returns helper (derived from the ARM64
 * encoding, not linked to D). */
static const uint32_t g_guest_tramp[] = {
    0xA9BF7BFDu, /* stp x29, x30, [sp, #-16]! */
    0xD10043FFu, /* sub sp, sp, #16 */
    0xF90003F1u, /* str x17, [sp] */
    0x910003FDu, /* mov x29, sp */
    0xD63F0200u, /* blr x16 */
    0xF94003F1u, /* ldr x17, [sp] */
    0x910043FFu, /* add sp, sp, #16 */
    0xA8C17BFDu, /* ldp x29, x30, [sp], #16 */
    0xF9000220u, /* str x0, [x17] */
    0xF9000621u, /* str x1, [x17, #8] */
    0xFD000A20u, /* str d0, [x17, #16] */
    0xD65F03C0u  /* ret */
};

int mb_h_io_guest_call(uint64_t fn, uint64_t x0, uint64_t x1, uint64_t x2,
                       uint64_t x3, uint64_t *ret_out) {
    static uint64_t g_outer_lo, g_outer_hi;
    if (ret_out) *ret_out = 0;
    if (!fn || !g_link_ctx) return 0;
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)g_link_ctx;
    if (!ctx->img) return 0;
    if (!g_outer_lo) {
        mb_stack_bounds(&g_outer_lo, &g_outer_hi);
        (void)mb_objc_fp_snapshot();
    }
    uint8_t *ret_page = (uint8_t *)mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (ret_page == MAP_FAILED) return 0;
    uint8_t *stub_page = (uint8_t *)mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stub_page == MAP_FAILED) {
        munmap(ret_page, 4096);
        return 0;
    }
    memcpy(stub_page, g_guest_tramp, sizeof(g_guest_tramp));
    if (mprotect(stub_page, 4096, PROT_READ | PROT_EXEC) != 0) {
        munmap(stub_page, 4096);
        munmap(ret_page, 4096);
        return 0;
    }
    mb_image_t *src = ctx->img;
    int add_stack = g_outer_lo && g_outer_hi > g_outer_lo;
    if (add_stack) {
        int have_stk = 0;
        for (size_t i = 0; i < src->nsegs; i++) {
            if (src->segs[i].vmaddr == g_outer_lo &&
                src->segs[i].vmsize == g_outer_hi - g_outer_lo) {
                have_stk = 1;
                break;
            }
        }
        if (!have_stk) {
            size_t old_n = src->nsegs;
            mb_seg_map_t *ns = (mb_seg_map_t *)calloc(old_n + 1, sizeof(*ns));
            if (!ns) {
                munmap(stub_page, 4096);
                munmap(ret_page, 4096);
                return 0;
            }
            if (old_n && src->segs)
                memcpy(ns, src->segs, old_n * sizeof(*ns));
            mb_seg_map_t *os = &ns[old_n];
            memcpy(os->segname, "__MB_HIO_OSTK", 14);
            os->vmaddr = g_outer_lo;
            os->vmsize = g_outer_hi - g_outer_lo;
            os->maxprot = 3;
            os->initprot = 3;
            os->mapped = 1;
            free(src->segs);
            src->segs = ns;
            src->nsegs = old_n + 1;
        }
    }
    size_t base_n = src->nsegs;
    size_t extra = 2;
    mb_seg_map_t *segs = (mb_seg_map_t *)calloc(base_n + extra,
                                                sizeof(*segs));
    if (!segs) {
        munmap(stub_page, 4096);
        munmap(ret_page, 4096);
        return 0;
    }
    if (base_n && src->segs)
        memcpy(segs, src->segs, base_n * sizeof(*segs));
    mb_seg_map_t *rs = &segs[base_n];
    memcpy(rs->segname, "__MB_HIO_RET", 13);
    rs->vmaddr = (uint64_t)(uintptr_t)ret_page;
    rs->vmsize = 4096;
    rs->maxprot = 3;
    rs->initprot = 3;
    rs->mapped = 1;
    mb_seg_map_t *ss = &segs[base_n + 1];
    memcpy(ss->segname, "__MB_HIO_STUB", 14);
    ss->vmaddr = (uint64_t)(uintptr_t)stub_page;
    ss->vmsize = 4096;
    ss->maxprot = 7;
    ss->initprot = 5;
    ss->mapped = 1;
    mb_image_t fake = *src;
    fake.segs = segs;
    fake.nsegs = base_n + extra;
    fake.entry_kind = MB_ENTRY_UNIXTHREAD;
    fake.entry = (uint64_t)(uintptr_t)stub_page;
    memset(&fake.thread, 0, sizeof(fake.thread));
    fake.thread.x[0] = x0;
    fake.thread.x[1] = x1;
    fake.thread.x[2] = x2;
    fake.thread.x[3] = x3;
    fake.thread.x[16] = fn;
    fake.thread.x[17] = (uint64_t)(uintptr_t)ret_page;
    fake.thread.x[30] = MB_SHIM_RETURN_PC;
    fake.thread.sp = 0;
    fake.thread.pc = (uint64_t)(uintptr_t)stub_page;
    fake.thread.cpsr = 0;
    mb_link_ctx_t fctx = *ctx;
    fctx.img = &fake;
    int exit_code = 0;
    char err[256] = {0};
    int rc = mb_a64_run(&fctx, 0, NULL, NULL, 0, &exit_code, err, sizeof(err));
    if (rc == MB_OK) {
        volatile uint64_t *slot = (volatile uint64_t *)(uintptr_t)ret_page;
        if (ret_out) *ret_out = slot[0];
    }
    free(segs);
    munmap(stub_page, 4096);
    munmap(ret_page, 4096);
    return rc == MB_OK;
}

int mb_foundation_io_call_guest(uint64_t fn, uint64_t x0, uint64_t x1,
                                uint64_t x2, uint64_t x3,
                                uint64_t *ret_out) {
    return mb_h_io_guest_call(fn, x0, x1, x2, x3, ret_out);
}

/* --------------------------------------------------------- bnode helpers */

mb_h_io_bnode_t *mb_h_io_bnode_new(int kind) {
    mb_h_io_bnode_t *n = (mb_h_io_bnode_t *)calloc(1, sizeof(*n));
    if (n) n->kind = kind;
    return n;
}

void mb_h_io_bplist_tree_free(mb_h_io_bnode_t *n) {
    if (!n) return;
    if (n->kind == MB_BN_ARRAY || n->kind == MB_BN_SET) {
        for (size_t i = 0; i < n->count; i++) mb_h_io_bplist_tree_free(n->items[i]);
        free(n->items);
    } else if (n->kind == MB_BN_DICT) {
        for (size_t i = 0; i < n->nkeys; i++) mb_h_io_bplist_tree_free(n->keys[i]);
        for (size_t i = 0; i < n->nkeys; i++) mb_h_io_bplist_tree_free(n->vals[i]);
        free(n->keys);
        free(n->vals);
    }
    free(n->bytes);
    free(n);
}

static mb_h_io_bnode_t *bnode_string(const char *s, size_t len) {
    if (!s && len) return NULL;
    mb_h_io_bnode_t *n = mb_h_io_bnode_new(MB_BN_STRING);
    if (!n) return NULL;
    n->bytes = (uint8_t *)malloc(len + 1);
    if (!n->bytes) { free(n); return NULL; }
    if (len) memcpy(n->bytes, s, len);
    n->bytes[len] = 0;
    n->len = len;
    return n;
}

static mb_h_io_bnode_t *bnode_cstr(const char *s) {
    return bnode_string(s ? s : "", s ? strlen(s) : 0);
}

static mb_h_io_bnode_t *bnode_data(const uint8_t *b, size_t len) {
    mb_h_io_bnode_t *n = mb_h_io_bnode_new(MB_BN_DATA);
    if (!n) return NULL;
    n->bytes = (uint8_t *)malloc(len ? len : 1);
    if (!n->bytes) { free(n); return NULL; }
    if (len && b) memcpy(n->bytes, b, len);
    n->len = len;
    return n;
}

static mb_h_io_bnode_t *bnode_int(int64_t v) {
    mb_h_io_bnode_t *n = mb_h_io_bnode_new(MB_BN_INT);
    if (n) n->i = v;
    return n;
}

static mb_h_io_bnode_t *bnode_bool(int v) {
    mb_h_io_bnode_t *n = mb_h_io_bnode_new(MB_BN_BOOL);
    if (n) { n->i = v ? 1 : 0; n->is_bool = 1; }
    return n;
}

static mb_h_io_bnode_t *bnode_real(double v) {
    mb_h_io_bnode_t *n = mb_h_io_bnode_new(MB_BN_REAL);
    if (n) n->d = v;
    return n;
}

static mb_h_io_bnode_t *bnode_date(double v) {
    mb_h_io_bnode_t *n = mb_h_io_bnode_new(MB_BN_DATE);
    if (n) n->d = v;
    return n;
}

static mb_h_io_bnode_t *bnode_uid(uint64_t uid) {
    mb_h_io_bnode_t *n = mb_h_io_bnode_new(MB_BN_UID);
    if (n) n->uid = uid;
    return n;
}

static int bnode_append(mb_h_io_bnode_t *arr, mb_h_io_bnode_t *child) {
    if (!arr) return 0;
    mb_h_io_bnode_t **n = (mb_h_io_bnode_t **)realloc(
        arr->items, (arr->count + 1) * sizeof(*n));
    if (!n) return 0;
    arr->items = n;
    arr->items[arr->count++] = child;
    return 1;
}

void mb_h_io_bnode_dict_add(mb_h_io_bnode_t *dict, mb_h_io_bnode_t *key,
                            mb_h_io_bnode_t *val) {
    if (!dict || !key || !val) return;
    size_t n = dict->nkeys;
    mb_h_io_bnode_t **nk = (mb_h_io_bnode_t **)realloc(
        dict->keys, (n + 1) * sizeof(*nk));
    if (!nk) return;
    dict->keys = nk;
    mb_h_io_bnode_t **nv = (mb_h_io_bnode_t **)realloc(
        dict->vals, (n + 1) * sizeof(*nv));
    if (!nv) return;
    dict->vals = nv;
    dict->keys[n] = key;
    dict->vals[n] = val;
    dict->nkeys = n + 1;
}

mb_h_io_bnode_t *mb_h_io_bnode_dict_get(const mb_h_io_bnode_t *dict,
                                        const char *key) {
    if (!dict || dict->kind != MB_BN_DICT || !key) return NULL;
    size_t klen = strlen(key);
    for (size_t i = 0; i < dict->nkeys; i++) {
        const mb_h_io_bnode_t *k = dict->keys[i];
        if (!k || k->kind != MB_BN_STRING) continue;
        if (k->len == klen && memcmp(k->bytes, key, klen) == 0)
            return dict->vals[i];
    }
    return NULL;
}

/* ---------------------------------------------------- bplist00 reader */

typedef struct {
    const uint8_t *b;
    size_t len;
    size_t off_size, ref_size;
    uint64_t nobjects, top, offtab;
    void **errp;
    int failed;
    int depth;
    char err[256];
} bparse_t;

static void bp_fail(bparse_t *p, const char *fmt, ...) {
    if (p->failed) return;
    p->failed = 1;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(p->err, sizeof(p->err), fmt, ap);
    va_end(ap);
}

static uint64_t bp_be(const uint8_t *s, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) v = (v << 8) | s[i];
    return v;
}

static int bp_count(bparse_t *p, size_t *pos, uint64_t *out) {
    *out = 0;
    if (*pos >= p->offtab) { bp_fail(p, "truncated object marker"); return -1; }
    uint8_t m = p->b[*pos];
    uint64_t v = m & 0x0Fu;
    if (v == 0x0F) {
        if (*pos + 1 >= p->offtab) { bp_fail(p, "truncated count"); return -1; }
        uint8_t im = p->b[*pos + 1];
        if ((im >> 4) != 1 || (im & 0x0F) > 3) {
            bp_fail(p, "extended count is not a supported integer");
            return -1;
        }
        size_t n = (size_t)1 << (im & 0x0F);
        if (*pos + 2 + n > p->offtab) { bp_fail(p, "truncated count"); return -1; }
        uint64_t c = bp_be(p->b + *pos + 2, n);
        *pos += 2 + n;
        v = c;
    } else {
        (*pos)++;
    }
    if (v > BPL_MAX_OBJECTS) { bp_fail(p, "count too large"); return -1; }
    *out = v;
    return 0;
}

static mb_h_io_bnode_t *bp_object(bparse_t *p, size_t pos) {
    if (p->failed) return NULL;
    if (p->depth >= BPL_MAX_DEPTH) { bp_fail(p, "bplist nesting too deep"); return NULL; }
    if (pos >= p->offtab) { bp_fail(p, "object offset out of range"); return NULL; }
    size_t pos0 = pos;
    uint8_t m = p->b[pos];
    unsigned hi = m >> 4;
    unsigned lo = m & 0x0Fu;
    (void)lo;
    p->depth++;
    mb_h_io_bnode_t *out = NULL;
    switch (hi) {
        case 0x0:
            if (m == 0x00) out = mb_h_io_bnode_new(MB_BN_NULL);
            else if (m == 0x08) out = bnode_bool(0);
            else if (m == 0x09) out = bnode_bool(1);
            else bp_fail(p, "unsupported bplist singleton 0x%02x", m);
            break;
        case 0x1: {
            if (lo > 3) { bp_fail(p, "bplist integer width unsupported"); break; }
            size_t n = (size_t)1 << lo;
            pos++;
            if (pos + n > p->offtab) { bp_fail(p, "truncated integer"); break; }
            uint64_t u = bp_be(p->b + pos, n);
            int64_t v;
            if (n == 8) memcpy(&v, &u, sizeof(v));
            else v = (int64_t)u;
            out = bnode_int(v);
            break;
        }
        case 0x2: {
            if (lo != 2 && lo != 3) { bp_fail(p, "bplist real width unsupported"); break; }
            size_t n = lo == 2 ? 4 : 8;
            pos++;
            if (pos + n > p->offtab) { bp_fail(p, "truncated real"); break; }
            double d;
            if (n == 4) {
                uint32_t bits = (uint32_t)bp_be(p->b + pos, 4);
                float f;
                memcpy(&f, &bits, sizeof(f));
                d = (double)f;
            } else {
                uint64_t bits = bp_be(p->b + pos, 8);
                memcpy(&d, &bits, sizeof(d));
            }
            out = bnode_real(d);
            break;
        }
        case 0x3: {
            if (lo != 3) { bp_fail(p, "bplist date width unsupported"); break; }
            pos++;
            if (pos + 8 > p->offtab) { bp_fail(p, "truncated date"); break; }
            uint64_t bits = bp_be(p->b + pos, 8);
            double abs = 0.0;
            memcpy(&abs, &bits, sizeof(abs));
            out = bnode_date(abs + 978307200.0);
            break;
        }
        case 0x4: {
            size_t ppos = pos;
            uint64_t count = 0;
            if (bp_count(p, &ppos, &count) != 0) break;
            if (count > BPL_MAX_BYTES || ppos + count > p->offtab) {
                bp_fail(p, "truncated bplist data");
                break;
            }
            out = bnode_data(NULL, 0);
            if (out) {
                free(out->bytes);
                out->bytes = (uint8_t *)malloc(count ? (size_t)count : 1);
                if (!out->bytes) { mb_h_io_bplist_tree_free(out); out = NULL; break; }
                if (count) memcpy(out->bytes, p->b + ppos, (size_t)count);
                out->len = (size_t)count;
            }
            break;
        }
        case 0x5:
        case 0x6:
        case 0x7: {
            size_t ppos = pos;
            uint64_t count = 0;
            if (bp_count(p, &ppos, &count) != 0) break;
            if (hi == 0x5 || hi == 0x7) {
                if (count > BPL_MAX_STRING || ppos + count > p->offtab) {
                    bp_fail(p, "truncated bplist string");
                    break;
                }
                if (!mb_h_io_utf8_validate(p->b + ppos, (size_t)count)) {
                    bp_fail(p, "invalid UTF-8 in bplist string");
                    break;
                }
                out = bnode_string((const char *)(p->b + ppos), (size_t)count);
            } else {
                if (count > BPL_MAX_STRING / 2 || ppos + (size_t)count * 2 > p->offtab) {
                    bp_fail(p, "truncated bplist UTF-16 string");
                    break;
                }
                const uint8_t *u = p->b + ppos;
                size_t n = (size_t)count;
                uint8_t *utf8 = (uint8_t *)malloc(n * 3 + 1);
                if (!utf8) break;
                size_t o = 0;
                int bad = 0;
                for (size_t i = 0; i < n; i++) {
                    uint32_t cp = ((uint32_t)u[i * 2] << 8) | u[i * 2 + 1];
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (i + 1 >= n) { bad = 1; break; }
                        uint32_t lo2 = ((uint32_t)u[(i + 1) * 2] << 8) |
                                       u[(i + 1) * 2 + 1];
                        if (lo2 < 0xDC00 || lo2 > 0xDFFF) { bad = 1; break; }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo2 - 0xDC00);
                        i++;
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        bad = 1;
                        break;
                    }
                    if (cp < 0x80) utf8[o++] = (uint8_t)cp;
                    else if (cp < 0x800) {
                        utf8[o++] = (uint8_t)(0xC0 | (cp >> 6));
                        utf8[o++] = (uint8_t)(0x80 | (cp & 0x3F));
                    } else if (cp < 0x10000) {
                        utf8[o++] = (uint8_t)(0xE0 | (cp >> 12));
                        utf8[o++] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
                        utf8[o++] = (uint8_t)(0x80 | (cp & 0x3F));
                    } else {
                        utf8[o++] = (uint8_t)(0xF0 | (cp >> 18));
                        utf8[o++] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
                        utf8[o++] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
                        utf8[o++] = (uint8_t)(0x80 | (cp & 0x3F));
                    }
                }
                if (bad) { free(utf8); bp_fail(p, "invalid UTF-16 in bplist string"); break; }
                out = mb_h_io_bnode_new(MB_BN_STRING);
                if (out) { out->bytes = utf8; out->len = o; }
                else free(utf8);
            }
            break;
        }
        case 0x8: {
            size_t n = (size_t)lo + 1;
            pos++;
            if (n > 8 || pos + n > p->offtab) { bp_fail(p, "truncated bplist UID"); break; }
            out = bnode_uid(bp_be(p->b + pos, n));
            break;
        }
        case 0xA:
        case 0xC: {
            size_t ppos = pos;
            uint64_t count = 0;
            if (bp_count(p, &ppos, &count) != 0) break;
            if (count > BPL_MAX_OBJECTS ||
                ppos + (size_t)count * p->ref_size > p->offtab) {
                bp_fail(p, "truncated bplist array");
                break;
            }
            out = mb_h_io_bnode_new(hi == 0xA ? MB_BN_ARRAY : MB_BN_SET);
            if (!out) break;
            for (uint64_t i = 0; i < count && !p->failed; i++) {
                uint64_t ref = bp_be(p->b + ppos + (size_t)i * p->ref_size,
                                     p->ref_size);
                if (ref >= p->nobjects) { bp_fail(p, "array ref out of range"); break; }
                uint64_t off = bp_be(p->b + p->offtab + (size_t)ref * p->off_size,
                                     p->off_size);
                mb_h_io_bnode_t *child = bp_object(p, (size_t)off);
                if (!child || !bnode_append(out, child)) {
                    if (!p->failed) bp_fail(p, "out of memory");
                    break;
                }
            }
            break;
        }
        case 0xD: {
            size_t ppos = pos;
            uint64_t count = 0;
            if (bp_count(p, &ppos, &count) != 0) break;
            if (count > BPL_MAX_OBJECTS ||
                ppos + (size_t)count * 2 * p->ref_size > p->offtab) {
                bp_fail(p, "truncated bplist dictionary");
                break;
            }
            out = mb_h_io_bnode_new(MB_BN_DICT);
            if (!out) break;
            for (uint64_t i = 0; i < count && !p->failed; i++) {
                uint64_t kr = bp_be(p->b + ppos + (size_t)i * p->ref_size,
                                    p->ref_size);
                uint64_t vr = bp_be(p->b + ppos + (size_t)(count + i) * p->ref_size,
                                    p->ref_size);
                if (kr >= p->nobjects || vr >= p->nobjects) {
                    bp_fail(p, "dictionary ref out of range");
                    break;
                }
                uint64_t ko = bp_be(p->b + p->offtab + (size_t)kr * p->off_size,
                                    p->off_size);
                uint64_t vo = bp_be(p->b + p->offtab + (size_t)vr * p->off_size,
                                    p->off_size);
                mb_h_io_bnode_t *k = bp_object(p, (size_t)ko);
                if (!k || p->failed) break;
                mb_h_io_bnode_t *v = bp_object(p, (size_t)vo);
                if (!v || p->failed) { mb_h_io_bplist_tree_free(k); break; }
                mb_h_io_bnode_dict_add(out, k, v);
                if (out->nkeys != (size_t)i + 1) {
                    mb_h_io_bplist_tree_free(k);
                    mb_h_io_bplist_tree_free(v);
                    bp_fail(p, "out of memory");
                    break;
                }
            }
            break;
        }
        default:
            bp_fail(p, "unsupported bplist marker 0x%02x", m);
            break;
    }
    (void)pos0;
    p->depth--;
    if (p->failed) {
        mb_h_io_bplist_tree_free(out);
        return NULL;
    }
    return out;
}

int mb_h_io_bplist_parse_tree(const uint8_t *bytes, size_t len,
                              mb_h_io_bnode_t **out_root, void **errp) {
    if (out_root) *out_root = NULL;
    if (errp) *errp = NULL;
    if (!bytes || len < 40 || memcmp(bytes, "bplist00", 8) != 0) {
        mb_h_io_set_error((void *)errp, 3840, "not a bplist00 property list");
        return 0;
    }
    bparse_t p;
    memset(&p, 0, sizeof(p));
    p.b = bytes;
    p.len = len;
    p.errp = errp;
    const uint8_t *tr = bytes + len - 32;
    p.off_size = tr[6];
    p.ref_size = tr[7];
    p.nobjects = bp_be(tr + 8, 8);
    p.top = bp_be(tr + 16, 8);
    p.offtab = (size_t)bp_be(tr + 24, 8);
    if (p.off_size < 1 || p.off_size > 8 || p.ref_size < 1 || p.ref_size > 8) {
        mb_h_io_set_error((void *)errp, 3840, "invalid bplist trailer sizes");
        return 0;
    }
    if (p.nobjects == 0 || p.nobjects > BPL_MAX_OBJECTS ||
        p.offtab >= len - 32 ||
        (uint64_t)p.offtab + p.nobjects * p.off_size > (uint64_t)(len - 32)) {
        mb_h_io_set_error((void *)errp, 3840, "invalid bplist table bounds");
        return 0;
    }
    if (p.top >= p.nobjects) {
        mb_h_io_set_error((void *)errp, 3840, "invalid bplist top object");
        return 0;
    }
    uint64_t toff = bp_be(bytes + p.offtab + (size_t)p.top * p.off_size,
                          p.off_size);
    mb_h_io_bnode_t *root = bp_object(&p, (size_t)toff);
    if (!root || p.failed) {
        mb_h_io_set_error((void *)errp, 3840, "%s",
                          p.err[0] ? p.err : "invalid bplist00");
        mb_h_io_bplist_tree_free(root);
        return 0;
    }
    if (out_root) *out_root = root;
    else mb_h_io_bplist_tree_free(root);
    return 1;
}

/* ------------------------------------------------- bnode -> NSFoundation */

void *mb_h_io_bnode_to_foundation(const mb_h_io_bnode_t *n, int depth) {
    if (!n || depth > BPL_MAX_DEPTH) return NULL;
    switch (n->kind) {
        case MB_BN_NULL:
            return mb_h_io_nsnull();
        case MB_BN_BOOL:
            return mb_h_io_number_bool(n->i != 0);
        case MB_BN_INT:
            return mb_h_io_number_ll((long long)n->i);
        case MB_BN_REAL:
            return mb_h_io_number_double(n->d);
        case MB_BN_DATE:
            return mb_h_io_nsdate_new(n->d);
        case MB_BN_DATA:
            return mb_h_io_data(n->bytes, n->len);
        case MB_BN_STRING:
            return mb_h_io_string_len((const char *)n->bytes, n->len);
        case MB_BN_UID:
            return mb_h_io_number_ll((long long)n->uid);
        case MB_BN_ARRAY:
        case MB_BN_SET: {
            if (n->count > BPL_MAX_OBJECTS) return NULL;
            const void **items = NULL;
            if (n->count) {
                items = (const void **)calloc(n->count, sizeof(*items));
                if (!items) return NULL;
                for (size_t i = 0; i < n->count; i++) {
                    void *v = mb_h_io_bnode_to_foundation(n->items[i], depth + 1);
                    if (!v) { free((void *)items); return NULL; }
                    items[i] = v;
                }
            }
            void *arr = mb_h_io_array(items, n->count);
            free((void *)items);
            return arr;
        }
        case MB_BN_DICT: {
            if (n->nkeys > BPL_MAX_OBJECTS) return NULL;
            const void **keys = NULL, **vals = NULL;
            if (n->nkeys) {
                keys = (const void **)calloc(n->nkeys, sizeof(*keys));
                vals = (const void **)calloc(n->nkeys, sizeof(*vals));
                if (!keys || !vals) { free((void *)keys); free((void *)vals); return NULL; }
                for (size_t i = 0; i < n->nkeys; i++) {
                    void *k = mb_h_io_bnode_to_foundation(n->keys[i], depth + 1);
                    void *v = mb_h_io_bnode_to_foundation(n->vals[i], depth + 1);
                    if (!k || !v || !((mb_h_io_bnode_t *)n->keys[i]) ||
                        ((mb_h_io_bnode_t *)n->keys[i])->kind != MB_BN_STRING) {
                        free((void *)keys); free((void *)vals);
                        return NULL;
                    }
                    keys[i] = k;
                    vals[i] = v;
                }
            }
            void *d = mb_h_io_dictionary(keys, vals, n->nkeys);
            free((void *)keys);
            free((void *)vals);
            return d;
        }
        default:
            return NULL;
    }
}

void *mb_h_io_bplist_parse_foundation(const uint8_t *bytes, size_t len,
                                      void **errp) {
    if (errp) *errp = NULL;
    mb_h_io_bnode_t *root = NULL;
    if (!mb_h_io_bplist_parse_tree(bytes, len, &root, errp)) return NULL;
    void *obj = mb_h_io_bnode_to_foundation(root, 0);
    mb_h_io_bplist_tree_free(root);
    if (!obj) {
        mb_h_io_set_error((void *)errp, 3840,
                          "unsupported bplist content for a property list");
        return NULL;
    }
    return obj;
}

/* ---------------------------------------------------- bplist00 writer */

typedef struct {
    uint8_t *data;
    size_t len, cap;
    int failed;
} hbuf_t;

static void hbuf_free(hbuf_t *b) { free(b->data); b->data = NULL; b->len = b->cap = 0; b->failed = 0; }

static int hbuf_reserve(hbuf_t *b, size_t extra) {
    if (b->failed) return 0;
    if (extra > BPL_MAX_BYTES || b->len > BPL_MAX_BYTES - extra) {
        b->failed = 1;
        return 0;
    }
    size_t need = b->len + extra;
    if (need <= b->cap) return 1;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < need) cap *= 2;
    uint8_t *n = (uint8_t *)realloc(b->data, cap);
    if (!n) { b->failed = 1; return 0; }
    b->data = n;
    b->cap = cap;
    return 1;
}

static void hbuf_put(hbuf_t *b, const void *p, size_t n) {
    if (!n) return;
    if (!hbuf_reserve(b, n)) return;
    memcpy(b->data + b->len, p, n);
    b->len += n;
}

static void hbuf_putc(hbuf_t *b, int c) {
    uint8_t v = (uint8_t)c;
    hbuf_put(b, &v, 1);
}

static void hbuf_be(hbuf_t *b, uint64_t v, int n) {
    uint8_t tmp[8];
    for (int i = 0; i < n; i++) tmp[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
    hbuf_put(b, tmp, (size_t)n);
}

static void hbuf_cstr(hbuf_t *b, const char *s) { hbuf_put(b, s, strlen(s)); }

typedef struct {
    const mb_h_io_bnode_t **nodes;
    size_t count, cap;
    int failed;
} bflat_t;

static int bf_add(bflat_t *f, const mb_h_io_bnode_t *n) {
    if (!n) { f->failed = 1; return -1; }
    if (f->count == f->cap) {
        size_t cap = f->cap ? f->cap * 2 : 32;
        if (cap > BPL_MAX_OBJECTS) { f->failed = 1; return -1; }
        const mb_h_io_bnode_t **nn = (const mb_h_io_bnode_t **)realloc(
            (void *)f->nodes, cap * sizeof(*nn));
        if (!nn) { f->failed = 1; return -1; }
        f->nodes = nn;
        f->cap = cap;
    }
    f->nodes[f->count] = n;
    return (int)f->count++;
}

/* Flatten the tree depth-first; return object index of n.  Children are
 * added after their parent so the parent index is lower than children. */
static int bf_flatten(bflat_t *f, const mb_h_io_bnode_t *n, int depth) {
    if (f->failed) return -1;
    if (!n || depth > BPL_MAX_DEPTH) { f->failed = 1; return -1; }
    if (f->count >= BPL_MAX_OBJECTS) { f->failed = 1; return -1; }
    int idx = bf_add(f, n);
    if (idx < 0) return -1;
    if (n->kind == MB_BN_ARRAY || n->kind == MB_BN_SET) {
        for (size_t i = 0; i < n->count; i++)
            if (bf_flatten(f, n->items[i], depth + 1) < 0) return -1;
    } else if (n->kind == MB_BN_DICT) {
        for (size_t i = 0; i < n->nkeys; i++)
            if (bf_flatten(f, n->keys[i], depth + 1) < 0) return -1;
        for (size_t i = 0; i < n->nkeys; i++)
            if (bf_flatten(f, n->vals[i], depth + 1) < 0) return -1;
    }
    return idx;
}

static int bf_find(const bflat_t *f, const mb_h_io_bnode_t *n) {
    for (size_t i = 0; i < f->count; i++)
        if (f->nodes[i] == n) return (int)i;
    return -1;
}

static int bp_put_count(hbuf_t *b, uint8_t base, uint64_t count) {
    if (count < 15) { hbuf_putc(b, (int)(base | (uint8_t)count)); return 1; }
    hbuf_putc(b, (int)(base | 0x0F));
    if (count <= 0xFF) { hbuf_putc(b, 0x10); hbuf_be(b, count, 1); }
    else if (count <= 0xFFFF) { hbuf_putc(b, 0x11); hbuf_be(b, count, 2); }
    else if (count <= 0xFFFFFFFFu) { hbuf_putc(b, 0x12); hbuf_be(b, count, 4); }
    else { hbuf_putc(b, 0x13); hbuf_be(b, count, 8); }
    return 1;
}

static int bplist_emit(const mb_h_io_bnode_t *root, uint8_t **out,
                       size_t *out_len, char *err, size_t errlen) {
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (err && errlen) err[0] = 0;
    if (!root) {
        if (err && errlen) snprintf(err, errlen, "no bplist root");
        return 0;
    }
    bflat_t f;
    memset(&f, 0, sizeof(f));
    if (bf_flatten(&f, root, 0) < 0 || f.count == 0) {
        free((void *)f.nodes);
        if (err && errlen) snprintf(err, errlen, "bplist graph too large");
        return 0;
    }
    size_t nobj = f.count;
    int ref_size = 1;
    if (nobj > 0xFF) ref_size = 2;
    if (nobj > 0xFFFF) ref_size = 4;
    if (nobj > 0xFFFFFFFFu) ref_size = 8;
    hbuf_t b;
    memset(&b, 0, sizeof(b));
    hbuf_cstr(&b, "bplist00");
    size_t *offs = (size_t *)calloc(nobj, sizeof(*offs));
    if (!offs) {
        free((void *)f.nodes);
        hbuf_free(&b);
        if (err && errlen) snprintf(err, errlen, "out of memory");
        return 0;
    }
    int failed = 0;
    for (size_t i = 0; i < nobj && !failed; i++) {
        const mb_h_io_bnode_t *n = f.nodes[i];
        offs[i] = b.len;
        switch (n->kind) {
            case MB_BN_NULL: hbuf_putc(&b, 0x00); break;
            case MB_BN_BOOL: hbuf_putc(&b, n->i ? 0x09 : 0x08); break;
            case MB_BN_INT: hbuf_putc(&b, 0x13); hbuf_be(&b, (uint64_t)n->i, 8); break;
            case MB_BN_REAL: {
                uint64_t bits = 0;
                memcpy(&bits, &n->d, sizeof(bits));
                hbuf_putc(&b, 0x23);
                hbuf_be(&b, bits, 8);
                break;
            }
            case MB_BN_DATE: {
                double abs = n->d - 978307200.0;
                uint64_t bits = 0;
                memcpy(&bits, &abs, sizeof(bits));
                hbuf_putc(&b, 0x33);
                hbuf_be(&b, bits, 8);
                break;
            }
            case MB_BN_DATA:
                bp_put_count(&b, 0x40, n->len);
                hbuf_put(&b, n->bytes, n->len);
                break;
            case MB_BN_STRING: {
                int ascii = 1;
                for (size_t k = 0; k < n->len; k++)
                    if (n->bytes[k] >= 0x80) { ascii = 0; break; }
                if (ascii) {
                    bp_put_count(&b, 0x50, n->len);
                    hbuf_put(&b, n->bytes, n->len);
                } else {
                    uint16_t *units = NULL;
                    size_t nunits = 0;
                    if (mb_h_io_utf8_to_utf16(n->bytes, n->len, &units,
                                              &nunits) != 0) {
                        failed = 1;
                        break;
                    }
                    bp_put_count(&b, 0x60, nunits);
                    for (size_t k = 0; k < nunits; k++)
                        hbuf_be(&b, units[k], 2);
                    free(units);
                }
                break;
            }
            case MB_BN_ARRAY:
            case MB_BN_SET: {
                bp_put_count(&b, n->kind == MB_BN_ARRAY ? 0xA0 : 0xC0, n->count);
                for (size_t k = 0; k < n->count && !failed; k++) {
                    int ci = bf_find(&f, n->items[k]);
                    if (ci < 0) { failed = 1; break; }
                    hbuf_be(&b, (uint64_t)ci, ref_size);
                }
                break;
            }
            case MB_BN_DICT: {
                bp_put_count(&b, 0xD0, n->nkeys);
                for (size_t k = 0; k < n->nkeys && !failed; k++) {
                    int ci = bf_find(&f, n->keys[k]);
                    if (ci < 0) { failed = 1; break; }
                    hbuf_be(&b, (uint64_t)ci, ref_size);
                }
                for (size_t k = 0; k < n->nkeys && !failed; k++) {
                    int ci = bf_find(&f, n->vals[k]);
                    if (ci < 0) { failed = 1; break; }
                    hbuf_be(&b, (uint64_t)ci, ref_size);
                }
                break;
            }
            case MB_BN_UID: {
                int nbytes = 1;
                while (nbytes < 8 && (n->uid >> (8 * nbytes)) != 0) nbytes++;
                hbuf_putc(&b, 0x80 | (nbytes - 1));
                hbuf_be(&b, n->uid, nbytes);
                break;
            }
            default:
                failed = 1;
                break;
        }
        if (b.failed) failed = 1;
    }
    if (!failed) {
        size_t offtab = b.len;
        int off_size = 1;
        if (offtab > 0xFF) off_size = 2;
        if (offtab > 0xFFFF) off_size = 4;
        if (offtab > 0xFFFFFFFFu) off_size = 8;
        for (size_t i = 0; i < nobj; i++) hbuf_be(&b, offs[i], off_size);
        for (int i = 0; i < 6; i++) hbuf_putc(&b, 0);
        hbuf_putc(&b, off_size);
        hbuf_putc(&b, ref_size);
        hbuf_be(&b, nobj, 8);
        hbuf_be(&b, 0, 8);
        hbuf_be(&b, offtab, 8);
        if (b.failed) failed = 1;
    }
    free(offs);
    free((void *)f.nodes);
    if (failed) {
        hbuf_free(&b);
        if (err && errlen) snprintf(err, errlen, "cannot emit bplist");
        return 0;
    }
    if (out) *out = b.data;
    else free(b.data);
    if (out_len) *out_len = b.len;
    return 1;
}

/* --------------------------------------------------- keyed archive encode */

#define ENC_MAX_CTX 64
#define ENC_MAX_CLASS_NAME 128

typedef struct {
    mb_h_io_bnode_t *dict;
    int generic;
} enc_ctx_t;

typedef struct {
    const void *obj;
    uint64_t uid;
} enc_ref_t;

typedef struct {
    char name[ENC_MAX_CLASS_NAME];
    uint64_t uid;
} enc_cls_t;

typedef struct {
    void *archiver;
    int failed;
    int requires_secure;
    int finished;
    mb_h_io_bnode_t *objects;
    enc_ref_t *refs;
    size_t nrefs, caprefs;
    enc_cls_t *classes;
    size_t nclasses, capclasses;
    enc_ctx_t ctx[ENC_MAX_CTX];
    int nctx;
    void *target_data;
    void *result_data;
} enc_state_t;

typedef struct {
    mb_class_t *isa;
    enc_state_t *st;
} enc_obj_t;

static mb_class_t *g_archiver_cls;

static void enc_fail(enc_state_t *s, const char *why) {
    if (getenv("MB_OBJC_DEBUG") && why)
        fprintf(stderr, "encfail: %s\n", why);
    if (s) s->failed = 1;
}

static enc_state_t *enc_state_of(void *archiver, int create) {
    if (!archiver) return NULL;
    enc_obj_t *o = (enc_obj_t *)archiver;
    if (o->st) return o->st;
    if (!create) return NULL;
    enc_state_t *s = (enc_state_t *)mb_objc_guest_alloc(sizeof(*s));
    if (!s) return NULL;
    s->archiver = archiver;
    s->objects = mb_h_io_bnode_new(MB_BN_ARRAY);
    if (!s->objects) return NULL;
    mb_h_io_bnode_t *nullstr = bnode_cstr("$null");
    if (!nullstr || !bnode_append(s->objects, nullstr)) {
        mb_h_io_bplist_tree_free(nullstr);
        return NULL;
    }
    s->ctx[0].dict = mb_h_io_bnode_new(MB_BN_DICT);
    s->ctx[0].generic = 0;
    if (!s->ctx[0].dict) return NULL;
    s->nctx = 1;
    o->st = s;
    return s;
}

static uint64_t enc_add_object(enc_state_t *s, mb_h_io_bnode_t *node) {
    if (!s || !s->objects || !bnode_append(s->objects, node)) {
        enc_fail(s, "encode object table full");
        return 0;
    }
    return s->objects->count - 1;
}

static uint64_t enc_ref_find(enc_state_t *s, const void *obj) {
    for (size_t i = 0; i < s->nrefs; i++)
        if (s->refs[i].obj == obj) return s->refs[i].uid;
    return (uint64_t)-1;
}

static uint64_t enc_ref_add(enc_state_t *s, const void *obj) {
    if (s->nrefs == s->caprefs) {
        size_t cap = s->caprefs ? s->caprefs * 2 : 32;
        enc_ref_t *nr = (enc_ref_t *)realloc(s->refs, cap * sizeof(*nr));
        if (!nr) { enc_fail(s, "out of memory"); return 0; }
        s->refs = nr;
        s->caprefs = cap;
    }
    uint64_t uid = s->objects->count;
    if (!bnode_append(s->objects, NULL)) { enc_fail(s, "out of memory"); return 0; }
    s->refs[s->nrefs].obj = obj;
    s->refs[s->nrefs].uid = uid;
    s->nrefs++;
    return uid;
}

static uint64_t enc_class_uid(enc_state_t *s, void *cls, const char *name) {
    if (!name) name = cls ? class_getName(cls) : "";
    for (size_t i = 0; i < s->nclasses; i++)
        if (strcmp(s->classes[i].name, name) == 0) return s->classes[i].uid;
    mb_h_io_bnode_t *cd = mb_h_io_bnode_new(MB_BN_DICT);
    mb_h_io_bnode_t *name_node = bnode_cstr(name);
    mb_h_io_bnode_t *classes = mb_h_io_bnode_new(MB_BN_ARRAY);
    if (!cd || !name_node || !classes) {
        mb_h_io_bplist_tree_free(cd);
        mb_h_io_bplist_tree_free(name_node);
        mb_h_io_bplist_tree_free(classes);
        enc_fail(s, "out of memory");
        return 0;
    }
    void *cur = cls;
    int guard = 0;
    while (cur && guard++ < 64) {
        const char *cn = class_getName(cur);
        mb_h_io_bnode_t *cn_node = bnode_cstr(cn ? cn : "");
        if (!cn_node || !bnode_append(classes, cn_node)) {
            mb_h_io_bplist_tree_free(cn_node);
            enc_fail(s, "out of memory");
            break;
        }
        void *next = class_getSuperclass(cur);
        if (next == cur) break;
        cur = next;
    }
    if (classes->count == 0) {
        mb_h_io_bnode_t *cn_node = bnode_cstr(name);
        if (!cn_node || !bnode_append(classes, cn_node)) {
            mb_h_io_bplist_tree_free(cn_node);
            enc_fail(s, "out of memory");
        }
    }
    mb_h_io_bnode_dict_add(cd, bnode_cstr("$classname"), name_node);
    mb_h_io_bnode_dict_add(cd, bnode_cstr("$classes"), classes);
    uint64_t uid = enc_add_object(s, cd);
    if (s->nclasses == s->capclasses) {
        size_t cap = s->capclasses ? s->capclasses * 2 : 16;
        enc_cls_t *nc = (enc_cls_t *)realloc(s->classes, cap * sizeof(*nc));
        if (!nc) { enc_fail(s, "out of memory"); return uid; }
        s->classes = nc;
        s->capclasses = cap;
    }
    if (s->nclasses < s->capclasses) {
        snprintf(s->classes[s->nclasses].name, ENC_MAX_CLASS_NAME, "%s", name);
        s->classes[s->nclasses].uid = uid;
        s->nclasses++;
    }
    return uid;
}

static mb_h_io_bnode_t *enc_escaped_key(const char *k, size_t len) {
    if (len && k[0] == '$') {
        char *b = (char *)malloc(len + 2);
        if (!b) return NULL;
        b[0] = '$';
        memcpy(b + 1, k, len);
        b[1 + len] = 0;
        mb_h_io_bnode_t *n = bnode_string(b, len + 1);
        free(b);
        return n;
    }
    return bnode_string(k, len);
}

static void enc_put(enc_state_t *s, mb_h_io_bnode_t *key, mb_h_io_bnode_t *val) {
    if (!s || s->nctx <= 0 || !key || !val) {
        mb_h_io_bplist_tree_free(key);
        mb_h_io_bplist_tree_free(val);
        enc_fail(s, "encode context");
        return;
    }
    mb_h_io_bnode_t *d = s->ctx[s->nctx - 1].dict;
    /* Replace a duplicate key in the same encoding context. */
    if (key->kind == MB_BN_STRING) {
        size_t klen = key->len;
        for (size_t i = 0; i < d->nkeys; i++) {
            mb_h_io_bnode_t *ek = d->keys[i];
            if (ek && ek->kind == MB_BN_STRING && ek->len == klen &&
                memcmp(ek->bytes, key->bytes, klen) == 0) {
                mb_h_io_bplist_tree_free(d->vals[i]);
                d->vals[i] = val;
                mb_h_io_bplist_tree_free(key);
                return;
            }
        }
    }
    size_t before = d->nkeys;
    mb_h_io_bnode_dict_add(d, key, val);
    if (d->nkeys != before + 1) {
        mb_h_io_bplist_tree_free(key);
        mb_h_io_bplist_tree_free(val);
        enc_fail(s, "out of memory");
    }
}

static void enc_put_logical(enc_state_t *s, void *key_obj, mb_h_io_bnode_t *val) {
    if (!s || s->nctx <= 0) {
        mb_h_io_bplist_tree_free(val);
        return;
    }
    const char *k = NULL;
    size_t klen = 0;
    if (key_obj && mb_nsstring_is_obj(key_obj))
        k = mb_h_io_nsstring_cstr(key_obj, &klen);
    if (!k) {
        char gk[32];
        snprintf(gk, sizeof(gk), "$%d", s->ctx[s->nctx - 1].generic++);
        enc_put(s, bnode_cstr(gk), val);
        return;
    }
    enc_put(s, enc_escaped_key(k, klen), val);
}

static mb_h_io_bnode_t *enc_number_node(void *obj) {
    const char *enc = (const char *)(uintptr_t)mb_h_io_call_instance(
        obj, "objCType", 0, 0, 0, 0);
    char t = enc ? enc[0] : 'q';
    if (t == 'B') {
        int v = (int)mb_h_io_call_instance(obj, "boolValue", 0, 0, 0, 0);
        return bnode_bool(v ? 1 : 0);
    }
    if (t == 'd' || t == 'f')
        return bnode_real(mb_nsnumber_double_value(obj));
    long long iv = (long long)mb_h_io_call_instance(obj, "longLongValue",
                                                    0, 0, 0, 0);
    if (t == 'Q' && iv < 0)
        return bnode_real(mb_nsnumber_double_value(obj));
    return bnode_int((int64_t)iv);
}

static int enc_value_matches(const char *type, const char *a, const char *b) {
    return type && (strcmp(type, a) == 0 || strcmp(type, b) == 0);
}

static mb_h_io_bnode_t *enc_value_node(enc_state_t *s, void *obj) {
    const uint8_t *bytes = NULL;
    size_t size = 0;
    const char *type = NULL;
    int got = mb_h_io_value_get(obj, &bytes, &size, &type);
    if (getenv("MB_OBJC_DEBUG"))
        fprintf(stderr, "encvalue: obj=%p class=%s got=%d bytes=%p size=%zu type=%s\n",
                obj, obj ? object_getClassName(obj) : "?", got,
                (const void *)bytes, size, type ? type : "(null)");
    if (!got || !type) return NULL;
    mb_h_io_bnode_t *d = mb_h_io_bnode_new(MB_BN_DICT);
    if (!d) return NULL;
    uint64_t cls = enc_class_uid(s, NSValue_class(), NULL);
    mb_h_io_bnode_dict_add(d, bnode_cstr("$class"), bnode_uid(cls));
    if (size == 16 && enc_value_matches(type, "{CGPoint=dd}", "{NSPoint=dd}")) {
        double v[2];
        memcpy(v, bytes, sizeof(v));
        char buf[128];
        snprintf(buf, sizeof(buf), "{%.17g, %.17g}", v[0], v[1]);
        mb_h_io_bnode_dict_add(d, bnode_cstr("NS.special"), bnode_int(1));
        mb_h_io_bnode_dict_add(d, bnode_cstr("NS.pointval"), bnode_cstr(buf));
        return d;
    }
    if (size == 16 && enc_value_matches(type, "{CGSize=dd}", "{NSSize=dd}")) {
        double v[2];
        memcpy(v, bytes, sizeof(v));
        char buf[128];
        snprintf(buf, sizeof(buf), "{%.17g, %.17g}", v[0], v[1]);
        mb_h_io_bnode_dict_add(d, bnode_cstr("NS.special"), bnode_int(2));
        mb_h_io_bnode_dict_add(d, bnode_cstr("NS.sizeval"), bnode_cstr(buf));
        return d;
    }
    if (size == 32 && enc_value_matches(type, "{CGRect={CGPoint=dd}{CGSize=dd}}",
                                        "{NSRect={NSPoint=dd}{NSSize=dd}}")) {
        double v[4];
        memcpy(v, bytes, sizeof(v));
        char buf[256];
        snprintf(buf, sizeof(buf), "{{%.17g, %.17g}, {%.17g, %.17g}}",
                 v[0], v[1], v[2], v[3]);
        mb_h_io_bnode_dict_add(d, bnode_cstr("NS.special"), bnode_int(3));
        mb_h_io_bnode_dict_add(d, bnode_cstr("NS.rectval"), bnode_cstr(buf));
        return d;
    }
    mb_h_io_bnode_dict_add(d, bnode_cstr("NS.value"), bnode_data(bytes, size));
    mb_h_io_bnode_dict_add(d, bnode_cstr("NS.objCType"), bnode_cstr(type));
    return d;
}

static mb_h_io_bnode_t *enc_indexset_node(enc_state_t *s, void *obj) {
    const uint64_t *ranges = NULL;
    size_t count = 0;
    if (!mb_h_io_indexset_ranges(obj, &ranges, &count)) return NULL;
    mb_h_io_bnode_t *d = mb_h_io_bnode_new(MB_BN_DICT);
    if (!d) return NULL;
    uint64_t cls = enc_class_uid(s, NSIndexSet_class(), NULL);
    mb_h_io_bnode_dict_add(d, bnode_cstr("$class"), bnode_uid(cls));
    mb_h_io_bnode_dict_add(d, bnode_cstr("NSRangeCount"),
                            bnode_int((int64_t)count));
    if (count == 1) {
        mb_h_io_bnode_dict_add(d, bnode_cstr("NSLocation"),
                                bnode_int((int64_t)ranges[0]));
        mb_h_io_bnode_dict_add(d, bnode_cstr("NSLength"),
                                bnode_int((int64_t)ranges[1]));
    } else if (count > 1) {
        hbuf_t b;
        memset(&b, 0, sizeof(b));
        for (size_t i = 0; i < count; i++) {
            for (int k = 0; k < 2; k++) {
                uint64_t v = ranges[i * 2 + (size_t)k];
                do {
                    uint8_t byte = (uint8_t)(v & 0x7F);
                    v >>= 7;
                    if (v) byte |= 0x80;
                    hbuf_putc(&b, byte);
                } while (v);
            }
        }
        mb_h_io_bnode_dict_add(d, bnode_cstr("NSRangeData"),
                                bnode_data(b.data, b.len));
        hbuf_free(&b);
    }
    return d;
}

static mb_h_io_bnode_t *enc_encode(enc_state_t *s, void *obj, int depth);

static int enc_call_encode_with_coder(enc_state_t *s, void *obj, void *cls,
                                      mb_h_io_bnode_t *dict) {
    void *sel = sel_registerName("encodeWithCoder:");
    void *m = class_getInstanceMethod(cls, sel);
    if (!sel || !m) {
        enc_fail(s, "object does not implement encodeWithCoder:");
        return 0;
    }
    void *imp = method_getImplementation(m);
    if (!imp) { enc_fail(s, "missing encodeWithCoder: IMP"); return 0; }
    if (s->nctx >= ENC_MAX_CTX) { enc_fail(s, "encode context too deep"); return 0; }
    s->ctx[s->nctx].dict = dict;
    s->ctx[s->nctx].generic = 0;
    s->nctx++;
    int ok = 0;
    if (mb_objc_is_host_class((mb_class_t *)cls)) {
        (void)mb_h_io_invoke(imp, obj, sel, U(s->archiver), 0, 0, 0);
        ok = 1;
    } else {
        ok = mb_h_io_guest_call((uint64_t)(uintptr_t)imp, U(obj), U(sel),
                                U(s->archiver), 0, NULL);
    }
    s->nctx--;
    if (!ok) enc_fail(s, "guest encodeWithCoder: failed");
    return ok;
}

static int enc_class_supports_secure(void *cls) {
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

static uint64_t enc_custom_uid(enc_state_t *s, void *obj) {
    void *cls = object_getClass(obj);
    if (!cls) { enc_fail(s, "object without class"); return 0; }
    if (s->requires_secure) {
        if (!enc_class_supports_secure(cls)) {
            enc_fail(s, "class does not support secure coding");
            return 0;
        }
    }
    uint64_t uid = enc_ref_add(s, obj);
    if (s->failed) return uid;
    mb_h_io_bnode_t *dict = mb_h_io_bnode_new(MB_BN_DICT);
    if (!dict) { enc_fail(s, "out of memory"); return uid; }
    if (!enc_call_encode_with_coder(s, obj, cls, dict)) {
        s->objects->items[uid] = dict;
        return uid;
    }
    uint64_t c = enc_class_uid(s, cls, NULL);
    mb_h_io_bnode_dict_add(dict, bnode_cstr("$class"), bnode_uid(c));
    s->objects->items[uid] = dict;
    return uid;
}

static uint64_t enc_ref_uid(enc_state_t *s, void *obj, int depth) {
    if (!obj) return 0;
    if (depth > BPL_MAX_DEPTH) { enc_fail(s, "archive too deep"); return 0; }
    uint64_t found = enc_ref_find(s, obj);
    if (found != (uint64_t)-1) return found;
    if (mb_h_io_is_nsnull(obj)) {
        uint64_t uid = enc_ref_add(s, obj);
        mb_h_io_bnode_t *dict = mb_h_io_bnode_new(MB_BN_DICT);
        if (!dict) { enc_fail(s, "out of memory"); return uid; }
        mb_h_io_bnode_dict_add(dict, bnode_cstr("$class"),
                                bnode_uid(enc_class_uid(s, NSNull_class(), NULL)));
        s->objects->items[uid] = dict;
        return uid;
    }
    if (mb_nsstring_is_obj(obj)) {
        size_t len = 0;
        const char *str = mb_h_io_nsstring_cstr(obj, &len);
        if (!str) { enc_fail(s, "invalid NSString"); return 0; }
        void *ms_cls = (void *)mb_foundation_nsmutablestring_class();
        if (ms_cls && object_getClass(obj) == ms_cls) {
            uint64_t uid = enc_ref_add(s, obj);
            mb_h_io_bnode_t *dict = mb_h_io_bnode_new(MB_BN_DICT);
            if (!dict) { enc_fail(s, "out of memory"); return uid; }
            mb_h_io_bnode_dict_add(dict, bnode_cstr("$class"),
                                    bnode_uid(enc_class_uid(s, ms_cls, "NSMutableString")));
            mb_h_io_bnode_dict_add(dict, bnode_cstr("NS.string"),
                                    bnode_string(str, len));
            s->objects->items[uid] = dict;
            return uid;
        }
        uint64_t uid = enc_ref_add(s, obj);
        s->objects->items[uid] = bnode_string(str, len);
        if (!s->objects->items[uid]) enc_fail(s, "out of memory");
        return uid;
    }
    if (mb_nsnumber_is_obj(obj)) {
        uint64_t uid = enc_ref_add(s, obj);
        s->objects->items[uid] = enc_number_node(obj);
        if (!s->objects->items[uid]) enc_fail(s, "out of memory");
        return uid;
    }
    if (mb_nsdata_is_obj(obj)) {
        const uint8_t *bytes = NULL;
        size_t len = 0;
        if (!mb_h_io_data_get(obj, &bytes, &len)) {
            enc_fail(s, "invalid NSData");
            return 0;
        }
        uint64_t uid = enc_ref_add(s, obj);
        s->objects->items[uid] = bnode_data(bytes, len);
        if (!s->objects->items[uid]) enc_fail(s, "out of memory");
        return uid;
    }
    if (mb_h_io_is_nsdate(obj)) {
        double at = 0.0;
        if (!mb_h_io_nsdate_get(obj, &at)) { enc_fail(s, "invalid NSDate"); return 0; }
        uint64_t uid = enc_ref_add(s, obj);
        s->objects->items[uid] = bnode_date(at);
        if (!s->objects->items[uid]) enc_fail(s, "out of memory");
        return uid;
    }
    if (mb_h_io_is_value(obj)) {
        uint64_t uid = enc_ref_add(s, obj);
        /* enc_value_node appends the class-info entry and may realloc
         * s->objects->items, so compute it before indexing the array. */
        mb_h_io_bnode_t *node = enc_value_node(s, obj);
        s->objects->items[uid] = node;
        if (!node) enc_fail(s, "invalid NSValue");
        return uid;
    }
    if (mb_h_io_is_indexset(obj)) {
        uint64_t uid = enc_ref_add(s, obj);
        mb_h_io_bnode_t *node = enc_indexset_node(s, obj);
        s->objects->items[uid] = node;
        if (!node) enc_fail(s, "invalid NSIndexSet");
        return uid;
    }
    if (mb_nsarray_is_obj(obj)) {
        void **items = NULL;
        size_t count = 0;
        if (!mb_h_io_array_get(obj, &items, &count)) {
            enc_fail(s, "invalid NSArray");
            return 0;
        }
        uint64_t uid = enc_ref_add(s, obj);
        mb_h_io_bnode_t *dict = mb_h_io_bnode_new(MB_BN_DICT);
        mb_h_io_bnode_t *arr = mb_h_io_bnode_new(MB_BN_ARRAY);
        if (!dict || !arr) {
            mb_h_io_bplist_tree_free(dict);
            mb_h_io_bplist_tree_free(arr);
            enc_fail(s, "out of memory");
            return uid;
        }
        void *ma = (void *)mb_foundation_nsmutablearray_class();
        int is_mut = ma && object_getClass(obj) == ma;
        void *cls = is_mut ? ma : (void *)mb_foundation_nsarray_class();
        mb_h_io_bnode_dict_add(dict, bnode_cstr("$class"),
                                bnode_uid(enc_class_uid(s, cls,
                                    is_mut ? "NSMutableArray" : "NSArray")));
        for (size_t i = 0; i < count && !s->failed; i++) {
            uint64_t iu = enc_ref_uid(s, items ? items[i] : NULL, depth + 1);
            if (!bnode_append(arr, bnode_uid(iu))) {
                enc_fail(s, "out of memory");
                break;
            }
        }
        mb_h_io_bnode_dict_add(dict, bnode_cstr("NS.objects"), arr);
        s->objects->items[uid] = dict;
        return uid;
    }
    if (mb_nsdictionary_is_obj(obj)) {
        void **keys = NULL, **vals = NULL;
        size_t count = 0;
        if (!mb_h_io_dict_get(obj, &keys, &vals, &count)) {
            enc_fail(s, "invalid NSDictionary");
            return 0;
        }
        uint64_t uid = enc_ref_add(s, obj);
        mb_h_io_bnode_t *dict = mb_h_io_bnode_new(MB_BN_DICT);
        mb_h_io_bnode_t *karr = mb_h_io_bnode_new(MB_BN_ARRAY);
        mb_h_io_bnode_t *varr = mb_h_io_bnode_new(MB_BN_ARRAY);
        if (!dict || !karr || !varr) {
            mb_h_io_bplist_tree_free(dict);
            mb_h_io_bplist_tree_free(karr);
            mb_h_io_bplist_tree_free(varr);
            enc_fail(s, "out of memory");
            return uid;
        }
        void *md = (void *)mb_foundation_nsmutabledictionary_class();
        int is_mut = md && object_getClass(obj) == md;
        void *cls = is_mut ? md : (void *)mb_foundation_nsdictionary_class();
        mb_h_io_bnode_dict_add(dict, bnode_cstr("$class"),
                                bnode_uid(enc_class_uid(s, cls,
                                    is_mut ? "NSMutableDictionary" : "NSDictionary")));
        for (size_t i = 0; i < count && !s->failed; i++) {
            uint64_t ku = enc_ref_uid(s, keys ? keys[i] : NULL, depth + 1);
            uint64_t vu = enc_ref_uid(s, vals ? vals[i] : NULL, depth + 1);
            if (!bnode_append(karr, bnode_uid(ku)) ||
                !bnode_append(varr, bnode_uid(vu))) {
                enc_fail(s, "out of memory");
                break;
            }
        }
        mb_h_io_bnode_dict_add(dict, bnode_cstr("NS.keys"), karr);
        mb_h_io_bnode_dict_add(dict, bnode_cstr("NS.objects"), varr);
        s->objects->items[uid] = dict;
        return uid;
    }
    return enc_custom_uid(s, obj);
}

static mb_h_io_bnode_t *enc_encode(enc_state_t *s, void *obj, int depth) {
    uint64_t uid = enc_ref_uid(s, obj, depth);
    return bnode_uid(uid);
}

/* ---------------------------------------------------- NSKeyedArchiver */

static u64 enc_init(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return self;
}

static u64 enc_init_secure(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (s) s->requires_secure = a2 ? 1 : 0;
    return self;
}

static u64 enc_init_writing(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    void *data = P(a2);
    if (!data || !mb_nsdata_is_obj(data)) return 0;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s) return 0;
    s->target_data = data;
    return self;
}

static u64 enc_set_secure(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (s) s->requires_secure = a2 ? 1 : 0;
    return 0;
}

static u64 enc_get_secure(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 0);
    return s && s->requires_secure ? 1 : 0;
}

static u64 enc_encode_object_key(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    if (a3 != 0 && !mb_nsstring_is_obj(P(a3))) {
        enc_fail(s, "encodeObject:forKey: key is not an NSString");
        return 0;
    }
    mb_h_io_bnode_t *val = enc_encode(s, P(a2), 0);
    if (!val) { enc_fail(s, "out of memory"); return 0; }
    enc_put_logical(s, P(a3), val);
    return 0;
}

static u64 enc_encode_object(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    mb_h_io_bnode_t *val = enc_encode(s, P(a2), 0);
    if (!val) { enc_fail(s, "out of memory"); return 0; }
    enc_put_logical(s, NULL, val);
    return 0;
}

static u64 enc_encode_bool(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    enc_put_logical(s, P(a3), bnode_bool((a2 & 0xFF) != 0));
    return 0;
}

static u64 enc_encode_int(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    int32_t v = (int32_t)a2;
    enc_put_logical(s, P(a3), bnode_int((int64_t)v));
    return 0;
}

static u64 enc_encode_int64(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    enc_put_logical(s, P(a3), bnode_int((int64_t)a2));
    return 0;
}

static u64 enc_encode_float(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    float f = 0.0f;
    if (mb_objc_fp_snapshot()) {
        uint64_t raw = 0;
        memcpy(&raw, &mb_objc_fp_snapshot()->d[0], sizeof(raw));
        uint32_t bits = (uint32_t)raw;
        memcpy(&f, &bits, sizeof(f));
    }
    enc_put_logical(s, P(a2), bnode_real((double)f));
    return 0;
}

static u64 enc_encode_double(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    double d = mb_objc_fp_snapshot() ? mb_objc_fp_snapshot()->d[0] : 0.0;
    enc_put_logical(s, P(a2), bnode_real(d));
    return 0;
}

static u64 enc_encode_bytes(ARGS6) {
    (void)sel; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 1);
    if (!s || s->failed) return 0;
    const uint8_t *bytes = (const uint8_t *)(uintptr_t)a2;
    enc_put_logical(s, P(a4), bnode_data(bytes, (size_t)a3));
    return 0;
}

static void enc_cleanup_tables(enc_state_t *s) {
    free(s->refs);
    s->refs = NULL;
    s->nrefs = s->caprefs = 0;
    free(s->classes);
    s->classes = NULL;
    s->nclasses = s->capclasses = 0;
}

static void enc_cleanup_failed(enc_state_t *s) {
    int i;
    for (i = 0; i < s->nctx; i++) {
        mb_h_io_bplist_tree_free(s->ctx[i].dict);
        s->ctx[i].dict = NULL;
    }
    s->nctx = 0;
    /* tree_free on the $objects array also frees every item. */
    mb_h_io_bplist_tree_free(s->objects);
    s->objects = NULL;
    enc_cleanup_tables(s);
}

static void enc_finish_state(enc_state_t *s) {
    if (!s || s->finished) return;
    s->finished = 1;
    if (s->failed || !s->objects || s->nctx != 1 || !s->ctx[0].dict) {
        s->failed = 1;
        enc_cleanup_failed(s);
        return;
    }
    for (size_t k = 0; k < s->objects->count; k++) {
        if (!s->objects->items[k]) { s->failed = 1; break; }
    }
    if (s->failed) {
        enc_cleanup_failed(s);
        return;
    }
    mb_h_io_bnode_t *top = mb_h_io_bnode_new(MB_BN_DICT);
    if (!top) {
        s->failed = 1;
        enc_cleanup_failed(s);
        return;
    }
    mb_h_io_bnode_dict_add(top, bnode_cstr("$version"), bnode_int(100000));
    mb_h_io_bnode_dict_add(top, bnode_cstr("$archiver"),
                            bnode_cstr("NSKeyedArchiver"));
    mb_h_io_bnode_dict_add(top, bnode_cstr("$top"), s->ctx[0].dict);
    mb_h_io_bnode_dict_add(top, bnode_cstr("$objects"), s->objects);
    s->ctx[0].dict = NULL;
    s->objects = NULL;
    s->nctx = 0;
    uint8_t *bytes = NULL;
    size_t len = 0;
    char err[128] = {0};
    int ok = bplist_emit(top, &bytes, &len, err, sizeof(err));
    mb_h_io_bplist_tree_free(top);
    enc_cleanup_tables(s);
    if (!ok) { s->failed = 1; return; }
    void *data = mb_h_io_data(bytes, len);
    free(bytes);
    if (!data) { s->failed = 1; return; }
    s->result_data = data;
    if (s->target_data && mb_nsdata_is_obj(s->target_data)) {
        const uint8_t *gb = NULL;
        size_t glen = 0;
        if (mb_h_io_data_get(data, &gb, &glen)) {
            mb_h_io_data_t *d = (mb_h_io_data_t *)s->target_data;
            d->bytes = (uint8_t *)gb;
            d->length = glen;
        }
    }
}

static u64 enc_finish(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 0);
    if (s) enc_finish_state(s);
    return 0;
}

static u64 enc_encoded_data(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    enc_state_t *s = enc_state_of(P(self), 0);
    if (!s) return 0;
    if (!s->finished) enc_finish_state(s);
    if (s->failed || !s->result_data) return 0;
    if (s->target_data && mb_nsdata_is_obj(s->target_data))
        return U(s->target_data);
    return U(s->result_data);
}

static u64 enc_allows_keyed(ARGS6) {
    (void)self; (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return 1;
}

static u64 enc_class_archived_data(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_class_t *cls = (mb_class_t *)P(self);
    if (!cls) cls = g_archiver_cls;
    void *a = mb_objc_alloc_raw(cls, 0);
    if (!a) return 0;
    enc_state_t *s = enc_state_of(a, 1);
    if (!s) return 0;
    void *key = mb_h_io_string("root");
    if (!key) return 0;
    mb_h_io_bnode_t *val = enc_encode(s, P(a2), 0);
    if (val) enc_put_logical(s, key, val);
    else enc_fail(s, "out of memory");
    enc_finish_state(s);
    if (s->failed || !s->result_data) return 0;
    return U(s->result_data);
}

static const mb_host_method_t *archiver_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"init", "@16@0:8", (void *)enc_init},
        {"initRequiringSecureCoding:", "@20@0:8c16", (void *)enc_init_secure},
        {"initForWritingWithMutableData:", "@24@0:8@16", (void *)enc_init_writing},
        {"setRequiresSecureCoding:", "v20@0:8c16", (void *)enc_set_secure},
        {"requiresSecureCoding", "c16@0:8", (void *)enc_get_secure},
        {"encodeObject:forKey:", "v32@0:8@16@24", (void *)enc_encode_object_key},
        {"encodeObject:", "v24@0:8@16", (void *)enc_encode_object},
        {"encodeBool:forKey:", "v28@0:8c16@20", (void *)enc_encode_bool},
        {"encodeInt:forKey:", "v28@0:8i16@20", (void *)enc_encode_int},
        {"encodeInt64:forKey:", "v32@0:8q16@24", (void *)enc_encode_int64},
        {"encodeInteger:forKey:", "v32@0:8q16@24", (void *)enc_encode_int64},
        {"encodeFloat:forKey:", "v28@0:8f16@20", (void *)enc_encode_float},
        {"encodeDouble:forKey:", "v32@0:8d16@24", (void *)enc_encode_double},
        {"encodeBytes:length:forKey:", "v40@0:8*16Q24@32", (void *)enc_encode_bytes},
        {"finishEncoding", "v16@0:8", (void *)enc_finish},
        {"encodedData", "@16@0:8", (void *)enc_encoded_data},
        {"allowsKeyedCoding", "c16@0:8", (void *)enc_allows_keyed},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *archiver_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"archivedDataWithRootObject:", "@24@0:8@16",
         (void *)enc_class_archived_data},
        {NULL, NULL, NULL}
    };
    return m;
}

void *mb_h_io_keyed_register_archiver(void) {
    if (g_archiver_cls) return g_archiver_cls;
    mb_objc_runtime_init();
    mb_class_t *super = mb_foundation_nsobject_class();
    if (!super) return NULL;
    g_archiver_cls = (mb_class_t *)mb_h_io_new_host_class(
        "NSKeyedArchiver", (void *)super, 16, archiver_instance_methods(),
        archiver_class_methods());
    return g_archiver_cls;
}

void *NSKeyedArchiver_class(void) {
    return (void *)mb_h_io_keyed_register_archiver();
}

int mb_h_io_keyed_is_archive_bytes(const uint8_t *bytes, size_t len) {
    if (!bytes || len < 8 || memcmp(bytes, "bplist00", 8) != 0) return 0;
    mb_h_io_bnode_t *root = NULL;
    if (!mb_h_io_bplist_parse_tree(bytes, len, &root, NULL)) return 0;
    int ok = 0;
    if (root && root->kind == MB_BN_DICT) {
        mb_h_io_bnode_t *ar = mb_h_io_bnode_dict_get(root, "$archiver");
        mb_h_io_bnode_t *ver = mb_h_io_bnode_dict_get(root, "$version");
        if (ar && ar->kind == MB_BN_STRING && ar->len == 15 &&
            memcmp(ar->bytes, "NSKeyedArchiver", 15) == 0 &&
            ver && ver->kind == MB_BN_INT && ver->i == 100000)
            ok = 1;
    }
    mb_h_io_bplist_tree_free(root);
    return ok;
}

int mb_h_io_keyed_archive_root(const void *root, uint8_t **out_bytes,
                               size_t *out_len, void **errp) {
    if (errp) *errp = NULL;
    if (out_bytes) *out_bytes = NULL;
    if (out_len) *out_len = 0;
    if (!out_bytes || !out_len || !root) {
        mb_h_io_set_error((void *)errp, 3840, "invalid keyed archive root");
        return 0;
    }
    void *a = mb_objc_alloc_raw(mb_h_io_keyed_register_archiver(), 0);
    if (!a) {
        mb_h_io_set_error((void *)errp, 3840, "cannot allocate NSKeyedArchiver");
        return 0;
    }
    enc_state_t *s = enc_state_of(a, 1);
    if (!s) {
        mb_h_io_set_error((void *)errp, 3840, "cannot allocate archive state");
        return 0;
    }
    void *key = mb_h_io_string("root");
    mb_h_io_bnode_t *val = enc_encode(s, (void *)root, 0);
    if (!key || !val) enc_fail(s, "out of memory");
    else enc_put_logical(s, key, val);
    enc_finish_state(s);
    if (s->failed || !s->result_data) {
        mb_h_io_set_error((void *)errp, 3840, "cannot encode keyed archive");
        return 0;
    }
    const uint8_t *b = NULL;
    size_t len = 0;
    if (!mb_h_io_data_get(s->result_data, &b, &len)) {
        mb_h_io_set_error((void *)errp, 3840, "cannot read encoded archive");
        return 0;
    }
    uint8_t *copy = (uint8_t *)malloc(len ? len : 1);
    if (!copy) {
        mb_h_io_set_error((void *)errp, 3840, "out of memory");
        return 0;
    }
    if (len) memcpy(copy, b, len);
    *out_bytes = copy;
    *out_len = len;
    return 1;
}
