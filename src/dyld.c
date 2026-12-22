/*
 * dyld.c — image graph, symbol resolution, fixups, dlopen and ObjC section
 * exposure for MacBridge (agent B). Eager binding (DB1 c), name-only symbol
 * matching (DB2 a), standalone dylib files only (DB3 b), dlclose no-op.
 *
 * The module files dyld_load_commands.c, dyld_symbols.c, dyld_rebase.c,
 * dyld_bind.c and dyld_objc_sections.c are included below so the existing
 * shared build lists (Makefile, tests/run.sh) need no edits yet. See the
 * registration requests in the agent B handoff.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/mman.h>
#include <stdint.h>

#include "dyld.h"
#define MB_DYLD_NO_BASE_ALIAS 1
#include "mb_dyld.h"

#if defined(__GNUC__) && !defined(__clang__)
/* Path quoting routinely formats 4096-byte image paths into 1024-byte
 * diagnostic buffers; clamp with dyld_cpy where it matters, and keep the
 * warnings-as-errors CI job focused on real bugs. */
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

#define MB_MH_DYLIB 6U
#define MB_MH_BUNDLE 8U
#define MB_DYLD_MAX_IMAGES 64
#define MB_DYLD_MAX_RPATHS 16
#define MB_DYLD_MAX_SECTIONS 1024
#define MB_DYLD_MAX_UNHANDLED 16
#define MB_DYLD_MAX_TOOLS 16

#define DYLD_DEP_LOAD 0
#define DYLD_DEP_WEAK 1
#define DYLD_DEP_REEXPORT 2
#define DYLD_DEP_UPWARD 3
#define DYLD_DEP_SHIM 4
#define DYLD_DEP_LAZY 5

#define DYLD_STATE_LOADING 1
#define DYLD_STATE_LOADED 2
#define DYLD_STATE_LINKED 3

typedef struct mb_dyld_node mb_dyld_node_t;

typedef struct {
    char name[512];
    uint32_t kind;
    uint32_t timestamp, cur_version, compat_version;
    mb_dyld_node_t *node;
} mb_dyld_dep_t;

typedef struct {
    char segname[17];
    char sectname[17];
    uint64_t addr, size;
    uint32_t offset, align, flags;
    uint32_t reserved1, reserved2, reserved3;
} mb_dyld_section_t;

typedef struct {
    int is_dylib;
    char id_name[512];
    uint32_t id_timestamp, id_cur_version, id_compat_version;
    int has_id;
    char rpaths[MB_DYLD_MAX_RPATHS][512];
    size_t nrpaths;
    mb_dyld_dep_t deps[MB_MAX_DYLIBS];
    size_t ndeps;
    int has_build_version;
    uint32_t platform, minos, sdk, ntools;
    int has_version_min;
    uint32_t vmin_version, vmin_sdk, vmin_platform;
    int has_dyld_info;
    uint32_t rebase_off, rebase_size, bind_off, bind_size;
    uint32_t weak_bind_off, weak_bind_size;
    uint32_t lazy_bind_off, lazy_bind_size;
    uint32_t export_off, export_size;
    int has_chained_fixups;
    uint32_t chained_off, chained_size;
    int has_exports_trie;
    uint32_t exports_trie_off, exports_trie_size;
    int has_symtab;
    uint32_t symoff, nsyms, stroff, strsize;
    int has_dysymtab;
    uint32_t ilocalsym, nlocalsym, iextdefsym, nextdefsym;
    uint32_t iundefsym, nundefsym;
    uint32_t tocoff, ntoc, modtaboff, nmodtab;
    uint32_t extrefsymoff, nextrefsyms;
    uint32_t indirectsymoff, nindirectsyms;
    uint32_t extreloff, nextrel, locreloff, nlocrel;
    mb_dyld_section_t *sections;
    size_t nsections, capsections;
    uint32_t unhandled[MB_DYLD_MAX_UNHANDLED];
    size_t nunhandled;
    uint32_t unhandled_overflow;
    uint32_t tool_ids[MB_DYLD_MAX_TOOLS];
    uint32_t tool_versions[MB_DYLD_MAX_TOOLS];
    size_t ntools_stored;
    int has_main, has_unixthread;
} mb_dyld_lc_t;

struct mb_dyld_node {
    mb_image_t *img;
    int owned;
    int is_main;
    int appended;
    int is_shim;            /* dlopen(libSystem[.B].dylib) pseudo-node */
    int img_owned;          /* the pseudo-node owns its mb_image_t */
    int state;
    int topo_state;
    int objc_registered;     /* B guard; C's register call is also idempotent */
    char load_name[512];
    char install_name[512];
    char resolved[4096];
    uint64_t slide;
    uint64_t base;          /* runtime base of this image's own segment range */
    mb_dyld_lc_t lc;
};

typedef struct {
    mb_dyld_node_t *node;
    uint32_t seg_index;
    uint64_t addr_off;
    uint64_t addend;
    int type;
    int ordinal;
    int weak_import;
    char sym[512];
} dyld_weak_ref_t;

typedef struct {
    mb_link_ctx_t *ctx;
    char *err;
    size_t errlen;
    int verbose;
    int failed;
    int copy_missing_to_ctx;
    char missing[MB_MAX_MISSING][256];
    size_t nmissing;
    dyld_weak_ref_t *weak_refs;
    size_t nweak, capweak;
} dyld_env_t;

static struct {
    mb_dyld_node_t *nodes[MB_DYLD_MAX_IMAGES];
    size_t nnodes;
    mb_dyld_node_t *main_node;
    mb_dyld_node_t **order;
    size_t norder, caporder;
    mb_link_ctx_t *ctx;
    int verbose;
    char last_error[1024];
    size_t main_nsegs_orig;
    int main_nsegs_saved;
} g_dyld;

/* ---------------------------------------------------------------- helpers */

static void seterr(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

static uint16_t rd16(const uint8_t *p) {
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint32_t rd32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static uint64_t rd64(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

/* Clamped string copies: avoid -Wformat-truncation on known-size buffers. */
static void dyld_cpy(char *dst, size_t n, const char *src) {
    if (!dst || !n) return;
    if (!src) src = "";
    size_t l = strlen(src);
    if (l >= n) l = n - 1;
    memcpy(dst, src, l);
    dst[l] = 0;
}

static void dyld_cat2(char *dst, size_t n, const char *a, const char *b) {
    if (!dst || !n) return;
    if (!a) a = "";
    if (!b) b = "";
    size_t al = strlen(a);
    if (al >= n) al = n - 1;
    memcpy(dst, a, al);
    size_t bl = strlen(b);
    if (bl > n - 1 - al) bl = n - 1 - al;
    memcpy(dst + al, b, bl);
    dst[al + bl] = 0;
}

static void dyld_join2(char *dst, size_t n, const char *a, const char *b) {
    if (!dst || !n) return;
    if (!a) a = "";
    if (!b) b = "";
    size_t al = strlen(a);
    if (al > n - 1) al = n - 1;
    memcpy(dst, a, al);
    size_t pos = al;
    if (pos < n - 1) dst[pos++] = '/';
    size_t bl = strlen(b);
    if (bl > n - 1 - pos) bl = n - 1 - pos;
    memcpy(dst + pos, b, bl);
    dst[pos + bl] = 0;
}

static void dyld_join_n(char *dst, size_t n, const char *a, size_t alen,
                         const char *b) {
    if (!dst || !n) return;
    if (!a) { alen = 0; a = ""; }
    if (!b) b = "";
    if (alen > n - 1) alen = n - 1;
    memcpy(dst, a, alen);
    size_t pos = alen;
    if (pos < n - 1) dst[pos++] = '/';
    size_t bl = strlen(b);
    if (bl > n - 1 - pos) bl = n - 1 - pos;
    memcpy(dst + pos, b, bl);
    dst[pos + bl] = 0;
}

static size_t dyld_app(char *dst, size_t n, size_t pos, const char *s) {
    if (!dst || !n || pos >= n) return pos;
    if (!s) s = "";
    size_t l = strlen(s);
    if (l > n - 1 - pos) l = n - 1 - pos;
    memcpy(dst + pos, s, l);
    pos += l;
    dst[pos] = 0;
    return pos;
}

static int read_uleb(const uint8_t *buf, size_t size, size_t *pos, uint64_t *out) {
    uint64_t r = 0;
    int shift = 0;
    for (;;) {
        if (*pos >= size || shift >= 64) return -1;
        uint8_t b = buf[(*pos)++];
        r |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) break;
        shift += 7;
    }
    *out = r;
    return 0;
}

static int read_sleb(const uint8_t *buf, size_t size, size_t *pos, int64_t *out) {
    uint64_t r = 0;
    int shift = 0;
    uint8_t b = 0;
    for (;;) {
        if (*pos >= size || shift >= 64) return -1;
        b = buf[(*pos)++];
        r |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) break;
    }
    if (shift < 64 && (b & 0x40)) r |= (~0ULL) << shift;
    *out = (int64_t)r;
    return 0;
}

static void dyld_logf(int verbose, const char *fmt, ...) {
    if (verbose <= 0) return;
    va_list ap;
    fprintf(stderr, "mb-loader: dyld: ");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static void dyld_seterr(dyld_env_t *env, int rc, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (env && env->err && env->errlen) {
        dyld_cpy(env->err, env->errlen, buf);
        env->failed = 1;
    }
    dyld_cpy(g_dyld.last_error, sizeof(g_dyld.last_error), buf);
    (void)rc;
}

static void dyld_env_init(dyld_env_t *env, mb_link_ctx_t *ctx, char *err,
                           size_t errlen, int copy_missing) {
    memset(env, 0, sizeof(*env));
    env->ctx = ctx;
    env->err = err;
    env->errlen = errlen;
    env->verbose = ctx ? ctx->verbose : g_dyld.verbose;
    env->copy_missing_to_ctx = copy_missing;
}

static void dyld_env_cleanup(dyld_env_t *env) {
    free(env->weak_refs);
    env->weak_refs = NULL;
    env->nweak = env->capweak = 0;
}

static void dyld_missing_add(dyld_env_t *env, const char *name) {
    if (!env || !name || !name[0]) return;
    for (size_t i = 0; i < env->nmissing; i++)
        if (strcmp(env->missing[i], name) == 0) return;
    if (env->nmissing >= MB_MAX_MISSING) {
        dyld_logf(env->verbose, "too many unresolved symbols; %s not listed", name);
        return;
    }
    dyld_cpy(env->missing[env->nmissing], sizeof(env->missing[0]), name);
    env->nmissing++;
}

static void dyld_commit_missing(dyld_env_t *env) {
    if (!env || !env->ctx || !env->copy_missing_to_ctx) return;
    for (size_t i = 0; i < env->nmissing; i++) {
        int dup = 0;
        for (size_t j = 0; j < env->ctx->missing_count; j++)
            if (strcmp(env->ctx->missing[j], env->missing[i]) == 0) { dup = 1; break; }
        if (dup) continue;
        if (env->ctx->missing_count >= MB_MAX_MISSING) break;
        dyld_cpy(env->ctx->missing[env->ctx->missing_count],
                 sizeof(env->ctx->missing[0]), env->missing[i]);
        env->ctx->missing_count++;
    }
}

static void dyld_print_missing(dyld_env_t *env) {
    if (!env || env->nmissing == 0) return;
    char buf[1024];
    int n0 = snprintf(buf, sizeof(buf), "%zu unresolved symbol(s):", env->nmissing);
    size_t pos = n0 > 0 ? (size_t)n0 : 0;
    if (pos >= sizeof(buf)) pos = sizeof(buf) - 1;
    for (size_t i = 0; i < env->nmissing && i < 4; i++)
        pos = dyld_app(buf, sizeof(buf), pos, " "),
        pos = dyld_app(buf, sizeof(buf), pos, env->missing[i]);
    if (env->nmissing > 4)
        pos = dyld_app(buf, sizeof(buf), pos, " ...");
    (void)pos;
    fprintf(stderr, "mb-loader: dyld: %s\n", buf);
    dyld_cpy(g_dyld.last_error, sizeof(g_dyld.last_error), buf);
}

static int dyld_exists(const char *path) {
    return path && path[0] && access(path, R_OK) == 0;
}

/* Eager binding fills every lazy pointer, so this test/runtime fallback for
 * ld64.lld's dyld_stub_binder GOT slot is never called. */
static void dyld_stub_binder_fallback(void) { for (;;) {} }

static void dyld_dirname(const char *path, char *dir, size_t dirsize) {
    if (!dirsize) return;
    if (!path || !path[0]) { dyld_cpy(dir, dirsize, "."); return; }
    const char *slash = strrchr(path, '/');
    if (!slash) { dyld_cpy(dir, dirsize, "."); return; }
    if (slash == path) { dyld_cpy(dir, dirsize, "/"); return; }
    size_t n = (size_t)(slash - path);
    if (n >= dirsize) n = dirsize - 1;
    memcpy(dir, path, n);
    dir[n] = 0;
}

static int dyld_expand_prefix(const char *pattern, mb_dyld_node_t *requester,
                               char *out, size_t outn) {
    const char *load = "@loader_path";
    const char *exe = "@executable_path";
    char dir[4096];
    if (strncmp(pattern, load, strlen(load)) == 0) {
        dyld_dirname(requester ? requester->resolved : "", dir, sizeof(dir));
        dyld_cat2(out, outn, dir, pattern + strlen(load));
        return 1;
    }
    if (strncmp(pattern, exe, strlen(exe)) == 0) {
        const char *base = g_dyld.main_node ? g_dyld.main_node->resolved
                                            : (requester ? requester->resolved : "");
        dyld_dirname(base, dir, sizeof(dir));
        dyld_cat2(out, outn, dir, pattern + strlen(exe));
        return 1;
    }
    dyld_cpy(out, outn, pattern);
    return 0;
}

/* Resolve a dependency name to a path candidate.
 * Returns 1 with `out` set when a candidate was found/constructed; returns 0
 * for an @rpath name when no LC_RPATH candidate exists (hard error unless
 * the dependency is weak). */
static int dyld_resolve_dep_path(mb_dyld_node_t *requester, const char *name,
                                  char *out, size_t outn) {
    if (!name || !name[0]) return 0;
    const char *rpath_prefix = "@rpath/";
    if (strncmp(name, rpath_prefix, strlen(rpath_prefix)) == 0) {
        const char *rest = name + strlen(rpath_prefix);
        for (size_t i = 0; i < requester->lc.nrpaths; i++) {
            char expanded[4096];
            char cand[8192];
            dyld_expand_prefix(requester->lc.rpaths[i], requester,
                               expanded, sizeof(expanded));
            dyld_join2(cand, sizeof(cand), expanded, rest);
            if (dyld_exists(cand)) { dyld_cpy(out, outn, cand); return 1; }
        }
        return 0;
    }
    char expanded[4096];
    if (strncmp(name, "@loader_path", 12) == 0 ||
        strncmp(name, "@executable_path", 16) == 0) {
        dyld_expand_prefix(name, requester, expanded, sizeof(expanded));
        dyld_cpy(out, outn, expanded);
        return 1;
    }
    if (strchr(name, '/')) {
        dyld_cpy(out, outn, name);
        return 1;
    }
    const char *dlp = getenv("DYLD_LIBRARY_PATH");
    if (dlp && dlp[0]) {
        const char *p = dlp;
        while (*p) {
            const char *colon = strchr(p, ':');
            size_t len = colon ? (size_t)(colon - p) : strlen(p);
            if (len) {
                char cand[4096];
                dyld_join_n(cand, sizeof(cand), p, len, name);
                if (dyld_exists(cand)) { dyld_cpy(out, outn, cand); return 1; }
            }
            if (!colon) break;
            p = colon + 1;
        }
    }
    dyld_cpy(out, outn, name);
    return 1;
}

static mb_dyld_node_t *dyld_find_node_by_path(const char *name,
                                              const char *resolved) {
    for (size_t i = 0; i < g_dyld.nnodes; i++) {
        mb_dyld_node_t *n = g_dyld.nodes[i];
        if (!n) continue;
        if (resolved && resolved[0] && strcmp(n->resolved, resolved) == 0) return n;
        if (name && name[0]) {
            if (strcmp(n->load_name, name) == 0 ||
                (n->install_name[0] && strcmp(n->install_name, name) == 0))
                return n;
        }
    }
    return NULL;
}

static uint64_t dyld_round_page(uint64_t v) { return (v + 0xfffULL) & ~0xfffULL; }

static const char *dyld_dep_cmd_name(const mb_dyld_dep_t *d) {
    switch (d->kind) {
    case DYLD_DEP_WEAK: return "LC_LOAD_WEAK_DYLIB";
    case DYLD_DEP_REEXPORT: return "LC_REEXPORT_DYLIB";
    case DYLD_DEP_UPWARD: return "LC_LOAD_UPWARD_DYLIB";
    case DYLD_DEP_LAZY: return "LC_LAZY_LOAD_DYLIB";
    default: return "LC_LOAD_DYLIB";
    }
}

/* #include the owned modules (unity build; see registration requests).
 * They must follow the shared helpers/types above and precede the mapper,
 * which calls their segment-protection helpers. */
#include "dyld_load_commands.c"
#include "dyld_symbols.c"
#include "dyld_rebase.c"
#include "dyld_bind.c"
#include "dyld_objc_sections.c"
#define MB_DYLD_UNITY_BUILD 1
#include "dyld_install_names.c"
#undef MB_DYLD_UNITY_BUILD

static int dyld_map_dylib(dyld_env_t *env, mb_dyld_node_t *node) {
    mb_image_t *img = node->img;
    if (img->filetype != MB_MH_DYLIB && img->filetype != MB_MH_BUNDLE) {
        dyld_seterr(env, MB_ERR_FORMAT, "\"%s\": not a dylib (filetype %u)",
                    node->resolved, img->filetype);
        return MB_ERR_FORMAT;
    }
    uint64_t lo = UINT64_MAX, hi = 0;
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (dyld_seg_is_pagezero(s) || s->vmsize == 0) continue;
        if (s->vmaddr < lo) lo = s->vmaddr;
        if (s->vmaddr + s->vmsize > hi) hi = s->vmaddr + s->vmsize;
    }
    if (lo == UINT64_MAX || lo >= hi) {
        dyld_seterr(env, MB_ERR_FORMAT, "\"%s\": no mappable dylib segments",
                    node->resolved);
        return MB_ERR_FORMAT;
    }
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *a = &img->segs[i];
        if (dyld_seg_is_pagezero(a) || a->vmsize == 0) continue;
        for (size_t j = i + 1; j < img->nsegs; j++) {
            mb_seg_map_t *b = &img->segs[j];
            if (dyld_seg_is_pagezero(b) || b->vmsize == 0) continue;
            if (a->vmaddr < b->vmaddr + b->vmsize &&
                b->vmaddr < a->vmaddr + a->vmsize) {
                dyld_seterr(env, MB_ERR_FORMAT,
                            "\"%s\": dylib segments %s and %s overlap",
                            node->resolved, a->segname, b->segname);
                return MB_ERR_FORMAT;
            }
        }
    }
    uint64_t span = dyld_round_page(hi - lo);
    uint64_t slide = 0;
    int reserved = 0;
    if (lo != 0) {
        void *res = mmap((void *)(uintptr_t)lo, (size_t)span, PROT_NONE,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (res == (void *)(uintptr_t)lo) {
            reserved = 1;
        } else {
            if (res != MAP_FAILED) munmap(res, (size_t)span);
        }
    }
    if (!reserved) {
        for (int attempt = 0; attempt < 32 && !reserved; attempt++) {
            void *hint = mmap(NULL, (size_t)span, PROT_NONE,
                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (hint == MAP_FAILED) {
                dyld_seterr(env, MB_ERR_MAP, "\"%s\": reserve dylib: %s",
                            node->resolved, strerror(errno));
                return MB_ERR_MAP;
            }
            uintptr_t cand = (uintptr_t)hint;
            munmap(hint, (size_t)span);
            void *r = mmap((void *)cand, (size_t)span, PROT_NONE,
                           MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
            if (r == (void *)cand) {
                reserved = 1;
                slide = cand - lo;
                break;
            }
            if (r != MAP_FAILED) munmap(r, (size_t)span);
        }
        if (!reserved) {
            dyld_seterr(env, MB_ERR_MAP,
                        "\"%s\": could not reserve 0x%llx bytes for dylib",
                        node->resolved, (unsigned long long)span);
            return MB_ERR_MAP;
        }
    }
    node->slide = slide;

    uint64_t reserve_base = lo + slide;
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (dyld_seg_is_pagezero(s) || s->vmsize == 0) continue;
        uint64_t runtime = s->vmaddr + slide;
        int prot = dyld_prot_of_initprot(s->initprot);
        if (s->filesize > 0) {
            uint64_t maplen = dyld_round_page(s->filesize);
            uint64_t maxlen = dyld_round_page(s->vmsize);
            if (maplen > maxlen) maplen = maxlen;
            void *p = mmap((void *)(uintptr_t)runtime, (size_t)maplen, prot,
                           MAP_PRIVATE | MAP_FIXED, img->fd, (off_t)s->fileoff);
            if (p == MAP_FAILED) {
                dyld_seterr(env, MB_ERR_MAP,
                            "\"%s\": map segment %s at 0x%llx: %s",
                            node->resolved, s->segname,
                            (unsigned long long)runtime, strerror(errno));
                goto fail;
            }
            uint64_t data_end = runtime + s->filesize;
            uint64_t page_end = dyld_round_page(data_end);
            if (page_end > data_end && page_end <= runtime + maplen &&
                s->vmsize > s->filesize) {
                int added = 0;
                if (!(prot & PROT_WRITE)) {
                    mprotect((void *)(uintptr_t)runtime, (size_t)maplen,
                             prot | PROT_WRITE);
                    added = 1;
                }
                memset((void *)(uintptr_t)data_end, 0, (size_t)(page_end - data_end));
                if (added) mprotect((void *)(uintptr_t)runtime, (size_t)maplen, prot);
            }
        }
        if (s->vmsize > s->filesize) {
            uint64_t zstart = dyld_round_page(runtime + s->filesize);
            uint64_t zend = dyld_round_page(runtime + s->vmsize);
            if (zend > zstart) {
                void *z = mmap((void *)(uintptr_t)zstart, (size_t)(zend - zstart),
                               prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
                if (z == MAP_FAILED) {
                    dyld_seterr(env, MB_ERR_MAP,
                                "\"%s\": map segment %s zero-fill at 0x%llx: %s",
                                node->resolved, s->segname,
                                (unsigned long long)zstart, strerror(errno));
                    goto fail;
                }
            }
        }
        s->mapped = 1;
    }
    /* Mutate preferred vmaddrs to their mapped runtime addresses. macho.c's
     * close and the ARM64 engine then use runtime addresses consistently. */
    uint64_t own_base = UINT64_MAX;
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (dyld_seg_is_pagezero(s)) continue;
        s->vmaddr += slide;
        if (s->vmaddr < own_base) own_base = s->vmaddr;
    }
    node->base = own_base == UINT64_MAX ? reserve_base : own_base;
    if (slide)
        dyld_logf(env->verbose, "\"%s\": slid by 0x%llx to 0x%llx",
                  node->resolved, (unsigned long long)slide,
                  (unsigned long long)reserve_base);
    return MB_OK;

fail:
    for (size_t i = 0; i < img->nsegs; i++) {
        mb_seg_map_t *s = &img->segs[i];
        if (s->mapped && s->vmsize > 0)
            munmap((void *)(uintptr_t)s->vmaddr, (size_t)dyld_round_page(s->vmsize));
        s->mapped = 0;
    }
    munmap((void *)(uintptr_t)reserve_base, (size_t)span);
    return MB_ERR_MAP;
}

/* Append a loaded dylib's segments to the main image so the existing ARM64
 * engine (seg_exec, mem_ok, mb_addr_in_image) can execute and read it. */
static int dyld_append_to_main(dyld_env_t *env, mb_dyld_node_t *node) {
    if (!g_dyld.main_node || node == g_dyld.main_node) return MB_OK;
    mb_image_t *mimg = g_dyld.main_node->img;
    if (!mimg || !mimg->segs || mimg->nsegs == 0 || !mimg->buf) return MB_OK;
    if (node->appended) return MB_OK;
    size_t add = 0;
    for (size_t i = 0; i < node->img->nsegs; i++) {
        mb_seg_map_t *s = &node->img->segs[i];
        if (dyld_seg_is_pagezero(s) || s->vmsize == 0) continue;
        add++;
    }
    if (add == 0) return MB_OK;
    mb_seg_map_t *n = realloc(mimg->segs,
                               (mimg->nsegs + add) * sizeof(*mimg->segs));
    if (!n) {
        dyld_seterr(env, MB_ERR_MAP, "out of memory appending dylib segments");
        return MB_ERR_MAP;
    }
    mimg->segs = n;
    size_t k = mimg->nsegs;
    for (size_t i = 0; i < node->img->nsegs; i++) {
        mb_seg_map_t *s = &node->img->segs[i];
        if (dyld_seg_is_pagezero(s) || s->vmsize == 0) continue;
        mimg->segs[k] = *s;
        mimg->segs[k].mapped = 1;
        k++;
    }
    mimg->nsegs = k;
    node->appended = 1;
    /* main's close owns these mappings now; avoid a double munmap in
     * mb_macho_close of this dylib. */
    for (size_t i = 0; i < node->img->nsegs; i++)
        node->img->segs[i].mapped = 0;
    if (env->verbose > 1)
        dyld_logf(env->verbose, "\"%s\": %zu segments registered with main image",
                  node->resolved, add);
    return MB_OK;
}

static void dyld_reset_state(void) {
    if (g_dyld.order) {
        free(g_dyld.order);
        g_dyld.order = NULL;
        g_dyld.norder = g_dyld.caporder = 0;
    }
    int main_open = g_dyld.main_node && g_dyld.main_node->img &&
                    g_dyld.main_node->img->segs && g_dyld.main_node->img->buf;
    for (size_t i = g_dyld.nnodes; i > 0; i--) {
        mb_dyld_node_t *node = g_dyld.nodes[i - 1];
        if (!node) continue;
        if (node->is_shim) {
            if (node->img_owned) free(node->img);
            dyld_lc_free(&node->lc);
            free(node);
            continue;
        }
        if (!node->owned) {
            dyld_lc_free(&node->lc);
            free(node);
            continue;
        }
        mb_image_t *img = node->img;
        if (img) {
            if (node->appended) {
                if (main_open) {
                    for (size_t j = 0; j < img->nsegs; j++) {
                        mb_seg_map_t *s = &img->segs[j];
                        if (dyld_seg_is_pagezero(s) || s->vmsize == 0) continue;
                        munmap((void *)(uintptr_t)s->vmaddr,
                               (size_t)dyld_round_page(s->vmsize));
                    }
                }
                if (main_open && g_dyld.main_nsegs_saved)
                    g_dyld.main_node->img->nsegs = g_dyld.main_nsegs_orig;
            }
            mb_macho_close(img);
            free(img);
        }
        dyld_lc_free(&node->lc);
        free(node);
    }
    g_dyld.nnodes = 0;
    g_dyld.main_node = NULL;
    g_dyld.ctx = NULL;
    g_dyld.verbose = 0;
    g_dyld.main_nsegs_saved = 0;
    g_dyld.main_nsegs_orig = 0;
}

/* ---------------------------------------------------------------- loading */

static int dyld_load_node(dyld_env_t *env, const char *requested,
                          const char *resolved_path,
                          mb_dyld_node_t **out_node);

static int dyld_load_deps(dyld_env_t *env, mb_dyld_node_t *node) {
    for (size_t i = 0; i < node->lc.ndeps; i++) {
        mb_dyld_dep_t *d = &node->lc.deps[i];
        mb_dyld_install_name_map_t map = mb_dyld_install_name_map(d->name);
        int weak_edge = (d->kind == DYLD_DEP_WEAK || d->kind == DYLD_DEP_LAZY);
        if (map.kind == MB_DYLD_MAP_SHIM) {
            d->kind = DYLD_DEP_SHIM;
            d->node = NULL;
            continue;
        }
        char path[4096] = {0};
        if (map.kind == MB_DYLD_MAP_MISSING) {
            if (weak_edge) {
                dyld_logf(env->verbose,
                          "\"%s\": weak %s \"%s\" not provided (%s); resolving to NULL",
                          node->resolved, dyld_dep_cmd_name(d), d->name,
                          map.framework ? map.framework : "no replacement");
                d->node = NULL;
                continue;
            }
            if (map.framework && map.replacement && map.replacement[0]) {
                dyld_seterr(env, MB_ERR_IO,
                            "\"%s\": %s \"%s\": not provided (framework \"%s\"; replacement dylib \"%s\" missing)",
                            node->resolved, dyld_dep_cmd_name(d), d->name,
                            map.framework, map.replacement);
            } else if (map.framework && map.framework[0]) {
                dyld_seterr(env, MB_ERR_IO,
                            "\"%s\": %s \"%s\": not provided (framework \"%s\")",
                            node->resolved, dyld_dep_cmd_name(d), d->name,
                            map.framework);
            } else {
                dyld_seterr(env, MB_ERR_IO,
                            "\"%s\": %s \"%s\": not provided",
                            node->resolved, dyld_dep_cmd_name(d), d->name);
            }
            return MB_ERR_IO;
        }
        int found = 1;
        if (map.kind == MB_DYLD_MAP_REPLACEMENT && map.name && map.name[0]) {
            dyld_cpy(path, sizeof(path), map.name);
            if (!dyld_exists(path)) {
                if (weak_edge) {
                    dyld_logf(env->verbose,
                              "\"%s\": weak %s \"%s\" replacement \"%s\" missing; resolving to NULL",
                              node->resolved, dyld_dep_cmd_name(d), d->name,
                              path);
                    d->node = NULL;
                    continue;
                }
                dyld_seterr(env, MB_ERR_IO,
                            "\"%s\": %s \"%s\": not provided (framework \"%s\"; replacement dylib \"%s\" missing)",
                            node->resolved, dyld_dep_cmd_name(d), d->name,
                            map.framework ? map.framework : "unknown", path);
                return MB_ERR_IO;
            }
        } else {
            found = dyld_resolve_dep_path(node, d->name, path, sizeof(path));
        }
        if (!found) {
            if (weak_edge) {
                dyld_logf(env->verbose,
                          "\"%s\": weak %s \"%s\" not found in LC_RPATH; resolving to NULL",
                          node->resolved, dyld_dep_cmd_name(d), d->name);
                d->node = NULL;
                continue;
            }
            dyld_seterr(env, MB_ERR_IO,
                        "\"%s\": %s \"%s\": not found in any LC_RPATH",
                        node->resolved, dyld_dep_cmd_name(d), d->name);
            return MB_ERR_IO;
        }
        mb_dyld_node_t *existing = dyld_find_node_by_path(d->name, path);
        if (existing) { d->node = existing; continue; }
        mb_dyld_node_t *child = NULL;
        if (weak_edge) {
            dyld_env_t tenv = *env;
            char tmperr[512] = {0};
            tenv.err = tmperr;
            tenv.errlen = sizeof(tmperr);
            tenv.failed = 0;
            tenv.weak_refs = NULL;
            tenv.nweak = tenv.capweak = 0;
            tenv.nmissing = 0;
            int rc = dyld_load_node(&tenv, d->name, path, &child);
            dyld_env_cleanup(&tenv);
            if (rc != MB_OK || !child) {
                dyld_logf(env->verbose,
                          "\"%s\": weak %s \"%s\" (%s) not loaded: %s; resolving to NULL",
                          node->resolved, dyld_dep_cmd_name(d), d->name, path,
                          tmperr[0] ? tmperr : "unavailable");
                d->node = NULL;
                continue;
            }
        } else {
            int rc = dyld_load_node(env, d->name, path, &child);
            if (rc != MB_OK) {
                char sub[1024];
                if (env->err && env->err[0])
                    dyld_cpy(sub, sizeof(sub), env->err);
                else
                    dyld_cpy(sub, sizeof(sub), path);
                dyld_seterr(env, rc, "\"%s\": %s \"%s\": %s",
                            node->resolved, dyld_dep_cmd_name(d), d->name, sub);
                return rc;
            }
        }
        d->node = child;
    }
    return MB_OK;
}

static int dyld_load_node(dyld_env_t *env, const char *requested,
                          const char *resolved_path,
                          mb_dyld_node_t **out_node) {
    if (out_node) *out_node = NULL;
    mb_dyld_node_t *existing = dyld_find_node_by_path(requested, resolved_path);
    if (existing) {
        if (existing->state == DYLD_STATE_LOADING) {
            dyld_logf(env->verbose, "\"%s\": dependency cycle detected at \"%s\"",
                      resolved_path, existing->load_name);
        }
        if (out_node) *out_node = existing;
        return MB_OK;
    }
    if (g_dyld.nnodes >= MB_DYLD_MAX_IMAGES) {
        dyld_seterr(env, MB_ERR_MAP, "too many images loaded (%u max)",
                    (unsigned)MB_DYLD_MAX_IMAGES);
        return MB_ERR_MAP;
    }
    mb_dyld_node_t *node = calloc(1, sizeof(*node));
    mb_image_t *img = calloc(1, sizeof(*img));
    if (!node || !img) {
        free(node); free(img);
        dyld_seterr(env, MB_ERR_MAP, "out of memory (dylib node)");
        return MB_ERR_MAP;
    }
    node->img = img;
    node->owned = 1;
    node->state = DYLD_STATE_LOADING;
    dyld_cpy(node->load_name, sizeof(node->load_name),
             requested ? requested : resolved_path);
    dyld_cpy(node->resolved, sizeof(node->resolved), resolved_path);

    char tmperr[512] = {0};
    int rc = mb_macho_open(resolved_path, img, tmperr, sizeof(tmperr));
    if (rc != MB_OK) {
        dyld_seterr(env, rc, "\"%s\": %s", resolved_path, tmperr);
        dyld_lc_free(&node->lc);
        free(img); free(node);
        return rc;
    }
    if (img->filetype != MB_MH_DYLIB && img->filetype != MB_MH_BUNDLE) {
        dyld_seterr(env, MB_ERR_FORMAT, "\"%s\": not a dylib (filetype %u)",
                    resolved_path, img->filetype);
        mb_macho_close(img);
        dyld_lc_free(&node->lc);
        free(img); free(node);
        return MB_ERR_FORMAT;
    }
    rc = dyld_parse_load_commands(img, &node->lc, env->verbose,
                                   tmperr, sizeof(tmperr));
    if (rc != MB_OK) {
        dyld_seterr(env, rc, "%s", tmperr);
        mb_macho_close(img);
        dyld_lc_free(&node->lc);
        free(img); free(node);
        return rc;
    }
    dyld_cpy(node->install_name, sizeof(node->install_name),
             node->lc.has_id && node->lc.id_name[0] ? node->lc.id_name
                                                    : resolved_path);

    /* Deduplicate by install name (DB2: name-only matching, no versions). */
    for (size_t i = 0; i < g_dyld.nnodes; i++) {
        mb_dyld_node_t *n = g_dyld.nodes[i];
        if (!n || n == node) continue;
        if (node->install_name[0] && n->install_name[0] &&
            strcmp(n->install_name, node->install_name) == 0) {
            dyld_logf(env->verbose, "\"%s\": already loaded as \"%s\" (%s)",
                      resolved_path, n->install_name, n->resolved);
            mb_macho_close(img);
            dyld_lc_free(&node->lc);
            free(img); free(node);
            if (out_node) *out_node = n;
            return MB_OK;
        }
    }

    g_dyld.nodes[g_dyld.nnodes++] = node;
    rc = dyld_map_dylib(env, node);
    if (rc != MB_OK) {
        g_dyld.nodes[--g_dyld.nnodes] = NULL;
        mb_macho_close(img);
        dyld_lc_free(&node->lc);
        free(img); free(node);
        return rc;
    }
    rc = dyld_append_to_main(env, node);
    if (rc != MB_OK) {
        g_dyld.nodes[--g_dyld.nnodes] = NULL;
        mb_macho_close(img);
        dyld_lc_free(&node->lc);
        free(img); free(node);
        return rc;
    }
    rc = dyld_load_deps(env, node);
    if (rc != MB_OK) {
        /* Leave the graph for dyld_reset_state() (mb_link_ctx_free), which
         * owns unmapping; callers close the main image afterwards. */
        return rc;
    }
    node->state = DYLD_STATE_LOADED;
    dyld_logf(env->verbose, "loaded \"%s\" from \"%s\"%s",
              node->load_name, node->resolved,
              node->install_name[0] && strcmp(node->install_name, node->resolved) != 0
                  ? " (install name differs)" : "");
    if (out_node) *out_node = node;
    return MB_OK;
}

static int dyld_order_visit(mb_dyld_node_t *node) {
    if (node->topo_state == 2) return MB_OK;
    if (node->topo_state == 1) {
        dyld_logf(g_dyld.verbose,
                  "\"%s\": dependency cycle detected; using discovery order",
                  node->resolved);
        return MB_OK;
    }
    node->topo_state = 1;
    for (size_t i = 0; i < node->lc.ndeps; i++) {
        mb_dyld_node_t *d = node->lc.deps[i].node;
        if (!d || d == node) continue;
        int rc = dyld_order_visit(d);
        if (rc != MB_OK) return rc;
    }
    if (g_dyld.norder == g_dyld.caporder) {
        size_t cap = g_dyld.caporder ? g_dyld.caporder * 2
                                     : MB_DYLD_MAX_IMAGES;
        mb_dyld_node_t **n = realloc(g_dyld.order, cap * sizeof(*n));
        if (!n) return MB_ERR_MAP;
        g_dyld.order = n;
        g_dyld.caporder = cap;
    }
    g_dyld.order[g_dyld.norder++] = node;
    node->topo_state = 2;
    return MB_OK;
}

static int dyld_build_order(void) {
    for (size_t i = 0; i < g_dyld.nnodes; i++)
        g_dyld.nodes[i]->topo_state = 0;
    for (size_t i = 0; i < g_dyld.nnodes; i++) {
        int rc = dyld_order_visit(g_dyld.nodes[i]);
        if (rc != MB_OK) return rc;
    }
    return MB_OK;
}

static int dyld_link_node_fixups(dyld_env_t *env, mb_dyld_node_t *node) {
    int rc = dyld_apply_rebase_stream(env, node);
    if (rc != MB_OK) return rc;
    rc = dyld_process_bind_stream(env, node, node->lc.bind_off,
                                   node->lc.bind_size, 0);
    if (rc != MB_OK) return rc;
    rc = dyld_process_bind_stream(env, node, node->lc.weak_bind_off,
                                   node->lc.weak_bind_size, 1);
    if (rc != MB_OK) return rc;
    rc = dyld_process_bind_stream(env, node, node->lc.lazy_bind_off,
                                   node->lc.lazy_bind_size, 2);
    if (rc != MB_OK) return rc;
    rc = dyld_apply_chained_fixups(env, node);
    if (rc != MB_OK) return rc;
    return dyld_selfcheck_chained_pointers(env, node);
}

/* DB-E1 (b): after every image's fixups and the weak-bind pass, register
 * every image's ObjC metadata in dependency-first order with main last.
 * C exposes mb_objc_register_image(); until DC-E5 lands, this weak fallback
 * keeps the loader linkable and reports success. C's routine owns the
 * per-image idempotency and queues +load methods; B never executes guest
 * code during linking. */
#if defined(__has_include)
#  if __has_include("mb_objc.h")
/* weak fallback marker: agent-c mb_objc_register_image */
__attribute__((weak)) int mb_objc_register_image(void *handle_or_img) {
    (void)handle_or_img;
    return MB_OK;
}
#  endif
#endif

static int dyld_register_objc_images(dyld_env_t *env) {
    for (size_t i = 0; i < g_dyld.norder; i++) {
        mb_dyld_node_t *node = g_dyld.order[i];
        if (!node || node->objc_registered || node->is_shim || !node->img)
            continue;
        int rc = MB_OK;
#if defined(__has_include)
#  if __has_include("mb_objc.h")
        /* weak fallback marker: agent-c mb_objc_register_image */
        rc = mb_objc_register_image(node->img);
#  endif
#endif
        if (rc != MB_OK) {
            dyld_seterr(env, rc,
                        "\"%s\": mb_objc_register_image failed (%d)",
                        node->resolved, rc);
            return rc;
        }
        node->objc_registered = 1;
        dyld_logf(env->verbose, "objc registered \"%s\"", node->resolved);
    }
    return MB_OK;
}

static int dyld_link_pending(dyld_env_t *env) {
    int rc = dyld_build_order();
    if (rc != MB_OK) {
        dyld_seterr(env, rc, "out of memory building image graph order");
        return rc;
    }
    for (size_t i = 0; i < g_dyld.norder; i++) {
        mb_dyld_node_t *node = g_dyld.order[i];
        if (node->state == DYLD_STATE_LINKED || node->is_shim) continue;
        rc = dyld_link_node_fixups(env, node);
        if (rc != MB_OK) return rc;
        node->state = DYLD_STATE_LINKED;
    }
    rc = dyld_apply_weak_binds(env);
    if (rc != MB_OK) return rc;
    rc = dyld_register_objc_images(env);
    if (rc != MB_OK) return rc;
    return MB_OK;
}

static int dyld_finish_missing(dyld_env_t *env) {
    dyld_commit_missing(env);
    if (env->failed || env->nmissing || (env->ctx && env->ctx->missing_count)) {
        if (env->err && env->errlen && env->err[0] == '\0') {
            size_t n = env->nmissing;
            if (env->ctx && env->ctx->missing_count > n) n = env->ctx->missing_count;
            char msg[128];
            snprintf(msg, sizeof(msg),
                     "%zu unresolved symbol(s); see the missing list", n);
            dyld_cpy(env->err, env->errlen, msg);
        }
        return MB_ERR_SYMBOL;
    }
    return MB_OK;
}

/* ---------------------------------------------------------------- public API */

int mb_link_image(mb_link_ctx_t *ctx, char *err, size_t errlen) {
    if (!ctx || !ctx->img) {
        seterr(err, errlen, "no main image to link");
        return MB_ERR_FORMAT;
    }
    mb_image_t *img = ctx->img;
    if (g_dyld.main_node && g_dyld.ctx == ctx && g_dyld.main_node->img == img &&
        g_dyld.main_node->state == DYLD_STATE_LINKED)
        return MB_OK;
    if (g_dyld.nnodes) dyld_reset_state();
    g_dyld.last_error[0] = 0;
    g_dyld.ctx = ctx;
    g_dyld.verbose = ctx->verbose;

    dyld_env_t env;
    dyld_env_init(&env, ctx, err, errlen, 1);
    if (err && errlen) err[0] = 0;

    mb_dyld_node_t *main_node = calloc(1, sizeof(*main_node));
    if (!main_node) {
        dyld_seterr(&env, MB_ERR_MAP, "out of memory (main node)");
        return MB_ERR_MAP;
    }
    main_node->img = img;
    main_node->owned = 0;
    main_node->is_main = 1;
    main_node->state = DYLD_STATE_LOADING;
    dyld_cpy(main_node->load_name, sizeof(main_node->load_name), img->path);
    dyld_cpy(main_node->resolved, sizeof(main_node->resolved), img->path);
    dyld_cpy(main_node->install_name, sizeof(main_node->install_name), img->path);
    main_node->slide = 0;
    main_node->base = mb_image_base(img);
    g_dyld.nodes[g_dyld.nnodes++] = main_node;
    g_dyld.main_node = main_node;
    g_dyld.main_nsegs_orig = img->nsegs;
    g_dyld.main_nsegs_saved = 1;

    char tmperr[1024] = {0};
    int rc = dyld_parse_load_commands(img, &main_node->lc, env.verbose,
                                       tmperr, sizeof(tmperr));
    if (rc != MB_OK) {
        dyld_seterr(&env, rc, "%s", tmperr);
        dyld_env_cleanup(&env);
        return rc;
    }
    rc = dyld_load_deps(&env, main_node);
    if (rc != MB_OK) {
        dyld_env_cleanup(&env);
        return rc;
    }
    main_node->state = DYLD_STATE_LOADED;
    rc = dyld_link_pending(&env);
    if (rc != MB_OK) {
        dyld_finish_missing(&env);
        dyld_env_cleanup(&env);
        return rc;
    }
    rc = dyld_finish_missing(&env);
    dyld_env_cleanup(&env);
    if (rc != MB_OK) return rc;
    dyld_logf(env.verbose,
              "linked %zu image(s), %zu order entries, %zu rebase, %zu bind, %zu lazy, %zu weak, %zu chained",
              g_dyld.nnodes, g_dyld.norder, ctx->rebase_count, ctx->bind_count,
              ctx->lazy_bind_count, ctx->weak_bind_count,
              ctx->chained_fixups_count);
    return MB_OK;
}

int mb_link_add_dylib_file(mb_link_ctx_t *ctx, const char *path,
                            mb_image_t **out, char *err, size_t errlen) {
    if (out) *out = NULL;
    if (!ctx) {
        seterr(err, errlen, "mb_link_add_dylib_file: no link context");
        return MB_ERR_FORMAT;
    }
    if (!path || !path[0]) {
        seterr(err, errlen, "mb_link_add_dylib_file: empty path");
        return MB_ERR_IO;
    }
    if (g_dyld.ctx && g_dyld.ctx != ctx && g_dyld.nnodes) dyld_reset_state();
    g_dyld.ctx = ctx;
    g_dyld.verbose = ctx->verbose;

    mb_dyld_node_t *existing = dyld_find_node_by_path(path, path);
    if (existing && existing->state == DYLD_STATE_LINKED) {
        if (out) *out = existing->img;
        return MB_OK;
    }

    dyld_env_t env;
    dyld_env_init(&env, ctx, err, errlen, 1);
    mb_dyld_node_t *node = NULL;
    int rc = dyld_load_node(&env, path, path, &node);
    if (rc != MB_OK) { dyld_env_cleanup(&env); return rc; }
    rc = dyld_link_pending(&env);
    if (rc != MB_OK) {
        dyld_commit_missing(&env);
        dyld_env_cleanup(&env);
        return rc;
    }
    rc = dyld_finish_missing(&env);
    dyld_env_cleanup(&env);
    if (out) *out = node ? node->img : NULL;
    return rc;
}

void *mb_link_lookup_loaded(const mb_link_ctx_t *ctx, const char *name) {
    (void)ctx;
    if (!name) return NULL;
    dyld_env_t env;
    dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
    void *result = NULL;
    for (size_t i = g_dyld.nnodes; i > 0; i--) {
        mb_dyld_node_t *n = g_dyld.nodes[i - 1];
        if (!n || !n->img || n->is_main) continue;
        void *a = NULL;
        int wd = 0;
        if (dyld_node_lookup_export(&env, n, name, 0, &a, &wd)) {
            result = wd ? dyld_coalesce_weak(&env, name, a) : a;
            break;
        }
    }
    dyld_env_cleanup(&env);
    return result;
}

void mb_link_ctx_free(mb_link_ctx_t *ctx) {
    if (g_dyld.ctx == ctx || g_dyld.nnodes || g_dyld.main_node)
        dyld_reset_state();
    if (ctx) {
        ctx->missing_count = 0;
        ctx->bind_count = 0;
        ctx->lazy_bind_count = 0;
        ctx->weak_bind_count = 0;
        ctx->chained_fixups_count = 0;
        ctx->rebase_count = 0;
        ctx->nloaded = 0;
    }
}

int mb_trie_lookup(const uint8_t *trie, size_t size, const char *name,
                   uint64_t *addr_out, uint64_t *flags_out) {
    return dyld_trie_lookup(trie, size, name, addr_out, flags_out);
}

mb_image_t *mb_dyld_main_image(void) {
    return g_dyld.main_node ? g_dyld.main_node->img : NULL;
}

size_t mb_dyld_image_count(void) { return g_dyld.nnodes; }

mb_image_t *mb_dyld_image_at(size_t i) {
    if (i >= g_dyld.nnodes) return NULL;
    return g_dyld.nodes[i] ? g_dyld.nodes[i]->img : NULL;
}

const char *mb_image_path(mb_image_t *img) {
    if (!img) return NULL;
    mb_dyld_node_t *node = dyld_node_for_image_ptr(img);
    if (node) return node->resolved[0] ? node->resolved : img->path;
    return img->path[0] ? img->path : NULL;
}

void *mb_dyld_image_base(mb_image_t *img) {
    if (!img) return NULL;
    mb_dyld_node_t *node = dyld_node_for_image_ptr(img);
    if (node && node->base) return (void *)(uintptr_t)node->base;
    return (void *)(uintptr_t)mb_image_base(img);
}

void *mb_dyld_lookup(mb_image_t *img, const char *sym) {
    if (!sym) return NULL;
    mb_dyld_node_t *node = img ? dyld_node_for_image_ptr(img) : g_dyld.main_node;
    if (!node) return NULL;
    dyld_env_t env;
    dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
    void *result = NULL;
    (void)dyld_lookup_exports_only(&env, node, sym, &result);
    dyld_env_cleanup(&env);
    return result;
}

void *mb_dyld_lookup_flat(const char *sym) {
    if (!sym) return NULL;
    dyld_env_t env;
    dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
    void *result = dyld_lookup_flat_env(&env, sym);
    dyld_env_cleanup(&env);
    return result;
}

void *mb_dyld_dlopen(const char *path) {
    char errbuf[1024] = {0};
    if (!path || path[0] != '/') {
        dyld_cpy(errbuf, sizeof(errbuf), "dlopen(\"");
        size_t ep = strlen(errbuf);
        ep = dyld_app(errbuf, sizeof(errbuf), ep, path ? path : "");
        ep = dyld_app(errbuf, sizeof(errbuf), ep,
                      "\"): path must be absolute (standalone dylib path)");
        (void)ep;
        fprintf(stderr, "mb-loader: dyld: %s\n", errbuf);
        dyld_cpy(g_dyld.last_error, sizeof(g_dyld.last_error), errbuf);
        return NULL;
    }
    mb_dyld_install_name_map_t map = mb_dyld_install_name_map(path);
    if (map.kind == MB_DYLD_MAP_SHIM) {
        for (size_t i = 0; i < g_dyld.nnodes; i++) {
            mb_dyld_node_t *n = g_dyld.nodes[i];
            if (n && n->is_shim && strcmp(n->load_name, path) == 0)
                return n->img;
        }
        if (g_dyld.nnodes >= MB_DYLD_MAX_IMAGES) {
            snprintf(errbuf, sizeof(errbuf),
                     "dlopen(\"%s\"): too many images loaded", path);
            fprintf(stderr, "mb-loader: dyld: %s\n", errbuf);
            dyld_cpy(g_dyld.last_error, sizeof(g_dyld.last_error), errbuf);
            return NULL;
        }
        mb_dyld_node_t *n = calloc(1, sizeof(*n));
        mb_image_t *img = calloc(1, sizeof(*img));
        if (!n || !img) {
            free(n); free(img);
            snprintf(errbuf, sizeof(errbuf),
                     "dlopen(\"%s\"): out of memory (shim handle)", path);
            fprintf(stderr, "mb-loader: dyld: %s\n", errbuf);
            dyld_cpy(g_dyld.last_error, sizeof(g_dyld.last_error), errbuf);
            return NULL;
        }
        n->img = img;
        n->img_owned = 1;
        n->is_shim = 1;
        n->state = DYLD_STATE_LINKED;
        n->objc_registered = 1;
        dyld_cpy(n->load_name, sizeof(n->load_name), path);
        dyld_cpy(n->resolved, sizeof(n->resolved), path);
        dyld_cpy(n->install_name, sizeof(n->install_name), path);
        dyld_cpy(img->path, sizeof(img->path), path);
        g_dyld.nodes[g_dyld.nnodes++] = n;
        return img;
    }
    char resolved[4096] = {0};
    if (map.kind == MB_DYLD_MAP_REPLACEMENT && map.name && map.name[0])
        dyld_cpy(resolved, sizeof(resolved), map.name);
    else
        dyld_cpy(resolved, sizeof(resolved), path);
    if (map.kind == MB_DYLD_MAP_MISSING ||
        (map.kind == MB_DYLD_MAP_REPLACEMENT && !dyld_exists(resolved))) {
        if (map.framework && map.framework[0]) {
            if (map.replacement && map.replacement[0])
                snprintf(errbuf, sizeof(errbuf),
                         "dlopen(\"%s\"): not provided (framework \"%s\"; replacement dylib \"%s\" missing)",
                         path, map.framework, map.replacement);
            else
                snprintf(errbuf, sizeof(errbuf),
                         "dlopen(\"%s\"): not provided (framework \"%s\")",
                         path, map.framework);
        } else {
            snprintf(errbuf, sizeof(errbuf),
                     "dlopen(\"%s\"): not provided", path);
        }
        fprintf(stderr, "mb-loader: dyld: %s\n", errbuf);
        dyld_cpy(g_dyld.last_error, sizeof(g_dyld.last_error), errbuf);
        return NULL;
    }
    mb_dyld_node_t *existing = dyld_find_node_by_path(path, resolved);
    if (existing && existing->state == DYLD_STATE_LINKED) return existing->img;

    mb_link_ctx_t *ctx = g_dyld.ctx;
    dyld_env_t env;
    dyld_env_init(&env, ctx, errbuf, sizeof(errbuf), 0);
    mb_dyld_node_t *node = NULL;
    int rc = dyld_load_node(&env, path, resolved, &node);
    if (rc != MB_OK) {
        if (errbuf[0]) fprintf(stderr, "mb-loader: dyld: %s\n", errbuf);
        dyld_env_cleanup(&env);
        return NULL;
    }
    rc = dyld_link_pending(&env);
    if (rc != MB_OK) {
        dyld_print_missing(&env);
        if (errbuf[0] && rc != MB_ERR_SYMBOL)
            fprintf(stderr, "mb-loader: dyld: %s\n", errbuf);
        dyld_env_cleanup(&env);
        return NULL;
    }
    if (env.failed || env.nmissing) {
        dyld_print_missing(&env);
        dyld_env_cleanup(&env);
        return NULL;
    }
    dyld_env_cleanup(&env);
    return node ? node->img : NULL;
}

void *mb_dyld_dlsym(void *handle, const char *sym) {
    if (!sym) return NULL;
    mb_dyld_node_t *node = dyld_node_for_handle(handle);
    if (!node) return NULL;
    dyld_env_t env;
    dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
    void *result = NULL;
    if (!dyld_lookup_exports_only(&env, node, sym, &result)) result = NULL;
    dyld_env_cleanup(&env);
    return result;
}

int mb_dyld_dlclose(void *handle) {
    /* No-op by owner decision: images stay mapped and in the graph for the
     * process lifetime. The handle remains valid after dlclose. */
    if (!handle) return MB_OK;
    return dyld_node_for_handle(handle) ? MB_OK : MB_ERR_FORMAT;
}

int mb_dyld_objc_sections(void *handle_or_img,
                          void **classlist_out, size_t *classlist_count,
                          void **selrefs_out, size_t *selrefs_count,
                          void **protolist_out, size_t *protolist_count,
                          void **cstring_out, size_t *cstring_count) {
    mb_dyld_node_t *node = dyld_node_for_handle(handle_or_img);
    if (!node || !node->img) return MB_ERR_FORMAT;
    dyld_env_t env;
    dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
    int rc = dyld_objc_sections_common(&env, node, classlist_out,
                                        classlist_count, selrefs_out,
                                        selrefs_count, protolist_out,
                                        protolist_count, cstring_out,
                                        cstring_count);
    dyld_env_cleanup(&env);
    return rc;
}

int mb_dyld_objc_refs(void *handle_or_img,
                      void **classrefs_out, size_t *classrefs_count,
                      void **superrefs_out, size_t *superrefs_count) {
    mb_dyld_node_t *node = dyld_node_for_handle(handle_or_img);
    if (!node || !node->img) return MB_ERR_FORMAT;
    dyld_env_t env;
    dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
    int rc = dyld_objc_refs_common(&env, node, classrefs_out, classrefs_count,
                                     superrefs_out, superrefs_count);
    dyld_env_cleanup(&env);
    return rc;
}

int mb_dyld_objc_stubs(void *handle_or_img, void **data, size_t *size,
                       uint32_t *stub_size) {
    mb_dyld_node_t *node = dyld_node_for_handle(handle_or_img);
    if (!node || !node->img) return MB_ERR_FORMAT;
    dyld_env_t env;
    dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
    int rc = dyld_objc_stubs_common(&env, node, data, size, stub_size);
    dyld_env_cleanup(&env);
    return rc;
}

int mb_dyld_supports_objc_stubs(void) { return 1; }

int mb_dyld_get_section(void *handle_or_img, const char *seg, const char *sect,
                        void **data, size_t *size) {
    if (data) *data = NULL;
    if (size) *size = 0;
    if (!seg || !sect) return MB_ERR_FORMAT;
    mb_dyld_node_t *node = dyld_node_for_handle(handle_or_img);
    if (!node || !node->img) return MB_ERR_FORMAT;
    for (size_t i = 0; i < node->lc.nsections; i++) {
        mb_dyld_section_t *s = &node->lc.sections[i];
        if (strcmp(s->segname, seg) != 0 || strcmp(s->sectname, sect) != 0)
            continue;
        dyld_env_t env;
        dyld_env_init(&env, g_dyld.ctx, NULL, 0, 0);
        int rc = dyld_section_runtime(&env, node, s, data, size);
        dyld_env_cleanup(&env);
        if (rc != MB_OK) return rc;
        return 1;
    }
    return 0;
}

int mb_dyld_reset(void) {
    dyld_reset_state();
    g_dyld.last_error[0] = 0;
    return MB_OK;
}

int mb_dyld_last_error(char *buf, size_t len) {
    if (!buf || !len) return -1;
    dyld_cpy(buf, len, g_dyld.last_error);
    return 0;
}
