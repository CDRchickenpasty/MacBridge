/*
 * dyld.c — minimalist dyld-compatible dynamic linker for MacBridge.
 *
 * Implements:
 *   - LC_DYLD_INFO_ONLY rebase opcodes (slide is 0; validated/counted)
 *   - bind / weak_bind / lazy_bind opcode streams
 *   - LC_DYLD_CHAINED_FIXUPS (DYLD_CHAINED_PTR_64 / _64_OFFSET)
 *   - export trie lookup, loaded-dylib registry and in-process dylib loading
 *
 * Not implemented (reported as missing symbols or explicit errors):
 *   - thread-local variables / TLV descriptors, ObjC metadata fixups
 *   - 32-bit and arm64e chained pointer formats (unsupported arch anyway)
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>

#include "dyld.h"

/* ---------------------------------------------------------------- helpers */

static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }

static void seterr(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) return;
    va_list ap; va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static int read_uleb(const uint8_t *buf, size_t size, size_t *pos, uint64_t *out) {
    uint64_t r = 0; int shift = 0;
    for (;;) {
        if (*pos >= size) return -1;
        uint8_t b = buf[(*pos)++];
        if (shift >= 64) return -1;
        r |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) break;
        shift += 7;
    }
    *out = r;
    return 0;
}

static int read_sleb(const uint8_t *buf, size_t size, size_t *pos, int64_t *out) {
    uint64_t r = 0; int shift = 0; uint8_t b = 0;
    for (;;) {
        if (*pos >= size) return -1;
        b = buf[(*pos)++];
        if (shift >= 64) return -1;
        r |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) break;
    }
    if (shift < 64 && (b & 0x40)) r |= (~0ULL) << shift;
    *out = (int64_t)r;
    return 0;
}

static int seg_prot_linux(const mb_seg_map_t *s) {
    int p = 0;
    if (s->initprot & 1) p |= PROT_READ;
    if (s->initprot & 2) p |= PROT_WRITE;
    if (s->initprot & 4) p |= PROT_EXEC;
    return p;
}

/* Write an 8-byte pointer into a mapped guest segment, temporarily adding
 * write permission for the pages involved if needed. */
static int write_ptr(mb_link_ctx_t *ctx, uint64_t addr, uint64_t value,
                     char *err, size_t errlen) {
    mb_image_t *img = ctx->img;
    mb_seg_map_t *s = mb_segment_for_vmaddr(img, addr);
    if (!s || !s->mapped) {
        seterr(err, errlen, "bind/rebase target 0x%llx is outside mapped segments", (unsigned long long)addr);
        return MB_ERR_FORMAT;
    }
    if (addr - s->vmaddr + 8 > s->vmsize) {
        seterr(err, errlen, "bind/rebase target 0x%llx crosses end of segment %s",
               (unsigned long long)addr, s->segname);
        return MB_ERR_FORMAT;
    }
    void *page = (void *)(uintptr_t)(addr & ~0xfffULL);
    size_t plen = (size_t)(((addr + 8) - (uint64_t)(uintptr_t)page + 0xfff) & ~0xfffULL);
    int prot = seg_prot_linux(s);
    int changed = 0;
    if (!(prot & PROT_WRITE)) {
        if (mprotect(page, plen, prot | PROT_WRITE) != 0) {
            seterr(err, errlen, "mprotect(0x%llx, RW) failed: %s", (unsigned long long)addr, strerror(errno));
            return MB_ERR_MAP;
        }
        changed = 1;
    }
    memcpy((void *)(uintptr_t)addr, &value, 8);
    if (changed) mprotect(page, plen, prot);
    return MB_OK;
}

static void record_missing(mb_link_ctx_t *ctx, const char *name) {
    if (ctx->missing_count >= MB_MAX_MISSING) return;
    for (size_t i = 0; i < ctx->missing_count; i++)
        if (strcmp(ctx->missing[i], name) == 0) return;
    snprintf(ctx->missing[ctx->missing_count], sizeof(ctx->missing[0]), "%s", name);
    ctx->missing_count++;
}

/* Resolve a Mach-O symbol name: libSystem shim first, then loaded dylibs. */
static void *resolve_symbol(mb_link_ctx_t *ctx, const char *name, int *from_dylib) {
    if (from_dylib) *from_dylib = 0;
    if (ctx->lookup_shim) {
        void *p = ctx->lookup_shim(name);
        if (p) return p;
    }
    void *d = mb_link_lookup_loaded(ctx, name);
    if (d) { if (from_dylib) *from_dylib = 1; return d; }
    return NULL;
}

/* ---------------------------------------------------------------- symbol lookup */

static void *lookup_symtab_defined(const mb_image_t *img, const char *name) {
    if (!img->has_symtab || img->nsyms == 0) return NULL;
    if ((uint64_t)img->symoff + (uint64_t)img->nsyms * 16 > img->size) return NULL;
    if ((uint64_t)img->stroff + img->strsize > img->size) return NULL;
    const uint8_t *nl = img->buf + img->symoff;
    const char *str = (const char *)img->buf + img->stroff;
    for (uint32_t i = 0; i < img->nsyms; i++) {
        const uint8_t *e = nl + (size_t)i * 16;
        uint32_t strx = rd32(e);
        uint8_t type = e[4];
        uint64_t value = rd64(e + 8);
        if ((type & 0x0e) != 0x0e) continue;   /* N_SECT */
        if ((type & 0x01) == 0) continue;      /* N_EXT */
        if (strx >= img->strsize) continue;
        if (strcmp(str + strx, name) == 0) return (void *)(uintptr_t)value;
    }
    return NULL;
}

int mb_trie_lookup(const uint8_t *trie, size_t size, const char *name,
                   uint64_t *addr_out, uint64_t *flags_out) {
    if (!trie || size == 0) return 0;
    size_t pos = 0;
    const char *p = name;
    for (;;) {
        if (pos >= size) return 0;
        uint64_t term_size = 0;
        if (read_uleb(trie, size, &pos, &term_size) != 0) return 0;
        uint64_t term_pos = pos;
        if (pos > size || term_size > size - pos) return 0;
        if (term_size > 0 && *p == '\0') {
            /* Terminal info: flags, then address or reexport. */
            size_t tp = term_pos;
            uint64_t flags = 0;
            if (read_uleb(trie, term_pos + (size_t)term_size, &tp, &flags) != 0) return 0;
            if (flags & 0x08) { /* EXPORT_SYMBOL_FLAGS_REEXPORT */
                if (flags_out) *flags_out = flags;
                return 0; /* re-exports require dylib lookup; not handled */
            }
            uint64_t addr = 0;
            if (read_uleb(trie, term_pos + (size_t)term_size, &tp, &addr) != 0) return 0;
            if (addr_out) *addr_out = addr;
            if (flags_out) *flags_out = flags;
            return 1;
        }
        pos = term_pos + (size_t)term_size;
        if (pos >= size) return 0;
        uint8_t nchild = trie[pos++];
        int found = 0;
        uint64_t next_off = 0;
        for (uint8_t c = 0; c < nchild; c++) {
            if (pos >= size) return 0;
            uint8_t elen = trie[pos++];
            if (pos + elen > size) return 0;
            const uint8_t *edge = trie + pos;
            uint64_t child = 0;
            pos += elen;
            if (read_uleb(trie, size, &pos, &child) != 0) return 0;
            if (!found && elen == 1 && edge[0] == (uint8_t)*p) {
                found = 1; next_off = child;
            }
        }
        if (!found) return 0;
        if (next_off >= size) return 0;
        pos = (size_t)next_off;
        p++;
    }
}

void *mb_link_lookup_loaded(const mb_link_ctx_t *ctx, const char *name) {
    for (size_t i = ctx->nloaded; i > 0; i--) {
        const mb_image_t *im = &ctx->loaded[i - 1].img;
        if (im->exports_size && im->exports_off &&
            (uint64_t)im->exports_off + im->exports_size <= im->size) {
            uint64_t addr = 0, flags = 0;
            if (mb_trie_lookup(im->buf + im->exports_off, im->exports_size, name, &addr, &flags))
                return (void *)(uintptr_t)(mb_image_base(im) + addr);
        }
        void *p = lookup_symtab_defined(im, name);
        if (p) return p;
    }
    return NULL;
}

/* ---------------------------------------------------------------- dyld info opcodes */

static int do_bind_one(mb_link_ctx_t *ctx, const char *sym, uint64_t addr,
                       uint64_t addend, int weak, int type, int *failed,
                       char *err, size_t errlen) {
    uint64_t value = 0;
    if (!sym || !*sym) {
        if (!weak) { seterr(err, errlen, "bind at 0x%llx has no symbol", (unsigned long long)addr); *failed = 1; return MB_ERR_FORMAT; }
        value = 0;
    } else {
        void *p = resolve_symbol(ctx, sym, NULL);
        if (!p) {
            if (weak) {
                value = 0;
            } else {
                record_missing(ctx, sym);
                value = 0;
                *failed = 1;
            }
        } else {
            value = (uint64_t)(uintptr_t)p;
            if (type == 1) value += addend;
        }
    }
    if (type == 1) {
        int rc = write_ptr(ctx, addr, value, err, errlen);
        if (rc != MB_OK) return rc;
        if (weak) ctx->weak_bind_count++; else ctx->bind_count++;
    } else if (type == 2) { /* TEXT_ABSOLUTE32 */
        mb_seg_map_t *s = mb_segment_for_vmaddr(ctx->img, addr);
        if (!s || !s->mapped) { seterr(err, errlen, "bind32 target 0x%llx unmapped", (unsigned long long)addr); return MB_ERR_FORMAT; }
        uint32_t v32 = (uint32_t)value;
        int prot = seg_prot_linux(s);
        void *page = (void *)(uintptr_t)(addr & ~0xfffULL);
        int changed = 0;
        if (!(prot & PROT_WRITE)) { mprotect(page, 0x1000, prot | PROT_WRITE); changed = 1; }
        memcpy((void *)(uintptr_t)addr, &v32, 4);
        if (changed) mprotect(page, 0x1000, prot);
        ctx->bind_count++;
    } else {
        seterr(err, errlen, "unsupported bind type %d at 0x%llx (only pointer/absolute32)", type, (unsigned long long)addr);
        return MB_ERR_FORMAT;
    }
    return MB_OK;
}

static int process_bind_stream(mb_link_ctx_t *ctx, uint32_t off, uint32_t size,
                               int kind, int *failed, char *err, size_t errlen) {
    /* kind: 0 = normal, 1 = weak, 2 = lazy */
    if (size == 0) return MB_OK;
    if ((uint64_t)off + size > ctx->img->size) {
        seterr(err, errlen, "dyld bind stream out of file bounds"); return MB_ERR_FORMAT;
    }
    const uint8_t *b = ctx->img->buf + off;
    size_t pos = 0;
    uint64_t seg_index = 0, addr_off = 0, addend = 0;
    int type = 1; /* pointer */
    int seg_valid = 0;
    char sym[512] = {0};
    int have_sym = 0;
    int stop = 0;
    while (pos < size && !stop) {
        uint8_t byte = b[pos++];
        uint8_t op = byte & 0xF0, imm = byte & 0x0F;
        switch (op) {
        case 0x00: /* DONE */
            if (kind == 2) {
                /* lazy: each entry is its own sequence; reset and continue */
                seg_valid = 0; have_sym = 0; addr_off = 0; addend = 0; type = 1;
                if (pos >= size) stop = 1;
                break;
            }
            stop = 1;
            break;
        case 0x10: /* SET_DYLIB_ORDINAL_IMM */ break;
        case 0x20: { uint64_t v; if (read_uleb(b, size, &pos, &v)) { seterr(err, errlen, "bad uleb in bind"); return MB_ERR_FORMAT; } break; }
        case 0x30: break; /* SET_DYLIB_SPECIAL_IMM */
        case 0x40: { /* SET_SYMBOL_TRAILING_FLAGS_IMM */
            size_t start = pos;
            while (pos < size && b[pos] != 0) pos++;
            if (pos >= size) { seterr(err, errlen, "unterminated symbol in bind stream"); return MB_ERR_FORMAT; }
            size_t n = pos - start;
            if (n >= sizeof(sym)) n = sizeof(sym) - 1;
            memcpy(sym, b + start, n); sym[n] = 0;
            pos++;
            have_sym = 1;
            break;
        }
        case 0x50: type = imm; break; /* SET_TYPE_IMM */
        case 0x60: { int64_t v; if (read_sleb(b, size, &pos, &v)) { seterr(err, errlen, "bad sleb in bind"); return MB_ERR_FORMAT; } addend = (uint64_t)v; break; }
        case 0x70: { /* SET_SEGMENT_AND_OFFSET_ULEB */
            seg_index = imm;
            uint64_t v;
            if (read_uleb(b, size, &pos, &v)) { seterr(err, errlen, "bad uleb in bind"); return MB_ERR_FORMAT; }
            addr_off = v;
            seg_valid = (seg_index < ctx->img->nsegs);
            if (!seg_valid) { seterr(err, errlen, "bind segment index %llu out of range", (unsigned long long)seg_index); return MB_ERR_FORMAT; }
            break;
        }
        case 0x80: { uint64_t v; if (read_uleb(b, size, &pos, &v)) { seterr(err, errlen, "bad uleb in bind"); return MB_ERR_FORMAT; } addr_off += v; break; }
        case 0x90: { /* DO_BIND */
            if (!seg_valid || !have_sym) { seterr(err, errlen, "DO_BIND without segment/symbol"); return MB_ERR_FORMAT; }
            mb_seg_map_t *s = &ctx->img->segs[seg_index];
            if (s->vmaddr == 0 && strcmp(s->segname, "__PAGEZERO") == 0) {
                seterr(err, errlen, "bind targets __PAGEZERO"); return MB_ERR_FORMAT;
            }
            uint64_t addr = s->vmaddr + addr_off;
            int rc = do_bind_one(ctx, sym, addr, addend, kind == 1, type, failed, err, errlen);
            if (rc != MB_OK) return rc;
            if (kind == 2) ctx->lazy_bind_count++;
            addr_off += 8;
            break;
        }
        case 0xA0: { /* DO_BIND_ADD_ADDR_ULEB */
            if (!seg_valid || !have_sym) { seterr(err, errlen, "DO_BIND_ADD_ADDR without segment/symbol"); return MB_ERR_FORMAT; }
            mb_seg_map_t *s = &ctx->img->segs[seg_index];
            uint64_t addr = s->vmaddr + addr_off;
            int rc = do_bind_one(ctx, sym, addr, addend, kind == 1, type, failed, err, errlen);
            if (rc != MB_OK) return rc;
            if (kind == 2) ctx->lazy_bind_count++;
            uint64_t v;
            if (read_uleb(b, size, &pos, &v)) { seterr(err, errlen, "bad uleb after DO_BIND_ADD_ADDR"); return MB_ERR_FORMAT; }
            addr_off += 8 + v;
            break;
        }
        case 0xB0: { /* DO_BIND_ADD_ADDR_IMM_SCALED */
            if (!seg_valid || !have_sym) { seterr(err, errlen, "DO_BIND_ADD_ADDR_IMM_SCALED without segment/symbol"); return MB_ERR_FORMAT; }
            mb_seg_map_t *s = &ctx->img->segs[seg_index];
            uint64_t addr = s->vmaddr + addr_off;
            int rc = do_bind_one(ctx, sym, addr, addend, kind == 1, type, failed, err, errlen);
            if (rc != MB_OK) return rc;
            if (kind == 2) ctx->lazy_bind_count++;
            addr_off += 8 + (uint64_t)imm * 8;
            break;
        }
        case 0xC0: { /* DO_BIND_ULEB_TIMES_SKIPPING_ULEB */
            if (!seg_valid || !have_sym) { seterr(err, errlen, "DO_BIND_ULEB_TIMES without segment/symbol"); return MB_ERR_FORMAT; }
            uint64_t count, skip;
            if (read_uleb(b, size, &pos, &count) || read_uleb(b, size, &pos, &skip)) {
                seterr(err, errlen, "bad uleb in DO_BIND_ULEB_TIMES"); return MB_ERR_FORMAT;
            }
            mb_seg_map_t *s = &ctx->img->segs[seg_index];
            for (uint64_t i = 0; i < count; i++) {
                int rc = do_bind_one(ctx, sym, s->vmaddr + addr_off, addend, kind == 1, type, failed, err, errlen);
                if (rc != MB_OK) return rc;
                if (kind == 2) ctx->lazy_bind_count++;
                addr_off += 8 + skip;
            }
            break;
        }
        default:
            seterr(err, errlen, "unknown bind opcode 0x%02x at offset %zu", op, pos - 1);
            return MB_ERR_FORMAT;
        }
    }
    return MB_OK;
}

static int process_rebase_stream(mb_link_ctx_t *ctx, uint32_t off, uint32_t size,
                                 char *err, size_t errlen) {
    if (size == 0) return MB_OK;
    if ((uint64_t)off + size > ctx->img->size) { seterr(err, errlen, "rebase stream out of bounds"); return MB_ERR_FORMAT; }
    const uint8_t *b = ctx->img->buf + off;
    size_t pos = 0;
    uint64_t seg_index = 0, addr_off = 0;
    int seg_valid = 0;
    int type = 1;
    while (pos < size) {
        uint8_t byte = b[pos++];
        uint8_t op = byte & 0xF0, imm = byte & 0x0F;
        switch (op) {
        case 0x00: return MB_OK; /* DONE */
        case 0x10: type = imm; (void)type; break;
        case 0x20: { seg_index = imm; uint64_t v; if (read_uleb(b, size, &pos, &v)) { seterr(err, errlen, "bad rebase uleb"); return MB_ERR_FORMAT; } addr_off = v;
            if (seg_index >= ctx->img->nsegs) { seterr(err, errlen, "rebase segment %llu out of range", (unsigned long long)seg_index); return MB_ERR_FORMAT; }
            seg_valid = 1; break; }
        case 0x30: { uint64_t v; if (read_uleb(b, size, &pos, &v) || !seg_valid) { seterr(err, errlen, "bad rebase ADD_ADDR"); return MB_ERR_FORMAT; } addr_off += v; break; }
        case 0x40: if (!seg_valid) { seterr(err, errlen, "bad rebase ADD_ADDR_IMM"); return MB_ERR_FORMAT; } addr_off += (uint64_t)imm * 8; break;
        case 0x50: /* DO_REBASE_IMM_TIMES */
            for (uint8_t i = 0; i < imm; i++) { ctx->rebase_count++; addr_off += 8; }
            break;
        case 0x60: { /* DO_REBASE_ULEB_TIMES */
            uint64_t count; if (read_uleb(b, size, &pos, &count)) { seterr(err, errlen, "bad rebase count"); return MB_ERR_FORMAT; }
            if (count > 0x10000000ULL || addr_off > 0x10000000000ULL) { seterr(err, errlen, "rebase count unreasonable"); return MB_ERR_FORMAT; }
            ctx->rebase_count += (size_t)count; addr_off += count * 8; break;
        }
        case 0x70: { /* DO_REBASE_ADD_ADDR_ULEB */
            uint64_t v; if (read_uleb(b, size, &pos, &v)) { seterr(err, errlen, "bad rebase add"); return MB_ERR_FORMAT; }
            ctx->rebase_count++; addr_off += 8 + v; break;
        }
        case 0x80: { /* DO_REBASE_ULEB_TIMES_SKIPPING_ULEB */
            uint64_t count, skip;
            if (read_uleb(b, size, &pos, &count) || read_uleb(b, size, &pos, &skip)) { seterr(err, errlen, "bad rebase skip"); return MB_ERR_FORMAT; }
            ctx->rebase_count += (size_t)count; addr_off += count * (8 + skip); break;
        }
        default:
            seterr(err, errlen, "unknown rebase opcode 0x%02x", op); return MB_ERR_FORMAT;
        }
    }
    return MB_OK;
}

/* ---------------------------------------------------------------- chained fixups */

typedef struct {
    char name[512];
    uint8_t weak;
} mb_chained_import_t;

static int process_chained_fixups(mb_link_ctx_t *ctx, char *err, size_t errlen) {
    const mb_image_t *img = ctx->img;
    if (!img->has_chained_fixups || img->chained_size == 0) return MB_OK;
    if ((uint64_t)img->chained_off + img->chained_size > img->size) {
        seterr(err, errlen, "chained fixups header out of file bounds"); return MB_ERR_FORMAT;
    }
    const uint8_t *fix = img->buf + img->chained_off;
    size_t fix_size = img->chained_size;
    if (fix_size < 28) { seterr(err, errlen, "chained fixups header too small"); return MB_ERR_FORMAT; }
    uint32_t starts_off = rd32(fix + 4);
    uint32_t imports_off = rd32(fix + 8);
    uint32_t symbols_off = rd32(fix + 12);
    uint32_t imports_count = rd32(fix + 16);
    uint32_t imports_format = rd32(fix + 20);
    uint32_t symbols_format = rd32(fix + 24);
    if (symbols_format != 0) {
        seterr(err, errlen, "chained fixups: compressed symbol pool (format %u) unsupported", symbols_format);
        return MB_ERR_FORMAT;
    }
    if (imports_count > 1000000) { seterr(err, errlen, "chained fixups: unreasonable import count"); return MB_ERR_FORMAT; }
    if ((uint64_t)imports_off >= fix_size || (uint64_t)symbols_off >= fix_size || (uint64_t)starts_off >= fix_size) {
        seterr(err, errlen, "chained fixups: offsets outside header"); return MB_ERR_FORMAT;
    }
    const char *strpool = (const char *)(fix + symbols_off);
    size_t strpool_size = fix_size - symbols_off;

    mb_chained_import_t *imports = calloc(imports_count ? imports_count : 1, sizeof(*imports));
    if (!imports) { seterr(err, errlen, "out of memory"); return MB_ERR_MAP; }
    size_t io = imports_off;
    for (uint32_t i = 0; i < imports_count; i++) {
        uint32_t name_off = 0;
        if (imports_format == 1 || imports_format == 2) {
            if (io + 4 > fix_size) { free(imports); seterr(err, errlen, "chained imports truncated"); return MB_ERR_FORMAT; }
            uint32_t v = rd32(fix + io); io += 4;
            name_off = v >> 9;
            imports[i].weak = (v >> 8) & 1;
            if (imports_format == 2) io += 4; /* addend */
        } else if (imports_format == 3) {
            if (io + 8 > fix_size) { free(imports); seterr(err, errlen, "chained imports truncated"); return MB_ERR_FORMAT; }
            uint64_t v = rd64(fix + io); io += 8;
            name_off = (uint32_t)(v >> 32);
            imports[i].weak = (v >> 16) & 1;
            io += 8; /* addend */
        } else {
            free(imports);
            seterr(err, errlen, "chained fixups: unsupported imports format %u", imports_format);
            return MB_ERR_FORMAT;
        }
        if (name_off >= strpool_size) {
            free(imports);
            seterr(err, errlen, "chained import %u name offset out of range", i);
            return MB_ERR_FORMAT;
        }
        size_t n = strnlen(strpool + name_off, strpool_size - name_off);
        if (n >= sizeof(imports[i].name)) n = sizeof(imports[i].name) - 1;
        memcpy(imports[i].name, strpool + name_off, n);
        imports[i].name[n] = 0;
    }

    int rc = MB_OK;
    uint64_t image_base = mb_image_base(img);
    const uint8_t *starts = fix + starts_off;
    size_t starts_size = fix_size - starts_off;
    if (starts_size < 4) { rc = MB_ERR_FORMAT; seterr(err, errlen, "starts_in_image truncated"); goto out; }
    uint32_t seg_count = rd32(starts);
    if (seg_count > img->nsegs) {
        seterr(err, errlen, "chained fixups: seg_count %u exceeds image segments %zu", seg_count, img->nsegs);
        rc = MB_ERR_FORMAT; goto out;
    }
    if (4 + (size_t)seg_count * 4 > starts_size) { rc = MB_ERR_FORMAT; seterr(err, errlen, "starts_in_image truncated"); goto out; }
    for (uint32_t si = 0; si < seg_count; si++) {
        uint32_t so = rd32(starts + 4 + (size_t)si * 4);
        if (so == 0) continue;
        if (so >= starts_size || so + 22 > starts_size) { rc = MB_ERR_FORMAT; seterr(err, errlen, "starts_in_segment %u truncated", si); goto out; }
        const uint8_t *ss = starts + so;
        uint16_t page_size = rd16(ss + 4);
        uint16_t ptr_format = rd16(ss + 6);
        uint64_t segment_offset = rd64(ss + 8);
        uint16_t page_count = rd16(ss + 20);
        if (page_size != 0x1000 && page_size != 0x4000) {
            seterr(err, errlen, "chained fixups: unsupported page size 0x%x", page_size);
            rc = MB_ERR_FORMAT; goto out;
        }
        if (ptr_format != 1 && ptr_format != 6) {
            seterr(err, errlen, "chained fixups: pointer format %u not supported (only DYLD_CHAINED_PTR_64/_64_OFFSET)", ptr_format);
            rc = MB_ERR_FORMAT; goto out;
        }
        if (22u + (size_t)page_count * 2 > starts_size - so) {
            seterr(err, errlen, "chained fixups: page_start table of segment %u out of bounds", si);
            rc = MB_ERR_FORMAT; goto out;
        }
        mb_seg_map_t *seg = &img->segs[si];
        for (uint16_t pg = 0; pg < page_count; pg++) {
            uint16_t ps = rd16(ss + 22 + (size_t)pg * 2);
            if (ps == 0xFFFF) continue;            /* DYLD_CHAINED_PTR_START_NONE */
            if (ps & 0x8000) {
                seterr(err, errlen, "chained fixups: multi-start chains (page_offset 0x%x) unsupported", ps);
                rc = MB_ERR_FORMAT; goto out;
            }
            uint64_t off = (uint64_t)pg * page_size + ps;
            uint64_t seg_base = seg->mapped ? seg->vmaddr : image_base + segment_offset;
            int guard = 0;
            for (;;) {
                uint64_t addr = seg_base + off;
                if (off >= seg->vmsize) {
                    seterr(err, errlen, "chained fixup at 0x%llx outside segment %s", (unsigned long long)addr, seg->segname);
                    rc = MB_ERR_FORMAT; goto out;
                }
                if (!mb_addr_in_image(img, addr, 8)) {
                    seterr(err, errlen, "chained fixup at 0x%llx outside mapped image", (unsigned long long)addr);
                    rc = MB_ERR_FORMAT; goto out;
                }
                uint64_t raw = rd64((const uint8_t *)(uintptr_t)addr);
                int is_bind = (int)(raw >> 63);
                uint64_t next = (raw >> 51) & 0xFFF;
                if (is_bind) {
                    uint32_t ordinal = (uint32_t)(raw & 0xFFFFFF);
                    if (ordinal >= imports_count) {
                        seterr(err, errlen, "chained bind ordinal %u >= imports_count %u", ordinal, imports_count);
                        rc = MB_ERR_FORMAT; goto out;
                    }
                    void *p = resolve_symbol(ctx, imports[ordinal].name, NULL);
                    if (!p) {
                        if (imports[ordinal].weak) p = NULL;
                        else { record_missing(ctx, imports[ordinal].name); rc = MB_ERR_SYMBOL; }
                    }
                    uint64_t v = (uint64_t)(uintptr_t)p;
                    rc = write_ptr(ctx, addr, v, err, errlen);
                    if (rc != MB_OK) goto out;
                    ctx->chained_fixups_count++;
                    if (!p && imports[ordinal].weak) ctx->weak_bind_count++;
                } else {
                    uint64_t target = raw & 0xFFFFFFFFFULL;      /* 36 bits */
                    uint64_t high8 = (raw >> 36) & 0xFFULL;
                    uint64_t v = target | (high8 << 56);
                    if (ptr_format == 6) v += image_base;         /* target is image-relative */
                    rc = write_ptr(ctx, addr, v, err, errlen);
                    if (rc != MB_OK) goto out;
                    ctx->rebase_count++;
                }
                if (next == 0) break;
                off += next * 4; /* stride is in 4-byte units for 64-bit formats */
                if (++guard > 1000000) {
                    seterr(err, errlen, "chained fixup chain too long (loop?)"); rc = MB_ERR_FORMAT; goto out;
                }
            }
        }
    }
    if (rc == MB_OK && ctx->missing_count > 0) rc = MB_ERR_SYMBOL;

out:
    free(imports);
    return rc;
}

/* ---------------------------------------------------------------- dylib loading */

int mb_link_add_dylib_file(mb_link_ctx_t *ctx, const char *path,
                           mb_image_t **out, char *err, size_t errlen) {
    if (ctx->nloaded >= MB_MAX_LOADED_DYLIBS) {
        seterr(err, errlen, "too many loaded dylibs (%d max)", MB_MAX_LOADED_DYLIBS);
        return MB_ERR_MAP;
    }
    mb_loaded_dylib_t *slot = &ctx->loaded[ctx->nloaded];
    memset(slot, 0, sizeof(*slot));
    int rc = mb_macho_open(path, &slot->img, err, errlen);
    if (rc != MB_OK) return rc;
    rc = mb_macho_map(&slot->img, err, errlen);
    if (rc != MB_OK) { mb_macho_close(&slot->img); return rc; }
    snprintf(slot->name, sizeof(slot->name), "%s", path);
    ctx->nloaded++;

    /* Link the dylib's own fixups with the current ctx, temporarily swapping img. */
    mb_image_t *saved = ctx->img;
    size_t saved_counts[4] = { ctx->bind_count, ctx->lazy_bind_count, ctx->weak_bind_count, ctx->chained_fixups_count };
    ctx->img = &slot->img;
    rc = mb_link_image(ctx, err, errlen);
    ctx->img = saved;
    ctx->bind_count = saved_counts[0]; ctx->lazy_bind_count = saved_counts[1];
    ctx->weak_bind_count = saved_counts[2]; ctx->chained_fixups_count = saved_counts[3];
    if (rc != MB_OK) {
        ctx->nloaded--;
        mb_macho_close(&slot->img);
        return rc;
    }
    if (out) *out = &slot->img;
    return MB_OK;
}

int mb_link_image(mb_link_ctx_t *ctx, char *err, size_t errlen) {
    mb_image_t *img = ctx->img;
    int failed = 0;
    int rc = MB_OK;

    if (img->has_dyld_info) {
        if ((rc = process_rebase_stream(ctx, img->rebase_off, img->rebase_size, err, errlen)) != MB_OK)
            return rc;
        if ((rc = process_bind_stream(ctx, img->bind_off, img->bind_size, 0, &failed, err, errlen)) != MB_OK)
            return rc;
        if ((rc = process_bind_stream(ctx, img->weak_bind_off, img->weak_bind_size, 1, &failed, err, errlen)) != MB_OK)
            return rc;
        if ((rc = process_bind_stream(ctx, img->lazy_bind_off, img->lazy_bind_size, 2, &failed, err, errlen)) != MB_OK)
            return rc;
    }
    if (img->has_chained_fixups) {
        rc = process_chained_fixups(ctx, err, errlen);
        if (rc != MB_OK && rc != MB_ERR_SYMBOL) return rc;
        if (rc == MB_ERR_SYMBOL) failed = 1;
    }
    if (failed || ctx->missing_count > 0) return MB_ERR_SYMBOL;
    return MB_OK;
}

void mb_link_ctx_free(mb_link_ctx_t *ctx) {
    if (!ctx) return;
    for (size_t i = 0; i < ctx->nloaded; i++)
        mb_macho_close(&ctx->loaded[i].img);
    ctx->nloaded = 0;
}
