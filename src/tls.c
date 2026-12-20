/*
 * tls.c — per-thread TLS block lifecycle and Darwin TLV bootstrap (agent A).
 *
 * Layout:
 *   - One host pthread_key_t holds the calling thread's TLS state object.
 *   - The state object is a small dynamic table of pointer-keyed entries
 *     plus the per-thread self value.
 *   - Darwin __thread variables use TLV descriptors in (__DATA,__thread_vars):
 *     {thunk, key, offset}.  ld64.lld stores in `offset` the variable's
 *     offset from the start of the image's contiguous TLV data area
 *     (__thread_data + __thread_bss).  The first access in a thread copies
 *     the whole area once and returns area_copy + offset, so each thread has
 *     isolated storage initialised from the image template.
 *   - Darwin pthread keys are small ids with an optional guest destructor
 *     function pointer.  mb_tls_teardown() runs pending destructors (up to
 *     4 passes) through the guest-call bridge registered by thread.c.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <unistd.h>
#include <pthread.h>

#include "mb_tls.h"

#define MB_TLS_MAX_ENTRIES 128
#define MB_TLS_MAX_KEYS     64
#define MB_TLS_KEY_TAG   0x4d42544bULL  /* distinguishes key slots from TLV keys */
#define MB_TLS_AREA_CAP   (256u * 1024u)
#define MB_TLS_REAL_DESTRUCTOR_ITERS 4

typedef struct {
    const void *key;
    void *ptr;
    size_t size;
    int owned;
} tls_entry_t;

typedef struct tls_thread {
    tls_entry_t entries[MB_TLS_MAX_ENTRIES];
    size_t nentries;
    uint64_t self;
} tls_thread_t;

typedef struct {
    int used;
    uint64_t dtor;       /* guest ARM64 function pointer, 0 = none */
} tls_key_t;

static pthread_key_t g_thread_key;
static pthread_once_t g_thread_once = PTHREAD_ONCE_INIT;
static int g_thread_key_ready;

static pthread_mutex_t g_tls_lock = PTHREAD_MUTEX_INITIALIZER;
static tls_key_t g_keys[MB_TLS_MAX_KEYS];
static void (*g_guest_call)(void *ctx, uint64_t pc, void *arg);
static void *g_guest_call_ctx;
static int (*g_area_alloc)(size_t size, void **out);

/* Mach-O image TLV area, discovered from the mapped image header. */
static pthread_once_t g_tlv_once = PTHREAD_ONCE_INIT;
static int g_tlv_ok;
static uint64_t g_tlv_vars_lo, g_tlv_vars_hi;
static uint64_t g_tlv_area_lo, g_tlv_area_hi;
static uint8_t *g_tlv_template;
static size_t g_tlv_area_size;

static void tls_state_free(void *p) {
    tls_thread_t *t = (tls_thread_t *)p;
    if (!t) return;
    for (size_t i = 0; i < t->nentries; i++) {
        if (t->entries[i].owned) free(t->entries[i].ptr);
        t->entries[i].ptr = NULL;
    }
    free(t);
}

static void tls_key_init(void) {
    if (pthread_key_create(&g_thread_key, tls_state_free) == 0)
        g_thread_key_ready = 1;
}

static tls_thread_t *tls_current(int create) {
    if (pthread_once(&g_thread_once, tls_key_init) != 0 || !g_thread_key_ready)
        return NULL;
    tls_thread_t *t = (tls_thread_t *)pthread_getspecific(g_thread_key);
    if (!t && create) {
        t = (tls_thread_t *)calloc(1, sizeof(*t));
        if (!t) return NULL;
        t->self = (uint64_t)(uintptr_t)pthread_self();
        if (pthread_setspecific(g_thread_key, t) != 0) {
            free(t);
            return NULL;
        }
    }
    return t;
}

int mb_tls_init(void) {
    return tls_current(1) ? 0 : -1;
}

int mb_tls_thread_begin(void) {
    return tls_current(1) ? 0 : -1;
}

static tls_entry_t *tls_find(tls_thread_t *t, const void *key) {
    for (size_t i = 0; i < t->nentries; i++)
        if (t->entries[i].key == key) return &t->entries[i];
    return NULL;
}

void *mb_thread_local_alloc(const void *key, size_t size) {
    if (!key) return NULL;
    tls_thread_t *t = tls_current(1);
    if (!t) return NULL;
    tls_entry_t *e = tls_find(t, key);
    if (e) return e->ptr;
    if (t->nentries >= MB_TLS_MAX_ENTRIES) return NULL;
    void *p = calloc(1, size ? size : 1);
    if (!p) return NULL;
    e = &t->entries[t->nentries++];
    e->key = key;
    e->ptr = p;
    e->size = size;
    e->owned = 1;
    return p;
}

void *mb_thread_local_get(const void *key) {
    if (!key) return NULL;
    tls_thread_t *t = tls_current(0);
    if (!t) return NULL;
    tls_entry_t *e = tls_find(t, key);
    return e ? e->ptr : NULL;
}

int mb_thread_local_set(const void *key, void *value) {
    if (!key) return -1;
    tls_thread_t *t = tls_current(1);
    if (!t) return -1;
    tls_entry_t *e = tls_find(t, key);
    if (!e) {
        if (t->nentries >= MB_TLS_MAX_ENTRIES) return -1;
        e = &t->entries[t->nentries++];
        e->key = key;
        e->size = 0;
        e->owned = 0;
    }
    e->ptr = value;
    return 0;
}

/* ------------------------------------------------------------ TLV discovery */

/* Scan /proc/self/maps for the executable Mach-O ARM64 image and parse its
 * section list for the thread-local data area and descriptor section. */
static void tlv_scan_once(void) {
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return;
    char line[1024];
    uint64_t base = 0, map_end = 0;
    while (fgets(line, sizeof(line), f)) {
        unsigned long long s = 0, e = 0;
        char perms[8] = {0};
        if (sscanf(line, "%llx-%llx %7s", &s, &e, perms) != 3) continue;
        if (perms[0] != 'r' || strchr(perms, 'x') == NULL) continue;
        if (s < 4096) continue;
        uint32_t magic = *(const volatile uint32_t *)(uintptr_t)s;
        uint32_t cpu = *(const volatile uint32_t *)(uintptr_t)(s + 4);
        if (magic == 0xfeedfacfU && cpu == 0x0100000cU) {
            base = (uint64_t)s;
            map_end = (uint64_t)e;
            break;
        }
    }
    fclose(f);
    if (!base || map_end <= base + 32) return;

    const uint8_t *h = (const uint8_t *)(uintptr_t)base;
    uint32_t ncmds = *(const uint32_t *)(h + 16);
    uint32_t sizeofcmds = *(const uint32_t *)(h + 20);
    const uint8_t *p = h + 32;
    const uint8_t *end = (const uint8_t *)(uintptr_t)map_end;
    if ((uint64_t)(end - p) < sizeofcmds) end = p + sizeofcmds;
    if (ncmds > 4096) return;

    uint64_t vars_lo = 0, vars_hi = 0;
    uint64_t data_lo = 0, data_hi = 0;
    uint64_t bss_lo = 0, bss_hi = 0;

    for (uint32_t i = 0; i < ncmds; i++) {
        if (p + 8 > end) break;
        uint32_t cmd = *(const uint32_t *)p;
        uint32_t cmdsize = *(const uint32_t *)(p + 4);
        if (cmdsize < 8 || p + cmdsize > end) break;
        if (cmd == 0x19U && cmdsize >= 72) { /* LC_SEGMENT_64 */
            uint32_t nsects = *(const uint32_t *)(p + 64);
            if (nsects > 4096) nsects = 4096;
            const uint8_t *s = p + 72;
            for (uint32_t j = 0; j < nsects && s + 80 <= p + cmdsize; j++, s += 80) {
                const char *sectname = (const char *)s;
                const char *segname = (const char *)(s + 16);
                uint64_t addr = *(const uint64_t *)(s + 32);
                uint64_t size = *(const uint64_t *)(s + 40);
                (void)segname;  /* TLV section names are unique; accept any segment */
                if (strncmp(sectname, "__thread_vars", 16) == 0) {
                    vars_lo = addr;
                    vars_hi = addr + size;
                } else if (strncmp(sectname, "__thread_data", 16) == 0) {
                    data_lo = addr;
                    data_hi = addr + size;
                } else if (strncmp(sectname, "__thread_bss", 16) == 0) {
                    bss_lo = addr;
                    bss_hi = addr + size;
                }
            }
        }
        p += cmdsize;
    }

    if (vars_lo == 0 || vars_hi < vars_lo + 24) return;
    uint64_t lo = 0, hi = 0;
    if (data_lo || data_hi) { lo = data_lo; hi = data_hi; }
    if (bss_lo || bss_hi) {
        if (!lo || bss_lo < lo) lo = bss_lo;
        if (bss_hi > hi) hi = bss_hi;
    }
    if (!lo || hi <= lo || hi - lo > MB_TLS_AREA_CAP) return;
    size_t area_size = (size_t)(hi - lo);
    uint8_t *snap = (uint8_t *)malloc(area_size);
    if (!snap) return;
    memcpy(snap, (const void *)(uintptr_t)lo, area_size);
    g_tlv_vars_lo = vars_lo;
    g_tlv_vars_hi = vars_hi;
    g_tlv_area_lo = lo;
    g_tlv_area_hi = hi;
    g_tlv_area_size = area_size;
    g_tlv_template = snap;
    g_tlv_ok = 1;
}

void *mb_tlv_bootstrap(const void *descriptor) {
    pthread_once(&g_tlv_once, tlv_scan_once);
    if (!g_tlv_ok || !descriptor) return NULL;
    uint64_t d = (uint64_t)(uintptr_t)descriptor;
    if (d < g_tlv_vars_lo || d + 24 > g_tlv_vars_hi) return NULL;
    if (((d - g_tlv_vars_lo) % 24) != 0) return NULL;

    uint64_t off = *(const uint64_t *)(d + 16);
    uint64_t area_size = g_tlv_area_hi - g_tlv_area_lo;
    if (off >= area_size) {
        /* Tolerate an absolute pointer into the image TLV area. */
        if (off >= g_tlv_area_lo && off < g_tlv_area_hi)
            off -= g_tlv_area_lo;
        else
            return NULL;
    }

    tls_thread_t *t = tls_current(1);
    if (!t) return NULL;
    const void *area_key = (const void *)(uintptr_t)g_tlv_area_lo;
    tls_entry_t *e = tls_find(t, area_key);
    if (!e) {
        if (t->nentries >= MB_TLS_MAX_ENTRIES) return NULL;
        void *p = NULL;
        if (g_area_alloc && g_area_alloc(g_tlv_area_size, &p) == 0 && p) {
            memcpy(p, g_tlv_template, g_tlv_area_size);
        } else {
            /* Main image thread: the image TLV area itself is guest-valid
             * and already holds the template values. */
            p = (void *)(uintptr_t)g_tlv_area_lo;
        }
        e = &t->entries[t->nentries++];
        e->key = area_key;
        e->ptr = p;
        e->size = g_tlv_area_size;
        e->owned = 0;
    }
    if (off >= e->size) return NULL;
    return (void *)((uint8_t *)e->ptr + (size_t)off);
}

uint64_t mb_darwin_tlv_bootstrap(uint64_t descriptor) {
    return (uint64_t)(uintptr_t)mb_tlv_bootstrap((const void *)(uintptr_t)descriptor);
}

void mb_tls_set_guest_call(void (*call)(void *ctx, uint64_t pc, void *arg),
                           void *ctx) {
    pthread_mutex_lock(&g_tls_lock);
    g_guest_call = call;
    g_guest_call_ctx = ctx;
    pthread_mutex_unlock(&g_tls_lock);
}

void mb_tls_set_area_alloc(int (*alloc)(size_t size, void **out)) {
    pthread_mutex_lock(&g_tls_lock);
    g_area_alloc = alloc;
    pthread_mutex_unlock(&g_tls_lock);
}

/* ------------------------------------------------------------ pthread keys */

static int key_is_used(uint32_t key) {
    if (key >= MB_TLS_MAX_KEYS) return 0;
    return g_keys[key].used;
}

static const void *key_tag(uint32_t key) {
    return (const void *)(uintptr_t)(MB_TLS_KEY_TAG + (uint64_t)key);
}

int mb_tls_key_create(uint32_t *key_out, void (*guest_destructor)(void *)) {
    if (!key_out) return EINVAL;
    pthread_mutex_lock(&g_tls_lock);
    int found = -1;
    for (int i = 0; i < MB_TLS_MAX_KEYS; i++) {
        if (!g_keys[i].used) { found = i; break; }
    }
    if (found < 0) {
        pthread_mutex_unlock(&g_tls_lock);
        return EAGAIN;
    }
    g_keys[found].used = 1;
    g_keys[found].dtor = (uint64_t)(uintptr_t)guest_destructor;
    pthread_mutex_unlock(&g_tls_lock);
    *key_out = (uint32_t)found;
    return 0;
}

int mb_tls_key_delete(uint32_t key) {
    if (key >= MB_TLS_MAX_KEYS) return EINVAL;
    pthread_mutex_lock(&g_tls_lock);
    if (!g_keys[key].used) {
        pthread_mutex_unlock(&g_tls_lock);
        return EINVAL;
    }
    g_keys[key].used = 0;
    g_keys[key].dtor = 0;
    pthread_mutex_unlock(&g_tls_lock);
    return 0;
}

int mb_tls_getspecific(uint32_t key, void **value_out) {
    if (!value_out) return EINVAL;
    pthread_mutex_lock(&g_tls_lock);
    int used = key_is_used(key);
    pthread_mutex_unlock(&g_tls_lock);
    if (!used) return EINVAL;
    tls_thread_t *t = tls_current(0);
    void *v = NULL;
    if (t) {
        tls_entry_t *e = tls_find(t, key_tag(key));
        if (e) v = e->ptr;
    }
    *value_out = v;
    return 0;
}

int mb_tls_setspecific(uint32_t key, void *value) {
    pthread_mutex_lock(&g_tls_lock);
    int used = key_is_used(key);
    pthread_mutex_unlock(&g_tls_lock);
    if (!used) return EINVAL;
    tls_thread_t *t = tls_current(1);
    if (!t) return ENOMEM;
    const void *tag = key_tag(key);
    tls_entry_t *e = tls_find(t, tag);
    if (!e) {
        if (t->nentries >= MB_TLS_MAX_ENTRIES) return ENOMEM;
        e = &t->entries[t->nentries++];
        e->key = tag;
        e->size = 0;
    }
    e->ptr = value;
    return 0;
}

void mb_tls_teardown(void) {
    if (!g_thread_key_ready) return;
    tls_thread_t *t = (tls_thread_t *)pthread_getspecific(g_thread_key);
    if (!t) return;

    for (int iter = 0; iter < MB_TLS_REAL_DESTRUCTOR_ITERS; iter++) {
        uint64_t dtors[MB_TLS_MAX_KEYS];
        int pending = 0;
        void (*call)(void *ctx, uint64_t pc, void *arg);
        void *cctx;

        pthread_mutex_lock(&g_tls_lock);
        call = g_guest_call;
        cctx = g_guest_call_ctx;
        for (int k = 0; k < MB_TLS_MAX_KEYS; k++) {
            dtors[k] = (g_keys[k].used) ? g_keys[k].dtor : 0;
            if (dtors[k]) pending = 1;
        }
        pthread_mutex_unlock(&g_tls_lock);
        if (!pending || !call) break;

        int ran = 0;
        for (int k = 0; k < MB_TLS_MAX_KEYS; k++) {
            if (!dtors[k]) continue;
            tls_entry_t *e = tls_find(t, key_tag((uint32_t)k));
            if (!e || !e->ptr) continue;
            void *val = e->ptr;
            e->ptr = NULL;
            call(cctx, dtors[k], val);
            ran = 1;
        }
        if (!ran) break;
    }

    for (size_t i = 0; i < t->nentries; i++)
        if (t->entries[i].owned) free(t->entries[i].ptr);
    free(t);
    pthread_setspecific(g_thread_key, NULL);
}

/* ------------------------------------------------------------ thread self */

uint64_t mb_tls_get_self(void) {
    tls_thread_t *t = tls_current(1);
    return t ? t->self : 0;
}

void mb_tls_set_self(uint64_t value) {
    tls_thread_t *t = tls_current(1);
    if (t) t->self = value;
}
