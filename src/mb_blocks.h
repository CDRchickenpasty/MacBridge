/*
 * mb_blocks.h — Apple libclosure block ABI for MacBridge (agent C, DC-E2 a).
 *
 * Clang (-fblocks) emits Block_layout literals with an isa pointing at one of
 * NSConcreteStackBlock / NSConcreteGlobalBlock / NSConcreteMallocBlock and
 * calls the libSystem entry points _Block_copy/_Block_release (plus
 * _Block_object_assign/_Block_object_dispose for __block byrefs).  The
 * runtime exports those symbols and the three concrete block classes so
 * blocks are ordinary objects (retain/release/autorelease/copy) and can
 * capture ObjC objects and byref variables.
 */
#ifndef MB_BLOCKS_H
#define MB_BLOCKS_H

#include <stdint.h>
#include <stddef.h>

/* Block_layout flags (libclosure). */
#define MB_BLOCK_IS_GLOBAL          (1 << 28)
#define MB_BLOCK_IS_NOESCAPE        (1 << 23)
#define MB_BLOCK_HAS_CTOR           (1 << 26)
#define MB_BLOCK_NEEDS_FREE         (1 << 24)
#define MB_BLOCK_HAS_COPY_DISPOSE   (1 << 25)
#define MB_BLOCK_HAS_SIGNATURE      (1 << 30)
#define MB_BLOCK_HAS_EXTENDED_LAYOUT (1 << 31)

/* __block byref flags. */
#define MB_BLOCK_BYREF_NEEDS_FREE        (1 << 24)
#define MB_BLOCK_BYREF_HAS_COPY_DISPOSE  (1 << 25)

/* Capture flags for _Block_object_assign/_Block_object_dispose. */
#define MB_BLOCK_FIELD_IS_OBJECT  3
#define MB_BLOCK_FIELD_IS_BLOCK   7
#define MB_BLOCK_FIELD_IS_BYREF   8
#define MB_BLOCK_FIELD_IS_WEAK    16
#define MB_BLOCK_BYREF_CALLER     128

typedef struct mb_block_descriptor_1 {
    unsigned long reserved;
    unsigned long size;
} mb_block_descriptor_1_t;

/* Compiler-emitted block literal; captured variables follow the descriptor
 * pointer.  Optional trailing descriptor fields (copy/dispose when
 * MB_BLOCK_HAS_COPY_DISPOSE, signature when MB_BLOCK_HAS_SIGNATURE,
 * extended layout when MB_BLOCK_HAS_EXTENDED_LAYOUT) follow
 * mb_block_descriptor_1_t in that order. */
typedef struct mb_block_layout {
    void *isa;
    int flags;
    int reserved;
    void *invoke;
    mb_block_descriptor_1_t *descriptor;
} mb_block_layout_t;

/* Compiler-emitted __block variable.  The keep/destroy pointers follow the
 * size field when MB_BLOCK_BYREF_HAS_COPY_DISPOSE is set, then the value. */
typedef struct mb_block_byref {
    void *isa;
    struct mb_block_byref *forwarding;
    int flags;
    int size;
} mb_block_byref_t;

/* libSystem symbols clang emits (Mach-O names carry a leading underscore):
 *   _Block_copy          _Block_release
 *   _Block_object_assign _Block_object_dispose
 *   _NSConcreteStackBlock _NSConcreteMallocBlock _NSConcreteGlobalBlock
 * They are resolved through mb_objc_lookup_symbol / mb_blocks_lookup_symbol. */
void *Block_copy(const void *block);
void Block_release(const void *block);
void *_Block_copy(const void *block);
void _Block_release(const void *block);
void _Block_object_assign(void *dest, const void *obj, int flags);
void _Block_object_dispose(const void *obj, int flags);

/* Concrete block classes (NSObject roots) for isa binding. */
void *mb_blocks_class_named(const char *name);
int mb_blocks_is_block(void *obj);
/* Initialize the block classes (called from mb_objc_runtime_init). */
void mb_blocks_init(void);

#endif
