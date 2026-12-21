/*
 * objc_blocks.c — Apple libclosure block ABI (agent C, DC-E2 a).
 *
 * Blocks are ordinary objects whose isa is one of the host classes
 * NSConcreteStackBlock / NSConcreteMallocBlock / NSConcreteGlobalBlock
 * (NSObject roots).  _Block_copy / _Block_release implement the libclosure
 * semantics: global blocks are returned unchanged; stack blocks are copied
 * to an object allocated from the guest arena with BLOCK_NEEDS_FREE set and
 * the capture area copied verbatim; malloc blocks are refcounted through
 * the runtime refcount table (objc_retain/objc_release agree with
 * _Block_copy/_Block_release on heap blocks).
 *
 * Guest copy/dispose helpers cannot be called from host C (re-entering
 * the ARM64 engine moves the global stack-bounds window), so _Block_copy
 * applies generic capture handling itself:
 *   - __block byref pointers (isa = stack/malloc/global block class or
 *     NULL, forwarding == self) are moved to the guest arena with their
 *     forwarding pointer updated in the stack byref and in the copy;
 *   - captured stack blocks are copied with _Block_copy;
 *   - captured objects/blocks allocated from the guest arena (the runtime
 *     allocator) are retained;
 * retained captures are recorded and released when the heap block is
 * destroyed (mb_blocks_object_cleanup, called from the runtime destroy
 * path).  Documented gaps: guest byref keep/destroy helper functions and
 * guest-emitted copy helper IMPs are not invoked; heap byrefs live in the
 * arena for the process lifetime.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"

static mb_class_t *g_stack_cls, *g_malloc_cls, *g_global_cls;

void mb_blocks_init(void) {
    if (g_stack_cls) return;
    mb_class_t *root = mb_foundation_nsobject_class();
    g_stack_cls = mb_objc_host_class_create("NSConcreteStackBlock", root,
                                            32, NULL);
    g_malloc_cls = mb_objc_host_class_create("NSConcreteMallocBlock", root,
                                             32, NULL);
    g_global_cls = mb_objc_host_class_create("NSConcreteGlobalBlock", root,
                                             32, NULL);
}

void *mb_blocks_class_named(const char *name) {
    if (!name) return NULL;
    mb_blocks_init();
    const char *n = name;
    while (*n == '_') n++;
    if (strcmp(n, "NSConcreteStackBlock") == 0) return g_stack_cls;
    if (strcmp(n, "NSConcreteMallocBlock") == 0) return g_malloc_cls;
    if (strcmp(n, "NSConcreteGlobalBlock") == 0) return g_global_cls;
    return NULL;
}

int mb_blocks_is_block(void *obj) {
    if (!obj || !g_stack_cls) return 0;
    void *isa = NULL;
    memcpy(&isa, obj, sizeof(isa));
    return isa == (void *)g_stack_cls || isa == (void *)g_malloc_cls ||
           isa == (void *)g_global_cls;
}

/* ---------------------------------------------------------- capture table */

#define MB_BLOCKS_MAX 1024
#define MB_BLOCKS_MAX_CAPS 16
typedef struct {
    void *block;
    int n;
    uint16_t off[MB_BLOCKS_MAX_CAPS];
} mb_block_mgr_t;
static mb_block_mgr_t g_block_mgr[MB_BLOCKS_MAX];
static int g_nblock_mgr;

static void mb_blocks_record(void *block, unsigned long off) {
    if (off > 0xffff) return;
    mb_objc_lock();
    int idx = -1;
    for (int i = 0; i < g_nblock_mgr; i++)
        if (g_block_mgr[i].block == block) { idx = i; break; }
    if (idx < 0 && g_nblock_mgr < MB_BLOCKS_MAX) {
        idx = g_nblock_mgr++;
        g_block_mgr[idx].block = block;
        g_block_mgr[idx].n = 0;
    }
    if (idx >= 0 && g_block_mgr[idx].n < MB_BLOCKS_MAX_CAPS)
        g_block_mgr[idx].off[g_block_mgr[idx].n++] = (uint16_t)off;
    mb_objc_unlock();
}

/* Release captures retained by a heap block copy (called once from the
 * object destroy path before the block memory is freed). */
void mb_blocks_object_cleanup(void *obj) {
    if (!obj || !g_stack_cls) return;
    uint16_t offs[MB_BLOCKS_MAX_CAPS];
    int n = 0;
    mb_objc_lock();
    for (int i = 0; i < g_nblock_mgr; i++) {
        if (g_block_mgr[i].block == obj) {
            n = g_block_mgr[i].n;
            for (int j = 0; j < n; j++) offs[j] = g_block_mgr[i].off[j];
            g_block_mgr[i] = g_block_mgr[g_nblock_mgr - 1];
            g_nblock_mgr--;
            break;
        }
    }
    mb_objc_unlock();
    for (int j = 0; j < n; j++) {
        void *v = NULL;
        memcpy(&v, (const unsigned char *)obj + offs[j], sizeof(v));
        if (v) objc_release(v);
    }
}

/* --------------------------------------------------------------- byrefs */

typedef struct {
    void *isa;
    void *forwarding;
    int flags;
    int size;
} mb_byref_hdr_t;

static int mb_blocks_window(uint64_t *lo, uint64_t *hi) {
    uint64_t l = 0, h = 0;
    mb_stack_bounds(&l, &h);
    if (lo) *lo = l;
    if (hi) *hi = h;
    return l && h > l;
}

static int mb_blocks_byref_candidate(const void *p, uint64_t lo, uint64_t hi,
                                     mb_byref_hdr_t *h) {
    uint64_t a = (uint64_t)(uintptr_t)p;
    if (!a || (a & 7) || a < lo || a + 24 > hi) return 0;
    memcpy(h, p, sizeof(*h));
    if (h->isa != NULL && h->isa != (void *)g_stack_cls &&
        h->isa != (void *)g_malloc_cls && h->isa != (void *)g_global_cls)
        return 0;
    if (h->size < 24 || h->size > 4096) return 0;
    if (h->forwarding == p) return 1;
    uint64_t fa = (uint64_t)(uintptr_t)h->forwarding;
    return (fa & 7) == 0 && fa >= lo && fa + 24 <= hi &&
           (h->flags & MB_BLOCK_BYREF_NEEDS_FREE) != 0;
}

/* Move a stack byref to the guest arena (or resolve its forwarding). */
static void *mb_blocks_byref_resolve(const void *p) {
    uint64_t lo = 0, hi = 0;
    if (!mb_blocks_window(&lo, &hi)) return (void *)p;
    mb_byref_hdr_t h;
    if (!mb_blocks_byref_candidate(p, lo, hi, &h)) return (void *)p;
    if (h.forwarding != p) return h.forwarding;
    if (h.flags & MB_BLOCK_BYREF_NEEDS_FREE) return (void *)p;
    mb_byref_hdr_t *copy =
        (mb_byref_hdr_t *)mb_objc_guest_alloc((size_t)h.size);
    if (!copy) return (void *)p;
    memcpy(copy, p, (size_t)h.size);
    copy->forwarding = copy;
    copy->flags = h.flags | MB_BLOCK_BYREF_NEEDS_FREE;
    h.forwarding = copy;
    memcpy((void *)(uintptr_t)p, &h, sizeof(h));
    return copy;
}

/* ---------------------------------------------------------- capture scan */

static void mb_blocks_fix_captures(void *block, unsigned long size) {
    if (size <= 32) return;
    uint64_t lo = 0, hi = 0;
    int have_win = mb_blocks_window(&lo, &hi);
    for (unsigned long off = 32; off + 8 <= size; off += 8) {
        void *v = NULL;
        memcpy(&v, (const unsigned char *)block + off, sizeof(v));
        if (!v) continue;
        uint64_t a = (uint64_t)(uintptr_t)v;
        /* __block byref pointer */
        if (have_win) {
            mb_byref_hdr_t h;
            if (mb_blocks_byref_candidate(v, lo, hi, &h)) {
                void *nv = mb_blocks_byref_resolve(v);
                if (nv != v) memcpy((unsigned char *)block + off, &nv,
                                    sizeof(nv));
                continue;
            }
        }
        /* captured stack block */
        if (have_win && (a & 7) == 0 && a >= lo && a + 32 <= hi) {
            void *isa = NULL;
            int flags = 0;
            memcpy(&isa, v, sizeof(isa));
            memcpy(&flags, (const unsigned char *)v + 8, 4);
            if (isa == (void *)g_stack_cls && !(flags & MB_BLOCK_IS_GLOBAL)) {
                mb_block_layout_t *bl = (mb_block_layout_t *)v;
                mb_block_descriptor_1_t *d1 = bl->descriptor;
                if (d1 && d1->size >= 32 && d1->size <= (1UL << 20)) {
                    void *bc = _Block_copy(v);
                    if (bc) {
                        memcpy((unsigned char *)block + off, &bc,
                               sizeof(bc));
                        mb_blocks_record(block, off);
                    }
                }
                continue;
            }
        }
        /* captured guest-arena object or heap block: isa must be one of
         * the runtime's registered class objects (pointer equality only). */
        if (have_win && a >= lo + 0x400 && a < hi && a + 8 <= hi &&
            hi > 0x1400 && a < hi - 0x1000) {
            void *isa = NULL;
            memcpy(&isa, v, sizeof(isa));
            if (isa && mb_objc_info_for_class((mb_class_t *)isa)) {
                void *rv = objc_retain(v);
                if (rv) {
                    memcpy((unsigned char *)block + off, &rv, sizeof(rv));
                    mb_blocks_record(block, off);
                }
            }
        }
    }
}

/* -------------------------------------------------------- libclosure ABI */

void *_Block_copy(const void *arg) {
    if (!arg) return NULL;
    mb_blocks_init();
    if (!g_malloc_cls) return (void *)arg;
    void *isa = NULL;
    int flags = 0;
    memcpy(&isa, arg, sizeof(isa));
    memcpy(&flags, (const unsigned char *)arg + 8, 4);
    if (flags & MB_BLOCK_IS_GLOBAL) return (void *)arg;
    if (flags & MB_BLOCK_NEEDS_FREE)
        return mb_objc_retain_internal((void *)arg);
    if (isa != (void *)g_stack_cls) {
        /* Not one of our concrete block classes: a stack block whose isa
         * was not initialised yet is still copied; anything else without
         * the stack class pointer is returned unchanged. */
        if (isa) return (void *)arg;
    }
    const mb_block_layout_t *blk = (const mb_block_layout_t *)arg;
    const mb_block_descriptor_1_t *d1 = blk->descriptor;
    if (!d1) return (void *)arg;
    unsigned long size = d1->size;
    if (size < sizeof(mb_block_layout_t) || size > (1UL << 20))
        return (void *)arg;
    void *copy = mb_objc_alloc_raw(g_malloc_cls,
                                   size - sizeof(mb_block_layout_t));
    if (!copy) return (void *)arg;
    unsigned char *dst = (unsigned char *)copy;
    const unsigned char *src = (const unsigned char *)arg;
    memcpy(dst + sizeof(mb_block_layout_t),
           src + sizeof(mb_block_layout_t),
           size - sizeof(mb_block_layout_t));
    mb_block_layout_t *nb = (mb_block_layout_t *)copy;
    nb->isa = (void *)g_malloc_cls;
    nb->flags = (flags & ~MB_BLOCK_IS_GLOBAL) | MB_BLOCK_NEEDS_FREE;
    nb->reserved = 0;
    nb->invoke = blk->invoke;
    nb->descriptor = (mb_block_descriptor_1_t *)d1;
    mb_blocks_fix_captures(copy, size);
    return copy;
}

void _Block_release(const void *arg) {
    if (!arg) return;
    if (!g_stack_cls) return;
    void *isa = NULL;
    int flags = 0;
    memcpy(&isa, arg, sizeof(isa));
    memcpy(&flags, (const unsigned char *)arg + 8, 4);
    if (flags & MB_BLOCK_IS_GLOBAL) return;
    if (isa == (void *)g_global_cls) return;
    if (!(flags & MB_BLOCK_NEEDS_FREE)) return; /* stack block: not owned */
    mb_objc_release_internal((void *)arg);
}

void *Block_copy(const void *block) { return _Block_copy(block); }
void Block_release(const void *block) { _Block_release(block); }

/* Used by clang-emitted copy helpers (`_Block_object_assign` calls). */
void _Block_object_assign(void *dest, const void *obj, int flags) {
    if (!dest) return;
    void *v = NULL;
    if (obj) {
        if (flags & MB_BLOCK_FIELD_IS_BYREF) {
            v = mb_blocks_byref_resolve(obj);
        } else if ((flags & 7) == MB_BLOCK_FIELD_IS_BLOCK) {
            v = mb_blocks_retain((void *)obj);
        } else if ((flags & 7) == MB_BLOCK_FIELD_IS_OBJECT) {
            if (flags & MB_BLOCK_FIELD_IS_WEAK)
                v = (void *)obj;
            else
                v = objc_retain((void *)obj);
        } else {
            v = (void *)obj;
        }
    }
    memcpy(dest, &v, sizeof(v));
}

void _Block_object_dispose(const void *obj, int flags) {
    if (!obj) return;
    if (flags & MB_BLOCK_FIELD_IS_BYREF) return; /* arena byrefs persist */
    if ((flags & 7) == MB_BLOCK_FIELD_IS_BLOCK) {
        _Block_release(obj);
    } else if ((flags & 7) == MB_BLOCK_FIELD_IS_OBJECT) {
        if (!(flags & MB_BLOCK_FIELD_IS_WEAK)) objc_release((void *)obj);
    }
}

/* objc_retainBlock: copy stack blocks, retain heap blocks (global blocks
 * are returned unchanged by _Block_copy). */
void *mb_blocks_retain(void *block) {
    if (!block) return NULL;
    return _Block_copy(block);
}
