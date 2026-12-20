/*
 * dyld_bind.c — bind / lazy-bind / weak-bind walkers, chained fixups, and
 * the eager (DB1 c) application of every symbol reference at load time.
 * Owned by agent B; included by dyld.c (unity build).
 */
#ifndef MB_DYLD_BIND_C
#define MB_DYLD_BIND_C

#define MB_BIND_OPCODE_MASK 0xF0
#define MB_BIND_IMMEDIATE_MASK 0x0F
#define MB_BIND_SYMBOL_FLAGS_WEAK_IMPORT 0x1
#define MB_BIND_SYMBOL_FLAGS_NON_WEAK_DEFINITION 0x8
#define MB_BIND_TYPE_POINTER 1
#define MB_BIND_TYPE_TEXT_ABSOLUTE32 2
#define MB_BIND_TYPE_TEXT_PCREL32 3

#define MB_BIND_SPECIAL_DYLIB_SELF 0
#define MB_BIND_SPECIAL_DYLIB_MAIN_EXECUTABLE (-1)
#define MB_BIND_SPECIAL_DYLIB_FLAT_LOOKUP (-2)
#define MB_BIND_SPECIAL_DYLIB_WEAK_LOOKUP (-3)

static int dyld_weak_ref_add(dyld_env_t *env, dyld_weak_ref_t *ref) {
    if (env->nweak == env->capweak) {
        size_t cap = env->capweak ? env->capweak * 2 : 32;
        dyld_weak_ref_t *n = realloc(env->weak_refs, cap * sizeof(*n));
        if (!n) return MB_ERR_MAP;
        env->weak_refs = n;
        env->capweak = cap;
    }
    env->weak_refs[env->nweak++] = *ref;
    return MB_OK;
}

/* Apply one bind target (pointer / absolute32 / pcrel32) at segment-relative
 * addr_off. Returns MB_OK or an error code; env has the quoted error. */
static int dyld_apply_bind_slot(dyld_env_t *env, mb_dyld_node_t *node,
                                 uint32_t seg_index, uint64_t addr_off,
                                 int type, uint64_t value, uint64_t addend,
                                 const char *what) {
    if (!node || !node->img) {
        dyld_seterr(env, MB_ERR_FORMAT, "bind slot without image (%s)", what);
        return MB_ERR_FORMAT;
    }
    mb_image_t *img = node->img;
    if (seg_index >= img->nsegs) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s segment index %u out of range (%zu)",
                    node->resolved, what, (unsigned)seg_index, img->nsegs);
        return MB_ERR_FORMAT;
    }
    mb_seg_map_t *s = &img->segs[seg_index];
    if (dyld_seg_is_pagezero(s)) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s targets __PAGEZERO (segment %u)",
                    node->resolved, what, (unsigned)seg_index);
        return MB_ERR_FORMAT;
    }
    uint64_t width = (type == MB_BIND_TYPE_POINTER) ? 8 :
                     (type == MB_BIND_TYPE_TEXT_ABSOLUTE32 ||
                      type == MB_BIND_TYPE_TEXT_PCREL32) ? 4 : 0;
    if (!width) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s has unsupported bind type %d (LC_DYLD_INFO)",
                    node->resolved, what, type);
        return MB_ERR_FORMAT;
    }
    if (addr_off > s->vmsize || width > s->vmsize - addr_off) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s at 0x%llx (+%llu) crosses segment %s end",
                    node->resolved, what,
                    (unsigned long long)(s->vmaddr + addr_off),
                    (unsigned long long)width, s->segname);
        return MB_ERR_FORMAT;
    }
    uint64_t at = s->vmaddr + addr_off;
    if (type == MB_BIND_TYPE_POINTER) {
        uint64_t v = value + addend;
        return dyld_write_u64(env, node, at, v, what);
    }
    if (type == MB_BIND_TYPE_TEXT_ABSOLUTE32) {
        return dyld_write_u32(env, node, at, (uint32_t)value, what);
    }
    int64_t target = (int64_t)value + (int64_t)addend;
    int32_t rel = (int32_t)(target - (int64_t)at);
    return dyld_write_mem(env, node, at, &rel, 4, what);
}

/* Process one LC_DYLD_INFO bind stream.
 * kind: 0 normal, 1 weak definitions (collected for global coalescing),
 *       2 lazy (every entry applied eagerly, DB1 c). */
static int dyld_process_bind_stream(dyld_env_t *env, mb_dyld_node_t *node,
                                     uint32_t off, uint32_t size, int kind) {
    if (!node || !node->img) return MB_OK;
    if (size == 0) return MB_OK;
    mb_dyld_lc_t *lc = &node->lc;
    mb_image_t *img = node->img;
    if ((uint64_t)img->slice_off + off + size > img->size) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s bind stream outside file (LC_DYLD_INFO)",
                    node->resolved, kind == 1 ? "weak" : kind == 2 ? "lazy" : "normal");
        return MB_ERR_FORMAT;
    }
    const uint8_t *b = img->buf + img->slice_off + off;
    size_t pos = 0;

    uint64_t seg_index = 0, addr_off = 0;
    int seg_valid = 0;
    int type = MB_BIND_TYPE_POINTER;
    int ordinal = 0;
    int weak_import = 0;
    uint64_t addend = 0;
    char sym[512] = {0};
    int have_sym = 0;
    int saw_done = 0;
    int lazy_started = 0;
    uint32_t entries = 0;
    uint64_t guard = 0;
    const char *what = kind == 1 ? "weak bind" : kind == 2 ? "lazy bind" : "bind";

    while (pos < size) {
        if (++guard > 10000000ULL) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": %s stream runaway at offset %zu (LC_DYLD_INFO)",
                        node->resolved, what, pos);
            return MB_ERR_FORMAT;
        }
        if (kind == 2 && !lazy_started) {
            seg_valid = 0; have_sym = 0; sym[0] = 0; addr_off = 0;
            addend = 0; type = MB_BIND_TYPE_POINTER; ordinal = 0;
            weak_import = 0;
            lazy_started = 1;
            entries++;
        }
        uint8_t byte = b[pos++];
        uint8_t op = byte & MB_BIND_OPCODE_MASK;
        uint8_t imm = byte & MB_BIND_IMMEDIATE_MASK;
        switch (op) {
        case 0x00: /* DONE */
            if (kind == 2) {
                lazy_started = 0;
                if (pos >= size) { saw_done = 1; goto done; }
            } else {
                saw_done = 1;
                goto done;
            }
            break;
        case 0x10: /* SET_DYLIB_ORDINAL_IMM */
            ordinal = imm;
            break;
        case 0x20: { /* SET_DYLIB_ORDINAL_ULEB */
            uint64_t v = 0;
            if (read_uleb(b, size, &pos, &v) != 0 || v > 0x7fffffffULL) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad %s ordinal uleb (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            ordinal = (int)v;
            break;
        }
        case 0x30: /* SET_DYLIB_SPECIAL_IMM */
            ordinal = imm == 0 ? 0 : (int)(int8_t)(0xF0 | imm);
            break;
        case 0x40: { /* SET_SYMBOL_TRAILING_FLAGS_IMM */
            size_t start = pos;
            while (pos < size && b[pos] != 0) pos++;
            if (pos >= size) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": unterminated %s symbol (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            size_t n = pos - start;
            if (n >= sizeof(sym)) n = sizeof(sym) - 1;
            memcpy(sym, b + start, n);
            sym[n] = 0;
            pos++;
            have_sym = 1;
            weak_import = (imm & MB_BIND_SYMBOL_FLAGS_WEAK_IMPORT) != 0;
            break;
        }
        case 0x50: /* SET_TYPE_IMM */
            type = imm;
            if (type == 0) type = MB_BIND_TYPE_POINTER;
            if (type != MB_BIND_TYPE_POINTER &&
                type != MB_BIND_TYPE_TEXT_ABSOLUTE32 &&
                type != MB_BIND_TYPE_TEXT_PCREL32) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": %s bind type %d unsupported (LC_DYLD_INFO)",
                            node->resolved, what, type);
                return MB_ERR_FORMAT;
            }
            break;
        case 0x60: { /* SET_ADDEND_SLEB */
            int64_t v = 0;
            if (read_sleb(b, size, &pos, &v) != 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad %s addend (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            addend = (uint64_t)v;
            break;
        }
        case 0x70: { /* SET_SEGMENT_AND_OFFSET_ULEB */
            seg_index = imm;
            uint64_t v = 0;
            if (read_uleb(b, size, &pos, &v) != 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad %s segment offset (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            addr_off = v;
            if (seg_index >= img->nsegs) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": %s segment index %llu out of range (%zu)",
                            node->resolved, what,
                            (unsigned long long)seg_index, img->nsegs);
                return MB_ERR_FORMAT;
            }
            if (dyld_seg_is_pagezero(&img->segs[seg_index])) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": %s targets __PAGEZERO (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            seg_valid = 1;
            break;
        }
        case 0x80: { /* ADD_ADDR_ULEB */
            uint64_t v = 0;
            if (!seg_valid || read_uleb(b, size, &pos, &v) != 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad %s ADD_ADDR (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            addr_off += v;
            break;
        }
        case 0x90: { /* DO_BIND */
            if (!seg_valid || !have_sym || sym[0] == 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": %s DO_BIND without segment/symbol (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            if (kind == 1) {
                dyld_weak_ref_t ref;
                memset(&ref, 0, sizeof(ref));
                ref.node = node;
                ref.seg_index = (uint32_t)seg_index;
                ref.addr_off = addr_off;
                ref.addend = addend;
                ref.type = type;
                ref.ordinal = ordinal;
                ref.weak_import = weak_import;
                dyld_cpy(ref.sym, sizeof(ref.sym), sym);
                int rc = dyld_weak_ref_add(env, &ref);
                if (rc != MB_OK) {
                    dyld_seterr(env, MB_ERR_MAP, "out of memory (weak binds)");
                    return rc;
                }
            } else {
                uint64_t value = 0;
                int st = dyld_resolve_ordinal(env, node, ordinal, sym,
                                              weak_import, (void **)&value);
                if (st == 3) return MB_ERR_FORMAT;
                if (st == 2) {
                    dyld_missing_add(env, sym);
                    env->failed = 1;
                    value = 0;
                } else if (st == 1) {
                    value = 0;
                    if (env->ctx) env->ctx->weak_bind_count++;
                }
                int rc = dyld_apply_bind_slot(env, node, (uint32_t)seg_index,
                                              addr_off, type, value, addend, what);
                if (rc != MB_OK) return rc;
                if (env->ctx && st == 0) env->ctx->bind_count++;
                else if (env->ctx && st == 2) env->ctx->bind_count++;
            }
            addr_off += 8;
            break;
        }
        case 0xA0: { /* DO_BIND_ADD_ADDR_ULEB */
            if (!seg_valid || !have_sym || sym[0] == 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": %s DO_BIND_ADD_ADDR without segment/symbol (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            uint64_t value = 0;
            int st = 0;
            if (kind == 1) {
                dyld_weak_ref_t ref;
                memset(&ref, 0, sizeof(ref));
                ref.node = node; ref.seg_index = (uint32_t)seg_index;
                ref.addr_off = addr_off; ref.addend = addend; ref.type = type;
                ref.ordinal = ordinal; ref.weak_import = weak_import;
                dyld_cpy(ref.sym, sizeof(ref.sym), sym);
                int rc = dyld_weak_ref_add(env, &ref);
                if (rc != MB_OK) {
                    dyld_seterr(env, MB_ERR_MAP, "out of memory (weak binds)");
                    return rc;
                }
            } else {
                st = dyld_resolve_ordinal(env, node, ordinal, sym, weak_import,
                                          (void **)&value);
                if (st == 3) return MB_ERR_FORMAT;
                if (st == 2) {
                    dyld_missing_add(env, sym);
                    env->failed = 1;
                    value = 0;
                } else if (st == 1) {
                    value = 0;
                    if (env->ctx) env->ctx->weak_bind_count++;
                }
                int rc = dyld_apply_bind_slot(env, node, (uint32_t)seg_index,
                                              addr_off, type, value, addend, what);
                if (rc != MB_OK) return rc;
                if (env->ctx && (st == 0 || st == 2)) env->ctx->bind_count++;
            }
            uint64_t v = 0;
            if (read_uleb(b, size, &pos, &v) != 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad %s uleb after DO_BIND_ADD_ADDR (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            addr_off += 8 + v;
            break;
        }
        case 0xB0: { /* DO_BIND_ADD_ADDR_IMM_SCALED */
            if (!seg_valid || !have_sym || sym[0] == 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": %s DO_BIND_ADD_ADDR_IMM without segment/symbol (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            if (kind == 1) {
                dyld_weak_ref_t ref;
                memset(&ref, 0, sizeof(ref));
                ref.node = node; ref.seg_index = (uint32_t)seg_index;
                ref.addr_off = addr_off; ref.addend = addend; ref.type = type;
                ref.ordinal = ordinal; ref.weak_import = weak_import;
                dyld_cpy(ref.sym, sizeof(ref.sym), sym);
                int rc = dyld_weak_ref_add(env, &ref);
                if (rc != MB_OK) {
                    dyld_seterr(env, MB_ERR_MAP, "out of memory (weak binds)");
                    return rc;
                }
            } else {
                uint64_t value = 0;
                int st = dyld_resolve_ordinal(env, node, ordinal, sym,
                                              weak_import, (void **)&value);
                if (st == 3) return MB_ERR_FORMAT;
                if (st == 2) {
                    dyld_missing_add(env, sym);
                    env->failed = 1;
                    value = 0;
                } else if (st == 1) {
                    value = 0;
                    if (env->ctx) env->ctx->weak_bind_count++;
                }
                int rc = dyld_apply_bind_slot(env, node, (uint32_t)seg_index,
                                              addr_off, type, value, addend, what);
                if (rc != MB_OK) return rc;
                if (env->ctx && (st == 0 || st == 2)) env->ctx->bind_count++;
            }
            addr_off += 8 + (uint64_t)imm * 8;
            break;
        }
        case 0xC0: { /* DO_BIND_ULEB_TIMES_SKIPPING_ULEB */
            if (!seg_valid || !have_sym || sym[0] == 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": %s DO_BIND_ULEB_TIMES without segment/symbol (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            uint64_t count = 0, skip = 0;
            if (read_uleb(b, size, &pos, &count) != 0 ||
                read_uleb(b, size, &pos, &skip) != 0 || count > 0x1000000ULL) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad %s DO_BIND_ULEB_TIMES (LC_DYLD_INFO)",
                            node->resolved, what);
                return MB_ERR_FORMAT;
            }
            for (uint64_t i = 0; i < count; i++) {
                if (kind == 1) {
                    dyld_weak_ref_t ref;
                    memset(&ref, 0, sizeof(ref));
                    ref.node = node; ref.seg_index = (uint32_t)seg_index;
                    ref.addr_off = addr_off; ref.addend = addend; ref.type = type;
                    ref.ordinal = ordinal; ref.weak_import = weak_import;
                    dyld_cpy(ref.sym, sizeof(ref.sym), sym);
                    int rc = dyld_weak_ref_add(env, &ref);
                    if (rc != MB_OK) {
                        dyld_seterr(env, MB_ERR_MAP, "out of memory (weak binds)");
                        return rc;
                    }
                } else {
                    uint64_t value = 0;
                    int st = dyld_resolve_ordinal(env, node, ordinal, sym,
                                                  weak_import, (void **)&value);
                    if (st == 3) return MB_ERR_FORMAT;
                    if (st == 2) {
                        dyld_missing_add(env, sym);
                        env->failed = 1;
                        value = 0;
                    } else if (st == 1) {
                        value = 0;
                        if (env->ctx) env->ctx->weak_bind_count++;
                    }
                    int rc = dyld_apply_bind_slot(env, node, (uint32_t)seg_index,
                                                  addr_off, type, value, addend, what);
                    if (rc != MB_OK) return rc;
                    if (env->ctx && (st == 0 || st == 2)) env->ctx->bind_count++;
                }
                addr_off += 8 + skip;
            }
            break;
        }
        case 0xD0: /* THREADED */
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": BIND_OPCODE_THREADED (0xd0) unsupported (threaded binds need arm64e; LC_DYLD_INFO)",
                        node->resolved);
            return MB_ERR_FORMAT;
        default:
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": unknown %s bind opcode 0x%02x at offset %zu (LC_DYLD_INFO)",
                        node->resolved, what, op, pos - 1);
            return MB_ERR_FORMAT;
        }
    }
done:
    if (kind == 2) {
        if (lazy_started) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": lazy bind entry %u has no DONE (LC_DYLD_INFO)",
                        node->resolved, (unsigned)entries);
            return MB_ERR_FORMAT;
        }
    } else if (!saw_done) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s stream has no DONE (LC_DYLD_INFO)",
                    node->resolved, what);
        return MB_ERR_FORMAT;
    }
    if (kind == 2 && env && env->ctx) env->ctx->lazy_bind_count += entries;
    dyld_logf(env ? env->verbose : 0, "\"%s\": applied %u %s entr%s",
              node->resolved, (unsigned)entries, what, entries == 1 ? "y" : "ies");
    (void)lc;
    return MB_OK;
}

/* Apply collected weak-bind slots after every image is loaded: coalesce the
 * weak definition with a strong definition elsewhere, then write each slot. */
static int dyld_apply_weak_binds(dyld_env_t *env) {
    for (size_t i = 0; i < env->nweak; i++) {
        dyld_weak_ref_t *ref = &env->weak_refs[i];
        void *a = NULL;
        int wd = 0;
        int found = dyld_lookup_flat_walk(env, ref->sym, &a, &wd);
        if (!found) {
            dyld_logf(env->verbose, "\"%s\": weak bind %s unresolved; slot unchanged",
                      ref->node ? ref->node->resolved : "?", ref->sym);
            continue;
        }
        uint64_t value = (uint64_t)(uintptr_t)a;
        if (wd) value = (uint64_t)(uintptr_t)dyld_coalesce_weak(env, ref->sym, a);
        int rc = dyld_apply_bind_slot(env, ref->node, ref->seg_index,
                                      ref->addr_off, ref->type, value,
                                      ref->addend, "weak bind");
        if (rc != MB_OK) return rc;
        if (env->ctx) env->ctx->weak_bind_count++;
    }
    return MB_OK;
}

/* ---------------------------------------------------------------- chained fixups */

typedef struct {
    char name[512];
    uint8_t weak;
    uint32_t lib_ordinal;
    int64_t addend;
} mb_chained_import_t;

static int dyld_chained_ordinal(uint32_t lib_ordinal) {
    if (lib_ordinal == 0) return MB_BIND_SPECIAL_DYLIB_SELF;
    if (lib_ordinal == 0xFD || lib_ordinal == 0xFFFD)
        return MB_BIND_SPECIAL_DYLIB_WEAK_LOOKUP;
    if (lib_ordinal == 0xFE || lib_ordinal == 0xFFFE)
        return MB_BIND_SPECIAL_DYLIB_FLAT_LOOKUP;
    if (lib_ordinal == 0xFF || lib_ordinal == 0xFFFF)
        return MB_BIND_SPECIAL_DYLIB_MAIN_EXECUTABLE;
    return (int)lib_ordinal;
}

static int dyld_apply_chained_fixups(dyld_env_t *env, mb_dyld_node_t *node) {
    if (!node || !node->img || !node->lc.has_chained_fixups) return MB_OK;
    mb_dyld_lc_t *lc = &node->lc;
    if (lc->chained_size == 0) return MB_OK;
    mb_image_t *img = node->img;
    if ((uint64_t)img->slice_off + lc->chained_off + lc->chained_size > img->size) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS outside file", node->resolved);
        return MB_ERR_FORMAT;
    }
    const uint8_t *fix = img->buf + img->slice_off + lc->chained_off;
    size_t fix_size = lc->chained_size;
    if (fix_size < 28) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS header too small", node->resolved);
        return MB_ERR_FORMAT;
    }
    uint32_t starts_off = rd32(fix + 4);
    uint32_t imports_off = rd32(fix + 8);
    uint32_t symbols_off = rd32(fix + 12);
    uint32_t imports_count = rd32(fix + 16);
    uint32_t imports_format = rd32(fix + 20);
    uint32_t symbols_format = rd32(fix + 24);
    if (symbols_format != 0) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS compressed symbol pool format %u unsupported",
                    node->resolved, symbols_format);
        return MB_ERR_FORMAT;
    }
    if (imports_count > 1000000) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS unreasonable import count %u",
                    node->resolved, imports_count);
        return MB_ERR_FORMAT;
    }
    if ((uint64_t)imports_off >= fix_size || (uint64_t)symbols_off >= fix_size ||
        (uint64_t)starts_off >= fix_size) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS offsets outside header",
                    node->resolved);
        return MB_ERR_FORMAT;
    }
    const char *strpool = (const char *)(fix + symbols_off);
    size_t strpool_size = fix_size - symbols_off;

    mb_chained_import_t *imports = calloc(imports_count ? imports_count : 1,
                                           sizeof(*imports));
    if (!imports) {
        dyld_seterr(env, MB_ERR_MAP, "out of memory (chained imports)");
        return MB_ERR_MAP;
    }
    size_t io = imports_off;
    int rc = MB_OK;
    for (uint32_t i = 0; i < imports_count; i++) {
        uint32_t name_off = 0, lib_ordinal = 0;
        int64_t addend = 0;
        if (imports_format == 1 || imports_format == 2) {
            if (io + 4 > fix_size) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": LC_DYLD_CHAINED_FIXUPS imports truncated",
                            node->resolved);
                rc = MB_ERR_FORMAT; goto out;
            }
            uint32_t v = rd32(fix + io); io += 4;
            lib_ordinal = v & 0xffU;
            imports[i].weak = (uint8_t)((v >> 8) & 1U);
            name_off = v >> 9;
            if (imports_format == 2) {
                if (io + 4 > fix_size) {
                    dyld_seterr(env, MB_ERR_FORMAT,
                                "\"%s\": LC_DYLD_CHAINED_FIXUPS addend truncated",
                                node->resolved);
                    rc = MB_ERR_FORMAT; goto out;
                }
                addend = (int32_t)rd32(fix + io); io += 4;
            }
        } else if (imports_format == 3) {
            if (io + 16 > fix_size) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": LC_DYLD_CHAINED_FIXUPS imports truncated",
                            node->resolved);
                rc = MB_ERR_FORMAT; goto out;
            }
            uint64_t v = rd64(fix + io); io += 8;
            lib_ordinal = (uint32_t)(v & 0xffffU);
            imports[i].weak = (uint8_t)((v >> 16) & 1U);
            name_off = (uint32_t)(v >> 32);
            addend = (int64_t)rd64(fix + io); io += 8;
        } else {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS imports format %u unsupported",
                        node->resolved, imports_format);
            rc = MB_ERR_FORMAT; goto out;
        }
        imports[i].lib_ordinal = lib_ordinal;
        imports[i].addend = addend;
        if (name_off >= strpool_size) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS import %u name offset out of range",
                        node->resolved, i);
            rc = MB_ERR_FORMAT; goto out;
        }
        size_t n = strnlen(strpool + name_off, strpool_size - name_off);
        if (n >= sizeof(imports[i].name)) n = sizeof(imports[i].name) - 1;
        memcpy(imports[i].name, strpool + name_off, n);
        imports[i].name[n] = 0;
    }

    const uint8_t *starts = fix + starts_off;
    size_t starts_size = fix_size - starts_off;
    if (starts_size < 4) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS starts_in_image truncated",
                    node->resolved);
        rc = MB_ERR_FORMAT; goto out;
    }
    uint32_t seg_count = rd32(starts);
    if (seg_count > img->nsegs) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS seg_count %u exceeds image segments %zu",
                    node->resolved, seg_count, img->nsegs);
        rc = MB_ERR_FORMAT; goto out;
    }
    if (4 + (size_t)seg_count * 4 > starts_size) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": LC_DYLD_CHAINED_FIXUPS starts_in_image truncated",
                    node->resolved);
        rc = MB_ERR_FORMAT; goto out;
    }
    for (uint32_t si = 0; si < seg_count; si++) {
        uint32_t so = rd32(starts + 4 + (size_t)si * 4);
        if (so == 0) continue;
        if (so >= starts_size || starts_size - so < 22) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS starts_in_segment %u truncated",
                        node->resolved, si);
            rc = MB_ERR_FORMAT; goto out;
        }
        const uint8_t *ss = starts + so;
        uint16_t page_size = rd16(ss + 4);
        uint16_t ptr_format = rd16(ss + 6);
        uint16_t page_count = rd16(ss + 20);
        if (page_size != 0x1000 && page_size != 0x4000) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS page size 0x%x unsupported",
                        node->resolved, page_size);
            rc = MB_ERR_FORMAT; goto out;
        }
        if (ptr_format != 1 && ptr_format != 6) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS pointer format %u not supported (only DYLD_CHAINED_PTR_64/_64_OFFSET)",
                        node->resolved, ptr_format);
            rc = MB_ERR_FORMAT; goto out;
        }
        if (22u + (size_t)page_count * 2 > starts_size - so) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS page_start table out of bounds",
                        node->resolved);
            rc = MB_ERR_FORMAT; goto out;
        }
        if (si >= img->nsegs || dyld_seg_is_pagezero(&img->segs[si])) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS segment %u is not mapped",
                        node->resolved, si);
            rc = MB_ERR_FORMAT; goto out;
        }
        mb_seg_map_t *seg = &img->segs[si];
        uint64_t image_base = node->base;
        for (uint16_t pg = 0; pg < page_count; pg++) {
            uint16_t ps = rd16(ss + 22 + (size_t)pg * 2);
            if (ps == 0xFFFF) continue;                 /* PTR_START_NONE */
            if (ps & 0x8000) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": LC_DYLD_CHAINED_FIXUPS multi-start chain (page_start 0x%x) unsupported",
                            node->resolved, ps);
                rc = MB_ERR_FORMAT; goto out;
            }
            uint64_t off = (uint64_t)pg * page_size + ps;
            if (off >= seg->vmsize) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": LC_DYLD_CHAINED_FIXUPS chain at 0x%llx outside segment %s",
                            node->resolved,
                            (unsigned long long)(seg->vmaddr + off), seg->segname);
                rc = MB_ERR_FORMAT; goto out;
            }
            uint64_t guard = 0;
            for (;;) {
                uint64_t addr = seg->vmaddr + off;
                if (off + 8 > seg->vmsize) {
                    dyld_seterr(env, MB_ERR_FORMAT,
                                "\"%s\": LC_DYLD_CHAINED_FIXUPS chain node at 0x%llx outside segment %s",
                                node->resolved, (unsigned long long)addr, seg->segname);
                    rc = MB_ERR_FORMAT; goto out;
                }
                uint64_t raw = 0;
                memcpy(&raw, (const void *)(uintptr_t)addr, 8);
                int is_bind = (int)((raw >> 63) & 1ULL);
                uint64_t next = (raw >> 51) & 0xFFFULL;
                if (is_bind) {
                    uint32_t ordinal = (uint32_t)(raw & 0xFFFFFFULL);
                    if (ordinal >= imports_count) {
                        dyld_seterr(env, MB_ERR_FORMAT,
                                    "\"%s\": LC_DYLD_CHAINED_FIXUPS bind ordinal %u >= imports_count %u",
                                    node->resolved, ordinal, imports_count);
                        rc = MB_ERR_FORMAT; goto out;
                    }
                    uint64_t value = 0;
                    int st = dyld_resolve_ordinal(env, node,
                                                   dyld_chained_ordinal(imports[ordinal].lib_ordinal),
                                                   imports[ordinal].name,
                                                   imports[ordinal].weak,
                                                   (void **)&value);
                    if (st == 3) { rc = MB_ERR_FORMAT; goto out; }
                    if (st == 2) {
                        dyld_missing_add(env, imports[ordinal].name);
                        env->failed = 1;
                        value = 0;
                    } else if (st == 1) {
                        value = 0;
                        if (env->ctx) env->ctx->weak_bind_count++;
                    }
                    uint64_t v = value + (uint64_t)imports[ordinal].addend;
                    rc = dyld_write_u64(env, node, addr, v, "chained fixup bind");
                    if (rc != MB_OK) goto out;
                    if (env->ctx) env->ctx->chained_fixups_count++;
                } else {
                    uint64_t target = raw & 0xFFFFFFFFFULL;      /* 36 bits */
                    uint64_t high8 = (raw >> 36) & 0xFFULL;
                    uint64_t v = 0;
                    if (target != 0 || high8 != 0) {
                        uint64_t base_target;
                        if (ptr_format == 1)
                            base_target = target + node->slide;
                        else
                            base_target = image_base + target; /* PTR_64_OFFSET */
                        v = (base_target & 0x00FFFFFFFFFFFFFFULL) | (high8 << 56);
                    }
                    rc = dyld_write_u64(env, node, addr, v, "chained fixup rebase");
                    if (rc != MB_OK) goto out;
                    if (env->ctx) env->ctx->chained_fixups_count++;
                }
                if (next == 0) break;
                off += next * 4;                     /* 4-byte stride, PTR_64 */
                if (++guard > 1000000ULL) {
                    dyld_seterr(env, MB_ERR_FORMAT,
                                "\"%s\": LC_DYLD_CHAINED_FIXUPS chain too long (loop?)",
                                node->resolved);
                    rc = MB_ERR_FORMAT; goto out;
                }
            }
        }
    }
out:
    free(imports);
    if (rc == MB_OK && env->failed) rc = MB_ERR_SYMBOL;
    return rc;
}

#endif /* MB_DYLD_BIND_C */
