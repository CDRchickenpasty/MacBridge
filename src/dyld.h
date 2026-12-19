/*
 * dyld.h — Mach-O dynamic linking: rebasing, binding, lazy binding, chained
 * fixups, export trie lookup, and in-process dylib loading for MacBridge.
 */
#ifndef MB_DYLD_H
#define MB_DYLD_H

#include "macho.h"

#define MB_MAX_LOADED_DYLIBS 16
#define MB_MAX_MISSING 32
/* Return address stored in LR when calling the guest entry from a shim. */
#define MB_SHIM_RETURN_PC 0xdeadbeef00000000ULL

typedef struct {
    mb_image_t img;
    char name[512];          /* install name / path it was loaded as */
} mb_loaded_dylib_t;

typedef struct mb_link_ctx {
    mb_image_t *img;
    void *(*lookup_shim)(const char *name);   /* exported libSystem shims */

    mb_loaded_dylib_t loaded[MB_MAX_LOADED_DYLIBS];
    size_t nloaded;

    size_t rebase_count;
    size_t bind_count;
    size_t lazy_bind_count;
    size_t weak_bind_count;
    size_t chained_fixups_count;
    size_t missing_count;
    char missing[MB_MAX_MISSING][256];

    int verbose;
} mb_link_ctx_t;

/* Process rebase/bind/lazy/weak/chained fixup metadata for ctx->img.
 * Returns MB_OK or MB_ERR_SYMBOL / MB_ERR_FORMAT. */
int mb_link_image(mb_link_ctx_t *ctx, char *err, size_t errlen);

/* Load a Mach-O dylib file, map it, register it and link its own metadata.
 * On failure *out is zeroed. */
int mb_link_add_dylib_file(mb_link_ctx_t *ctx, const char *path,
                           mb_image_t **out, char *err, size_t errlen);

/* Search already-loaded dylibs for an exported symbol. */
void *mb_link_lookup_loaded(const mb_link_ctx_t *ctx, const char *name);

/* Walk a dyld export trie; returns 1 when found, filling vmaddr (preferred
 * address; caller adds slide if any) and export flags. */
int mb_trie_lookup(const uint8_t *trie, size_t size, const char *name,
                   uint64_t *addr_out, uint64_t *flags_out);

/* Free every dylib loaded by the context. */
void mb_link_ctx_free(mb_link_ctx_t *ctx);

#endif
