/*
 * dyld_rebase.c — LC_DYLD_INFO rebase walker and mapped-memory writes.
 * Owned by agent B; included by dyld.c (unity build).
 */
#ifndef MB_DYLD_REBASE_C
#define MB_DYLD_REBASE_C

static int dyld_prot_of_initprot(uint32_t mach_prot) {
    int p = 0;
    if (mach_prot & 1) p |= PROT_READ;
    if (mach_prot & 2) p |= PROT_WRITE;
    if (mach_prot & 4) p |= PROT_EXEC;
    return p;
}

static int dyld_seg_is_pagezero(const mb_seg_map_t *s) {
    return strcmp(s->segname, "__PAGEZERO") == 0;
}

/* Find a segment of node's image by runtime vmaddr. We mutate each image's
 * seg vmaddr to the mapped (slid) address in dyld_map_dylib(), so runtime
 * addresses compare directly for both main (slide 0) and loaded dylibs. */
static mb_seg_map_t *dyld_seg_for_runtime(mb_dyld_node_t *node, uint64_t addr,
                                           size_t len) {
    if (!node || !node->img) return NULL;
    for (size_t i = 0; i < node->img->nsegs; i++) {
        mb_seg_map_t *s = &node->img->segs[i];
        if (dyld_seg_is_pagezero(s) || s->vmsize == 0) continue;
        if (addr >= s->vmaddr && addr + len <= s->vmaddr + s->vmsize)
            return s;
    }
    return NULL;
}

static int dyld_addr_mapped(mb_dyld_node_t *node, uint64_t addr, size_t len) {
    return dyld_seg_for_runtime(node, addr, len) != NULL;
}

/* Write bytes into mapped guest memory, temporarily adding write access to
 * pages whose segment is read-only. Quoted path in errors. */
static int dyld_write_mem(dyld_env_t *env, mb_dyld_node_t *node, uint64_t addr,
                           const void *data, size_t len, const char *what) {
    mb_seg_map_t *s = dyld_seg_for_runtime(node, addr, len);
    if (!s) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s at 0x%llx is outside mapped segments",
                    node && node->img ? node->resolved : "?",
                    what, (unsigned long long)addr);
        return MB_ERR_FORMAT;
    }
    int prot = dyld_prot_of_initprot(s->initprot);
    uintptr_t page = (uintptr_t)(addr & ~0xfffULL);
    uintptr_t end = (uintptr_t)(addr + len);
    size_t plen = (size_t)((((end + 0xfff) & ~(uintptr_t)0xfff)) - page);
    int changed = 0;
    if (!(prot & PROT_WRITE)) {
        if (mprotect((void *)page, plen, prot | PROT_WRITE) != 0) {
            dyld_seterr(env, MB_ERR_MAP,
                        "\"%s\": mprotect(0x%llx, 0x%zx, RW) for %s failed: %s",
                        node->resolved, (unsigned long long)addr, plen, what,
                        strerror(errno));
            return MB_ERR_MAP;
        }
        changed = 1;
    }
    memcpy((void *)(uintptr_t)addr, data, len);
    if (changed) mprotect((void *)page, plen, prot);
    return MB_OK;
}

static int dyld_read_mem(dyld_env_t *env, mb_dyld_node_t *node, uint64_t addr,
                          void *out, size_t len, const char *what) {
    if (!dyld_addr_mapped(node, addr, len)) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": %s at 0x%llx is outside mapped segments",
                    node && node->img ? node->resolved : "?",
                    what, (unsigned long long)addr);
        return MB_ERR_FORMAT;
    }
    memcpy(out, (const void *)(uintptr_t)addr, len);
    return MB_OK;
}

static int dyld_write_u64(dyld_env_t *env, mb_dyld_node_t *node, uint64_t addr,
                           uint64_t v, const char *what) {
    return dyld_write_mem(env, node, addr, &v, 8, what);
}

static int dyld_write_u32(dyld_env_t *env, mb_dyld_node_t *node, uint64_t addr,
                           uint32_t v, const char *what) {
    return dyld_write_mem(env, node, addr, &v, 4, what);
}

/* Apply the LC_DYLD_INFO rebase stream. Done inline by dyld_process_image(),
 * which owns the counters (this helper is kept separate for measurements). */
static int dyld_apply_rebase_stream(dyld_env_t *env, mb_dyld_node_t *node) {
    if (!node || !node->lc.has_dyld_info) return MB_OK;
    mb_dyld_lc_t *lc = &node->lc;
    if (lc->rebase_size == 0) return MB_OK;
    mb_image_t *img = node->img;
    if ((uint64_t)img->slice_off + lc->rebase_off + lc->rebase_size > img->size) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": rebase stream outside file (LC_DYLD_INFO)",
                    node->resolved);
        return MB_ERR_FORMAT;
    }
    const uint8_t *b = img->buf + img->slice_off + lc->rebase_off;
    size_t size = lc->rebase_size;
    size_t pos = 0;
    uint64_t seg_index = 0, addr_off = 0;
    int seg_valid = 0;
    int type = 1;
    int saw_done = 0;
    uint32_t applied = 0;
    uint64_t guard = 0;

    while (pos < size) {
        if (++guard > 10000000ULL) {
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": rebase stream runaway (LC_DYLD_INFO)", node->resolved);
            return MB_ERR_FORMAT;
        }
        uint8_t byte = b[pos++];
        uint8_t op = byte & 0xF0, imm = byte & 0x0F;
        switch (op) {
        case 0x00: /* DONE */
            saw_done = 1;
            break;
        case 0x10: /* SET_TYPE_IMM */
            type = imm;
            if (type == 0) type = 1;
            if (type != 1) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": rebase type %d unsupported (only pointer=1; LC_DYLD_INFO)",
                            node->resolved, type);
                return MB_ERR_FORMAT;
            }
            break;
        case 0x20: { /* SET_SEGMENT_AND_OFFSET_ULEB */
            seg_index = imm;
            uint64_t v = 0;
            if (read_uleb(b, size, &pos, &v) != 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": truncated rebase SET_SEGMENT (LC_DYLD_INFO)",
                            node->resolved);
                return MB_ERR_FORMAT;
            }
            addr_off = v;
            if (seg_index >= img->nsegs) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": rebase segment %llu out of range (%zu; LC_DYLD_INFO)",
                            node->resolved, (unsigned long long)seg_index, img->nsegs);
                return MB_ERR_FORMAT;
            }
            if (dyld_seg_is_pagezero(&img->segs[seg_index])) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": rebase targets __PAGEZERO (LC_DYLD_INFO)",
                            node->resolved);
                return MB_ERR_FORMAT;
            }
            seg_valid = 1;
            break;
        }
        case 0x30: { /* ADD_ADDR_ULEB */
            uint64_t v = 0;
            if (!seg_valid || read_uleb(b, size, &pos, &v) != 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad rebase ADD_ADDR (LC_DYLD_INFO)", node->resolved);
                return MB_ERR_FORMAT;
            }
            addr_off += v;
            break;
        }
        case 0x40: /* ADD_ADDR_IMM_SCALED */
            if (!seg_valid) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": rebase ADD_ADDR_IMM without segment (LC_DYLD_INFO)",
                            node->resolved);
                return MB_ERR_FORMAT;
            }
            addr_off += (uint64_t)imm * 8;
            break;
        case 0x50: /* DO_REBASE_IMM_TIMES */
            if (!seg_valid) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": rebase DO_REBASE_IMM without segment (LC_DYLD_INFO)",
                            node->resolved);
                return MB_ERR_FORMAT;
            }
            for (uint8_t i = 0; i < imm; i++) {
                uint64_t at = img->segs[seg_index].vmaddr + addr_off;
                uint64_t raw = 0;
                if (dyld_read_mem(env, node, at, &raw, 8, "rebase pointer") != MB_OK)
                    return MB_ERR_FORMAT;
                uint64_t v = raw + node->slide;
                if (dyld_write_u64(env, node, at, v, "rebase pointer") != MB_OK)
                    return MB_ERR_FORMAT;
                applied++;
                addr_off += 8;
            }
            break;
        case 0x60: { /* DO_REBASE_ULEB_TIMES */
            uint64_t count = 0;
            if (!seg_valid || read_uleb(b, size, &pos, &count) != 0 ||
                count > 0x1000000ULL) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad rebase ULEB_TIMES (LC_DYLD_INFO)", node->resolved);
                return MB_ERR_FORMAT;
            }
            for (uint64_t i = 0; i < count; i++) {
                uint64_t at = img->segs[seg_index].vmaddr + addr_off;
                uint64_t raw = 0;
                if (dyld_read_mem(env, node, at, &raw, 8, "rebase pointer") != MB_OK)
                    return MB_ERR_FORMAT;
                uint64_t v = raw + node->slide;
                if (dyld_write_u64(env, node, at, v, "rebase pointer") != MB_OK)
                    return MB_ERR_FORMAT;
                applied++;
                addr_off += 8;
            }
            break;
        }
        case 0x70: { /* DO_REBASE_ADD_ADDR_ULEB */
            uint64_t v = 0;
            if (!seg_valid || read_uleb(b, size, &pos, &v) != 0) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad rebase ADD_ADDR opcode (LC_DYLD_INFO)", node->resolved);
                return MB_ERR_FORMAT;
            }
            uint64_t at = img->segs[seg_index].vmaddr + addr_off;
            uint64_t raw = 0;
            if (dyld_read_mem(env, node, at, &raw, 8, "rebase pointer") != MB_OK)
                return MB_ERR_FORMAT;
            uint64_t val = raw + node->slide;
            if (dyld_write_u64(env, node, at, val, "rebase pointer") != MB_OK)
                return MB_ERR_FORMAT;
            applied++;
            addr_off += 8 + v;
            break;
        }
        case 0x80: { /* DO_REBASE_ULEB_TIMES_SKIPPING_ULEB */
            uint64_t count = 0, skip = 0;
            if (!seg_valid || read_uleb(b, size, &pos, &count) != 0 ||
                read_uleb(b, size, &pos, &skip) != 0 || count > 0x1000000ULL) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": bad rebase SKIP opcode (LC_DYLD_INFO)", node->resolved);
                return MB_ERR_FORMAT;
            }
            for (uint64_t i = 0; i < count; i++) {
                uint64_t at = img->segs[seg_index].vmaddr + addr_off;
                uint64_t raw = 0;
                if (dyld_read_mem(env, node, at, &raw, 8, "rebase pointer") != MB_OK)
                    return MB_ERR_FORMAT;
                uint64_t val = raw + node->slide;
                if (dyld_write_u64(env, node, at, val, "rebase pointer") != MB_OK)
                    return MB_ERR_FORMAT;
                applied++;
                addr_off += 8 + skip;
            }
            break;
        }
        default:
            dyld_seterr(env, MB_ERR_FORMAT,
                        "\"%s\": unknown rebase opcode 0x%02x (LC_DYLD_INFO)",
                        node->resolved, op);
            return MB_ERR_FORMAT;
        }
        if (saw_done) break;
    }
    if (!saw_done) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": rebase stream has no DONE (LC_DYLD_INFO)", node->resolved);
        return MB_ERR_FORMAT;
    }
    if (env && env->ctx) env->ctx->rebase_count += applied;
    dyld_logf(env ? env->verbose : 0, "\"%s\": applied %u rebase(s)",
              node->resolved, (unsigned)applied);
    return MB_OK;
}

static int dyld_chained_node_ptr_info(mb_dyld_node_t *node, int *is32,
                                        int *has_bind_bit);

/* Self-check for chained-fixups images: pointer sections must hold runtime
 * pointers, not raw chained words (bit 63 bind for 64-bit formats; bit 31 bind
 * for PTR_32 format 3; formats 4/5 are rebase-only). */
static int dyld_selfcheck_chained_pointers(dyld_env_t *env, mb_dyld_node_t *node) {
    if (!node || !node->lc.has_chained_fixups) return MB_OK;
    int is32 = 0, has_bind_bit = 0;
    (void)dyld_chained_node_ptr_info(node, &is32, &has_bind_bit);
    size_t width = is32 ? 4 : 8;
    for (size_t i = 0; i < node->lc.nsections; i++) {
        mb_dyld_section_t *sec = &node->lc.sections[i];
        uint32_t t = sec->flags & MB_SECTION_TYPE_MASK;
        if (t != MB_SECTION_TYPE_NON_LAZY_SYMBOL_POINTERS &&
            t != MB_SECTION_TYPE_LAZY_SYMBOL_POINTERS &&
            t != MB_SECTION_TYPE_MOD_INIT_FUNC_POINTERS &&
            t != MB_SECTION_TYPE_MOD_TERM_FUNC_POINTERS)
            continue;
        if (sec->size == 0 || (sec->size % width) != 0) continue;
        uint64_t base = sec->addr + node->slide;
        if (!dyld_addr_mapped(node, base, (size_t)sec->size)) continue;
        /* 64-bit: a raw chained bind has bit 63 set. 32-bit PTR_32 (format 3):
         * bit 31 is the bind bit; formats 4/5 have no bind bit. */
        for (uint64_t off = 0; off < sec->size; off += width) {
            if (is32) {
                uint32_t w = 0;
                memcpy(&w, (const void *)(uintptr_t)(base + off), 4);
                if (has_bind_bit && (w >> 31) != 0) {
                    dyld_seterr(env, MB_ERR_FORMAT,
                                "\"%s\": unfixed 32-bit pointer at 0x%llx (%s,%s) after chained fixups",
                                node->resolved,
                                (unsigned long long)(base + off),
                                sec->segname, sec->sectname);
                    return MB_ERR_FORMAT;
                }
            } else {
                uint64_t w = 0;
                memcpy(&w, (const void *)(uintptr_t)(base + off), 8);
                if ((w >> 63) != 0) {
                    dyld_seterr(env, MB_ERR_FORMAT,
                                "\"%s\": unfixed pointer at 0x%llx (%s,%s) after chained fixups",
                                node->resolved, (unsigned long long)(base + off),
                                sec->segname, sec->sectname);
                    return MB_ERR_FORMAT;
                }
            }
        }
    }
    return MB_OK;
}

#endif /* MB_DYLD_REBASE_C */
