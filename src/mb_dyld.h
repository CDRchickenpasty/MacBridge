/*
 * mb_dyld.h — public contract for the MacBridge dyld image graph, symbol
 * resolution, rebase/bind walker, dlopen-family and ObjC section exposure.
 *
 * Handle ABI (canonical type): every handle is an `mb_image_t *`.
 *   - NULL means the main image (the executable loaded by mb-loader).
 *   - a value returned by mb_dyld_image_at(), mb_dyld_main_image() or
 *     mb_dyld_dlopen() is the same pointer type.
 * For the two handle_or_img parameters, NULL, an mb_image_t * from the image
 * graph and an mb_dyld_dlopen() handle are all accepted. Invalid non-NULL
 * handles return a negative MB_ERR_* code (or NULL for pointer results).
 *
 * Design notes (agent B): eager binding (DB1 c), name-only symbol matching
 * (DB2 a), standalone dylib files only — shared-cache dylibs are explicit
 * errors (DB3 b). See tests/programs/agent-b/DYLD_DESIGN.md.
 */
#ifndef MB_DYLD_API_H
#define MB_DYLD_API_H

#include <stdint.h>
#include <stddef.h>
#include "macho.h"

/* Canonical handle type. */
typedef mb_image_t *mb_dyld_handle_t;

/* Image graph. Index 0 is the main image when one is loaded; dependencies
 * follow in discovery order. Lookups accept NULL as the main image. */
mb_image_t *mb_dyld_main_image(void);
size_t mb_dyld_image_count(void);
mb_image_t *mb_dyld_image_at(size_t i);
const char *mb_image_path(mb_image_t *img);

/* Mapped base address of img (NULL -> NULL).
 *
 * ABI note: macho.h already declares uint64_t mb_image_base(const mb_image_t *).
 * To keep C's single symbol namespace while spelling the contract as void *,
 * sources that include mb_dyld.h see a static inline wrapper returning void *
 * (and a macro for direct calls). Define MB_DYLD_NO_BASE_ALIAS before this
 * include to keep the uint64_t declaration from macho.h. The linkable symbol
 * remains mb_image_base from macho.c; its value is the mapped base address. */
static inline void *mb_dyld_image_base(mb_image_t *img) {
    return img ? (void *)(uintptr_t)mb_image_base(img) : NULL;
}
#ifndef MB_DYLD_NO_BASE_ALIAS
#define mb_image_base(img) mb_dyld_image_base(img)
#endif

/* Symbol resolution.
 * mb_dyld_lookup(img, sym) searches the exports of img (NULL -> main), its
 * re-exports, and finally the flat image set when img has a flat-namespace
 * self reference. mb_dyld_lookup_flat(sym) searches the shim table and every
 * loaded image (main, dependencies in discovery order, dlopen handles).
 * Both return NULL when not found. Names with the _OBJC_CLASS_$_ /
 * _OBJC_METACLASS_$_ prefixes are reserved for the ObjC runtime (agent C):
 * when not found in a symbol table they return NULL without being reported
 * as missing-symbol errors. */
void *mb_dyld_lookup(mb_image_t *img, const char *sym);
void *mb_dyld_lookup_flat(const char *sym);

/* Minimal dlopen family. dlopen requires an absolute path; it maps, links
 * and returns a stable mb_image_t * handle. dlsym searches only that image
 * (and its re-exports). dlclose is a documented no-op (images stay mapped
 * for the process lifetime; owner approved). */
void *mb_dyld_dlopen(const char *path);
void *mb_dyld_dlsym(void *handle, const char *sym);
int   mb_dyld_dlclose(void *handle);

/* ObjC section exposure (consumed by agent C).
 * handle_or_img: NULL = main image, or an mb_image_t * handle.
 * Returns MB_OK (0) on success, negative MB_ERR_* on an invalid handle.
 * Missing sections are not errors: their pointer is NULL and count is 0.
 * Counts: __objc_classlist, __objc_selrefs, __objc_protolist are entry
 * counts (size / sizeof(void *)); __objc_cstring is a byte count and is
 * read from (__TEXT,__objc_methname). Returned pointers are the mapped
 * section addresses in this process; entries hold runtime (slid) addresses
 * after rebase/bind. */
int mb_dyld_objc_sections(void *handle_or_img,
                          void **classlist_out, size_t *classlist_count,
                          void **selrefs_out,   size_t *selrefs_count,
                          void **protolist_out, size_t *protolist_count,
                          void **cstring_out,   size_t *cstring_count);

/* Generic section readout.
 * Returns 1 when the section exists (fills data/size with the mapped
 * address and byte size), 0 when it is absent, and a negative MB_ERR_* for
 * an invalid handle. */
int mb_dyld_get_section(void *handle_or_img, const char *seg,
                        const char *sect, void **data, size_t *size);

/* Extra helpers for tests and diagnostics (not part of C/D's contract). */
int mb_dyld_reset(void);
int mb_dyld_last_error(char *buf, size_t len);

#endif /* MB_DYLD_API_H */
