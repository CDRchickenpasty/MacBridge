/*
 * macho.c — Mach-O parser and in-process loader (Milestone 1).
 *
 * Responsibilities:
 *  - parse thin and universal Mach-O files, select the x86-64 slice
 *  - validate header, load commands, segment file ranges
 *  - map segments at their preferred vmaddr without clobbering host memory
 *  - understand both LC_MAIN and LC_UNIXTHREAD entry semantics
 *  - validate the entry point lies in an executable mapped segment
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/mman.h>

#include "macho.h"

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

typedef struct {
    uint32_t magic;
    uint32_t cputype;
    uint32_t cpusubtype;
    uint32_t filetype;
    uint32_t ncmds;
    uint32_t sizeofcmds;
    uint32_t flags;
    uint32_t reserved;
} mach_header_64_t;

typedef struct { uint32_t cmd, cmdsize; } load_command_t;

typedef struct {
    uint32_t cmd, cmdsize;
    char segname[16];
    uint64_t vmaddr, vmsize;
    uint64_t fileoff, filesize;
    uint32_t maxprot, initprot;
    uint32_t nsects, flags;
} segment_command_64_t;

typedef struct {
    uint32_t cmd, cmdsize;
    uint32_t name_off;
    uint32_t timestamp;
    uint32_t cur_version, compat_version;
} dylib_command_t;

typedef struct {
    uint32_t cmd, cmdsize;
    uint64_t entryoff, stacksize;
} entry_point_command_t;

typedef struct {
    uint32_t cmd, cmdsize;
    uint32_t offset, size;
} linkedit_data_command_t;

typedef struct {
    uint32_t cmd, cmdsize;
    uint32_t symoff, nsyms, stroff, strsize;
} symtab_command_t;

typedef struct {
    uint32_t cmd, cmdsize;
    uint32_t rebase_off, rebase_size;
    uint32_t bind_off, bind_size;
    uint32_t weak_bind_off, weak_bind_size;
    uint32_t lazy_bind_off, lazy_bind_size;
    uint32_t export_off, export_size;
} dyld_info_command_t;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static uint64_t be64(const uint8_t *p) {
    return ((uint64_t)be32(p) << 32) | be32(p + 4);
}

static void seterr(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) return;
    va_list ap; va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static const char *arch_from_cpu(uint32_t c) {
    switch (c & CPU_TYPE_MASK) {
        case CPU_TYPE_X86_64: return "x86_64";
        case CPU_TYPE_ARM64: return "arm64";
        default: return "unknown";
    }
}

/* ARM64 thread state (arm_thread_state64_t) field count: x0-x30, fp, lr,
 * sp, pc, cpsr = 34 64-bit words (x29/x30 are fp/lr; count=68 uint32). */
static void copy_arm_thread_state(mb_thread_state_t *t, const uint8_t *st) {
    for (int k = 0; k < 29; k++) t->x[k] = rd64(st + (size_t)k * 8);
    t->x[29] = rd64(st + 29 * 8);
    t->x[30] = rd64(st + 30 * 8);
    t->sp = rd64(st + 31 * 8);
    t->pc = rd64(st + 32 * 8);
    t->cpsr = rd32(st + 33 * 8);
}

static uint64_t round_page(uint64_t v) { return (v + 0xfffULL) & ~0xfffULL; }

static int prot_of(uint32_t mach_prot) {
    int p = 0;
    if (mach_prot & 1) p |= PROT_READ;
    if (mach_prot & 2) p |= PROT_WRITE;
    if (mach_prot & 4) p |= PROT_EXEC;
    return p;
}

static int is_pagezero(const mb_seg_map_t *s) {
    return strcmp(s->segname, "__PAGEZERO") == 0;
}

int mb_macho_open(const char *path, mb_image_t *img, char *err, size_t errlen) {
    memset(img, 0, sizeof(*img));
    img->fd = -1;
    snprintf(img->path, sizeof(img->path), "%s", path);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { seterr(err, errlen, "open %s: %s", path, strerror(errno)); return MB_ERR_IO; }
    struct stat st;
    if (fstat(fd, &st) != 0) { seterr(err, errlen, "fstat: %s", strerror(errno)); close(fd); return MB_ERR_IO; }
    if (st.st_size < 32) {
        seterr(err, errlen, "file is too small to be a Mach-O (%lld bytes)", (long long)st.st_size);
        close(fd); return MB_ERR_FORMAT;
    }
    img->fd = fd;
    img->size = (size_t)st.st_size;
    img->buf = mmap(NULL, img->size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (img->buf == MAP_FAILED) { seterr(err, errlen, "mmap: %s", strerror(errno)); close(fd); img->fd = -1; return MB_ERR_IO; }

    uint8_t *slice = img->buf;
    uint32_t bmagic = be32(img->buf);
    if (bmagic == FAT_MAGIC || bmagic == FAT_MAGIC_64) {
        uint32_t nfat = be32(img->buf + 4);
        if (nfat == 0 || nfat > MB_MAX_SLICES) {
            seterr(err, errlen, "universal binary has invalid slice count %u", nfat);
            return MB_ERR_FORMAT;
        }
        size_t entsz = (bmagic == FAT_MAGIC) ? 20 : 32;
        size_t off = 8;
        int chosen = -1;
        int saw_x86 = 0;
        for (uint32_t i = 0; i < nfat; i++, off += entsz) {
            if (off + entsz > img->size) { seterr(err, errlen, "truncated universal header"); return MB_ERR_FORMAT; }
            uint32_t cpu = be32(img->buf + off);
            uint32_t sub = be32(img->buf + off + 4);
            uint64_t foff, fsize;
            if (bmagic == FAT_MAGIC) {
                foff = be32(img->buf + off + 8);
                fsize = be32(img->buf + off + 12);
            } else {
                foff = be64(img->buf + off + 8);
                fsize = be64(img->buf + off + 16);
            }
            if (foff > img->size || fsize > img->size - foff) {
                seterr(err, errlen, "universal slice %u out of file bounds", i);
                return MB_ERR_FORMAT;
            }
            mb_slice_t *s = &img->slices[img->nslices++];
            s->cputype = cpu; s->cpusubtype = sub; s->offset = foff; s->size = fsize;
            if (cpu == CPU_TYPE_ARM64) chosen = (int)i;
            if (cpu == CPU_TYPE_X86_64) saw_x86 = 1;
        }
        if (chosen < 0) {
            if (saw_x86)
                seterr(err, errlen, "universal binary has only an x86-64 slice (MacBridge targets ARM64 Apple Silicon binaries)");
            else
                seterr(err, errlen, "universal binary has no arm64 slice");
            return MB_ERR_ARCH;
        }
        img->slice_off = img->slices[chosen].offset;
        slice = img->buf + img->slice_off;
    }

    uint32_t smagic = rd32(slice);
    if (smagic != MH_MAGIC_64) {
        seterr(err, errlen, "not a 64-bit little-endian Mach-O (magic 0x%08x)", smagic);
        return MB_ERR_FORMAT;
    }
    mach_header_64_t h;
    memcpy(&h, slice, sizeof(h));
    img->cputype = h.cputype;
    img->cpusubtype = h.cpusubtype;
    img->filetype = h.filetype;
    img->ncmds = h.ncmds;
    img->arch_name = arch_from_cpu(h.cputype);

    if (h.cputype != CPU_TYPE_ARM64) {
        if (h.cputype == CPU_TYPE_X86_64)
            seterr(err, errlen, "x86-64 Mach-O: MacBridge targets ARM64 Apple Silicon binaries (no Intel backend)");
        else
            seterr(err, errlen, "unsupported Mach-O CPU type 0x%08x (%s)", h.cputype, img->arch_name);
        return MB_ERR_ARCH;
    }
    if (h.ncmds == 0 || h.ncmds > 4096 || h.sizeofcmds > img->size) {
        seterr(err, errlen, "invalid load command count/size (ncmds=%u sizeofcmds=%u)", h.ncmds, h.sizeofcmds);
        return MB_ERR_FORMAT;
    }
    uint64_t cmds_start = img->slice_off + sizeof(mach_header_64_t);
    if (cmds_start + h.sizeofcmds > img->size) {
        seterr(err, errlen, "load commands exceed file size");
        return MB_ERR_FORMAT;
    }
    const uint8_t *cur = img->buf + cmds_start;
    const uint8_t *end = cur + h.sizeofcmds;

    size_t seg_cap = 16;
    img->segs = calloc(seg_cap, sizeof(mb_seg_map_t));
    if (!img->segs) { seterr(err, errlen, "out of memory"); return MB_ERR_MAP; }
    img->nsegs = 0;

    int have_main = 0, have_thread = 0;

    for (uint32_t i = 0; i < h.ncmds; i++) {
        if (cur + sizeof(load_command_t) > end) {
            seterr(err, errlen, "truncated load command %u", i); return MB_ERR_FORMAT;
        }
        load_command_t lc;
        memcpy(&lc, cur, sizeof(lc));
        if (lc.cmdsize < sizeof(load_command_t) || cur + lc.cmdsize > end) {
            seterr(err, errlen, "load command %u has invalid cmdsize %u", i, lc.cmdsize);
            return MB_ERR_FORMAT;
        }
        switch (lc.cmd) {
        case LC_SEGMENT_64: {
            if (lc.cmdsize < sizeof(segment_command_64_t)) {
                seterr(err, errlen, "LC_SEGMENT_64 too small"); return MB_ERR_FORMAT;
            }
            segment_command_64_t sc; memcpy(&sc, cur, sizeof(sc));
            if (img->nsegs == seg_cap) {
                seg_cap *= 2;
                mb_seg_map_t *n = realloc(img->segs, seg_cap * sizeof(mb_seg_map_t));
                if (!n) { seterr(err, errlen, "out of memory"); return MB_ERR_MAP; }
                img->segs = n;
                memset(img->segs + img->nsegs, 0, (seg_cap - img->nsegs) * sizeof(mb_seg_map_t));
            }
            mb_seg_map_t *s = &img->segs[img->nsegs++];
            memcpy(s->segname, sc.segname, 16);
            s->segname[16] = 0;
            s->vmaddr = sc.vmaddr; s->vmsize = sc.vmsize;
            s->fileoff = sc.fileoff; s->filesize = sc.filesize;
            s->maxprot = sc.maxprot; s->initprot = sc.initprot;
            s->mapped = 0;
            if (sc.filesize > 0) {
                if (sc.fileoff > img->size || sc.filesize > img->size - sc.fileoff) {
                    seterr(err, errlen, "segment %s file range [0x%llx,+0x%llx) exceeds file size 0x%zx",
                           s->segname, (unsigned long long)sc.fileoff,
                           (unsigned long long)sc.filesize, img->size);
                    return MB_ERR_FORMAT;
                }
            }
            if (!is_pagezero(s) && (s->fileoff & 0xfff)) {
                seterr(err, errlen, "segment %s fileoff 0x%llx is not page aligned",
                       s->segname, (unsigned long long)s->fileoff);
                return MB_ERR_FORMAT;
            }
            break;
        }
        case LC_LOAD_DYLIB:
        case LC_LOAD_WEAK_DYLIB:
        case LC_REEXPORT_DYLIB: {
            if (lc.cmdsize < sizeof(dylib_command_t)) {
                seterr(err, errlen, "dylib load command too small"); return MB_ERR_FORMAT;
            }
            dylib_command_t dc; memcpy(&dc, cur, sizeof(dc));
            if (img->ndylibs < MB_MAX_DYLIBS) {
                mb_dylib_t *d = &img->dylibs[img->ndylibs++];
                memset(d, 0, sizeof(*d));
                if (dc.name_off < lc.cmdsize)
                    snprintf(d->name, sizeof(d->name), "%s", (const char *)cur + dc.name_off);
                d->timestamp = dc.timestamp;
                d->cur_version = dc.cur_version;
                d->compat_version = dc.compat_version;
            }
            break;
        }
        case LC_MAIN: {
            if (lc.cmdsize < sizeof(entry_point_command_t)) {
                seterr(err, errlen, "LC_MAIN too small"); return MB_ERR_FORMAT;
            }
            entry_point_command_t ec; memcpy(&ec, cur, sizeof(ec));
            img->entry_kind = MB_ENTRY_MAIN;
            img->entry_fileoff = ec.entryoff;
            have_main = 1;
            break;
        }
        case LC_UNIXTHREAD:
        case LC_THREAD: {
            /* struct thread_command { cmd, cmdsize, flavor, count, state... } */
            if (lc.cmdsize < 16) { seterr(err, errlen, "thread command too small"); return MB_ERR_FORMAT; }
            uint32_t flavor = rd32(cur + 8);
            uint32_t count = rd32(cur + 12);
            if (flavor == X86_THREAD_STATE64 && count >= X86_THREAD_STATE64_COUNT &&
                lc.cmdsize >= 16 + 168) {
                const uint8_t *st = cur + 16;
                uint64_t *f = (uint64_t *)&img->thread;
                for (int k = 0; k < 21; k++) {
                    uint64_t v = rd64(st + (size_t)k * 8);
                    memcpy((uint8_t *)f + (size_t)k * 8, &v, 8);
                }
                img->entry_kind = MB_ENTRY_UNIXTHREAD;
                have_thread = 1;
            } else if (flavor == ARM_THREAD_STATE64 && count >= ARM_THREAD_STATE64_COUNT &&
                       lc.cmdsize >= 16 + 272) {
                copy_arm_thread_state(&img->thread, cur + 16);
                img->entry_kind = MB_ENTRY_UNIXTHREAD;
                have_thread = 1;
            }
            break;
        }
        case LC_SYMTAB: {
            if (lc.cmdsize < sizeof(symtab_command_t)) { seterr(err, errlen, "LC_SYMTAB too small"); return MB_ERR_FORMAT; }
            symtab_command_t sc; memcpy(&sc, cur, sizeof(sc));
            img->symoff = sc.symoff; img->nsyms = sc.nsyms;
            img->stroff = sc.stroff; img->strsize = sc.strsize;
            img->has_symtab = 1;
            break;
        }
        case LC_DYLD_INFO:
        case LC_DYLD_INFO_ONLY: {
            if (lc.cmdsize < sizeof(dyld_info_command_t)) { seterr(err, errlen, "LC_DYLD_INFO too small"); return MB_ERR_FORMAT; }
            dyld_info_command_t di; memcpy(&di, cur, sizeof(di));
            img->rebase_off = di.rebase_off; img->rebase_size = di.rebase_size;
            img->bind_off = di.bind_off; img->bind_size = di.bind_size;
            img->weak_bind_off = di.weak_bind_off; img->weak_bind_size = di.weak_bind_size;
            img->lazy_bind_off = di.lazy_bind_off; img->lazy_bind_size = di.lazy_bind_size;
            img->exports_off = di.export_off; img->exports_size = di.export_size;
            img->has_dyld_info = 1;
            break;
        }
        case LC_DYLD_CHAINED_FIXUPS: {
            if (lc.cmdsize < sizeof(linkedit_data_command_t)) { seterr(err, errlen, "chained fixups command too small"); return MB_ERR_FORMAT; }
            linkedit_data_command_t l; memcpy(&l, cur, sizeof(l));
            img->chained_off = l.offset; img->chained_size = l.size;
            img->has_chained_fixups = 1;
            break;
        }
        case LC_DYLD_EXPORTS_TRIE: {
            if (lc.cmdsize < sizeof(linkedit_data_command_t)) { seterr(err, errlen, "exports trie command too small"); return MB_ERR_FORMAT; }
            linkedit_data_command_t l; memcpy(&l, cur, sizeof(l));
            img->exports_off = l.offset; img->exports_size = l.size;
            break;
        }
        case LC_UUID: {
            if (lc.cmdsize >= 24) {
                for (int k = 0; k < 4; k++) img->uuid[k] = rd32(cur + 8 + k * 4);
                img->has_uuid = 1;
            }
            break;
        }
        default: break;
        }
        cur += lc.cmdsize;
    }
    (void)have_main; (void)have_thread;
    if (img->nsegs == 0) { seterr(err, errlen, "no LC_SEGMENT_64 commands"); return MB_ERR_FORMAT; }
    if (img->entry_kind == MB_ENTRY_NONE)
        seterr(err, errlen, "no LC_MAIN or LC_UNIXTHREAD entry point (is this a dylib?)");
    /* Mach-O offsets are slice-relative: make every stored offset absolute in
     * the file so segment mapping, linking and symbol lookup agree. */
    if (img->slice_off) {
        uint64_t d = img->slice_off;
        for (size_t i = 0; i < img->nsegs; i++) {
            if (!is_pagezero(&img->segs[i])) img->segs[i].fileoff += d;
        }
        if (img->entry_kind == MB_ENTRY_MAIN) img->entry_fileoff += d;
        img->symoff += (uint32_t)d; img->stroff += (uint32_t)d;
        if (img->rebase_size) img->rebase_off += (uint32_t)d;
        if (img->bind_size) img->bind_off += (uint32_t)d;
        if (img->weak_bind_size) img->weak_bind_off += (uint32_t)d;
        if (img->lazy_bind_size) img->lazy_bind_off += (uint32_t)d;
        if (img->exports_size) img->exports_off += (uint32_t)d;
        if (img->chained_size) img->chained_off += (uint32_t)d;
    }
    return MB_OK;
}

mb_seg_map_t *mb_segment_for_vmaddr(mb_image_t *img, uint64_t addr) {
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (is_pagezero(s)) continue;
        if (addr >= s->vmaddr && addr < s->vmaddr + s->vmsize) return s;
    }
    return NULL;
}

mb_seg_map_t *mb_segment_for_fileoff(mb_image_t *img, uint64_t off) {
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (is_pagezero(s)) continue;
        if (off >= s->fileoff && off < s->fileoff + s->filesize) return s;
    }
    return NULL;
}

int mb_addr_in_image(const mb_image_t *img, uint64_t addr, size_t len) {
    for (size_t i = 0; i < img->nsegs; i++) {
        const mb_seg_map_t *s = &img->segs[i];
        if (is_pagezero(s)) continue;
        if (addr >= s->vmaddr && addr + len <= s->vmaddr + s->vmsize) return 1;
    }
    return 0;
}

uint64_t mb_image_base(const mb_image_t *img) {
    uint64_t lo = UINT64_MAX;
    for (size_t i = 0; i < img->nsegs; i++) {
        const mb_seg_map_t *s = &img->segs[i];
        if (is_pagezero(s)) continue;
        if (s->vmaddr < lo) lo = s->vmaddr;
    }
    return lo;
}

int mb_macho_map(mb_image_t *img, char *err, size_t errlen) {
    if (img->cputype != CPU_TYPE_ARM64) {
        seterr(err, errlen, "cannot map non-arm64 image (target is ARM64)");
        return MB_ERR_ARCH;
    }
    /* Collect mapped segments and their span. */
    uint64_t lo = UINT64_MAX, hi = 0;
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (is_pagezero(s) || s->vmsize == 0) continue;
        if (s->vmaddr == 0) { seterr(err, errlen, "segment %s at address 0", s->segname); return MB_ERR_MAP; }
        if (s->vmaddr < lo) lo = s->vmaddr;
        if (s->vmaddr + s->vmsize > hi) hi = s->vmaddr + s->vmsize;
    }
    if (lo == UINT64_MAX || lo >= hi) { seterr(err, errlen, "no mappable segments"); return MB_ERR_MAP; }
    /* Reject overlapping segments in the file itself. */
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *a = &img->segs[i];
        if (is_pagezero(a) || a->vmsize == 0) continue;
        for (size_t j = i + 1; j < img->nsegs; j++) {
            mb_seg_map_t *b = &img->segs[j];
            if (is_pagezero(b) || b->vmsize == 0) continue;
            if (a->vmaddr < b->vmaddr + b->vmsize && b->vmaddr < a->vmaddr + a->vmsize) {
                seterr(err, errlen, "segments %s and %s overlap", a->segname, b->segname);
                return MB_ERR_FORMAT;
            }
        }
    }
    uint64_t span = round_page(hi - lo);
    /* Reserve the whole range at its preferred address. Never overwrite. */
    void *res = mmap((void *)(uintptr_t)lo, span, PROT_NONE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (res == MAP_FAILED) {
        if (errno == EEXIST)
            seterr(err, errlen, "preferred address range [0x%llx,0x%llx) is already mapped on the host",
                   (unsigned long long)lo, (unsigned long long)hi);
        else
            seterr(err, errlen, "reserve 0x%llx..0x%llx: %s",
                   (unsigned long long)lo, (unsigned long long)hi, strerror(errno));
        return (errno == EEXIST) ? MB_ERR_OVERLAP : MB_ERR_MAP;
    }
    if ((uintptr_t)res != lo) {
        munmap(res, span);
        seterr(err, errlen, "kernel ignored MAP_FIXED_NOREPLACE (got 0x%llx, wanted 0x%llx)",
               (unsigned long long)(uintptr_t)res, (unsigned long long)lo);
        return MB_ERR_MAP;
    }
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (is_pagezero(s) || s->vmsize == 0) continue;
        int prot = prot_of(s->initprot);
        if (s->filesize > 0) {
            uint64_t maplen = round_page(s->filesize);
            uint64_t maxlen = round_page(s->vmsize);
            if (maplen > maxlen) maplen = maxlen;
            void *p = mmap((void *)(uintptr_t)s->vmaddr, maplen, prot,
                           MAP_PRIVATE | MAP_FIXED, img->fd, (off_t)s->fileoff);
            if (p == MAP_FAILED) {
                seterr(err, errlen, "map segment %s file part at 0x%llx: %s",
                       s->segname, (unsigned long long)s->vmaddr, strerror(errno));
                return MB_ERR_MAP;
            }
            /* Zero bytes between filesize and end of page (only if writable map needed). */
            uint64_t data_end = s->vmaddr + s->filesize;
            uint64_t page_end = round_page(data_end);
            if (page_end > data_end && page_end <= s->vmaddr + maplen && s->vmsize > s->filesize) {
                int added = 0;
                if (!(prot & PROT_WRITE)) { mprotect((void *)(uintptr_t)s->vmaddr, maplen, prot | PROT_WRITE); added = 1; }
                memset((void *)(uintptr_t)data_end, 0, (size_t)(page_end - data_end));
                if (added) mprotect((void *)(uintptr_t)s->vmaddr, maplen, prot);
            }
        }
        if (s->vmsize > s->filesize) {
            uint64_t zstart = round_page(s->vmaddr + s->filesize);
            uint64_t zend = round_page(s->vmaddr + s->vmsize);
            if (zend > zstart) {
                void *z = mmap((void *)(uintptr_t)zstart, zend - zstart, prot,
                               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
                if (z == MAP_FAILED) {
                    seterr(err, errlen, "map segment %s zero-fill at 0x%llx: %s",
                           s->segname, (unsigned long long)zstart, strerror(errno));
                    return MB_ERR_MAP;
                }
            }
        }
        s->mapped = 1;
    }

    /* Resolve and validate the entry point. */
    if (img->entry_kind == MB_ENTRY_MAIN) {
        mb_seg_map_t *s = mb_segment_for_fileoff(img, img->entry_fileoff);
        if (!s || !s->mapped) {
            seterr(err, errlen, "LC_MAIN entryoff 0x%llx is outside every mapped segment",
                   (unsigned long long)img->entry_fileoff);
            return MB_ERR_ENTRY;
        }
        if (!(s->initprot & 4)) {
            seterr(err, errlen, "LC_MAIN entry lies in non-executable segment %s", s->segname);
            return MB_ERR_ENTRY;
        }
        uint64_t eaddr = s->vmaddr + (img->entry_fileoff - s->fileoff);
        if (eaddr >= s->vmaddr + s->filesize) {
            seterr(err, errlen, "LC_MAIN entry 0x%llx is outside segment %s file data",
                   (unsigned long long)eaddr, s->segname);
            return MB_ERR_ENTRY;
        }
        img->entry = eaddr;
    } else if (img->entry_kind == MB_ENTRY_UNIXTHREAD) {
        uint64_t rip = img->thread.pc ? img->thread.pc : img->thread.rip;
        mb_seg_map_t *s = mb_segment_for_vmaddr(img, rip);
        if (!s || !s->mapped || !(s->initprot & 4)) {
            seterr(err, errlen, "LC_UNIXTHREAD rip 0x%llx is not in an executable mapped segment",
                   (unsigned long long)rip);
            return MB_ERR_ENTRY;
        }
        img->entry = rip;
    } else {
        seterr(err, errlen, "no entry point (no LC_MAIN / LC_UNIXTHREAD)");
        return MB_ERR_ENTRY;
    }
    return MB_OK;
}

void mb_macho_close(mb_image_t *img) {
    if (!img) return;
    if (img->segs) {
        for (size_t i = 0; i < img->nsegs; i++) {
            mb_seg_map_t *s = &img->segs[i];
            if (s->mapped && s->vmsize > 0) {
                uint64_t span = round_page(s->vmsize);
                munmap((void *)(uintptr_t)s->vmaddr, span);
            }
        }
        free(img->segs);
    }
    if (img->buf && img->buf != MAP_FAILED) munmap(img->buf, img->size);
    if (img->fd >= 0) close(img->fd);
    memset(img, 0, sizeof(*img));
    img->fd = -1;
}

static uint64_t g_stack_lo = 0, g_stack_hi = 0;

void mb_stack_bounds(uint64_t *lo, uint64_t *hi) {
    if (lo) *lo = g_stack_lo;
    if (hi) *hi = g_stack_hi;
}

/* Restore bounds saved before a nested mb_a64_run (agent D
 * ObjC bridge re-entry): the suspended outer engine must keep
 * accepting addresses on its own stack after the nested guest
 * IMP returns. */
void mb_stack_set_bounds(uint64_t lo, uint64_t hi) {
    g_stack_lo = lo;
    g_stack_hi = hi;
}

int mb_build_stack(int argc, char **argv, char **envp,
                   uint64_t *sp_out, uint64_t *argv_out, uint64_t *envp_out,
                   uint64_t *apple_out, char *err, size_t errlen) {
    size_t total = 16384;
    for (int i = 0; i < argc; i++) total += strlen(argv[i]) + 1;
    size_t nenv = 0;
    if (envp) while (envp[nenv]) nenv++;
    for (size_t i = 0; i < nenv; i++) total += strlen(envp[i]) + 1;
    total = round_page(total);
    void *m = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) { seterr(err, errlen, "stack mmap: %s", strerror(errno)); return MB_ERR_MAP; }
    uint8_t *top = (uint8_t *)m + total;

    uint64_t *argv_ptrs = calloc((size_t)argc + 1, sizeof(uint64_t));
    uint64_t *env_ptrs = calloc(nenv + 1, sizeof(uint64_t));
    if (!argv_ptrs || !env_ptrs) { free(argv_ptrs); free(env_ptrs); munmap(m, total); return MB_ERR_MAP; }

    for (int i = argc - 1; i >= 0; i--) {
        size_t l = strlen(argv[i]) + 1;
        top -= l;
        memcpy(top, argv[i], l);
        argv_ptrs[i] = (uintptr_t)top;
    }
    for (int i = (int)nenv - 1; i >= 0; i--) {
        size_t l = strlen(envp[i]) + 1;
        top -= l;
        memcpy(top, envp[i], l);
        env_ptrs[i] = (uintptr_t)top;
    }
    /* Number of 8-byte slots pushed: argc + argv[] + envp[] + apple[] */
    size_t slots = 1 + ((size_t)argc + 1) + (nenv + 1) + 1;
    uintptr_t sp_addr = (uintptr_t)top & ~(uintptr_t)0xf;
    if ((sp_addr - slots * 8) & 0xf) sp_addr -= 8;
    uint64_t *sp = (uint64_t *)sp_addr;

    *--sp = 0; /* apple[0] = NULL */
    uint64_t apple = (uintptr_t)sp;
    for (size_t i = nenv + 1; i > 0; i--) *--sp = env_ptrs[i - 1];
    uint64_t envp_addr = (uintptr_t)sp;
    for (int i = argc + 1; i > 0; i--) *--sp = argv_ptrs[i - 1];
    uint64_t argv_addr = (uintptr_t)sp;
    *--sp = (uint64_t)argc;

    *sp_out = (uintptr_t)sp;
    *argv_out = argv_addr;
    *envp_out = envp_addr;
    *apple_out = apple;
    g_stack_lo = (uintptr_t)m;
    g_stack_hi = (uintptr_t)m + total;
    free(argv_ptrs);
    free(env_ptrs);
    return MB_OK;
}
