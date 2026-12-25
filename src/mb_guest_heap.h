/*
 * mb_guest_heap.h — reclaimable guest heap for MacBridge (agent J, Wave 4).
 *
 * Real guests allocate and free repeatedly (Objective-C objects, dynamic
 * NSString/NSMutableString/NSData buffers, keyed-archive state, blocks and
 * runtime tables).  The old guest bump arena (mb_objc_guest_alloc) lived at
 * the bottom of the guest stack window and never reclaimed a byte.  This
 * heap replaces it: it is backed by host mmap chunks that are mapped into
 * the same address space the ARM64 engine reads and writes, so guest loads
 * and stores reach every block after mem_ok() accepts the heap range.
 *
 * Allocation contract:
 *  - every returned pointer is at least 16-byte aligned;
 *  - mb_guest_alloc(0) returns a unique non-NULL pointer (16-byte block);
 *  - mb_guest_free(NULL) is a no-op; freeing a pointer that is not live
 *    in the heap is ignored (the libc free shim keeps host fallback);
 *  - mb_guest_realloc preserves min(old requested size, new size) bytes,
 *    realloc(ptr, 0) frees ptr and returns NULL, realloc(NULL, n) is
 *    mb_guest_alloc(n);
 *  - mb_guest_posix_memalign returns 0 on success, EINVAL for a
 *    non-power-of-two alignment or one smaller than sizeof(void *), and
 *    ENOMEM if no block is available;
 *  - mb_guest_calloc zeroes the whole (count * size) block and returns
 *    NULL on multiplication overflow.
 *
 * Memory bounds:
 *  - blocks <= 4096 bytes are served from size-class free lists carved
 *    from 256 KiB mmap chunks; larger requests get dedicated page-rounded
 *    chunks.  Chunks are never unmapped or shrunk before process exit;
 *    freed blocks go back to their class/large free list and are reused.
 *  - the heap range grows beyond the guest stack window (the window is
 *    about 16 KiB plus argv/env) and is accepted by mem_ok() through the
 *    weak mb_guest_heap_contains() hook that the agent J registration
 *    request adds to mem_ok() in src/arm64.c (Wave 4).  Host code and the
 *    libc shims use the same predicate to recognise heap pointers.
 *  - mb_guest_heap_contains(p, 1) is also the routing test for the libc
 *    malloc shims: guest-heap pointers are freed/reallocated here, host
 *    pointers keep the host allocator and old ObjC arena pointers keep
 *    the previous skip behaviour.
 *
 * Thread safety: the chunk list, free lists and stats are protected by
 * one process-local pthread mutex.
 *
 * Host tests: tests/programs/agent-j/agent_j_heap_test.c.  Guest tests:
 * agent-j-malloc-shim.c and agent-j-memok-heap.c (manifest O2, interp +
 * JIT differential).  See tests/programs/agent-j/FINAL_REPORT.md for the
 * follow-ups that switch C's mb_objc_guest_alloc and H's NSMutableString
 * growth onto this heap.
 */
#ifndef MB_GUEST_HEAP_H
#define MB_GUEST_HEAP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MB_GUEST_HEAP_ALIGNMENT 16u

typedef struct mb_guest_heap_stats {
    uint64_t in_use_bytes;       /* sum of requested sizes of live blocks */
    uint64_t chunk_bytes;        /* total mapped bytes in all chunks */
    uint64_t chunks;             /* number of mapped heap chunks */
    uint64_t allocs;             /* block allocations (incl. realloc) */
    uint64_t frees;              /* block frees */
    uint64_t reallocs;           /* mb_guest_realloc calls that succeeded */
    uint64_t peak_in_use_bytes;  /* high-water mark of in_use_bytes */
    uint64_t double_frees;       /* frees of an already-freed block */
} mb_guest_heap_stats_t;

/* Allocate a 16-byte-aligned zero-free block (malloc semantics). */
void *mb_guest_alloc(size_t size);
/* Allocate count * size zeroed bytes; NULL on overflow or out of memory. */
void *mb_guest_calloc(size_t count, size_t size);
/* Resize a heap block, preserving min(old size, size) bytes. */
void *mb_guest_realloc(void *ptr, size_t size);
/* Free a heap block; NULL and foreign pointers are ignored. */
void mb_guest_free(void *ptr);
/* POSIX posix_memalign: 0 on success, EINVAL or ENOMEM otherwise. */
int mb_guest_posix_memalign(void **memptr, size_t alignment, size_t size);
/* Payload capacity of a live heap block, or 0 when ptr is not live here. */
size_t mb_guest_heap_usable_size(const void *ptr);

/* Copy the current counters into *out (NULL is a no-op). */
void mb_guest_heap_stats(mb_guest_heap_stats_t *out);
/* 1 when [ptr, ptr + len) lies in one mapped heap chunk (len == 0 checks
 * only that ptr is inside a chunk).  NULL/zero-address returns 0.
 * Called by src/arm64.c mem_ok() (registration request) and by the libc
 * free/realloc routing. */
int mb_guest_heap_contains(const void *ptr, size_t len);

/* Print one "guest-heap: in_use_bytes=... chunks=..." line to stderr. */
void mb_guest_heap_report(void);

#ifdef __cplusplus
}
#endif

#endif /* MB_GUEST_HEAP_H */
