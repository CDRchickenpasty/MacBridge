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

/* ------------------------------------------------ DB-E2 zlib symbol pool
 * Self-contained DEFLATE decoder for symbols_format == 1 (zlib wrapper).
 * No external zlib dependency: MB_TEXT_BASE only links -lm. Supports stored,
 * fixed and dynamic Huffman blocks, growing the output pool on demand. */
typedef struct {
    const uint8_t *in;
    size_t in_size, in_pos;
    uint32_t bits;
    int nbits;
    uint8_t *out;
    size_t out_len, out_cap;
    int err;
} mb_inf_t;

typedef struct {
    uint16_t count[16];
    uint16_t symbol[288];
} mb_huff_t;

static void inf_drop(mb_inf_t *s) { s->err = 1; }

static int inf_bits(mb_inf_t *s, int n) {
    if (n <= 0) return 0;
    while (s->nbits < n) {
        if (s->in_pos >= s->in_size) { inf_drop(s); return 0; }
        s->bits |= (uint32_t)s->in[s->in_pos++] << s->nbits;
        s->nbits += 8;
    }
    int v = (int)(s->bits & ((1u << n) - 1u));
    s->bits >>= n;
    s->nbits -= n;
    return v;
}

static void inf_align(mb_inf_t *s) {
    int drop = s->nbits & 7;
    s->bits >>= drop;
    s->nbits -= drop;
}

static int inf_byte(mb_inf_t *s) {
    if (s->nbits >= 8) {
        int v = (int)(s->bits & 0xffu);
        s->bits >>= 8;
        s->nbits -= 8;
        return v;
    }
    if (s->in_pos >= s->in_size) { inf_drop(s); return 0; }
    return s->in[s->in_pos++];
}

static int inf_put(mb_inf_t *s, uint8_t b) {
    if (s->out_len == s->out_cap) {
        size_t cap = s->out_cap ? s->out_cap * 2 : 256;
        if (cap < s->out_cap || cap > (64u * 1024u * 1024u)) {
            inf_drop(s);
            return -1;
        }
        uint8_t *n = realloc(s->out, cap);
        if (!n) { inf_drop(s); return -1; }
        s->out = n;
        s->out_cap = cap;
    }
    s->out[s->out_len++] = b;
    return 0;
}

static int huff_build(mb_huff_t *h, const uint8_t *len, int n) {
    memset(h->count, 0, sizeof(h->count));
    memset(h->symbol, 0, sizeof(h->symbol));
    if (n <= 0 || n > 288) return -1;
    for (int i = 0; i < n; i++) {
        if (len[i] > 15) return -1;
        h->count[len[i]]++;
    }
    h->count[0] = 0;
    uint16_t offs[16];
    offs[1] = 0;
    for (int i = 1; i < 15; i++) {
        if ((int)offs[i] + (int)h->count[i] > 288) return -1;
        offs[i + 1] = (uint16_t)(offs[i] + h->count[i]);
    }
    if ((int)offs[15] + (int)h->count[15] > 288) return -1;
    for (int i = 0; i < n; i++) {
        if (!len[i]) continue;
        if (offs[len[i]] >= 288) return -1;
        h->symbol[offs[len[i]]++] = (uint16_t)i;
    }
    return 0;
}

static int huff_decode(mb_inf_t *s, const mb_huff_t *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= inf_bits(s, 1);
        if (s->err) return -1;
        int count = h->count[len];
        if (code >= first && code - first < count)
            return h->symbol[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    inf_drop(s);
    return -1;
}

static int inf_block(mb_inf_t *s, const mb_huff_t *lit, const mb_huff_t *dist) {
    static const uint16_t lb[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51,
        59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t le[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4,
        4, 5, 5, 5, 5, 0
    };
    static const uint16_t db[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
        513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static const uint8_t de[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10,
        10, 11, 11, 12, 12, 13, 13
    };
    for (;;) {
        int sym = huff_decode(s, lit);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (inf_put(s, (uint8_t)sym) != 0) return -1;
            continue;
        }
        if (sym == 256) return 0;
        if (sym < 257 || sym > 285) { inf_drop(s); return -1; }
        int li = sym - 257;
        int length = lb[li] + (le[li] ? inf_bits(s, le[li]) : 0);
        if (s->err) return -1;
        int dsym = huff_decode(s, dist);
        if (dsym < 0 || dsym > 29) { inf_drop(s); return -1; }
        int distance = db[dsym] + (de[dsym] ? inf_bits(s, de[dsym]) : 0);
        if (s->err || distance <= 0 || (size_t)distance > s->out_len) {
            inf_drop(s);
            return -1;
        }
        for (int i = 0; i < length; i++) {
            uint8_t b = s->out[s->out_len - (size_t)distance];
            if (inf_put(s, b) != 0) return -1;
        }
    }
}

static int inf_dynamic(mb_inf_t *s) {
    static const uint8_t order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    int hlit = inf_bits(s, 5) + 257;
    int hdist = inf_bits(s, 5) + 1;
    int hclen = inf_bits(s, 4) + 4;
    if (s->err || hlit > 286 || hdist > 30) { inf_drop(s); return -1; }
    uint8_t clen[19];
    memset(clen, 0, sizeof(clen));
    for (int i = 0; i < hclen; i++) {
        int v = inf_bits(s, 3);
        if (s->err) return -1;
        clen[order[i]] = (uint8_t)v;
    }
    mb_huff_t clh;
    if (huff_build(&clh, clen, 19) != 0) { inf_drop(s); return -1; }
    uint8_t lens[320];
    int n = hlit + hdist;
    int i = 0;
    while (i < n) {
        int sym = huff_decode(s, &clh);
        if (sym < 0) return -1;
        if (sym < 16) {
            lens[i++] = (uint8_t)sym;
        } else if (sym == 16) {
            if (i == 0) { inf_drop(s); return -1; }
            int rep = inf_bits(s, 2) + 3;
            if (s->err || rep > n - i) { inf_drop(s); return -1; }
            uint8_t v = lens[i - 1];
            while (rep--) lens[i++] = v;
        } else if (sym == 17) {
            int rep = inf_bits(s, 3) + 3;
            if (s->err || rep > n - i) { inf_drop(s); return -1; }
            while (rep--) lens[i++] = 0;
        } else if (sym == 18) {
            int rep = inf_bits(s, 7) + 11;
            if (s->err || rep > n - i) { inf_drop(s); return -1; }
            while (rep--) lens[i++] = 0;
        } else {
            inf_drop(s);
            return -1;
        }
    }
    if (lens[256] == 0) { inf_drop(s); return -1; }
    mb_huff_t lit, dist;
    if (huff_build(&lit, lens, hlit) != 0 ||
        huff_build(&dist, lens + hlit, hdist) != 0) {
        inf_drop(s);
        return -1;
    }
    return inf_block(s, &lit, &dist);
}

static int inf_fixed(mb_inf_t *s) {
    uint8_t ll[288];
    int i;
    for (i = 0; i < 144; i++) ll[i] = 8;
    for (; i < 256; i++) ll[i] = 9;
    for (; i < 280; i++) ll[i] = 7;
    for (; i < 288; i++) ll[i] = 8;
    uint8_t dl[32];
    for (i = 0; i < 32; i++) dl[i] = 5;
    mb_huff_t lit, dist;
    if (huff_build(&lit, ll, 288) != 0 ||
        huff_build(&dist, dl, 32) != 0) {
        inf_drop(s);
        return -1;
    }
    return inf_block(s, &lit, &dist);
}

static int inf_stored(mb_inf_t *s) {
    inf_align(s);
    if (s->err) return -1;
    int b0 = inf_byte(s), b1 = inf_byte(s);
    int b2 = inf_byte(s), b3 = inf_byte(s);
    if (s->err) return -1;
    uint16_t len = (uint16_t)(b0 | (b1 << 8));
    uint16_t nlen = (uint16_t)(b2 | (b3 << 8));
    if ((uint16_t)(len ^ nlen) != 0xffffu) { inf_drop(s); return -1; }
    for (uint16_t i = 0; i < len; i++) {
        int b = inf_byte(s);
        if (s->err || inf_put(s, (uint8_t)b) != 0) return -1;
    }
    return 0;
}

static int dyld_inflate_symbols(const uint8_t *src, size_t src_size,
                                 uint8_t **out, size_t *out_len) {
    *out = NULL;
    *out_len = 0;
    if (!src || src_size < 2) return -1;
    uint8_t cmf = src[0], flg = src[1];
    if ((cmf & 0x0f) != 8 || (cmf >> 4) > 7 ||
        ((((unsigned)cmf << 8) | flg) % 31u) != 0)
        return -1;
    size_t start = 2;
    if (flg & 0x20) {
        if (src_size < 6) return -1;
        start = 6;
    }
    mb_inf_t s;
    memset(&s, 0, sizeof(s));
    s.in = src + start;
    s.in_size = src_size - start;
    int final = 0;
    while (!final && !s.err) {
        final = inf_bits(&s, 1);
        int type = inf_bits(&s, 2);
        if (s.err) break;
        int rc;
        if (type == 0) rc = inf_stored(&s);
        else if (type == 1) rc = inf_fixed(&s);
        else if (type == 2) rc = inf_dynamic(&s);
        else { inf_drop(&s); rc = -1; }
        if (rc != 0) break;
    }
    if (s.err || !final) {
        free(s.out);
        return -1;
    }
    inf_align(&s);
    int c0 = inf_byte(&s), c1 = inf_byte(&s);
    int c2 = inf_byte(&s), c3 = inf_byte(&s);
    if (s.err) {
        free(s.out);
        return -1;
    }
    uint32_t want = ((uint32_t)c0 << 24) | ((uint32_t)c1 << 16) |
                    ((uint32_t)c2 << 8) | (uint32_t)c3;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < s.out_len; i++) {
        a = (a + s.out[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    if (((b << 16) | a) != want) {
        free(s.out);
        return -1;
    }
    *out = s.out;
    *out_len = s.out_len;
    return 0;
}

static int dyld_chained_ptr_format(uint16_t ptr_format) {
    /* MachO.h: 1 = legacy fixture alias for ARM64E/PTR_64, 2 = PTR_64,
     * 3 = PTR_32, 4 = PTR_32_CACHE, 5 = PTR_32_FIRMWARE,
     * 6 = PTR_64_OFFSET. Formats 1/2/3/5 carry a vmaddr target; formats
     * 4/6 carry a runtime offset (4: from the image base, acting as the
     * cache base because no shared-cache parser exists; 6: from image base). */
    return ptr_format == 1 || ptr_format == 2 || ptr_format == 3 ||
           ptr_format == 4 || ptr_format == 5 || ptr_format == 6;
}

/* Wave 4 DB4.3 A: structured names for unsupported chained pointer
 * formats (especially arm64e 7/9/12) in the quoted LC_DYLD_CHAINED_FIXUPS
 * error, so a real Apple arm64e binary fails predictably instead of
 * crashing or being silently skipped. */
static const char *dyld_chained_ptr_format_name(uint16_t ptr_format) {
    switch (ptr_format) {
    case 1: return "DYLD_CHAINED_PTR_ARM64E";
    case 2: return "DYLD_CHAINED_PTR_64";
    case 3: return "DYLD_CHAINED_PTR_32";
    case 4: return "DYLD_CHAINED_PTR_32_CACHE";
    case 5: return "DYLD_CHAINED_PTR_32_FIRMWARE";
    case 6: return "DYLD_CHAINED_PTR_64_OFFSET";
    case 7: return "DYLD_CHAINED_PTR_ARM64E_KERNEL";
    case 8: return "DYLD_CHAINED_PTR_64_KERNEL_CACHE";
    case 9: return "DYLD_CHAINED_PTR_ARM64E_USERLAND";
    case 10: return "DYLD_CHAINED_PTR_ARM64E_FIRMWARE";
    case 11: return "DYLD_CHAINED_PTR_X86_64_KERNEL_CACHE";
    case 12: return "DYLD_CHAINED_PTR_ARM64E_USERLAND24";
    case 13: return "DYLD_CHAINED_PTR_ARM64E_SHARED_CACHE";
    case 14: return "DYLD_CHAINED_PTR_ARM64E_SEGMENTED";
    default: return "unknown";
    }
}

static int dyld_chained_ptr_format_is_arm64e(uint16_t ptr_format) {
    return ptr_format == 7 || ptr_format == 9 || ptr_format == 12;
}

static int dyld_chained_ptr_is_32bit(uint16_t ptr_format) {
    return ptr_format == 3 || ptr_format == 4 || ptr_format == 5;
}

static int dyld_chained_ptr_is_offset(uint16_t ptr_format) {
    return ptr_format == 4 || ptr_format == 6;
}

/* Self-check helper (used by dyld_rebase.c): report whether the image uses
 * a 32-bit chain and whether that format has a bind bit (PTR_32 only). */
static int dyld_chained_node_ptr_info(mb_dyld_node_t *node, int *is32,
                                        int *has_bind_bit) {
    if (is32) *is32 = 0;
    if (has_bind_bit) *has_bind_bit = 0;
    if (!node || !node->img || !node->lc.has_chained_fixups ||
        !node->lc.chained_size)
        return 0;
    const mb_dyld_lc_t *lc = &node->lc;
    const mb_image_t *img = node->img;
    if ((uint64_t)img->slice_off + lc->chained_off + lc->chained_size >
        img->size)
        return 0;
    const uint8_t *fix = img->buf + img->slice_off + lc->chained_off;
    size_t fix_size = lc->chained_size;
    if (fix_size < 28) return 0;
    uint32_t starts_off = rd32(fix + 4);
    if ((uint64_t)starts_off + 4 > fix_size) return 0;
    const uint8_t *starts = fix + starts_off;
    size_t starts_size = fix_size - starts_off;
    uint32_t seg_count = rd32(starts);
    if ((uint64_t)4 + (uint64_t)seg_count * 4 > starts_size) return 0;
    for (uint32_t si = 0; si < seg_count; si++) {
        uint32_t so = rd32(starts + 4 + (size_t)si * 4);
        if (so == 0) continue;
        if (so >= starts_size || starts_size - so < 22) continue;
        const uint8_t *ss = starts + so;
        uint16_t ptr_format = rd16(ss + 6);
        if (dyld_chained_ptr_is_32bit(ptr_format)) {
            if (is32) *is32 = 1;
            if (has_bind_bit) *has_bind_bit = (ptr_format == 3);
            return 1;
        }
    }
    return 0;
}

/* Walk one chained-fixup chain starting at seg_off (segment-relative bytes).
 * 64-bit formats 1/2/6 use 8-byte entries; 32-bit formats 3/4/5 use 4-byte
 * entries (DB3.3 A). Every format uses a 4-byte stride for the next field.
 * Format 3 is PTR_32: bind bit 31, ordinal 20 bits, addend 6 bits, next 5
 * bits; rebase target is a 26-bit vmaddr and values greater than
 * max_valid_pointer are non-pointers restored by subtracting the Apple bias.
 * Format 4 is PTR_32_CACHE: rebase-only, target 30 bits + next 2 bits;
 * the target is an offset from the image base (no shared cache is parsed).
 * Format 5 is PTR_32_FIRMWARE: rebase-only, 26-bit vmaddr target + next 6. */
static int dyld_chained_walk(dyld_env_t *env, mb_dyld_node_t *node,
                               mb_seg_map_t *seg, uint64_t seg_off,
                               uint16_t ptr_format,
                               const mb_chained_import_t *imports,
                               uint32_t imports_count,
                               uint32_t max_valid_pointer) {
    uint64_t image_base = node->base;
    uint64_t off = seg_off;
    uint64_t guard = 0;
    int is32 = dyld_chained_ptr_is_32bit(ptr_format);
    for (;;) {
        uint64_t addr = seg->vmaddr + off;
        if (off + (is32 ? 4u : 8u) > seg->vmsize) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS chain node at 0x%llx outside segment %s",
                        node->resolved, (unsigned long long)addr, seg->segname);
            return MB_ERR_FORMAT;
        }
        uint64_t next = 0;
        int rc = MB_OK;
        if (is32) {
            uint32_t raw32 = 0;
            memcpy(&raw32, (const void *)(uintptr_t)addr, 4);
            if (ptr_format == 3) {
                int is_bind = (int)((raw32 >> 31) & 1u);
                next = (raw32 >> 26) & 0x1Fu;
                if (is_bind) {
                    uint32_t ordinal = raw32 & 0xFFFFFu;
                    uint64_t inline_addend = (raw32 >> 20) & 0x3Fu;
                    if (ordinal >= imports_count) {
                        dyld_seterr(env, MB_ERR_FORMAT,
                                    "\"%s\": LC_DYLD_CHAINED_FIXUPS bind ordinal %u >= imports_count %u",
                                    node->resolved, ordinal, imports_count);
                        return MB_ERR_FORMAT;
                    }
                    uint64_t value = 0;
                    int st = dyld_resolve_ordinal(
                        env, node,
                        dyld_chained_ordinal(imports[ordinal].lib_ordinal),
                        imports[ordinal].name, imports[ordinal].weak,
                        (void **)&value);
                    if (st == 3) return MB_ERR_FORMAT;
                    if (st == 2) {
                        dyld_missing_add(env, imports[ordinal].name);
                        env->failed = 1;
                        value = 0;
                    } else if (st == 1) {
                        value = 0;
                        if (env->ctx) env->ctx->weak_bind_count++;
                    }
                    uint64_t v = value + (uint64_t)imports[ordinal].addend +
                                 inline_addend;
                    rc = dyld_write_u32(env, node, addr, (uint32_t)v,
                                         "chained fixup bind");
                    if (rc != MB_OK) return rc;
                    if (env->ctx) env->ctx->chained_fixups_count++;
                } else {
                    uint32_t target = raw32 & 0x3FFFFFFu;
                    uint32_t v;
                    if (target > max_valid_pointer) {
                        /* Out-of-range rebases are non-pointers: undo the
                         * Apple bias (64MB + max_valid_pointer) / 2. */
                        uint32_t bias = (uint32_t)((0x4000000ULL +
                                                    (uint64_t)max_valid_pointer) /
                                                    2ULL);
                        v = (uint32_t)(target - bias);
                    } else {
                        v = (uint32_t)((uint64_t)target + node->slide);
                    }
                    rc = dyld_write_u32(env, node, addr, v,
                                         "chained fixup rebase");
                    if (rc != MB_OK) return rc;
                    if (env->ctx) env->ctx->chained_fixups_count++;
                }
            } else if (ptr_format == 4) {
                next = (raw32 >> 30) & 0x3u;
                uint64_t target = raw32 & 0x3FFFFFFFu;
                uint32_t v = (uint32_t)(image_base + target);
                rc = dyld_write_u32(env, node, addr, v,
                                     "chained fixup rebase");
                if (rc != MB_OK) return rc;
                if (env->ctx) env->ctx->chained_fixups_count++;
            } else {                                      /* format 5 */
                next = (raw32 >> 26) & 0x3Fu;
                uint64_t target = raw32 & 0x3FFFFFFu;
                uint32_t v = (uint32_t)(target + node->slide);
                rc = dyld_write_u32(env, node, addr, v,
                                     "chained fixup rebase");
                if (rc != MB_OK) return rc;
                if (env->ctx) env->ctx->chained_fixups_count++;
            }
        } else {
            uint64_t raw = 0;
            memcpy(&raw, (const void *)(uintptr_t)addr, 8);
            int is_bind = (int)((raw >> 63) & 1ULL);
            next = (raw >> 51) & 0xFFFULL;
            if (is_bind) {
                uint32_t ordinal = (uint32_t)(raw & 0xFFFFFFULL);
                uint64_t inline_addend = (raw >> 24) & 0xFFULL;
                if (ordinal >= imports_count) {
                    dyld_seterr(env, MB_ERR_FORMAT,
                                "\"%s\": LC_DYLD_CHAINED_FIXUPS bind ordinal %u >= imports_count %u",
                                node->resolved, ordinal, imports_count);
                    return MB_ERR_FORMAT;
                }
                uint64_t value = 0;
                int st = dyld_resolve_ordinal(
                    env, node,
                    dyld_chained_ordinal(imports[ordinal].lib_ordinal),
                    imports[ordinal].name, imports[ordinal].weak,
                    (void **)&value);
                if (st == 3) return MB_ERR_FORMAT;
                if (st == 2) {
                    dyld_missing_add(env, imports[ordinal].name);
                    env->failed = 1;
                    value = 0;
                } else if (st == 1) {
                    value = 0;
                    if (env->ctx) env->ctx->weak_bind_count++;
                }
                uint64_t v = value + (uint64_t)imports[ordinal].addend +
                             inline_addend;
                rc = dyld_write_u64(env, node, addr, v, "chained fixup bind");
                if (rc != MB_OK) return rc;
                if (env->ctx) env->ctx->chained_fixups_count++;
            } else {
                uint64_t target = raw & 0xFFFFFFFFFULL;      /* 36 bits */
                uint64_t high8 = (raw >> 36) & 0xFFULL;
                uint64_t v = 0;
                if (target != 0 || high8 != 0) {
                    uint64_t base_target;
                    if (dyld_chained_ptr_is_offset(ptr_format))
                        base_target = image_base + target;
                    else
                        base_target = target + node->slide;
                    v = (base_target & 0x00FFFFFFFFFFFFFFULL) | (high8 << 56);
                }
                rc = dyld_write_u64(env, node, addr, v,
                                     "chained fixup rebase");
                if (rc != MB_OK) return rc;
                if (env->ctx) env->ctx->chained_fixups_count++;
            }
        }
        if (next == 0) break;
        off += next * 4;                     /* 4-byte stride for all formats */
        if (++guard > 1000000ULL) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS chain too long (loop?)",
                        node->resolved);
            return MB_ERR_FORMAT;
        }
    }
    return MB_OK;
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
    if (symbols_format != 0 && symbols_format != 1) {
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
    uint8_t *inflated = NULL;
    size_t inflated_len = 0;
    const char *strpool;
    size_t strpool_size;
    if (symbols_format == 1 && imports_count > 0) {
        if (dyld_inflate_symbols(fix + symbols_off, fix_size - symbols_off,
                                  &inflated, &inflated_len) != 0) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS compressed symbol pool zlib inflate failed",
                        node->resolved);
            return MB_ERR_FORMAT;
        }
        strpool = (const char *)inflated;
        strpool_size = inflated_len;
    } else {
        strpool = (const char *)(fix + symbols_off);
        strpool_size = fix_size - symbols_off;
    }

    mb_chained_import_t *imports = calloc(imports_count ? imports_count : 1,
                                           sizeof(*imports));
    if (!imports) {
        dyld_seterr(env, MB_ERR_MAP, "out of memory (chained imports)");
        free(inflated);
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
        uint32_t ss_size = rd32(ss);
        uint16_t page_size = rd16(ss + 4);
        uint16_t ptr_format = rd16(ss + 6);
        uint32_t max_valid_pointer = rd32(ss + 16);
        uint16_t page_count = rd16(ss + 20);
        if (ss_size < 22u + (size_t)page_count * 2 ||
            (size_t)ss_size > starts_size - so) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS starts_in_segment size %u out of bounds",
                        node->resolved, ss_size);
            rc = MB_ERR_FORMAT; goto out;
        }
        if (page_size != 0x1000 && page_size != 0x4000) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS page size 0x%x unsupported",
                        node->resolved, page_size);
            rc = MB_ERR_FORMAT; goto out;
        }
        if (!dyld_chained_ptr_format(ptr_format)) {
            const char *fname = dyld_chained_ptr_format_name(ptr_format);
            if (dyld_chained_ptr_format_is_arm64e(ptr_format)) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": LC_DYLD_CHAINED_FIXUPS pointer format %u (%s) is arm64e and not supported (arm64e execution is out of scope)",
                            node->resolved, ptr_format, fname);
            } else {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": LC_DYLD_CHAINED_FIXUPS pointer format %u (%s) not supported (64-bit: 1/2/6; 32-bit: 3/4/5; arm64e: 7/9/12)",
                            node->resolved, ptr_format, fname);
            }
            rc = MB_ERR_FORMAT; goto out;
        }
        if (si >= img->nsegs || dyld_seg_is_pagezero(&img->segs[si])) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": LC_DYLD_CHAINED_FIXUPS segment %u is not mapped",
                        node->resolved, si);
            rc = MB_ERR_FORMAT; goto out;
        }
        mb_seg_map_t *seg = &img->segs[si];
        uint32_t overflow_max = (ss_size - 22u) / 2u;
        for (uint16_t pg = 0; pg < page_count; pg++) {
            uint16_t ps = rd16(ss + 22 + (size_t)pg * 2);
            if (ps == 0xFFFF) continue;                 /* PTR_START_NONE */
            if (ps & 0x8000) {                          /* PTR_START_MULTI */
                uint32_t idx = ps & 0x7FFFu;
                int closed = 0;
                while (!closed) {
                    if (idx >= overflow_max) {
                        dyld_seterr(env, MB_ERR_FORMAT,
                                    "\"%s\": LC_DYLD_CHAINED_FIXUPS multi-start index %u out of bounds (segment %s, page %u)",
                                    node->resolved, idx, seg->segname, pg);
                        rc = MB_ERR_FORMAT; goto out;
                    }
                    uint16_t e = rd16(ss + 22 + (size_t)idx * 2);
                    closed = (e & 0x8000) != 0;          /* PTR_START_LAST */
                    uint16_t start = (uint16_t)(e & 0x7FFFu);
                    if (start >= page_size) {
                        dyld_seterr(env, MB_ERR_FORMAT,
                                    "\"%s\": LC_DYLD_CHAINED_FIXUPS multi-start offset 0x%x exceeds page size (segment %s, page %u)",
                                    node->resolved, start, seg->segname, pg);
                        rc = MB_ERR_FORMAT; goto out;
                    }
                    uint64_t off = (uint64_t)pg * page_size + start;
                    if (off >= seg->vmsize) {
                        dyld_seterr(env, MB_ERR_FORMAT,
                                    "\"%s\": LC_DYLD_CHAINED_FIXUPS multi-start chain at 0x%llx outside segment %s",
                                    node->resolved,
                                    (unsigned long long)(seg->vmaddr + off),
                                    seg->segname);
                        rc = MB_ERR_FORMAT; goto out;
                    }
                    rc = dyld_chained_walk(env, node, seg, off, ptr_format,
                                             imports, imports_count,
                                             max_valid_pointer);
                    if (rc != MB_OK) goto out;
                    idx++;
                }
            } else {
                uint64_t off = (uint64_t)pg * page_size + ps;
                if (off >= seg->vmsize) {
                    dyld_seterr(env, MB_ERR_FORMAT,
                                "\"%s\": LC_DYLD_CHAINED_FIXUPS chain at 0x%llx outside segment %s",
                                node->resolved,
                                (unsigned long long)(seg->vmaddr + off), seg->segname);
                    rc = MB_ERR_FORMAT; goto out;
                }
                rc = dyld_chained_walk(env, node, seg, off, ptr_format,
                                         imports, imports_count,
                                         max_valid_pointer);
                if (rc != MB_OK) goto out;
            }
        }
    }
out:
    free(imports);
    free(inflated);
    if (rc == MB_OK && env->failed) rc = MB_ERR_SYMBOL;
    return rc;
}

#endif /* MB_DYLD_BIND_C */
