/*
 * guest_heap.c — reclaimable guest heap for MacBridge (agent J, Wave 4).
 *
 * Size-class free-list allocator over host mmap chunks.  Blocks <= 4096
 * bytes come from 40 size classes (16..256 in 16-byte steps, 320..1024 in
 * 64-byte steps, 1280..4096 in 256-byte steps) carved from 256 KiB
 * chunks; larger or over-aligned requests get dedicated page-rounded
 * chunks.  Freed blocks return to their class or the large free list and
 * are reused; chunks are never unmapped before process exit.
 *
 * Every chunk is mapped into the host address space the ARM64 engine
 * dereferences directly, and accepted by mem_ok():
 *  - mb_guest_heap_contains() is the hook the agent J registration
 *    request adds to mem_ok() in src/arm64.c (worker and nested images too).
 *
 * The public API and memory bounds are documented in mb_guest_heap.h.
 * See tests/programs/agent-j/FINAL_REPORT.md for the C/H follow-ups.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "mb_guest_heap.h"

#define MB_GH_MAGIC_LIVE 0x4D4247484C495645ULL /* "MBGHLIVE" */
#define MB_GH_MAGIC_FREE 0x4D42474846524545ULL /* "MBGHFREE" */
#define MB_GH_HDR_SIZE 64u
#define MB_GH_MIN_CAP 16u
#define MB_GH_SMALL_MAX 4096u
#define MB_GH_CHUNK_SIZE (256u * 1024u)
#define MB_GH_MAX_ALLOC ((size_t)1 << 30) /* 1 GiB per request */
#define MB_GH_CLASS_LARGE 0xFFFFFFFFu
#define MB_GH_NCLASSES 40u
#define MB_GH_PAGE_SIZE 4096u

/* Header sits immediately before the payload (payload - 64).  block is
 * the start of the reserved span (equal to payload - 64 for 16-byte
 * aligned blocks, earlier for posix_memalign alignments > 16). */
typedef struct mb_gh_hdr {
    uint64_t magic;    /* MB_GH_MAGIC_LIVE or MB_GH_MAGIC_FREE */
    uint64_t block;    /* reserved block start (valid while free too) */
    uint64_t payload;  /* returned pointer */
    uint64_t cap;      /* usable payload capacity (multiple of 16) */
    uint64_t req;      /* requested size (stats in_use_bytes) */
    uint64_t next;     /* free-list link (header pointer) */
    uint64_t pad;
    uint32_t cls;      /* size class index or MB_GH_CLASS_LARGE */
    uint32_t flags;
} mb_gh_hdr_t;

_Static_assert(sizeof(mb_gh_hdr_t) == MB_GH_HDR_SIZE,
               "guest heap header must be 64 bytes");

typedef struct mb_gh_chunk {
    uint64_t base;
    uint64_t size;
    uint64_t next; /* bump pointer (carve chunk only) */
    uint64_t end;  /* base + size */
    struct mb_gh_chunk *next_chunk;
} mb_gh_chunk_t;

static pthread_mutex_t g_gh_lock = PTHREAD_MUTEX_INITIALIZER;
static mb_gh_chunk_t *g_gh_chunks; /* every mapped chunk, newest first */
static mb_gh_chunk_t *g_gh_carve;  /* current small-class bump chunk */
static mb_gh_hdr_t *g_gh_free[MB_GH_NCLASSES];
static mb_gh_hdr_t *g_gh_large_free;
static uint64_t g_gh_in_use;
static uint64_t g_gh_chunk_bytes;
static uint64_t g_gh_chunks_count;
static uint64_t g_gh_allocs;
static uint64_t g_gh_frees;
static uint64_t g_gh_reallocs;
static uint64_t g_gh_peak_in_use;
static uint64_t g_gh_double_frees;

/* ---------------------------------------------------------------- classes */

static uint32_t gh_class_cap(uint32_t cls) {
    if (cls < 16u) return (cls + 1u) * 16u;
    if (cls < 28u) return 256u + (cls - 15u) * 64u;
    return 1024u + (cls - 27u) * 256u;
}

static uint32_t gh_class_for(size_t cap) {
    if (cap <= 256u) return (uint32_t)((cap + 15u) / 16u - 1u);
    if (cap <= 1024u) return (uint32_t)(16u + (cap - 256u + 63u) / 64u - 1u);
    return (uint32_t)(28u + (cap - 1024u + 255u) / 256u - 1u);
}

static size_t gh_align_up(size_t n, size_t align) {
    return (n + align - 1u) & ~(align - 1u);
}

static uint64_t gh_align_up64(uint64_t n, uint64_t align) {
    return (n + align - 1u) & ~(align - 1u);
}

/* ---------------------------------------------------------------- chunks */

/* Caller holds g_gh_lock.  len == 0 checks containment only; a range
 * that overflows or crosses the chunk end is rejected. */
static mb_gh_chunk_t *gh_chunk_for_locked(uint64_t addr, size_t len) {
    if (!addr) return NULL;
    for (mb_gh_chunk_t *c = g_gh_chunks; c; c = c->next_chunk) {
        uint64_t end = c->base + c->size;
        if (addr < c->base || addr >= end) continue;
        if (len == 0) return c;
        if (len <= end - addr) return c;
    }
    return NULL;
}

/* Caller holds g_gh_lock.  Maps a page-rounded chunk and links it. */
static mb_gh_chunk_t *gh_add_chunk_locked(size_t want) {
    if (want > SIZE_MAX - (MB_GH_PAGE_SIZE - 1u)) return NULL;
    size_t size = (want + (MB_GH_PAGE_SIZE - 1u)) &
                  ~(size_t)(MB_GH_PAGE_SIZE - 1u);
    if (size < MB_GH_PAGE_SIZE) size = MB_GH_PAGE_SIZE;
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    mb_gh_chunk_t *c = (mb_gh_chunk_t *)calloc(1, sizeof(*c));
    if (!c) {
        (void)munmap(p, size);
        return NULL;
    }
    c->base = (uint64_t)(uintptr_t)p;
    c->size = (uint64_t)size;
    c->next = c->base;
    c->end = c->base + (uint64_t)size;
    c->next_chunk = g_gh_chunks;
    g_gh_chunks = c;
    g_gh_chunk_bytes += (uint64_t)size;
    g_gh_chunks_count++;
    return c;
}

/* ---------------------------------------------------------------- headers */

static mb_gh_hdr_t *gh_hdr_of(uint64_t payload) {
    return (mb_gh_hdr_t *)(uintptr_t)(payload - (uint64_t)MB_GH_HDR_SIZE);
}

static void gh_hdr_init(mb_gh_hdr_t *h, uint64_t block, uint64_t payload,
                        uint64_t cap, uint64_t req, uint32_t cls) {
    h->magic = MB_GH_MAGIC_LIVE;
    h->block = block;
    h->payload = payload;
    h->cap = cap;
    h->req = req;
    h->next = 0;
    h->pad = 0;
    h->cls = cls;
    h->flags = 0;
}

static int gh_hdr_valid_locked(const mb_gh_hdr_t *h, const mb_gh_chunk_t *c,
                               uint64_t payload) {
    if (h->magic != MB_GH_MAGIC_LIVE) return 0;
    if (h->payload != payload) return 0;
    if (h->block < c->base || h->block >= payload) return 0;
    if (payload - h->block < (uint64_t)MB_GH_HDR_SIZE) return 0;
    if (h->cap < (uint64_t)MB_GH_MIN_CAP) return 0;
    if ((h->cap & (uint64_t)(MB_GH_MIN_CAP - 1u)) != 0) return 0;
    if (h->req > h->cap) return 0;
    if (payload > c->base + c->size) return 0;
    if (h->cap > c->base + c->size - payload) return 0;
    if (h->cls != MB_GH_CLASS_LARGE && h->cls >= MB_GH_NCLASSES) return 0;
    return 1;
}

static void gh_account_alloc_locked(uint64_t req) {
    g_gh_in_use += req;
    g_gh_allocs++;
    if (g_gh_in_use > g_gh_peak_in_use) g_gh_peak_in_use = g_gh_in_use;
}

/* Caller holds g_gh_lock.  Returns a live block to its free list. */
static void gh_free_hdr_locked(mb_gh_hdr_t *h) {
    uint64_t req = h->req;
    if (g_gh_in_use >= req) g_gh_in_use -= req;
    else g_gh_in_use = 0;
    g_gh_frees++;
    h->magic = MB_GH_MAGIC_FREE;
    if (h->cls < MB_GH_NCLASSES) {
        h->next = (uint64_t)(uintptr_t)g_gh_free[h->cls];
        g_gh_free[h->cls] = h;
    } else {
        h->next = (uint64_t)(uintptr_t)g_gh_large_free;
        g_gh_large_free = h;
    }
}

/* Caller holds g_gh_lock.  alignment is a power of two >= 16. */
static void *gh_alloc_locked(size_t size, size_t alignment) {
    if (size > MB_GH_MAX_ALLOC || alignment > MB_GH_MAX_ALLOC) return NULL;
    size_t req = size ? size : 1u;
    size_t cap = gh_align_up(req, MB_GUEST_HEAP_ALIGNMENT);
    if (cap < MB_GH_MIN_CAP) cap = MB_GH_MIN_CAP;

    if (alignment > MB_GUEST_HEAP_ALIGNMENT) {
        /* Over-aligned blocks live in the large free list when a freed
         * block is already aligned enough and large enough. */
        mb_gh_hdr_t *prev = NULL;
        for (mb_gh_hdr_t *h = g_gh_large_free; h;
             prev = h, h = (mb_gh_hdr_t *)(uintptr_t)h->next) {
            if (h->cap < (uint64_t)cap) continue;
            if ((h->payload & (uint64_t)(alignment - 1u)) != 0) continue;
            if (prev) prev->next = h->next;
            else g_gh_large_free = (mb_gh_hdr_t *)(uintptr_t)h->next;
            gh_hdr_init(h, h->block, h->payload, h->cap, (uint64_t)req,
                        MB_GH_CLASS_LARGE);
            gh_account_alloc_locked((uint64_t)req);
            return (void *)(uintptr_t)h->payload;
        }
        size_t want = (size_t)MB_GH_HDR_SIZE + alignment + cap;
        mb_gh_chunk_t *c = gh_add_chunk_locked(want);
        if (!c) return NULL;
        uint64_t block = c->base;
        uint64_t payload = gh_align_up64(block + (uint64_t)MB_GH_HDR_SIZE,
                                         (uint64_t)alignment);
        mb_gh_hdr_t *h = gh_hdr_of(payload);
        gh_hdr_init(h, block, payload, (uint64_t)cap, (uint64_t)req,
                    MB_GH_CLASS_LARGE);
        gh_account_alloc_locked((uint64_t)req);
        return (void *)(uintptr_t)payload;
    }

    if (cap <= MB_GH_SMALL_MAX) {
        uint32_t cls = gh_class_for(cap);
        uint64_t ccap = (uint64_t)gh_class_cap(cls);
        mb_gh_hdr_t *h = g_gh_free[cls];
        if (h) {
            g_gh_free[cls] = (mb_gh_hdr_t *)(uintptr_t)h->next;
            gh_hdr_init(h, h->block, h->payload, ccap, (uint64_t)req, cls);
            gh_account_alloc_locked((uint64_t)req);
            return (void *)(uintptr_t)h->payload;
        }
        if (!g_gh_carve ||
            g_gh_carve->next + (uint64_t)MB_GH_HDR_SIZE + ccap >
                g_gh_carve->end) {
            size_t want = MB_GH_CHUNK_SIZE;
            if (want < (size_t)MB_GH_HDR_SIZE + (size_t)ccap)
                want = (size_t)MB_GH_HDR_SIZE + (size_t)ccap;
            mb_gh_chunk_t *nc = gh_add_chunk_locked(want);
            if (!nc) return NULL;
            g_gh_carve = nc;
        }
        uint64_t block = g_gh_carve->next;
        uint64_t payload = block + (uint64_t)MB_GH_HDR_SIZE;
        h = gh_hdr_of(payload);
        gh_hdr_init(h, block, payload, ccap, (uint64_t)req, cls);
        g_gh_carve->next = payload + ccap;
        gh_account_alloc_locked((uint64_t)req);
        return (void *)(uintptr_t)payload;
    }

    /* Large allocation with 16-byte alignment: reuse a freed chunk block
     * when it is large enough, else map a dedicated chunk. */
    mb_gh_hdr_t *prev = NULL;
    for (mb_gh_hdr_t *h = g_gh_large_free; h;
         prev = h, h = (mb_gh_hdr_t *)(uintptr_t)h->next) {
        if (h->cap < (uint64_t)cap) continue;
        if (prev) prev->next = h->next;
        else g_gh_large_free = (mb_gh_hdr_t *)(uintptr_t)h->next;
        gh_hdr_init(h, h->block, h->payload, h->cap, (uint64_t)req,
                    MB_GH_CLASS_LARGE);
        gh_account_alloc_locked((uint64_t)req);
        return (void *)(uintptr_t)h->payload;
    }
    size_t want = (size_t)MB_GH_HDR_SIZE + cap;
    mb_gh_chunk_t *c = gh_add_chunk_locked(want);
    if (!c) return NULL;
    uint64_t block = c->base;
    uint64_t payload = block + (uint64_t)MB_GH_HDR_SIZE;
    mb_gh_hdr_t *h = gh_hdr_of(payload);
    gh_hdr_init(h, block, payload, (uint64_t)cap, (uint64_t)req,
                MB_GH_CLASS_LARGE);
    gh_account_alloc_locked((uint64_t)req);
    return (void *)(uintptr_t)payload;
}

/* ---------------------------------------------------------------- public API */

void *mb_guest_alloc(size_t size) {
    pthread_mutex_lock(&g_gh_lock);
    void *p = gh_alloc_locked(size, MB_GUEST_HEAP_ALIGNMENT);
    pthread_mutex_unlock(&g_gh_lock);
    return p;
}

void *mb_guest_calloc(size_t count, size_t size) {
    if (count != 0 && size > SIZE_MAX / count) return NULL;
    size_t total = count * size;
    void *p = mb_guest_alloc(total);
    if (p && total) memset(p, 0, total);
    return p;
}

void mb_guest_free(void *ptr) {
    if (!ptr) return;
    uint64_t payload = (uint64_t)(uintptr_t)ptr;
    pthread_mutex_lock(&g_gh_lock);
    mb_gh_chunk_t *c = gh_chunk_for_locked(payload, 1);
    if (!c || payload < c->base + (uint64_t)MB_GH_HDR_SIZE) {
        pthread_mutex_unlock(&g_gh_lock);
        return;
    }
    mb_gh_hdr_t *h = gh_hdr_of(payload);
    if (h->magic == MB_GH_MAGIC_FREE && h->payload == payload &&
        h->block >= c->base && h->block < payload) {
        g_gh_double_frees++;
        pthread_mutex_unlock(&g_gh_lock);
        return;
    }
    if (!gh_hdr_valid_locked(h, c, payload)) {
        pthread_mutex_unlock(&g_gh_lock);
        return;
    }
    gh_free_hdr_locked(h);
    pthread_mutex_unlock(&g_gh_lock);
}

void *mb_guest_realloc(void *ptr, size_t size) {
    if (!ptr) return mb_guest_alloc(size);
    if (size == 0) {
        mb_guest_free(ptr);
        return NULL;
    }
    if (size > MB_GH_MAX_ALLOC) return NULL;
    uint64_t payload = (uint64_t)(uintptr_t)ptr;
    void *result = NULL;
    pthread_mutex_lock(&g_gh_lock);
    mb_gh_chunk_t *c = gh_chunk_for_locked(payload, 1);
    if (!c || payload < c->base + (uint64_t)MB_GH_HDR_SIZE) {
        pthread_mutex_unlock(&g_gh_lock);
        return mb_guest_alloc(size);
    }
    mb_gh_hdr_t *h = gh_hdr_of(payload);
    if (!gh_hdr_valid_locked(h, c, payload)) {
        pthread_mutex_unlock(&g_gh_lock);
        return mb_guest_alloc(size);
    }
    size_t cap = gh_align_up(size, MB_GUEST_HEAP_ALIGNMENT);
    if (cap < MB_GH_MIN_CAP) cap = MB_GH_MIN_CAP;
    if (cap <= (size_t)h->cap) {
        uint64_t old = h->req;
        h->req = (uint64_t)size;
        if (g_gh_in_use >= old) g_gh_in_use -= old;
        else g_gh_in_use = 0;
        g_gh_in_use += (uint64_t)size;
        if (g_gh_in_use > g_gh_peak_in_use) g_gh_peak_in_use = g_gh_in_use;
        g_gh_reallocs++;
        pthread_mutex_unlock(&g_gh_lock);
        return ptr;
    }
    void *np = gh_alloc_locked(size, MB_GUEST_HEAP_ALIGNMENT);
    if (np) {
        size_t copy = (size_t)h->req < size ? (size_t)h->req : size;
        if (copy) memcpy(np, ptr, copy);
        gh_free_hdr_locked(h);
        g_gh_reallocs++;
        result = np;
    }
    pthread_mutex_unlock(&g_gh_lock);
    return result;
}

int mb_guest_posix_memalign(void **memptr, size_t alignment, size_t size) {
    if (!memptr) return EINVAL;
    if (alignment < sizeof(void *) ||
        (alignment & (alignment - 1u)) != 0)
        return EINVAL;
    if (alignment > MB_GH_MAX_ALLOC || size > MB_GH_MAX_ALLOC) return ENOMEM;
    pthread_mutex_lock(&g_gh_lock);
    void *p = gh_alloc_locked(size, alignment);
    pthread_mutex_unlock(&g_gh_lock);
    if (!p) return ENOMEM;
    *memptr = p;
    return 0;
}

size_t mb_guest_heap_usable_size(const void *ptr) {
    if (!ptr) return 0;
    uint64_t payload = (uint64_t)(uintptr_t)ptr;
    pthread_mutex_lock(&g_gh_lock);
    mb_gh_chunk_t *c = gh_chunk_for_locked(payload, 1);
    size_t out = 0;
    if (c && payload >= c->base + (uint64_t)MB_GH_HDR_SIZE) {
        mb_gh_hdr_t *h = gh_hdr_of(payload);
        if (gh_hdr_valid_locked(h, c, payload)) out = (size_t)h->cap;
    }
    pthread_mutex_unlock(&g_gh_lock);
    return out;
}

void mb_guest_heap_stats(mb_guest_heap_stats_t *out) {
    if (!out) return;
    pthread_mutex_lock(&g_gh_lock);
    out->in_use_bytes = g_gh_in_use;
    out->chunk_bytes = g_gh_chunk_bytes;
    out->chunks = g_gh_chunks_count;
    out->allocs = g_gh_allocs;
    out->frees = g_gh_frees;
    out->reallocs = g_gh_reallocs;
    out->peak_in_use_bytes = g_gh_peak_in_use;
    out->double_frees = g_gh_double_frees;
    pthread_mutex_unlock(&g_gh_lock);
}

int mb_guest_heap_contains(const void *ptr, size_t len) {
    if (!ptr) return 0;
    uint64_t addr = (uint64_t)(uintptr_t)ptr;
    pthread_mutex_lock(&g_gh_lock);
    int ok = gh_chunk_for_locked(addr, len) != NULL;
    pthread_mutex_unlock(&g_gh_lock);
    return ok;
}

void mb_guest_heap_report(void) {
    mb_guest_heap_stats_t st;
    mb_guest_heap_stats(&st);
    fprintf(stderr,
            "guest-heap: in_use_bytes=%llu chunks=%llu chunk_bytes=%llu "
            "allocs=%llu frees=%llu reallocs=%llu peak_in_use_bytes=%llu "
            "double_frees=%llu\n",
            (unsigned long long)st.in_use_bytes,
            (unsigned long long)st.chunks,
            (unsigned long long)st.chunk_bytes,
            (unsigned long long)st.allocs,
            (unsigned long long)st.frees,
            (unsigned long long)st.reallocs,
            (unsigned long long)st.peak_in_use_bytes,
            (unsigned long long)st.double_frees);
    fflush(stderr);
}

static void gh_atexit(void) {
    const char *env = getenv("MB_GUEST_HEAP_REPORT");
    if (!env || !*env || strcmp(env, "0") == 0) return;
    mb_guest_heap_report();
}

__attribute__((constructor))
static void gh_ctor(void) {
    (void)atexit(gh_atexit);
}
