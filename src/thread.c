/*
 * thread.c — threading substrate for MacBridge (agent A).
 *
 * DA1 option (c) hybrid: the host API (mb_pthread_*) wraps Linux pthreads;
 * Darwin arm64 pthread objects are opaque unions matching Darwin's sizes and
 * hold the host handle keyed by the object's address; zero/static-initialised
 * objects are lazily initialised.  Darwin pthread_* guest symbols are routed
 * here by thin ABI bridges registered in src/shims.c.
 *
 * Guest threads are real host pthreads.  Each guest thread runs its ARM64
 * start routine through mb_a64_run() using a private mb_link_ctx_t /
 * mb_image_t copy with two synthetic mapped segments appended to the main
 * image segments:
 *   __MB_STACK  (RW)  control page + thread stack + exit stack
 *   __MB_STUB   (RX)  guest trampoline that captures the full 64-bit result
 *
 * Engine constraint (no edits to shared arm64.c/macho.c): mb_a64_run() always
 * calls mb_build_stack(), which replaces the process-wide stack-bounds window
 * used by mem_ok().  The synthetic segments keep each guest thread's stack
 * valid regardless of that window.
 * Spawned guest threads run the same engine mode as the main thread: with
 * MB_JIT=1 workers execute JIT blocks too.  The JIT cache and code buffer
 * in arm64.c are shared and serialised by one global lock (DA-E1 option a);
 * cached blocks execute outside the lock, so workers run generated code
 * concurrently.  The macho.c stack-bounds window write stays a documented
 * gap, semantically bypassed by each worker's synthetic stack segment.
 *
 * Scope: local threads only; no TLS destructors for the main thread (loader
 * does not call teardown on process exit); pthread attributes are accepted as
 * NULL (default attributes); cancellation and signals are deferred.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/time.h>

#include "mb_thread.h"
#include "mb_tls.h"
#include "mb_mach_ipc.h"
#include "arm64.h"
#include "macho.h"
#include "dyld.h"

#define MB_THREAD_MAGIC 0x4d425448u
#define MB_THREAD_DEAD  0x4d425444u
#define MB_MUTEX_MAGIC  0x4d424d58u
#define MB_COND_MAGIC   0x4d424344u
#define MB_RWLOCK_MAGIC 0x4d425257u

#define MB_GUEST_CTRL       4096u
#define MB_GUEST_TLV_CAP    (64u * 1024u)
#define MB_GUEST_STACK      (128u * 1024u)
#define MB_GUEST_EXIT_STACK (32u * 1024u)
#define MB_STUB_PAGE        4096u
#define MB_MAX_HOST_SEGS    64

typedef struct mb_thread_impl mb_thread_impl;

struct mb_thread_impl {
    uint32_t magic;
    pthread_t host;
    mb_thread_start_t start;
    void *arg;
    void *retval;
    int done;
    int detached;
    int joined;
    int finished;
    int guest;
    int is_main_guest;
    int registered;

    /* Guest execution state (guest threads only). */
    mb_link_ctx_t ctx;
    mb_image_t img;
    mb_seg_map_t *segs;
    size_t nsegs;
    uint8_t *stack;
    size_t stack_size;
    uint8_t *stub;
    size_t guest_tlv_used;
    uint64_t guest_result_slot;
    uint64_t guest_stack_top;
    uint64_t guest_exit_sp;
    uint64_t guest_start_pc;
    uint64_t guest_ret;

    mb_thread_impl *next;
};

static pthread_mutex_t g_threads_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_threads_cond = PTHREAD_COND_INITIALIZER;
static mb_thread_impl *g_threads;

static pthread_key_t g_self_key;
static pthread_once_t g_self_once = PTHREAD_ONCE_INIT;

static pthread_mutex_t g_obj_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_once_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_once_cond = PTHREAD_COND_INITIALIZER;

static void *thread_entry(void *p);
static void thread_finish(mb_thread_impl *t, void *retval);
static void *guest_thread_entry(void *p);
static void guest_call(void *ctx, uint64_t pc, void *arg);
static void install_tls_hook(void);

/* ---------------------------------------------------------------- registry */

static void self_key_init(void) {
    pthread_key_create(&g_self_key, NULL);
}

static mb_thread_impl *current_thread(void) {
    pthread_once(&g_self_once, self_key_init);
    return (mb_thread_impl *)pthread_getspecific(g_self_key);
}

static void set_current_thread(mb_thread_impl *t) {
    pthread_once(&g_self_once, self_key_init);
    pthread_setspecific(g_self_key, t);
}

static void registry_add(mb_thread_impl *t) {
    pthread_mutex_lock(&g_threads_lock);
    t->next = g_threads;
    g_threads = t;
    t->registered = 1;
    pthread_mutex_unlock(&g_threads_lock);
}

static void registry_remove(mb_thread_impl *t) {
    pthread_mutex_lock(&g_threads_lock);
    mb_thread_impl **pp = &g_threads;
    while (*pp) {
        if (*pp == t) { *pp = t->next; break; }
        pp = &(*pp)->next;
    }
    t->registered = 0;
    t->next = NULL;
    pthread_mutex_unlock(&g_threads_lock);
}

static int registry_contains(mb_thread_impl *t) {
    int found = 0;
    pthread_mutex_lock(&g_threads_lock);
    for (mb_thread_impl *p = g_threads; p; p = p->next) {
        if (p == t) { found = 1; break; }
    }
    pthread_mutex_unlock(&g_threads_lock);
    return found;
}

static mb_thread_impl *ensure_current_thread(int guest) {
    pthread_once(&g_self_once, self_key_init);
    mb_tls_set_guest_call(guest_call, NULL);
    install_tls_hook();
    mb_thread_impl *t = current_thread();
    if (t && t->magic == MB_THREAD_MAGIC) return t;
    t = (mb_thread_impl *)calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->magic = MB_THREAD_MAGIC;
    t->guest = guest;
    t->is_main_guest = 1;
    t->host = pthread_self();
    registry_add(t);
    set_current_thread(t);
    return t;
}

/* ------------------------------------------------------- main image scan */

static pthread_mutex_t g_image_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_image_scanned, g_image_ok;
static mb_seg_map_t g_base_segs[MB_MAX_HOST_SEGS];
static size_t g_base_nsegs;

static void set_segname(char dst[17], const char *src) {
    size_t n = strlen(src);
    if (n > 16) n = 16;
    memset(dst, 0, 17);
    memcpy(dst, src, n);
}

/* Discover the mapped main ARM64 Mach-O image from /proc/self/maps and copy
 * its LC_SEGMENT_64 entries into g_base_segs[]. */
static void scan_main_image_locked(void) {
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
    if (ncmds > 4096) return;
    const uint8_t *p = h + 32;
    const uint8_t *end = (const uint8_t *)(uintptr_t)map_end;
    if ((uint64_t)(end - p) < sizeofcmds) end = p + sizeofcmds;

    size_t n = 0;
    for (uint32_t i = 0; i < ncmds; i++) {
        if (p + 8 > end) break;
        uint32_t cmd = *(const uint32_t *)p;
        uint32_t cmdsize = *(const uint32_t *)(p + 4);
        if (cmdsize < 8 || p + cmdsize > end) break;
        if (cmd == 0x19U && cmdsize >= 72 && n < MB_MAX_HOST_SEGS) {
            const char *segname = (const char *)(p + 8);
            if (strncmp(segname, "__PAGEZERO", 16) != 0) {
                mb_seg_map_t *s = &g_base_segs[n++];
                memset(s, 0, sizeof(*s));
                set_segname(s->segname, segname);
                s->vmaddr = *(const uint64_t *)(p + 24);
                s->vmsize = *(const uint64_t *)(p + 32);
                s->fileoff = *(const uint64_t *)(p + 40);
                s->filesize = *(const uint64_t *)(p + 48);
                s->maxprot = *(const uint32_t *)(p + 56);
                s->initprot = *(const uint32_t *)(p + 60);
                s->mapped = 1;
            }
        }
        p += cmdsize;
    }
    g_base_nsegs = n;
    g_image_ok = (n > 0);
}

static int ensure_base_image(void) {
    pthread_mutex_lock(&g_image_lock);
    if (!g_image_scanned) {
        g_image_scanned = 1;
        scan_main_image_locked();
    }
    int ok = g_image_ok;
    pthread_mutex_unlock(&g_image_lock);
    return ok;
}

/* ---------------------------------------------------- guest thread resources */

/* Per-thread TLV area allocator for guest worker threads: the copy of the
 * image TLV area lives in the __MB_STACK synthetic segment (guest-valid for
 * the interpreter's mem_ok).  The main image thread uses the image TLV area
 * itself, so this returns -1 for it. */
static int tls_area_alloc(size_t size, void **out) {
    mb_thread_impl *t = current_thread();
    if (!t || t->magic != MB_THREAD_MAGIC) return -1;
    if (!t->guest || t->is_main_guest || !t->ctx.img || !t->stack) return -1;
    size_t aligned = (size + 15u) & ~(size_t)15u;
    if (aligned == 0) aligned = 16;
    if (t->guest_tlv_used > MB_GUEST_TLV_CAP ||
        aligned > MB_GUEST_TLV_CAP - t->guest_tlv_used)
        return -1;
    *out = t->stack + MB_GUEST_CTRL + t->guest_tlv_used;
    t->guest_tlv_used += aligned;
    return 0;
}

static pthread_once_t g_tls_hook_once = PTHREAD_ONCE_INIT;
static void install_tls_hook_once(void) {
    mb_tls_set_area_alloc(tls_area_alloc);
}
static void install_tls_hook(void) {
    pthread_once(&g_tls_hook_once, install_tls_hook_once);
}

/* Guest trampoline (10 AArch64 instructions, see DESIGN.md):
 *   stp x29, x30, [sp, #-16]!
 *   sub sp, sp, #16
 *   str x17, [sp]               ; save result-slot pointer
 *   mov x29, sp
 *   blr x16                     ; call start routine (x0 = arg)
 *   ldr x17, [sp]               ; restore result-slot pointer
 *   add sp, sp, #16
 *   ldp x29, x30, [sp], #16
 *   str x0, [x17]               ; publish full 64-bit return value
 *   ret                         ; LR is the engine sentinel
 */
static const uint32_t g_guest_stub_code[10] = {
    0xA9BF7BFDu, 0xD10043FFu, 0xF90003F1u, 0x910003FDu, 0xD63F0200u,
    0xF94003F1u, 0x910043FFu, 0xA8C17BFDu, 0xF9000220u, 0xD65F03C0u,
};

static void guest_resources_free(mb_thread_impl *t) {
    if (!t) return;
    if (t->stack) munmap(t->stack, t->stack_size);
    if (t->stub) munmap(t->stub, MB_STUB_PAGE);
    free(t->segs);
    t->stack = NULL;
    t->stub = NULL;
    t->stack_size = 0;
    t->segs = NULL;
    t->nsegs = 0;
    t->img.segs = NULL;
    t->img.nsegs = 0;
    t->ctx.img = NULL;
}

static int guest_resources_init(mb_thread_impl *t) {
    if (!ensure_base_image()) return -1;
    size_t nsegs = g_base_nsegs + 2;
    mb_seg_map_t *segs = (mb_seg_map_t *)calloc(nsegs, sizeof(*segs));
    if (!segs) return -1;
    memcpy(segs, g_base_segs, g_base_nsegs * sizeof(*segs));

    size_t stack_size = MB_GUEST_CTRL + MB_GUEST_TLV_CAP
                      + MB_GUEST_EXIT_STACK + MB_GUEST_STACK;
    void *stack = mmap(NULL, stack_size, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stack == MAP_FAILED) { free(segs); return -1; }
    void *stub = mmap(NULL, MB_STUB_PAGE, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stub == MAP_FAILED) {
        munmap(stack, stack_size);
        free(segs);
        return -1;
    }
    memcpy(stub, g_guest_stub_code, sizeof(g_guest_stub_code));
    if (mprotect(stub, MB_STUB_PAGE, PROT_READ | PROT_EXEC) != 0) {
        munmap(stub, MB_STUB_PAGE);
        munmap(stack, stack_size);
        free(segs);
        return -1;
    }

    mb_seg_map_t *ss = &segs[g_base_nsegs];
    memset(ss, 0, sizeof(*ss));
    set_segname(ss->segname, "__MB_STACK");
    ss->vmaddr = (uint64_t)(uintptr_t)stack;
    ss->vmsize = (uint64_t)stack_size;
    ss->maxprot = 3;
    ss->initprot = 3;
    ss->mapped = 1;

    mb_seg_map_t *sb = &segs[g_base_nsegs + 1];
    memset(sb, 0, sizeof(*sb));
    set_segname(sb->segname, "__MB_STUB");
    sb->vmaddr = (uint64_t)(uintptr_t)stub;
    sb->vmsize = MB_STUB_PAGE;
    sb->maxprot = 7;
    sb->initprot = 5;
    sb->mapped = 1;

    memset(&t->ctx, 0, sizeof(t->ctx));
    memset(&t->img, 0, sizeof(t->img));
    t->segs = segs;
    t->nsegs = nsegs;
    t->stack = (uint8_t *)stack;
    t->stack_size = stack_size;
    t->stub = (uint8_t *)stub;
    t->img.segs = segs;
    t->img.nsegs = nsegs;
    t->img.entry_kind = MB_ENTRY_UNIXTHREAD;
    t->img.entry = (uint64_t)(uintptr_t)stub;
    t->ctx.img = &t->img;

    t->guest_result_slot = (uint64_t)(uintptr_t)stack + 0x100u;
    t->guest_stack_top = (uint64_t)(uintptr_t)stack + (uint64_t)stack_size;
    t->guest_exit_sp = (uint64_t)(uintptr_t)stack
                     + (uint64_t)MB_GUEST_CTRL + (uint64_t)MB_GUEST_TLV_CAP
                     + (uint64_t)MB_GUEST_EXIT_STACK;
    return 0;
}

/* Run a guest ARM64 function on the calling thread's guest CPU context.
 * Used for pthread key destructors and once initialisers. */
static void guest_call(void *call_ctx, uint64_t pc, void *arg) {
    (void)call_ctx;
    mb_thread_impl *t = current_thread();
    if (!t || t->magic != MB_THREAD_MAGIC) t = ensure_current_thread(1);
    if (!t) return;
    if (!t->ctx.img) {
        if (guest_resources_init(t) != 0) return;
    }
    mb_thread_state_t th;
    memset(&th, 0, sizeof(th));
    th.x[0] = (uint64_t)(uintptr_t)arg;
    th.x[30] = MB_SHIM_RETURN_PC;
    th.sp = t->guest_exit_sp;
    th.pc = pc;
    t->img.entry_kind = MB_ENTRY_UNIXTHREAD;
    t->img.entry = pc;
    t->img.thread = th;

    int exit_code = 0;
    char err[256] = {0};
    int rc = mb_a64_run(&t->ctx, 0, NULL, environ, 0, &exit_code, err, sizeof(err));
    if (rc != MB_OK)
        fprintf(stderr, "mb-loader: guest callback 0x%llx failed: %s\n",
                (unsigned long long)pc, err);
}

static void *guest_thread_entry(void *p) {
    mb_thread_impl *t = (mb_thread_impl *)p;
    install_tls_hook();
    (void)mb_tls_thread_begin();
    int exit_code = 0;
    char err[256] = {0};
    int rc = mb_a64_run(&t->ctx, 0, NULL, environ, 0, &exit_code, err, sizeof(err));
    if (rc != MB_OK) {
        fprintf(stderr, "mb-loader: guest thread 0x%llx failed: %s\n",
                (unsigned long long)t->guest_start_pc, err);
        t->guest_ret = 0xdeadbeef00000000ULL;
    } else {
        t->guest_ret = *(volatile uint64_t *)(uintptr_t)t->guest_result_slot;
    }
    return (void *)(uintptr_t)t->guest_ret;
}

/* Guest worker threads run the same engine mode as the main thread; the
 * shared JIT state in arm64.c is thread-safe (global JIT lock), so workers
 * are not forced to the interpreter. */
static int guest_thread_create(uint64_t *thread_out, uint64_t start, uint64_t arg) {
    if (!start) return EINVAL;
    mb_thread_impl *t = (mb_thread_impl *)calloc(1, sizeof(*t));
    if (!t) return ENOMEM;
    t->magic = MB_THREAD_MAGIC;
    t->guest = 1;
    t->guest_start_pc = start;
    t->start = guest_thread_entry;
    t->arg = t;
    if (guest_resources_init(t) != 0) {
        free(t);
        return ENOMEM;
    }
    t->img.thread.x[0] = arg;
    t->img.thread.x[16] = start;
    t->img.thread.x[17] = t->guest_result_slot;
    t->img.thread.x[30] = MB_SHIM_RETURN_PC;
    t->img.thread.sp = t->guest_stack_top;
    t->img.thread.pc = (uint64_t)(uintptr_t)t->stub;
    t->img.thread.cpsr = 0;
    t->img.entry = t->img.thread.pc;
    *((volatile uint64_t *)(uintptr_t)t->guest_result_slot) = 0;

    registry_add(t);
    if (pthread_create(&t->host, NULL, thread_entry, t) != 0) {
        registry_remove(t);
        guest_resources_free(t);
        t->magic = MB_THREAD_DEAD;
        free(t);
        return EAGAIN;
    }
    if (thread_out) *thread_out = (uint64_t)(uintptr_t)t;
    return 0;
}

/* ------------------------------------------------------------ thread lifecycle */

static void *thread_entry(void *p) {
    mb_thread_impl *t = (mb_thread_impl *)p;
    set_current_thread(t);
    install_tls_hook();
    (void)mb_tls_thread_begin();
    mb_tls_set_guest_call(guest_call, NULL);
    void *ret = t->start ? t->start(t->arg) : NULL;
    thread_finish(t, ret);
    return ret;
}

static void thread_finish(mb_thread_impl *t, void *retval) {
    if (!t) return;
    pthread_mutex_lock(&g_threads_lock);
    if (t->finished) { pthread_mutex_unlock(&g_threads_lock); return; }
    t->finished = 1;
    pthread_mutex_unlock(&g_threads_lock);

    t->retval = retval;
    mb_tls_teardown();
    if (t->guest) guest_resources_free(t);

    int free_detached = 0;
    pthread_mutex_lock(&g_threads_lock);
    t->done = 1;
    pthread_cond_broadcast(&g_threads_cond);
    if (t->detached && !t->joined) {
        mb_thread_impl **pp = &g_threads;
        while (*pp) {
            if (*pp == t) { *pp = t->next; break; }
            pp = &(*pp)->next;
        }
        t->registered = 0;
        t->next = NULL;
        free_detached = 1;
    }
    pthread_mutex_unlock(&g_threads_lock);
    if (free_detached) {
        t->magic = MB_THREAD_DEAD;
        free(t);
    }
}

/* ---------------------------------------------------------------- threads */

int mb_pthread_create(mb_pthread_t *thread, const void *attr,
                      mb_thread_start_t start, void *arg) {
    (void)attr;
    if (!thread || !start) return EINVAL;
    mb_thread_impl *t = (mb_thread_impl *)calloc(1, sizeof(*t));
    if (!t) return ENOMEM;
    t->magic = MB_THREAD_MAGIC;
    t->start = start;
    t->arg = arg;
    registry_add(t);
    if (pthread_create(&t->host, NULL, thread_entry, t) != 0) {
        registry_remove(t);
        t->magic = MB_THREAD_DEAD;
        free(t);
        return EAGAIN;
    }
    *thread = t;
    return 0;
}

int mb_pthread_join(mb_pthread_t thread, void **retval) {
    if (!thread) return ESRCH;
    if (thread->magic != MB_THREAD_MAGIC || !registry_contains(thread))
        return ESRCH;
    if (thread == current_thread()) return EDEADLK;
    pthread_mutex_lock(&g_threads_lock);
    if (thread->detached || thread->joined) {
        pthread_mutex_unlock(&g_threads_lock);
        return EINVAL;
    }
    while (!thread->done) pthread_cond_wait(&g_threads_cond, &g_threads_lock);
    thread->joined = 1;
    if (retval) *retval = thread->retval;
    mb_thread_impl **pp = &g_threads;
    while (*pp) {
        if (*pp == thread) { *pp = thread->next; break; }
        pp = &(*pp)->next;
    }
    thread->registered = 0;
    thread->next = NULL;
    pthread_mutex_unlock(&g_threads_lock);
    thread->magic = MB_THREAD_DEAD;
    free(thread);
    return 0;
}

void mb_pthread_exit(void *retval) {
    mb_thread_impl *t = current_thread();
    if (t && t->magic == MB_THREAD_MAGIC) thread_finish(t, retval);
    pthread_exit(NULL);
    for (;;) { }
}

int mb_pthread_detach(mb_pthread_t thread) {
    if (!thread) return ESRCH;
    if (thread->magic != MB_THREAD_MAGIC || !registry_contains(thread))
        return ESRCH;
    int free_now = 0;
    pthread_mutex_lock(&g_threads_lock);
    if (thread->detached || thread->joined) {
        pthread_mutex_unlock(&g_threads_lock);
        return EINVAL;
    }
    thread->detached = 1;
    if (thread->done) {
        mb_thread_impl **pp = &g_threads;
        while (*pp) {
            if (*pp == thread) { *pp = thread->next; break; }
            pp = &(*pp)->next;
        }
        thread->registered = 0;
        thread->next = NULL;
        free_now = 1;
    }
    pthread_mutex_unlock(&g_threads_lock);
    if (free_now) {
        thread->magic = MB_THREAD_DEAD;
        free(thread);
    }
    return 0;
}

mb_pthread_t mb_pthread_self(void) {
    mb_thread_impl *t = ensure_current_thread(0);
    return t;
}

int mb_pthread_equal(mb_pthread_t a, mb_pthread_t b) {
    return a == b ? 1 : 0;
}

/* ---------------------------------------------------------------- mutexes */

typedef struct {
    uint32_t magic;
    pthread_mutex_t lock;
} mb_mutex_impl;

typedef struct {
    uint32_t magic;
    pthread_cond_t cond;
} mb_cond_impl;

typedef struct {
    uint32_t magic;
    pthread_rwlock_t lock;
} mb_rwlock_impl;

static mb_mutex_impl *mutex_impl(mb_pthread_mutex_t *m, int create) {
    if (!m) return NULL;
    pthread_mutex_lock(&g_obj_lock);
    mb_mutex_impl *p = NULL;
    if (m->opaque[0] == MB_MUTEX_MAGIC && m->opaque[1]) {
        p = (mb_mutex_impl *)(uintptr_t)m->opaque[1];
    } else if (create) {
        p = (mb_mutex_impl *)calloc(1, sizeof(*p));
        if (p) {
            p->magic = MB_MUTEX_MAGIC;
            pthread_mutex_init(&p->lock, NULL);
            m->opaque[0] = MB_MUTEX_MAGIC;
            m->opaque[1] = (uint64_t)(uintptr_t)p;
        }
    }
    pthread_mutex_unlock(&g_obj_lock);
    return p;
}

int mb_pthread_mutex_init(mb_pthread_mutex_t *m, const void *attr) {
    (void)attr;
    if (!m) return EINVAL;
    pthread_mutex_lock(&g_obj_lock);
    if (m->opaque[0] == MB_MUTEX_MAGIC && m->opaque[1]) {
        mb_mutex_impl *old = (mb_mutex_impl *)(uintptr_t)m->opaque[1];
        pthread_mutex_destroy(&old->lock);
        free(old);
    }
    mb_mutex_impl *p = (mb_mutex_impl *)calloc(1, sizeof(*p));
    if (!p) { pthread_mutex_unlock(&g_obj_lock); return ENOMEM; }
    p->magic = MB_MUTEX_MAGIC;
    int e = pthread_mutex_init(&p->lock, NULL);
    if (e != 0) { free(p); pthread_mutex_unlock(&g_obj_lock); return e; }
    m->opaque[0] = MB_MUTEX_MAGIC;
    m->opaque[1] = (uint64_t)(uintptr_t)p;
    pthread_mutex_unlock(&g_obj_lock);
    return 0;
}

int mb_pthread_mutex_destroy(mb_pthread_mutex_t *m) {
    if (!m) return EINVAL;
    pthread_mutex_lock(&g_obj_lock);
    if (m->opaque[0] != MB_MUTEX_MAGIC || !m->opaque[1]) {
        pthread_mutex_unlock(&g_obj_lock);
        return EINVAL;
    }
    mb_mutex_impl *p = (mb_mutex_impl *)(uintptr_t)m->opaque[1];
    int e = pthread_mutex_destroy(&p->lock);
    if (e == 0) {
        m->opaque[0] = 0;
        m->opaque[1] = 0;
        free(p);
    }
    pthread_mutex_unlock(&g_obj_lock);
    return e;
}

int mb_pthread_mutex_lock(mb_pthread_mutex_t *m) {
    mb_mutex_impl *p = mutex_impl(m, 1);
    if (!p) return EINVAL;
    return pthread_mutex_lock(&p->lock);
}

int mb_pthread_mutex_trylock(mb_pthread_mutex_t *m) {
    mb_mutex_impl *p = mutex_impl(m, 1);
    if (!p) return EINVAL;
    return pthread_mutex_trylock(&p->lock);
}

int mb_pthread_mutex_unlock(mb_pthread_mutex_t *m) {
    mb_mutex_impl *p = mutex_impl(m, 0);
    if (!p) return EPERM;
    return pthread_mutex_unlock(&p->lock);
}

/* ----------------------------------------------------- condition variables */

static mb_cond_impl *cond_impl(mb_pthread_cond_t *c, int create) {
    if (!c) return NULL;
    pthread_mutex_lock(&g_obj_lock);
    mb_cond_impl *p = NULL;
    if (c->opaque[0] == MB_COND_MAGIC && c->opaque[1]) {
        p = (mb_cond_impl *)(uintptr_t)c->opaque[1];
    } else if (create) {
        p = (mb_cond_impl *)calloc(1, sizeof(*p));
        if (p) {
            p->magic = MB_COND_MAGIC;
            pthread_cond_init(&p->cond, NULL);
            c->opaque[0] = MB_COND_MAGIC;
            c->opaque[1] = (uint64_t)(uintptr_t)p;
        }
    }
    pthread_mutex_unlock(&g_obj_lock);
    return p;
}

int mb_pthread_cond_init(mb_pthread_cond_t *c, const void *attr) {
    (void)attr;
    if (!c) return EINVAL;
    pthread_mutex_lock(&g_obj_lock);
    if (c->opaque[0] == MB_COND_MAGIC && c->opaque[1]) {
        mb_cond_impl *old = (mb_cond_impl *)(uintptr_t)c->opaque[1];
        pthread_cond_destroy(&old->cond);
        free(old);
    }
    mb_cond_impl *p = (mb_cond_impl *)calloc(1, sizeof(*p));
    if (!p) { pthread_mutex_unlock(&g_obj_lock); return ENOMEM; }
    p->magic = MB_COND_MAGIC;
    int e = pthread_cond_init(&p->cond, NULL);
    if (e != 0) { free(p); pthread_mutex_unlock(&g_obj_lock); return e; }
    c->opaque[0] = MB_COND_MAGIC;
    c->opaque[1] = (uint64_t)(uintptr_t)p;
    pthread_mutex_unlock(&g_obj_lock);
    return 0;
}

int mb_pthread_cond_destroy(mb_pthread_cond_t *c) {
    if (!c) return EINVAL;
    pthread_mutex_lock(&g_obj_lock);
    if (c->opaque[0] != MB_COND_MAGIC || !c->opaque[1]) {
        pthread_mutex_unlock(&g_obj_lock);
        return EINVAL;
    }
    mb_cond_impl *p = (mb_cond_impl *)(uintptr_t)c->opaque[1];
    int e = pthread_cond_destroy(&p->cond);
    if (e == 0) {
        c->opaque[0] = 0;
        c->opaque[1] = 0;
        free(p);
    }
    pthread_mutex_unlock(&g_obj_lock);
    return e;
}

int mb_pthread_cond_wait(mb_pthread_cond_t *c, mb_pthread_mutex_t *m) {
    mb_cond_impl *cp = cond_impl(c, 1);
    mb_mutex_impl *mp = mutex_impl(m, 1);
    if (!cp || !mp) return EINVAL;
    return pthread_cond_wait(&cp->cond, &mp->lock);
}

int mb_pthread_cond_timedwait(mb_pthread_cond_t *c, mb_pthread_mutex_t *m,
                              const struct timespec *abstime) {
    mb_cond_impl *cp = cond_impl(c, 1);
    mb_mutex_impl *mp = mutex_impl(m, 1);
    if (!cp || !mp || !abstime) return EINVAL;
    return pthread_cond_timedwait(&cp->cond, &mp->lock, abstime);
}

int mb_pthread_cond_signal(mb_pthread_cond_t *c) {
    mb_cond_impl *cp = cond_impl(c, 1);
    if (!cp) return EINVAL;
    return pthread_cond_signal(&cp->cond);
}

int mb_pthread_cond_broadcast(mb_pthread_cond_t *c) {
    mb_cond_impl *cp = cond_impl(c, 1);
    if (!cp) return EINVAL;
    return pthread_cond_broadcast(&cp->cond);
}

/* --------------------------------------------------------------- rwlocks */

static mb_rwlock_impl *rwlock_impl(mb_pthread_rwlock_t *rw, int create) {
    if (!rw) return NULL;
    pthread_mutex_lock(&g_obj_lock);
    mb_rwlock_impl *p = NULL;
    if (rw->opaque[0] == MB_RWLOCK_MAGIC && rw->opaque[1]) {
        p = (mb_rwlock_impl *)(uintptr_t)rw->opaque[1];
    } else if (create) {
        p = (mb_rwlock_impl *)calloc(1, sizeof(*p));
        if (p) {
            p->magic = MB_RWLOCK_MAGIC;
            pthread_rwlock_init(&p->lock, NULL);
            rw->opaque[0] = MB_RWLOCK_MAGIC;
            rw->opaque[1] = (uint64_t)(uintptr_t)p;
        }
    }
    pthread_mutex_unlock(&g_obj_lock);
    return p;
}

int mb_pthread_rwlock_init(mb_pthread_rwlock_t *rw, const void *attr) {
    (void)attr;
    if (!rw) return EINVAL;
    pthread_mutex_lock(&g_obj_lock);
    if (rw->opaque[0] == MB_RWLOCK_MAGIC && rw->opaque[1]) {
        mb_rwlock_impl *old = (mb_rwlock_impl *)(uintptr_t)rw->opaque[1];
        pthread_rwlock_destroy(&old->lock);
        free(old);
    }
    mb_rwlock_impl *p = (mb_rwlock_impl *)calloc(1, sizeof(*p));
    if (!p) { pthread_mutex_unlock(&g_obj_lock); return ENOMEM; }
    p->magic = MB_RWLOCK_MAGIC;
    int e = pthread_rwlock_init(&p->lock, NULL);
    if (e != 0) { free(p); pthread_mutex_unlock(&g_obj_lock); return e; }
    rw->opaque[0] = MB_RWLOCK_MAGIC;
    rw->opaque[1] = (uint64_t)(uintptr_t)p;
    pthread_mutex_unlock(&g_obj_lock);
    return 0;
}

int mb_pthread_rwlock_destroy(mb_pthread_rwlock_t *rw) {
    if (!rw) return EINVAL;
    pthread_mutex_lock(&g_obj_lock);
    if (rw->opaque[0] != MB_RWLOCK_MAGIC || !rw->opaque[1]) {
        pthread_mutex_unlock(&g_obj_lock);
        return EINVAL;
    }
    mb_rwlock_impl *p = (mb_rwlock_impl *)(uintptr_t)rw->opaque[1];
    int e = pthread_rwlock_destroy(&p->lock);
    if (e == 0) {
        rw->opaque[0] = 0;
        rw->opaque[1] = 0;
        free(p);
    }
    pthread_mutex_unlock(&g_obj_lock);
    return e;
}

int mb_pthread_rwlock_rdlock(mb_pthread_rwlock_t *rw) {
    mb_rwlock_impl *p = rwlock_impl(rw, 1);
    if (!p) return EINVAL;
    return pthread_rwlock_rdlock(&p->lock);
}

int mb_pthread_rwlock_tryrdlock(mb_pthread_rwlock_t *rw) {
    mb_rwlock_impl *p = rwlock_impl(rw, 1);
    if (!p) return EINVAL;
    return pthread_rwlock_tryrdlock(&p->lock);
}

int mb_pthread_rwlock_wrlock(mb_pthread_rwlock_t *rw) {
    mb_rwlock_impl *p = rwlock_impl(rw, 1);
    if (!p) return EINVAL;
    return pthread_rwlock_wrlock(&p->lock);
}

int mb_pthread_rwlock_trywrlock(mb_pthread_rwlock_t *rw) {
    mb_rwlock_impl *p = rwlock_impl(rw, 1);
    if (!p) return EINVAL;
    return pthread_rwlock_trywrlock(&p->lock);
}

int mb_pthread_rwlock_unlock(mb_pthread_rwlock_t *rw) {
    mb_rwlock_impl *p = rwlock_impl(rw, 0);
    if (!p) return EPERM;
    return pthread_rwlock_unlock(&p->lock);
}

/* ------------------------------------------------------------------- once */

int mb_pthread_once(mb_pthread_once_t *once, void (*init_routine)(void)) {
    if (!once || !init_routine) return EINVAL;
    pthread_mutex_lock(&g_once_lock);
    if (once->opaque[0] == 2) {
        pthread_mutex_unlock(&g_once_lock);
        return 0;
    }
    if (once->opaque[0] == 1) {
        while (once->opaque[0] == 1)
            pthread_cond_wait(&g_once_cond, &g_once_lock);
        pthread_mutex_unlock(&g_once_lock);
        return 0;
    }
    once->opaque[0] = 1;
    pthread_mutex_unlock(&g_once_lock);
    init_routine();
    pthread_mutex_lock(&g_once_lock);
    once->opaque[0] = 2;
    pthread_cond_broadcast(&g_once_cond);
    pthread_mutex_unlock(&g_once_lock);
    return 0;
}

/* ----------------------------------------------------- Darwin guest bridges */

uint64_t mb_darwin_pthread_create(uint64_t thread_out, uint64_t attr,
                                  uint64_t start, uint64_t arg) {
    (void)attr;
    if (!thread_out) return EINVAL;
    uint64_t t = 0;
    int e = guest_thread_create(&t, start, arg);
    if (e == 0) *(uint64_t *)(uintptr_t)thread_out = t;
    return (uint64_t)e;
}

uint64_t mb_darwin_pthread_join(uint64_t thread, uint64_t retval_out) {
    void *rv = NULL;
    int e = mb_pthread_join((mb_pthread_t)(uintptr_t)thread, &rv);
    if (e == 0 && retval_out)
        *(uint64_t *)(uintptr_t)retval_out = (uint64_t)(uintptr_t)rv;
    return (uint64_t)e;
}

uint64_t mb_darwin_pthread_exit(uint64_t retval) {
    mb_pthread_exit((void *)(uintptr_t)retval);
}

uint64_t mb_darwin_pthread_detach(uint64_t thread) {
    return (uint64_t)mb_pthread_detach((mb_pthread_t)(uintptr_t)thread);
}

uint64_t mb_darwin_pthread_self(void) {
    return (uint64_t)(uintptr_t)ensure_current_thread(1);
}

uint64_t mb_darwin_pthread_equal(uint64_t a, uint64_t b) {
    return (uint64_t)(a == b ? 1 : 0);
}

uint64_t mb_darwin_pthread_mutex_init(uint64_t m, uint64_t attr) {
    (void)attr;
    return (uint64_t)mb_pthread_mutex_init((mb_pthread_mutex_t *)(uintptr_t)m, NULL);
}
uint64_t mb_darwin_pthread_mutex_destroy(uint64_t m) {
    return (uint64_t)mb_pthread_mutex_destroy((mb_pthread_mutex_t *)(uintptr_t)m);
}
uint64_t mb_darwin_pthread_mutex_lock(uint64_t m) {
    return (uint64_t)mb_pthread_mutex_lock((mb_pthread_mutex_t *)(uintptr_t)m);
}
uint64_t mb_darwin_pthread_mutex_trylock(uint64_t m) {
    return (uint64_t)mb_pthread_mutex_trylock((mb_pthread_mutex_t *)(uintptr_t)m);
}
uint64_t mb_darwin_pthread_mutex_unlock(uint64_t m) {
    return (uint64_t)mb_pthread_mutex_unlock((mb_pthread_mutex_t *)(uintptr_t)m);
}

uint64_t mb_darwin_pthread_cond_init(uint64_t c, uint64_t attr) {
    (void)attr;
    return (uint64_t)mb_pthread_cond_init((mb_pthread_cond_t *)(uintptr_t)c, NULL);
}
uint64_t mb_darwin_pthread_cond_destroy(uint64_t c) {
    return (uint64_t)mb_pthread_cond_destroy((mb_pthread_cond_t *)(uintptr_t)c);
}
uint64_t mb_darwin_pthread_cond_wait(uint64_t c, uint64_t m) {
    return (uint64_t)mb_pthread_cond_wait((mb_pthread_cond_t *)(uintptr_t)c,
                                         (mb_pthread_mutex_t *)(uintptr_t)m);
}
uint64_t mb_darwin_pthread_cond_timedwait(uint64_t c, uint64_t m, uint64_t abstime) {
    return (uint64_t)mb_pthread_cond_timedwait((mb_pthread_cond_t *)(uintptr_t)c,
                                               (mb_pthread_mutex_t *)(uintptr_t)m,
                                               (const struct timespec *)(uintptr_t)abstime);
}
uint64_t mb_darwin_pthread_cond_signal(uint64_t c) {
    return (uint64_t)mb_pthread_cond_signal((mb_pthread_cond_t *)(uintptr_t)c);
}
uint64_t mb_darwin_pthread_cond_broadcast(uint64_t c) {
    return (uint64_t)mb_pthread_cond_broadcast((mb_pthread_cond_t *)(uintptr_t)c);
}

uint64_t mb_darwin_pthread_rwlock_init(uint64_t rw, uint64_t attr) {
    (void)attr;
    return (uint64_t)mb_pthread_rwlock_init((mb_pthread_rwlock_t *)(uintptr_t)rw, NULL);
}
uint64_t mb_darwin_pthread_rwlock_destroy(uint64_t rw) {
    return (uint64_t)mb_pthread_rwlock_destroy((mb_pthread_rwlock_t *)(uintptr_t)rw);
}
uint64_t mb_darwin_pthread_rwlock_rdlock(uint64_t rw) {
    return (uint64_t)mb_pthread_rwlock_rdlock((mb_pthread_rwlock_t *)(uintptr_t)rw);
}
uint64_t mb_darwin_pthread_rwlock_tryrdlock(uint64_t rw) {
    return (uint64_t)mb_pthread_rwlock_tryrdlock((mb_pthread_rwlock_t *)(uintptr_t)rw);
}
uint64_t mb_darwin_pthread_rwlock_wrlock(uint64_t rw) {
    return (uint64_t)mb_pthread_rwlock_wrlock((mb_pthread_rwlock_t *)(uintptr_t)rw);
}
uint64_t mb_darwin_pthread_rwlock_trywrlock(uint64_t rw) {
    return (uint64_t)mb_pthread_rwlock_trywrlock((mb_pthread_rwlock_t *)(uintptr_t)rw);
}
uint64_t mb_darwin_pthread_rwlock_unlock(uint64_t rw) {
    return (uint64_t)mb_pthread_rwlock_unlock((mb_pthread_rwlock_t *)(uintptr_t)rw);
}

uint64_t mb_darwin_pthread_once(uint64_t once, uint64_t fn) {
    if (!once || !fn) return EINVAL;
    mb_tls_set_guest_call(guest_call, NULL);
    mb_pthread_once_t *o = (mb_pthread_once_t *)(uintptr_t)once;
    pthread_mutex_lock(&g_once_lock);
    if (o->opaque[0] == 2) {
        pthread_mutex_unlock(&g_once_lock);
        return 0;
    }
    if (o->opaque[0] == 1) {
        while (o->opaque[0] == 1)
            pthread_cond_wait(&g_once_cond, &g_once_lock);
        pthread_mutex_unlock(&g_once_lock);
        return 0;
    }
    o->opaque[0] = 1;
    pthread_mutex_unlock(&g_once_lock);
    guest_call(NULL, fn, NULL);
    pthread_mutex_lock(&g_once_lock);
    o->opaque[0] = 2;
    pthread_cond_broadcast(&g_once_cond);
    pthread_mutex_unlock(&g_once_lock);
    return 0;
}

uint64_t mb_darwin_pthread_key_create(uint64_t key_out, uint64_t dtor) {
    mb_tls_set_guest_call(guest_call, NULL);
    uint32_t k = 0;
    int e = mb_tls_key_create(&k, (void (*)(void *))(uintptr_t)dtor);
    if (e == 0 && key_out) *(uint32_t *)(uintptr_t)key_out = k;
    return (uint64_t)e;
}
uint64_t mb_darwin_pthread_key_delete(uint64_t key) {
    return (uint64_t)mb_tls_key_delete((uint32_t)key);
}
uint64_t mb_darwin_pthread_getspecific(uint64_t key) {
    void *v = NULL;
    int e = mb_tls_getspecific((uint32_t)key, &v);
    return e == 0 ? (uint64_t)(uintptr_t)v : 0;
}
uint64_t mb_darwin_pthread_setspecific(uint64_t key, uint64_t value) {
    return (uint64_t)mb_tls_setspecific((uint32_t)key, (void *)(uintptr_t)value);
}

uint64_t mb_darwin_dyld_stub_binder(uint64_t a0, uint64_t a1) {
    (void)a0;
    (void)a1;
    /* Eager lazy binding: dyld.c resolves the lazy bind stream at load, so
     * ld64.lld's stub helper is not entered.  Present so the helper's GOT
     * reference links.  Documented gap: runtime lazy binding is not done. */
    return 0;
}

/* --------------------------------------------------- errno and thread ids */

int *mb_thread_errno_location(void) { return &errno; }

long mb_thread_gettid(uint32_t *uidp, uint32_t *gidp) {
    if (uidp) *uidp = (uint32_t)getuid();
    if (gidp) *gidp = (uint32_t)getgid();
    return (long)syscall(SYS_gettid);
}

uint64_t mb_thread_selfid(void) {
    return (uint64_t)(uint32_t)syscall(SYS_gettid);
}

/* -------------------------------------------------- Darwin syscall helpers */

long mb_thread_bsdthread_create(uint64_t fn, uint64_t arg, uint64_t stack,
                                uint64_t pthread_out, uint64_t flags) {
    (void)stack;
    (void)flags;
    if (!fn) { errno = EINVAL; return -1; }
    uint64_t t = 0;
    int e = guest_thread_create(&t, fn, arg);
    if (e != 0) { errno = e; return -1; }
    if (pthread_out) *(uint64_t *)(uintptr_t)pthread_out = t;
    return 0;
}

void mb_thread_bsdthread_terminate(uint64_t stackaddr, uint64_t freesize,
                                   uint64_t port, uint64_t sema) {
    (void)stackaddr; (void)freesize; (void)port; (void)sema;
    /* do_svc() marks the current guest execution as finished; the host
     * thread wrapper then runs TLS teardown and frees thread resources. */
}

long mb_thread_psynch_mutexwait(uint64_t mutex, uint64_t mgen, uint64_t ugen,
                                uint64_t tid, uint64_t flags) {
    (void)mgen; (void)ugen; (void)tid; (void)flags;
    int e = mb_pthread_mutex_lock((mb_pthread_mutex_t *)(uintptr_t)mutex);
    if (e != 0) { errno = e; return -1; }
    return 0;
}

long mb_thread_psynch_mutexdrop(uint64_t mutex, uint64_t mgen, uint64_t ugen,
                                uint64_t tid, uint64_t flags) {
    (void)mgen; (void)ugen; (void)tid; (void)flags;
    int e = mb_pthread_mutex_unlock((mb_pthread_mutex_t *)(uintptr_t)mutex);
    if (e != 0) { errno = e; return -1; }
    return 0;
}

long mb_thread_psynch_cvwait(uint64_t cv, uint64_t cvlsgen, uint64_t cvugen,
                             uint64_t mutex, uint64_t mugen, uint64_t flags,
                             int64_t sec, uint32_t nsec) {
    (void)cvlsgen; (void)cvugen; (void)mugen; (void)flags;
    mb_pthread_cond_t *c = (mb_pthread_cond_t *)(uintptr_t)cv;
    mb_pthread_mutex_t *m = (mb_pthread_mutex_t *)(uintptr_t)mutex;
    int e;
    if (sec || nsec) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += (time_t)sec;
        ts.tv_nsec += (long)nsec;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec += 1;
            ts.tv_nsec -= 1000000000L;
        }
        e = mb_pthread_cond_timedwait(c, m, &ts);
    } else {
        e = mb_pthread_cond_wait(c, m);
    }
    if (e == ETIMEDOUT) return ETIMEDOUT;
    if (e != 0) return e;
    return 0;
}

long mb_thread_psynch_cvsignal(uint64_t cv, uint64_t cvlsgen, uint64_t cvugen,
                               uint64_t thread_port, uint64_t mutex,
                               uint64_t mugen, uint64_t tid, uint64_t flags) {
    (void)cvlsgen; (void)cvugen; (void)thread_port; (void)mutex;
    (void)mugen; (void)tid; (void)flags;
    return (long)mb_pthread_cond_signal((mb_pthread_cond_t *)(uintptr_t)cv);
}

long mb_thread_psynch_cvbroad(uint64_t cv, uint64_t cvlsgen, uint64_t cvugen,
                              uint64_t flags, uint64_t mutex, uint64_t mugen,
                              uint64_t tid) {
    (void)cvlsgen; (void)cvugen; (void)flags; (void)mutex;
    (void)mugen; (void)tid;
    return (long)mb_pthread_cond_broadcast((mb_pthread_cond_t *)(uintptr_t)cv);
}

long mb_thread_psynch_rwlock(uint64_t op, uint64_t rwlock, uint64_t lgen,
                             uint64_t ugen, uint64_t rw_wc, uint64_t flags) {
    (void)lgen; (void)ugen; (void)rw_wc; (void)flags;
    mb_pthread_rwlock_t *rw = (mb_pthread_rwlock_t *)(uintptr_t)rwlock;
    int e = 0;
    switch (op) {
    case 0: e = mb_pthread_rwlock_rdlock(rw); break;
    case 1: e = mb_pthread_rwlock_wrlock(rw); break;
    default: e = mb_pthread_rwlock_unlock(rw); break;
    }
    return (long)e;
}

/* MacBridge semaphore objects for __semwait_signal (no Mach trap semaphore
 * creation is present yet; downstream libSystem shims can create them via
 * mb_thread_sem_alloc). */
#define MB_THREAD_MAX_SEMS 32
#define MB_THREAD_SEM_BASE 5123
static pthread_mutex_t g_sem_lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct {
    int used;
    sem_t sem;
} mb_sem_t;
static mb_sem_t g_sems[MB_THREAD_MAX_SEMS];

int mb_thread_sem_alloc(uint32_t value) {
    pthread_mutex_lock(&g_sem_lock);
    for (int i = 0; i < MB_THREAD_MAX_SEMS; i++) {
        if (!g_sems[i].used) {
            if (sem_init(&g_sems[i].sem, 0, value) != 0) {
                pthread_mutex_unlock(&g_sem_lock);
                return -1;
            }
            g_sems[i].used = 1;
            pthread_mutex_unlock(&g_sem_lock);
            return MB_THREAD_SEM_BASE + i;
        }
    }
    pthread_mutex_unlock(&g_sem_lock);
    return -1;
}

static mb_sem_t *sem_lookup(int name) {
    int i = name - MB_THREAD_SEM_BASE;
    if (i < 0 || i >= MB_THREAD_MAX_SEMS) return NULL;
    return g_sems[i].used ? &g_sems[i] : NULL;
}

int mb_thread_sem_signal(int name) {
    pthread_mutex_lock(&g_sem_lock);
    mb_sem_t *s = sem_lookup(name);
    if (!s) { pthread_mutex_unlock(&g_sem_lock); return EINVAL; }
    int e = sem_post(&s->sem);
    pthread_mutex_unlock(&g_sem_lock);
    return e == 0 ? 0 : errno;
}

int mb_thread_sem_wait(int name, int timeout_ms) {
    pthread_mutex_lock(&g_sem_lock);
    mb_sem_t *s = sem_lookup(name);
    pthread_mutex_unlock(&g_sem_lock);
    if (!s) return EINVAL;
    int e;
    if (timeout_ms < 0) {
        while ((e = sem_wait(&s->sem)) != 0 && errno == EINTR) { }
        return e == 0 ? 0 : errno;
    }
    if (timeout_ms == 0) {
        if (sem_trywait(&s->sem) == 0) return 0;
        return errno == EAGAIN ? ETIMEDOUT : errno;
    }
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
    while (sem_timedwait(&s->sem, &ts) != 0) {
        if (errno == EINTR) continue;
        return errno == ETIMEDOUT ? ETIMEDOUT : errno;
    }
    return 0;
}

long mb_thread_semwait_signal(int cond_sem, int mutex_sem, int timeout,
                              int relative, int64_t tv_sec, int32_t tv_nsec) {
    (void)relative;
    /* Documented subset: wait on cond_sem (a MacBridge semaphore handle);
     * if mutex_sem names a second handle, signal it before waiting (the
     * Darwin pthread-cond "release the mutex" step).  timeout/timeval give a
     * relative timeout. */
    pthread_mutex_lock(&g_sem_lock);
    int cond_ok = sem_lookup(cond_sem) != NULL;
    int mutex_ok = mutex_sem == 0 || sem_lookup(mutex_sem) != NULL;
    pthread_mutex_unlock(&g_sem_lock);
    if (!cond_ok || !mutex_ok) { errno = EINVAL; return -1; }
    if (mutex_sem != 0) (void)mb_thread_sem_signal(mutex_sem);
    int tmo = -1;
    if (timeout) {
        if (tv_sec < 0 || tv_nsec < 0) { errno = EINVAL; return -1; }
        int64_t ms = (int64_t)(tv_sec * 1000) + (int64_t)(tv_nsec / 1000000);
        if (ms > 0x7fffffffLL) ms = 0x7fffffffLL;
        tmo = (int)ms;
    }
    int e = mb_thread_sem_wait(cond_sem, tmo);
    if (e != 0) { errno = e; return -1; }
    return 0;
}

/* ------------------------------------------------------------- lookup */

static const struct { const char *name; void *fn; } g_thread_shims[] = {
    { "_pthread_create", (void *)mb_darwin_pthread_create },
    { "_pthread_join", (void *)mb_darwin_pthread_join },
    { "_pthread_exit", (void *)mb_darwin_pthread_exit },
    { "_pthread_detach", (void *)mb_darwin_pthread_detach },
    { "_pthread_self", (void *)mb_darwin_pthread_self },
    { "_pthread_equal", (void *)mb_darwin_pthread_equal },
    { "_pthread_mutex_init", (void *)mb_darwin_pthread_mutex_init },
    { "_pthread_mutex_destroy", (void *)mb_darwin_pthread_mutex_destroy },
    { "_pthread_mutex_lock", (void *)mb_darwin_pthread_mutex_lock },
    { "_pthread_mutex_trylock", (void *)mb_darwin_pthread_mutex_trylock },
    { "_pthread_mutex_unlock", (void *)mb_darwin_pthread_mutex_unlock },
    { "_pthread_cond_init", (void *)mb_darwin_pthread_cond_init },
    { "_pthread_cond_destroy", (void *)mb_darwin_pthread_cond_destroy },
    { "_pthread_cond_wait", (void *)mb_darwin_pthread_cond_wait },
    { "_pthread_cond_timedwait", (void *)mb_darwin_pthread_cond_timedwait },
    { "_pthread_cond_signal", (void *)mb_darwin_pthread_cond_signal },
    { "_pthread_cond_broadcast", (void *)mb_darwin_pthread_cond_broadcast },
    { "_pthread_rwlock_init", (void *)mb_darwin_pthread_rwlock_init },
    { "_pthread_rwlock_destroy", (void *)mb_darwin_pthread_rwlock_destroy },
    { "_pthread_rwlock_rdlock", (void *)mb_darwin_pthread_rwlock_rdlock },
    { "_pthread_rwlock_tryrdlock", (void *)mb_darwin_pthread_rwlock_tryrdlock },
    { "_pthread_rwlock_wrlock", (void *)mb_darwin_pthread_rwlock_wrlock },
    { "_pthread_rwlock_trywrlock", (void *)mb_darwin_pthread_rwlock_trywrlock },
    { "_pthread_rwlock_unlock", (void *)mb_darwin_pthread_rwlock_unlock },
    { "_pthread_once", (void *)mb_darwin_pthread_once },
    { "_pthread_key_create", (void *)mb_darwin_pthread_key_create },
    { "_pthread_key_delete", (void *)mb_darwin_pthread_key_delete },
    { "_pthread_getspecific", (void *)mb_darwin_pthread_getspecific },
    { "_pthread_setspecific", (void *)mb_darwin_pthread_setspecific },
    { "__tlv_bootstrap", (void *)mb_darwin_tlv_bootstrap },
};

void *mb_thread_shim_lookup(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof(g_thread_shims) / sizeof(g_thread_shims[0]); i++)
        if (strcmp(g_thread_shims[i].name, name) == 0)
            return g_thread_shims[i].fn;
    return mb_mach_ipc_shim_lookup(name);
}
