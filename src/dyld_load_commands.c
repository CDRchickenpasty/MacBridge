/*
 * dyld_load_commands.c — Mach-O load-command parser for the dyld image graph.
 *
 * Owned by agent B. Compiled through dyld.c's unity include so the shared
 * Makefile and tests/run.sh need no edits (see registration requests).
 * It re-reads the load commands from img->buf because macho.c keeps only
 * segments/dylib names, not sections, rpaths or LC_ID_DYLIB.
 */
#ifndef MB_DYLD_LOAD_COMMANDS_C
#define MB_DYLD_LOAD_COMMANDS_C

#define MB_LC_REQ_DYLD 0x80000000U
#define MB_LC_SYMTAB 0x02U
#define MB_LC_UNIXTHREAD 0x05U
#define MB_LC_DYSYMTAB 0x0bU
#define MB_LC_LOAD_DYLIB 0x0cU
#define MB_LC_ID_DYLIB 0x0dU
#define MB_LC_LOAD_WEAK_DYLIB (0x18U | MB_LC_REQ_DYLD)
#define MB_LC_SEGMENT_64 0x19U
#define MB_LC_RPATH (0x1cU | MB_LC_REQ_DYLD)
#define MB_LC_REEXPORT_DYLIB (0x1fU | MB_LC_REQ_DYLD)
#define MB_LC_LAZY_LOAD_DYLIB 0x20U
#define MB_LC_DYLD_INFO 0x22U
#define MB_LC_DYLD_INFO_ONLY (0x22U | MB_LC_REQ_DYLD)
#define MB_LC_LOAD_UPWARD_DYLIB (0x23U | MB_LC_REQ_DYLD)
#define MB_LC_VERSION_MIN_MACOSX 0x24U
#define MB_LC_VERSION_MIN_IPHONEOS 0x25U
#define MB_LC_MAIN (0x28U | MB_LC_REQ_DYLD)
#define MB_LC_BUILD_VERSION 0x32U
#define MB_LC_DYLD_EXPORTS_TRIE (0x33U | MB_LC_REQ_DYLD)
#define MB_LC_DYLD_CHAINED_FIXUPS (0x34U | MB_LC_REQ_DYLD)
#define MB_LC_THREAD 0x04U

#define MB_SEGMENT_CMD_SIZE 72U
#define MB_SECTION_CMD_SIZE 80U
#define MB_DYLIB_CMD_SIZE 24U

#define MB_DYLD_MAX_RPATHS 16
#define MB_DYLD_MAX_SECTIONS 1024
#define MB_DYLD_MAX_UNHANDLED 16

/* Segment/section flags relevant to the self-check. */
#define MB_SECTION_TYPE_MASK 0xffU
#define MB_SECTION_TYPE_NON_LAZY_SYMBOL_POINTERS 0x6U
#define MB_SECTION_TYPE_LAZY_SYMBOL_POINTERS 0x7U
#define MB_SECTION_TYPE_MOD_INIT_FUNC_POINTERS 0x9U
#define MB_SECTION_TYPE_MOD_TERM_FUNC_POINTERS 0xaU

/* mb_trie_lookup() export flags (dyld <mach-o/loader.h>). */
#define MB_EXPORT_KIND_MASK 0x3U
#define MB_EXPORT_KIND_REGULAR 0x0U
#define MB_EXPORT_KIND_THREAD_LOCAL 0x1U
#define MB_EXPORT_KIND_ABSOLUTE 0x2U
#define MB_EXPORT_WEAK_DEFINITION 0x04U
#define MB_EXPORT_REEXPORT 0x08U
#define MB_EXPORT_STUB_AND_RESOLVER 0x10U

static int dyld_parse_load_commands(const mb_image_t *img, mb_dyld_lc_t *lc,
                                    int verbose, char *err, size_t errlen);
static void dyld_lc_free(mb_dyld_lc_t *lc);
static int dyld_lc_exports(const mb_dyld_lc_t *lc, uint32_t *off, uint32_t *size);
static mb_dyld_section_t *dyld_lc_find_section_any(mb_dyld_lc_t *lc,
                                                  const char *sect);

static int dyld_slice_range_ok(const mb_image_t *img, uint32_t raw_off,
                              uint32_t raw_size) {
    uint64_t off = (uint64_t)img->slice_off + raw_off;
    if (off > img->size) return 0;
    if ((uint64_t)raw_size > (uint64_t)img->size - off) return 0;
    return 1;
}

static const char *dyld_lc_name(uint32_t cmd) {
    switch (cmd) {
    case MB_LC_SEGMENT_64: return "LC_SEGMENT_64";
    case MB_LC_SYMTAB: return "LC_SYMTAB";
    case MB_LC_DYSYMTAB: return "LC_DYSYMTAB";
    case MB_LC_LOAD_DYLIB: return "LC_LOAD_DYLIB";
    case MB_LC_LOAD_WEAK_DYLIB: return "LC_LOAD_WEAK_DYLIB";
    case MB_LC_REEXPORT_DYLIB: return "LC_REEXPORT_DYLIB";
    case MB_LC_LOAD_UPWARD_DYLIB: return "LC_LOAD_UPWARD_DYLIB";
    case MB_LC_LAZY_LOAD_DYLIB: return "LC_LAZY_LOAD_DYLIB";
    case MB_LC_ID_DYLIB: return "LC_ID_DYLIB";
    case MB_LC_RPATH: return "LC_RPATH";
    case MB_LC_BUILD_VERSION: return "LC_BUILD_VERSION";
    case MB_LC_VERSION_MIN_MACOSX: return "LC_VERSION_MIN_MACOSX";
    case MB_LC_VERSION_MIN_IPHONEOS: return "LC_VERSION_MIN_IPHONEOS";
    case MB_LC_DYLD_INFO: return "LC_DYLD_INFO";
    case MB_LC_DYLD_INFO_ONLY: return "LC_DYLD_INFO_ONLY";
    case MB_LC_DYLD_CHAINED_FIXUPS: return "LC_DYLD_CHAINED_FIXUPS";
    case MB_LC_DYLD_EXPORTS_TRIE: return "LC_DYLD_EXPORTS_TRIE";
    case MB_LC_MAIN: return "LC_MAIN";
    case MB_LC_UNIXTHREAD: return "LC_UNIXTHREAD";
    case MB_LC_THREAD: return "LC_THREAD";
    default: return NULL;
    }
}

static int dyld_lc_unhandled(mb_dyld_lc_t *lc, uint32_t cmd) {
    if (lc->nunhandled < MB_DYLD_MAX_UNHANDLED) {
        lc->unhandled[lc->nunhandled++] = cmd;
        return 1;
    }
    lc->unhandled_overflow++;
    return 0;
}

static int dyld_lc_add_dep(mb_dyld_lc_t *lc, const char *name, uint32_t kind,
                           uint32_t timestamp, uint32_t cur, uint32_t compat,
                           char *err, size_t errlen) {
    if (lc->ndeps >= MB_MAX_DYLIBS) {
        seterr(err, errlen, "too many dylib load commands (> %u)", (unsigned)MB_MAX_DYLIBS);
        return MB_ERR_FORMAT;
    }
    mb_dyld_dep_t *d = &lc->deps[lc->ndeps++];
    memset(d, 0, sizeof(*d));
    dyld_cpy(d->name, sizeof(d->name), name);
    d->kind = kind;
    d->timestamp = timestamp;
    d->cur_version = cur;
    d->compat_version = compat;
    return MB_OK;
}

static int dyld_lc_add_section(mb_dyld_lc_t *lc, const uint8_t *s,
                               char *err, size_t errlen) {
    if (lc->nsections == MB_DYLD_MAX_SECTIONS) {
        seterr(err, errlen, "too many sections (> %u)", (unsigned)MB_DYLD_MAX_SECTIONS);
        return MB_ERR_FORMAT;
    }
    if (lc->nsections == lc->capsections) {
        size_t cap = lc->capsections ? lc->capsections * 2 : 16;
        if (cap > MB_DYLD_MAX_SECTIONS) cap = MB_DYLD_MAX_SECTIONS;
        mb_dyld_section_t *n = realloc(lc->sections, cap * sizeof(*n));
        if (!n) { seterr(err, errlen, "out of memory (sections)"); return MB_ERR_MAP; }
        lc->sections = n;
        lc->capsections = cap;
    }
    mb_dyld_section_t *sec = &lc->sections[lc->nsections++];
    memset(sec, 0, sizeof(*sec));
    memcpy(sec->sectname, s, 16);
    sec->sectname[16] = 0;
    memcpy(sec->segname, s + 16, 16);
    sec->segname[16] = 0;
    sec->addr = rd64(s + 32);
    sec->size = rd64(s + 40);
    sec->offset = rd32(s + 48);
    sec->align = rd32(s + 52);
    sec->flags = rd32(s + 64);
    sec->reserved1 = rd32(s + 68);
    sec->reserved2 = rd32(s + 72);
    sec->reserved3 = rd32(s + 76);
    return MB_OK;
}

static int dyld_parse_dylib_cmd(const mb_image_t *img, const uint8_t *cur,
                                uint32_t cmdsize, uint32_t kind,
                                mb_dyld_lc_t *lc, char *err, size_t errlen) {
    if (cmdsize < MB_DYLIB_CMD_SIZE) {
        seterr(err, errlen, "\"%s\": load command 0x%x (%s) too small (%u)",
               img->path, kind, dyld_lc_name(kind) ? dyld_lc_name(kind) : "?",
               (unsigned)cmdsize);
        return MB_ERR_FORMAT;
    }
    uint32_t name_off = rd32(cur + 8);
    if (name_off < MB_DYLIB_CMD_SIZE || name_off >= cmdsize) {
        seterr(err, errlen, "\"%s\": LC_LOAD_DYLIB name offset %u outside cmdsize %u",
               img->path, (unsigned)name_off, (unsigned)cmdsize);
        return MB_ERR_FORMAT;
    }
    const char *name = (const char *)cur + name_off;
    size_t max = (size_t)cmdsize - name_off;
    size_t len = strnlen(name, max);
    if (len == max) {
        seterr(err, errlen, "\"%s\": LC_LOAD_DYLIB name is not NUL-terminated",
               img->path);
        return MB_ERR_FORMAT;
    }
    char tmp[512];
    if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
    memcpy(tmp, name, len);
    tmp[len] = 0;
    return dyld_lc_add_dep(lc, tmp, kind, rd32(cur + 12), rd32(cur + 16),
                           rd32(cur + 20), err, errlen);
}

static int dyld_parse_sections(const mb_image_t *img, const uint8_t *cur,
                               uint32_t cmdsize, mb_dyld_lc_t *lc,
                               char *err, size_t errlen) {
    if (cmdsize < MB_SEGMENT_CMD_SIZE) {
        seterr(err, errlen, "\"%s\": LC_SEGMENT_64 too small (%u)",
               img->path, (unsigned)cmdsize);
        return MB_ERR_FORMAT;
    }
    uint32_t nsects = rd32(cur + 64);
    if (nsects > (cmdsize - MB_SEGMENT_CMD_SIZE) / MB_SECTION_CMD_SIZE) {
        seterr(err, errlen,
               "\"%s\": LC_SEGMENT_64 nsects %u does not fit cmdsize %u",
               img->path, (unsigned)nsects, (unsigned)cmdsize);
        return MB_ERR_FORMAT;
    }
    const uint8_t *s = cur + MB_SEGMENT_CMD_SIZE;
    for (uint32_t i = 0; i < nsects; i++, s += MB_SECTION_CMD_SIZE) {
        int rc = dyld_lc_add_section(lc, s, err, errlen);
        if (rc != MB_OK) return rc;
    }
    (void)img;
    return MB_OK;
}

static int dyld_parse_build_version(const mb_image_t *img, const uint8_t *cur,
                                    uint32_t cmdsize, uint32_t cmd,
                                    mb_dyld_lc_t *lc, char *err, size_t errlen) {
    if (cmd == MB_LC_BUILD_VERSION) {
        if (cmdsize < 24) {
            seterr(err, errlen, "\"%s\": LC_BUILD_VERSION too small (%u)",
                   img->path, (unsigned)cmdsize);
            return MB_ERR_FORMAT;
        }
        uint32_t ntools = rd32(cur + 20);
        if (24u + (uint64_t)ntools * 8u != cmdsize) {
            seterr(err, errlen,
                   "\"%s\": LC_BUILD_VERSION ntools %u does not fit cmdsize %u",
                   img->path, (unsigned)ntools, (unsigned)cmdsize);
            return MB_ERR_FORMAT;
        }
        uint32_t platform = rd32(cur + 8);
        if (platform == 0 || platform > 12) {
            seterr(err, errlen,
                   "\"%s\": LC_BUILD_VERSION platform %u unsupported",
                   img->path, (unsigned)platform);
            return MB_ERR_FORMAT;
        }
        lc->has_build_version = 1;
        lc->platform = platform;
        lc->minos = rd32(cur + 12);
        lc->sdk = rd32(cur + 16);
        lc->ntools = ntools;
        lc->ntools_stored = 0;
        for (uint32_t i = 0; i < ntools && i < MB_DYLD_MAX_TOOLS; i++) {
            lc->tool_ids[i] = rd32(cur + 24 + (size_t)i * 8);
            lc->tool_versions[i] = rd32(cur + 28 + (size_t)i * 8);
            lc->ntools_stored++;
        }
        if (ntools) lc->has_version_min = 0;
        return MB_OK;
    }
    if (cmdsize < 16) {
        seterr(err, errlen, "\"%s\": LC_VERSION_MIN_* too small (%u)",
               img->path, (unsigned)cmdsize);
        return MB_ERR_FORMAT;
    }
    lc->has_version_min = 1;
    lc->vmin_version = rd32(cur + 8);
    lc->vmin_sdk = rd32(cur + 12);
    lc->vmin_platform = (cmd == MB_LC_VERSION_MIN_MACOSX) ? 1 : 2;
    return MB_OK;
}

static int dyld_parse_dyld_info(const mb_image_t *img, const uint8_t *cur,
                                uint32_t cmdsize, mb_dyld_lc_t *lc,
                                char *err, size_t errlen) {
    if (cmdsize < 48) {
        seterr(err, errlen, "\"%s\": LC_DYLD_INFO(_ONLY) too small (%u)",
               img->path, (unsigned)cmdsize);
        return MB_ERR_FORMAT;
    }
    lc->has_dyld_info = 1;
    lc->rebase_off = rd32(cur + 8);
    lc->rebase_size = rd32(cur + 12);
    lc->bind_off = rd32(cur + 16);
    lc->bind_size = rd32(cur + 20);
    lc->weak_bind_off = rd32(cur + 24);
    lc->weak_bind_size = rd32(cur + 28);
    lc->lazy_bind_off = rd32(cur + 32);
    lc->lazy_bind_size = rd32(cur + 36);
    lc->export_off = rd32(cur + 40);
    lc->export_size = rd32(cur + 44);
    if (lc->rebase_size && !dyld_slice_range_ok(img, lc->rebase_off, lc->rebase_size)) {
        seterr(err, errlen, "\"%s\": LC_DYLD_INFO rebase stream outside file", img->path);
        return MB_ERR_FORMAT;
    }
    if (lc->bind_size && !dyld_slice_range_ok(img, lc->bind_off, lc->bind_size)) {
        seterr(err, errlen, "\"%s\": LC_DYLD_INFO bind stream outside file", img->path);
        return MB_ERR_FORMAT;
    }
    if (lc->weak_bind_size && !dyld_slice_range_ok(img, lc->weak_bind_off, lc->weak_bind_size)) {
        seterr(err, errlen, "\"%s\": LC_DYLD_INFO weak bind stream outside file", img->path);
        return MB_ERR_FORMAT;
    }
    if (lc->lazy_bind_size && !dyld_slice_range_ok(img, lc->lazy_bind_off, lc->lazy_bind_size)) {
        seterr(err, errlen, "\"%s\": LC_DYLD_INFO lazy bind stream outside file", img->path);
        return MB_ERR_FORMAT;
    }
    if (lc->export_size && !dyld_slice_range_ok(img, lc->export_off, lc->export_size)) {
        seterr(err, errlen, "\"%s\": LC_DYLD_INFO export trie outside file", img->path);
        return MB_ERR_FORMAT;
    }
    return MB_OK;
}

static int dyld_parse_dysymtab(const mb_image_t *img, const uint8_t *cur,
                               uint32_t cmdsize, mb_dyld_lc_t *lc,
                               char *err, size_t errlen) {
    if (cmdsize < 80) {
        seterr(err, errlen, "\"%s\": LC_DYSYMTAB too small (%u)",
               img->path, (unsigned)cmdsize);
        return MB_ERR_FORMAT;
    }
    lc->has_dysymtab = 1;
    lc->ilocalsym = rd32(cur + 8);
    lc->nlocalsym = rd32(cur + 12);
    lc->iextdefsym = rd32(cur + 16);
    lc->nextdefsym = rd32(cur + 20);
    lc->iundefsym = rd32(cur + 24);
    lc->nundefsym = rd32(cur + 28);
    lc->tocoff = rd32(cur + 32);
    lc->ntoc = rd32(cur + 36);
    lc->modtaboff = rd32(cur + 40);
    lc->nmodtab = rd32(cur + 44);
    lc->extrefsymoff = rd32(cur + 48);
    lc->nextrefsyms = rd32(cur + 52);
    lc->indirectsymoff = rd32(cur + 56);
    lc->nindirectsyms = rd32(cur + 60);
    lc->extreloff = rd32(cur + 64);
    lc->nextrel = rd32(cur + 68);
    lc->locreloff = rd32(cur + 72);
    lc->nlocrel = rd32(cur + 76);
    return MB_OK;
}

static int dyld_parse_load_commands(const mb_image_t *img, mb_dyld_lc_t *lc,
                                    int verbose, char *err, size_t errlen) {
    memset(lc, 0, sizeof(*lc));
    if (!img || !img->buf) {
        seterr(err, errlen, "no mapped file buffer for load commands");
        return MB_ERR_FORMAT;
    }
    if (img->slice_off > img->size || img->size - img->slice_off < 32) {
        seterr(err, errlen, "\"%s\": Mach-O header outside file", img->path);
        return MB_ERR_FORMAT;
    }
    const uint8_t *base = img->buf + img->slice_off;
    uint32_t ncmds = rd32(base + 16);
    uint32_t sizeofcmds = rd32(base + 20);
    if (ncmds > 4096 || (uint64_t)32 + sizeofcmds > (uint64_t)img->size - img->slice_off) {
        seterr(err, errlen, "\"%s\": load commands (%u, %u bytes) exceed slice",
               img->path, (unsigned)ncmds, (unsigned)sizeofcmds);
        return MB_ERR_FORMAT;
    }
    const uint8_t *cur = base + 32;
    const uint8_t *end = cur + sizeofcmds;

    for (uint32_t i = 0; i < ncmds; i++) {
        if ((size_t)(end - cur) < 8) {
            seterr(err, errlen, "\"%s\": truncated load command %u", img->path, (unsigned)i);
            return MB_ERR_FORMAT;
        }
        uint32_t cmd = rd32(cur);
        uint32_t cmdsize = rd32(cur + 4);
        if (cmdsize < 8 || (size_t)(end - cur) < cmdsize) {
            seterr(err, errlen, "\"%s\": load command 0x%x has invalid cmdsize %u",
                   img->path, (unsigned)cmd, (unsigned)cmdsize);
            return MB_ERR_FORMAT;
        }
        int rc = MB_OK;
        switch (cmd) {
        case MB_LC_SEGMENT_64:
            rc = dyld_parse_sections(img, cur, cmdsize, lc, err, errlen);
            break;
        case MB_LC_SYMTAB:
            if (cmdsize < 24) {
                seterr(err, errlen, "\"%s\": LC_SYMTAB too small", img->path);
                return MB_ERR_FORMAT;
            }
            lc->has_symtab = 1;
            lc->symoff = rd32(cur + 8);
            lc->nsyms = rd32(cur + 12);
            lc->stroff = rd32(cur + 16);
            lc->strsize = rd32(cur + 20);
            if ((lc->nsyms && !dyld_slice_range_ok(img, lc->symoff, lc->nsyms * 16U)) ||
                (lc->strsize && !dyld_slice_range_ok(img, lc->stroff, lc->strsize))) {
                seterr(err, errlen, "\"%s\": LC_SYMTAB ranges outside file", img->path);
                return MB_ERR_FORMAT;
            }
            break;
        case MB_LC_DYSYMTAB:
            rc = dyld_parse_dysymtab(img, cur, cmdsize, lc, err, errlen);
            break;
        case MB_LC_LOAD_DYLIB:
        case MB_LC_LOAD_WEAK_DYLIB:
        case MB_LC_REEXPORT_DYLIB:
        case MB_LC_LOAD_UPWARD_DYLIB:
        case MB_LC_LAZY_LOAD_DYLIB: {
            uint32_t kind = DYLD_DEP_LOAD;
            if (cmd == MB_LC_LOAD_WEAK_DYLIB) kind = DYLD_DEP_WEAK;
            else if (cmd == MB_LC_REEXPORT_DYLIB) kind = DYLD_DEP_REEXPORT;
            else if (cmd == MB_LC_LOAD_UPWARD_DYLIB) kind = DYLD_DEP_UPWARD;
            else if (cmd == MB_LC_LAZY_LOAD_DYLIB) kind = DYLD_DEP_LAZY;
            rc = dyld_parse_dylib_cmd(img, cur, cmdsize, kind, lc, err, errlen);
            break;
        }
        case MB_LC_ID_DYLIB: {
            if (cmdsize < MB_DYLIB_CMD_SIZE) {
                seterr(err, errlen, "\"%s\": LC_ID_DYLIB too small", img->path);
                return MB_ERR_FORMAT;
            }
            uint32_t name_off = rd32(cur + 8);
            if (name_off < MB_DYLIB_CMD_SIZE || name_off >= cmdsize) {
                seterr(err, errlen, "\"%s\": LC_ID_DYLIB name offset outside command", img->path);
                return MB_ERR_FORMAT;
            }
            const char *name = (const char *)cur + name_off;
            size_t max = (size_t)cmdsize - name_off;
            size_t len = strnlen(name, max);
            if (len == max) {
                seterr(err, errlen, "\"%s\": LC_ID_DYLIB name is not NUL-terminated", img->path);
                return MB_ERR_FORMAT;
            }
            if (len >= sizeof(lc->id_name)) len = sizeof(lc->id_name) - 1;
            memcpy(lc->id_name, name, len);
            lc->id_name[len] = 0;
            lc->id_timestamp = rd32(cur + 12);
            lc->id_cur_version = rd32(cur + 16);
            lc->id_compat_version = rd32(cur + 20);
            lc->has_id = 1;
            break;
        }
        case MB_LC_RPATH: {
            if (cmdsize < 12) {
                seterr(err, errlen, "\"%s\": LC_RPATH too small", img->path);
                return MB_ERR_FORMAT;
            }
            uint32_t off = rd32(cur + 8);
            if (off < 12 || off >= cmdsize) {
                seterr(err, errlen, "\"%s\": LC_RPATH path offset outside command", img->path);
                return MB_ERR_FORMAT;
            }
            const char *p = (const char *)cur + off;
            size_t max = (size_t)cmdsize - off;
            size_t len = strnlen(p, max);
            if (len == max) {
                seterr(err, errlen, "\"%s\": LC_RPATH path is not NUL-terminated", img->path);
                return MB_ERR_FORMAT;
            }
            if (lc->nrpaths >= MB_DYLD_MAX_RPATHS) {
                seterr(err, errlen, "\"%s\": too many LC_RPATH entries (> %u)",
                       img->path, (unsigned)MB_DYLD_MAX_RPATHS);
                return MB_ERR_FORMAT;
            }
            if (len >= sizeof(lc->rpaths[0])) len = sizeof(lc->rpaths[0]) - 1;
            memcpy(lc->rpaths[lc->nrpaths], p, len);
            lc->rpaths[lc->nrpaths][len] = 0;
            lc->nrpaths++;
            break;
        }
        case MB_LC_BUILD_VERSION:
        case MB_LC_VERSION_MIN_MACOSX:
        case MB_LC_VERSION_MIN_IPHONEOS:
            rc = dyld_parse_build_version(img, cur, cmdsize, cmd, lc, err, errlen);
            break;
        case MB_LC_DYLD_INFO:
        case MB_LC_DYLD_INFO_ONLY:
            rc = dyld_parse_dyld_info(img, cur, cmdsize, lc, err, errlen);
            break;
        case MB_LC_DYLD_CHAINED_FIXUPS:
        case MB_LC_DYLD_EXPORTS_TRIE: {
            if (cmdsize < 16) {
                seterr(err, errlen, "\"%s\": %s too small", img->path,
                       cmd == MB_LC_DYLD_CHAINED_FIXUPS ? "LC_DYLD_CHAINED_FIXUPS"
                                                        : "LC_DYLD_EXPORTS_TRIE");
                return MB_ERR_FORMAT;
            }
            uint32_t off = rd32(cur + 8), size = rd32(cur + 12);
            if (size && !dyld_slice_range_ok(img, off, size)) {
                seterr(err, errlen, "\"%s\": %s range outside file", img->path,
                       cmd == MB_LC_DYLD_CHAINED_FIXUPS ? "LC_DYLD_CHAINED_FIXUPS"
                                                        : "LC_DYLD_EXPORTS_TRIE");
                return MB_ERR_FORMAT;
            }
            if (cmd == MB_LC_DYLD_CHAINED_FIXUPS) {
                lc->has_chained_fixups = 1;
                lc->chained_off = off;
                lc->chained_size = size;
            } else {
                lc->has_exports_trie = 1;
                lc->exports_trie_off = off;
                lc->exports_trie_size = size;
            }
            break;
        }
        case MB_LC_MAIN:
            if (cmdsize < 24) {
                seterr(err, errlen, "\"%s\": LC_MAIN too small", img->path);
                return MB_ERR_FORMAT;
            }
            lc->has_main = 1;
            break;
        case MB_LC_UNIXTHREAD:
        case MB_LC_THREAD:
            if (cmdsize < 16) {
                seterr(err, errlen, "\"%s\": LC_UNIXTHREAD too small", img->path);
                return MB_ERR_FORMAT;
            }
            lc->has_unixthread = 1;
            break;
        default: {
            const char *nm = dyld_lc_name(cmd);
            dyld_lc_unhandled(lc, cmd);
            dyld_logf(verbose, "\"%s\": unhandled load command 0x%08x%s%s (size %u)",
                      img->path, (unsigned)cmd, nm ? " " : "", nm ? nm : "",
                      (unsigned)cmdsize);
            break;
        }
        }
        if (rc != MB_OK) return rc;
        cur += cmdsize;
    }
    return MB_OK;
}

static void dyld_lc_free(mb_dyld_lc_t *lc) {
    if (!lc) return;
    free(lc->sections);
    memset(lc, 0, sizeof(*lc));
}

static int dyld_lc_exports(const mb_dyld_lc_t *lc, uint32_t *off, uint32_t *size) {
    if (lc->has_exports_trie && lc->exports_trie_size) {
        *off = lc->exports_trie_off;
        *size = lc->exports_trie_size;
        return 1;
    }
    if (lc->has_dyld_info && lc->export_size) {
        *off = lc->export_off;
        *size = lc->export_size;
        return 1;
    }
    return 0;
}

static mb_dyld_section_t *dyld_lc_find_section_any(mb_dyld_lc_t *lc,
                                                  const char *sect) {
    if (!lc || !sect) return NULL;
    for (size_t i = 0; i < lc->nsections; i++)
        if (strcmp(lc->sections[i].sectname, sect) == 0)
            return &lc->sections[i];
    return NULL;
}

#endif /* MB_DYLD_LOAD_COMMANDS_C */
