/*
 * dyld_symbols.c — export trie, symbol table and two-level namespace lookup.
 *
 * owned by agent B; included by dyld.c (unity build).
 * DB1 = eager binding (all binds resolved at load). DB2 = name-only symbol
 * matching (symbol versions are ignored). DB3 = standalone dylib files only.
 */
#ifndef MB_DYLD_SYMBOLS_C
#define MB_DYLD_SYMBOLS_C

#define MB_N_STAB 0xe0U
#define MB_N_TYPE 0x0eU
#define MB_N_UNDF 0x00U
#define MB_N_ABS 0x02U
#define MB_N_SECT 0x0eU
#define MB_N_EXT 0x01U
#define MB_N_WEAK_DEF 0x0080U

static const char dyld_objc_class_prefix[] = "_OBJC_CLASS_$_";
static const char dyld_objc_metaclass_prefix[] = "_OBJC_METACLASS_$_";

static int dyld_is_objc_reserved(const char *name) {
    if (!name) return 0;
    if (strncmp(name, dyld_objc_class_prefix,
                sizeof(dyld_objc_class_prefix) - 1) == 0) return 1;
    if (strncmp(name, dyld_objc_metaclass_prefix,
                sizeof(dyld_objc_metaclass_prefix) - 1) == 0) return 1;
    return 0;
}

/* Return: 1 found (regular: *addr_out set, kind_out=0; reexport: kind_out=1,
 * *reexport_ordinal_out and import_name set), 0 not found, -1 malformed. */
static int dyld_trie_lookup_ex(const uint8_t *trie, size_t size,
                               const char *name, uint64_t *addr_out,
                               uint64_t *flags_out, int *kind_out,
                               uint32_t *reexport_ordinal_out,
                               char *import_name, size_t import_name_size) {
    if (!trie || !size || !name) return 0;
    size_t pos = 0;
    const char *p = name;
    for (;;) {
        if (pos >= size) return -1;
        uint64_t term_size = 0;
        if (read_uleb(trie, size, &pos, &term_size) != 0) return -1;
        size_t term_pos = pos;
        if (term_size > size - pos) return -1;
        if (term_size > 0 && *p == '\0') {
            size_t tp = term_pos;
            size_t tend = term_pos + (size_t)term_size;
            uint64_t flags = 0;
            if (read_uleb(trie, tend, &tp, &flags) != 0) return -1;
            if (flags_out) *flags_out = flags;
            if (name && kind_out) *kind_out = 0;
            if (flags & MB_EXPORT_REEXPORT) {
                uint64_t ordinal = 0;
                if (read_uleb(trie, tend, &tp, &ordinal) != 0) return -1;
                if (reexport_ordinal_out) *reexport_ordinal_out = (uint32_t)ordinal;
                if (kind_out) *kind_out = 1;
                if (import_name && import_name_size) {
                    import_name[0] = 0;
                    if (tp < tend) {
                        size_t n = strnlen((const char *)trie + tp, tend - tp);
                        if (n == tend - tp) return -1;
                        if (n >= import_name_size) n = import_name_size - 1;
                        memcpy(import_name, trie + tp, n);
                        import_name[n] = 0;
                    }
                }
                if (addr_out) *addr_out = 0;
                return 1;
            }
            uint64_t addr = 0;
            if (read_uleb(trie, tend, &tp, &addr) != 0) return -1;
            if (flags & MB_EXPORT_STUB_AND_RESOLVER) {
                uint64_t resolver = 0;
                if (read_uleb(trie, tend, &tp, &resolver) != 0) return -1;
                addr = resolver;
            }
            if (addr_out) *addr_out = addr;
            return 1;
        }
        pos = term_pos + (size_t)term_size;
        if (pos >= size) return -1;
        uint8_t nchild = trie[pos++];
        int found = 0;
        uint64_t next_off = 0;
        size_t p_len = strlen(p);
        size_t match_len = 0;
        for (uint8_t c = 0; c < nchild; c++) {
            if (pos >= size) return -1;
            size_t estart = pos;
            while (pos < size && trie[pos] != 0) pos++;
            if (pos >= size) return -1;
            size_t elen = pos - estart;
            const uint8_t *edge = trie + estart;
            pos++;                                  /* NUL terminator */
            uint64_t child = 0;
            if (read_uleb(trie, size, &pos, &child) != 0) return -1;
            if (!found && elen <= p_len && memcmp(edge, p, elen) == 0) {
                found = 1;
                next_off = child;
                match_len = elen;
            }
        }
        if (!found) return 0;
        if (next_off >= size) return -1;
        pos = (size_t)next_off;
        p += match_len;
    }
}

static int dyld_trie_lookup(const uint8_t *trie, size_t size, const char *name,
                            uint64_t *addr_out, uint64_t *flags_out) {
    uint64_t addr = 0, flags = 0;
    int kind = 0;
    uint32_t ordinal = 0;
    int r = dyld_trie_lookup_ex(trie, size, name, &addr, &flags, &kind,
                                &ordinal, NULL, 0);
    if (r != 1 || kind != 0) return 0;
    if (addr_out) *addr_out = addr;
    if (flags_out) *flags_out = flags;
    return 1;
}

static void *dyld_node_base(mb_dyld_node_t *node) {
    if (!node || !node->img) return NULL;
    return (void *)(uintptr_t)node->base;
}

/* Wave 4 framework shell lookup: a shell dylib exports its whitelist through
 * the usual libSystem.B re-export trie, and carries a __TEXT,__mb_shell table
 * mapping each symbol name to a guest not-implemented stub offset. Called
 * only when lookup_shim found nothing, so no A shim table entry is shadowed.
 * Table: 16-byte header {"MBS1", version=1, count, names_off}; then count
 * 8-byte {name_off, stub_off} entries (offsets relative to the section). */
static void *dyld_shell_stub_lookup(mb_dyld_node_t *node, const char *name) {
    if (!node || !node->img || !name || !name[0]) return NULL;
    mb_dyld_section_t *sec = dyld_lc_find_section_any(&node->lc, "__mb_shell");
    if (!sec || sec->size < 16) return NULL;
    const mb_image_t *img = node->img;
    if ((uint64_t)img->slice_off + sec->offset > img->size ||
        sec->size > img->size - ((uint64_t)img->slice_off + sec->offset))
        return NULL;
    const uint8_t *tab = img->buf + img->slice_off + sec->offset;
    if (memcmp(tab, "MBS1", 4) != 0) return NULL;
    uint32_t version = rd32(tab + 4);
    uint32_t count = rd32(tab + 8);
    uint32_t names_off = rd32(tab + 12);
    if (version != 1 || names_off > sec->size) return NULL;
    if (count > (sec->size - 16) / 8) return NULL;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *e = tab + 16 + (size_t)i * 8;
        uint32_t name_off = rd32(e);
        uint32_t stub_off = rd32(e + 4);
        if (name_off >= sec->size || names_off + name_off >= sec->size)
            return NULL;
        const char *cand = (const char *)(tab + names_off + name_off);
        size_t left = sec->size - (names_off + name_off);
        size_t n = strnlen(cand, left);
        if (n == left) return NULL;
        if (strcmp(cand, name) == 0)
            return (void *)((uintptr_t)node->base + stub_off);
    }
    return NULL;
}

static int dyld_node_lookup_export(dyld_env_t *env, mb_dyld_node_t *node,
                                   const char *name, int depth,
                                   void **addr_inout, int *weak_def_out);
static void *dyld_lookup_flat_env(dyld_env_t *env, const char *name);

/* Two-level / self / reexport ordinal to node (NULL = shim or weak-missing). */
static mb_dyld_node_t *dyld_dep_node(mb_dyld_node_t *req, int ordinal) {
    if (!req || ordinal < 1 || (size_t)ordinal > req->lc.ndeps) return NULL;
    mb_dyld_dep_t *d = &req->lc.deps[ordinal - 1];
    return d->node;
}

/* Real Apple binaries bind Foundation classes (for example NSDictionary and
 * NSConstantArray) through CoreFoundation's re-export surface. The generated
 * CoreFoundation replacement exports CF symbols, not every re-exported ObjC
 * class, so for reserved ObjC metadata names ask the host ObjC bridge
 * (lookup_shim) when the named dependency's export trie has no entry. */
static void *dyld_objc_reserved_fallback(dyld_env_t *env, const char *name) {
    if (!name || !dyld_is_objc_reserved(name)) return NULL;
    if (!env || !env->ctx || !env->ctx->lookup_shim) return NULL;
    return env->ctx->lookup_shim(name);
}

/* LC_REEXPORT_DYLIB re-exports all symbols of the dependency. Used as a
 * fallback when the trie's re-export terminal is absent or unhelpful. */
static int dyld_node_reexports(dyld_env_t *env, mb_dyld_node_t *node,
                                const char *name, int depth,
                                void **addr_inout, int *weak_def_out) {
    if (!node || depth > 16) return 0;
    for (size_t i = 0; i < node->lc.ndeps; i++) {
        mb_dyld_dep_t *d = &node->lc.deps[i];
        if (d->kind != DYLD_DEP_REEXPORT || !d->node) continue;
        if (dyld_node_lookup_export(env, d->node, name, depth + 1,
                                    addr_inout, weak_def_out))
            return 1;
    }
    return 0;
}

/* Look up a symbol in one dependency's export list, following re-exports. */
static int dyld_reexport_lookup(dyld_env_t *env, mb_dyld_node_t *node,
                                int ordinal, const char *name, int depth,
                                void **addr_inout, int *weak_def_out) {
    if (depth > 16) return 0;
    if (ordinal == 0) {
        /* Self ordinal in a re-export table. */
        return dyld_node_lookup_export(env, node, name, depth + 1,
                                       addr_inout, weak_def_out);
    }
    if (ordinal < 0) return 0;
    (void)dyld_dep_node(node, ordinal);
    if (!node || (size_t)ordinal > node->lc.ndeps) return 0;
    mb_dyld_dep_t *d = &node->lc.deps[ordinal - 1];
    if (d->kind == DYLD_DEP_SHIM) {
        if (env && env->ctx && env->ctx->lookup_shim) {
            void *p = env->ctx->lookup_shim(name);
            if (p) { *addr_inout = p; if (weak_def_out) *weak_def_out = 0; return 1; }
        }
        /* Wave 4: framework shell whitelist symbols re-export to libSystem.B
         * as before; when the host shim table has no implementation, resolve
         * to the shell's guest not-implemented stub. */
        void *shell = dyld_shell_stub_lookup(node, name);
        if (shell) {
            if (addr_inout) *addr_inout = shell;
            if (weak_def_out) *weak_def_out = 0;
            return 1;
        }
        return 0;
    }
    if (!d->node) return 0;
    return dyld_node_lookup_export(env, d->node, name, depth + 1,
                                   addr_inout, weak_def_out);
}

/* Resolve through a node's export trie (with re-exports) and defined symtab. */
static int dyld_node_lookup_export(dyld_env_t *env, mb_dyld_node_t *node,
                                   const char *name, int depth,
                                   void **addr_inout, int *weak_def_out) {
    if (!node || !node->img || !name || depth > 16) return 0;
    if (weak_def_out) *weak_def_out = 0;
    if (node->is_shim) {
        if (env && env->ctx && env->ctx->lookup_shim) {
            void *p = env->ctx->lookup_shim(name);
            if (p) {
                if (addr_inout) *addr_inout = p;
                return 1;
            }
        }
        return 0;
    }
    uint32_t eoff = 0, esize = 0;
    if (dyld_lc_exports(&node->lc, &eoff, &esize) && esize) {
        const uint8_t *trie = node->img->buf + node->img->slice_off + eoff;
        uint64_t taddr = 0, flags = 0;
        int kind = 0;
        uint32_t ord = 0;
        char imp[512] = {0};
        int r = dyld_trie_lookup_ex(trie, esize, name, &taddr, &flags,
                                    &kind, &ord, imp, sizeof(imp));
        if (r < 0) {
            dyld_logf(env ? env->verbose : 0,
                      "\"%s\": malformed export trie for \"%s\"",
                      node->resolved, name);
            if (dyld_node_reexports(env, node, name, depth + 1,
                                    addr_inout, weak_def_out))
                return 1;
            return 0;
        }
        if (r == 1) {
            if (kind == 0) {
                if (addr_inout)
                    *addr_inout = (void *)(uintptr_t)((uintptr_t)dyld_node_base(node) +
                                                     (uintptr_t)taddr);
                if (weak_def_out) *weak_def_out = (flags & MB_EXPORT_WEAK_DEFINITION) != 0;
                return 1;
            }
            const char *imp_name = imp[0] ? imp : name;
            void *a = NULL;
            int weak = 0;
            if (dyld_reexport_lookup(env, node, (int)ord, imp_name, depth + 1,
                                     &a, &weak)) {
                if (addr_inout) *addr_inout = a;
                if (weak_def_out)
                    *weak_def_out = (flags & MB_EXPORT_WEAK_DEFINITION) || weak;
                return 1;
            }
            if (dyld_node_reexports(env, node, imp_name, depth + 1,
                                    addr_inout, weak_def_out)) {
                if (weak_def_out && (flags & MB_EXPORT_WEAK_DEFINITION))
                    *weak_def_out = 1;
                return 1;
            }
            /* The re-export target may be in the flat namespace. */
            if (env) {
                void *fp = dyld_lookup_flat_env(env, imp_name);
                if (fp) {
                    if (addr_inout) *addr_inout = fp;
                    if (weak_def_out)
                        *weak_def_out = (flags & MB_EXPORT_WEAK_DEFINITION) != 0;
                    return 1;
                }
            }
            return 0;
        }
    }
    if (dyld_node_reexports(env, node, name, depth + 1,
                            addr_inout, weak_def_out))
        return 1;
    /* Fall back to defined external symbols in LC_SYMTAB. */
    if (!node->lc.has_symtab || node->lc.nsyms == 0) return 0;
    const mb_image_t *img = node->img;
    uint64_t symfile = (uint64_t)img->slice_off + node->lc.symoff;
    uint64_t strfile = (uint64_t)img->slice_off + node->lc.stroff;
    if (symfile > img->size || strfile > img->size) return 0;
    if ((uint64_t)node->lc.nsyms * 16 > img->size - symfile) return 0;
    if (node->lc.strsize > img->size - strfile) return 0;

    const uint8_t *nl = img->buf + symfile;
    const char *str = (const char *)img->buf + strfile;
    for (uint32_t i = 0; i < node->lc.nsyms; i++) {
        const uint8_t *e = nl + (size_t)i * 16;
        uint32_t strx = rd32(e);
        uint8_t type = e[4];
        uint16_t desc = rd16(e + 6);
        uint64_t value = rd64(e + 8);
        if (type & MB_N_STAB) continue;
        if (!(type & MB_N_EXT)) continue;
        uint8_t nt = type & MB_N_TYPE;
        if (nt != MB_N_SECT && nt != MB_N_ABS) continue;
        if (strx >= node->lc.strsize) continue;
        if (strcmp(str + strx, name) == 0) {
            if (addr_inout)
                *addr_inout = (void *)(uintptr_t)(value + node->slide);
            if (weak_def_out) *weak_def_out = (desc & MB_N_WEAK_DEF) != 0;
            return 1;
        }
    }
    return 0;
}

/* Flat lookup with weak coalescing: shims, then strong definitions across the
 * whole graph, then the first weak definition. No missing-symbol recording. */
static void *dyld_lookup_flat_env(dyld_env_t *env, const char *name) {
    if (!name) return NULL;
    if (env && env->ctx && env->ctx->lookup_shim) {
        void *p = env->ctx->lookup_shim(name);
        if (p) return p;
    }
    void *weak = NULL;
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < g_dyld.nnodes; i++) {
            mb_dyld_node_t *n = g_dyld.nodes[i];
            if (!n || !n->img || n->state == DYLD_STATE_LOADING) continue;
            void *a = NULL;
            int wd = 0;
            if (dyld_node_lookup_export(env, n, name, 0, &a, &wd)) {
                if (!wd) return a;
                if (!weak) weak = a;
            }
        }
        if (weak) return weak;
    }
    return NULL;
}

static int dyld_lookup_flat_walk(dyld_env_t *env, const char *name,
                                void **addr_out, int *is_weak_out) {
    void *weak = NULL;
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < g_dyld.nnodes; i++) {
            mb_dyld_node_t *n = g_dyld.nodes[i];
            if (!n || !n->img || n->state == DYLD_STATE_LOADING) continue;
            void *a = NULL;
            int wd = 0;
            if (dyld_node_lookup_export(env, n, name, 0, &a, &wd)) {
                if (!wd) {
                    if (addr_out) *addr_out = a;
                    if (is_weak_out) *is_weak_out = 0;
                    return 1;
                }
                if (!weak) weak = a;
            }
        }
        if (weak) {
            if (addr_out) *addr_out = weak;
            if (is_weak_out) *is_weak_out = 1;
            return 1;
        }
    }
    return 0;
}

/* Coalesce a weak definition with a strong definition elsewhere. */
static void *dyld_coalesce_weak(dyld_env_t *env, const char *name,
                                void *fallback) {
    void *strong = NULL;
    if (dyld_lookup_flat_walk(env, name, &strong, NULL)) return strong;
    return fallback;
}

/* Resolve a bind ordinal.
 * status: 0 = resolved (*value_out), 1 = weak/missing dylib => NULL,
 *         2 = strong missing symbol (caller records it), 3 = invalid ordinal
 *         (caller returns a format error). */
static int dyld_resolve_ordinal(dyld_env_t *env, mb_dyld_node_t *req,
                                 int ordinal, const char *name,
                                 int weak_import, void **value_out) {
    if (value_out) *value_out = NULL;
    void *a = NULL;
    int wd = 0;
    if (ordinal == -2 || ordinal == -3) {           /* flat / weak lookup */
        a = dyld_lookup_flat_env(env, name);
        if (a) { if (value_out) *value_out = a; return 0; }
        return (ordinal == -3 || weak_import ||
                dyld_is_objc_reserved(name)) ? 1 : 2;
    }
    if (ordinal == -1) {                            /* main executable */
        if (!g_dyld.main_node || !g_dyld.main_node->img) {
            a = dyld_lookup_flat_env(env, name);
            if (a) { if (value_out) *value_out = a; return 0; }
            return (weak_import || dyld_is_objc_reserved(name)) ? 1 : 2;
        }
        if (dyld_node_lookup_export(env, g_dyld.main_node, name, 0, &a, &wd)) {
            if (wd) a = dyld_coalesce_weak(env, name, a);
            if (value_out) *value_out = a;
            return 0;
        }
        return (weak_import || dyld_is_objc_reserved(name)) ? 1 : 2;
    }
    if (ordinal == 0) {                             /* self */
        if (dyld_node_lookup_export(env, req, name, 0, &a, &wd)) {
            if (wd) a = dyld_coalesce_weak(env, name, a);
            if (value_out) *value_out = a;
            return 0;
        }
        return (weak_import || dyld_is_objc_reserved(name)) ? 1 : 2;
    }
    if (!req || ordinal < 0 || (size_t)ordinal > req->lc.ndeps) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": bind ordinal %d out of range for \"%s\" (LC_DYLD_INFO)",
                    req ? req->resolved : "?", ordinal, name);
        return 3;
    }
    mb_dyld_dep_t *d = &req->lc.deps[ordinal - 1];
    if (d->kind == DYLD_DEP_SHIM) {
        if (env && env->ctx && env->ctx->lookup_shim)
            a = env->ctx->lookup_shim(name);
        if (!a && (strcmp(name, "dyld_stub_binder") == 0 ||
                   strcmp(name, "_dyld_stub_binder") == 0))
            a = (void *)(uintptr_t)dyld_stub_binder_fallback;
        if (a) { if (value_out) *value_out = a; return 0; }
        return (weak_import || dyld_is_objc_reserved(name)) ? 1 : 2;
    }
    if (!d->node) {
        if (d->kind == DYLD_DEP_WEAK || d->kind == DYLD_DEP_LAZY ||
            d->kind == DYLD_DEP_UPWARD)
            return 1;                               /* weak-missing dependency */
        return (weak_import || dyld_is_objc_reserved(name)) ? 1 : 2;
    }
    if (dyld_node_lookup_export(env, d->node, name, 0, &a, &wd)) {
        if (wd) a = dyld_coalesce_weak(env, name, a);
        if (value_out) *value_out = a;
        return 0;
    }
    a = dyld_objc_reserved_fallback(env, name);
    if (a) {
        if (value_out) *value_out = a;
        return 0;
    }
    if (d->kind == DYLD_DEP_WEAK) return 1;
    return (weak_import || dyld_is_objc_reserved(name)) ? 1 : 2;
}

static int dyld_lookup_exports_only(dyld_env_t *env, mb_dyld_node_t *node,
                                     const char *name, void **out) {
    if (!node || !name) return 0;
    void *a = NULL;
    int wd = 0;
    if (dyld_node_lookup_export(env, node, name, 0, &a, &wd)) {
        if (out) *out = wd ? dyld_coalesce_weak(env, name, a) : a;
        return 1;
    }
    return 0;
}

#endif /* MB_DYLD_SYMBOLS_C */
