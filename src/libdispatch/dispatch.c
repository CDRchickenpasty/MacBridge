/*
 * dispatch.c — libdispatch / GCD core for MacBridge (agent E).
 *
 * Scope: serial/concurrent/main/global queues, async/sync/after/once/apply,
 * semaphores, groups, a minimal timer source, dispatch_main, target queues
 * and time helpers.  See src/mb_dispatch.h for the contract and
 * tests/programs/agent-e/DESIGN.md for the owner-approved decisions
 * (DE-E1..DE-E5).
 *
 * Guest blocks are guest ARM64 code, so each job re-enters mb_a64_run() on a
 * host pthread with a private copy of the main link context, a synthetic
 * __MB_DISP_STK stack segment and (when available) the outer main stack
 * window as __MB_DISP_OSTK.  This keeps mem_ok() valid for every thread
 * stack after mb_build_stack() moves the process-wide stack window.  Workers
 * run interpreter-only (MB_JIT=0) so the main thread's JIT cache is not
 * touched by another thread.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <sys/mman.h>

#include "../mb_dispatch.h"
#include "../arm64.h"
#include "../macho.h"
#include "../dyld.h"

#if defined(__has_include)
#  if __has_include("../mb_blocks.h")
#    include "../mb_blocks.h"
#    define MB_DISP_HAVE_BLOCKS 1
#  endif
#  if __has_include("../objc_internal.h")
#    define MB_DISP_HAVE_OBJC_INTERNAL 1
#  endif
#endif

#ifdef MB_DISP_HAVE_OBJC_INTERNAL
extern void *mb_objc_guest_alloc(size_t n);
#endif

#define MB_DQ_MAGIC_Q      0x4d445131u /* MDQ1 */
#define MB_DQ_MAGIC_SEMA   0x4d445332u
#define MB_DQ_MAGIC_GROUP  0x4d445333u
#define MB_DQ_MAGIC_SOURCE 0x4d445334u

#define MB_DQ_POOL_WORKERS 4
#define MB_DQ_GUEST_STACK  (256u * 1024u)

typedef struct mb_dq_queue mb_dq_queue;
typedef struct mb_dq_job mb_dq_job;
typedef struct mb_dq_group mb_dq_group;
typedef struct mb_dq_semaphore mb_dq_semaphore;
typedef struct mb_dq_source mb_dq_source;

typedef struct mb_dq_obj {
    uint32_t magic;
    int refs;
    void *context;
} mb_dq_obj;

typedef struct mb_dq_wait {
    pthread_mutex_t m;
    pthread_cond_t c;
    int done;
} mb_dq_wait;

enum { MB_DQ_SERIAL = 0, MB_DQ_CONCURRENT = 1, MB_DQ_MAIN = 2 };

struct mb_dq_queue {
    mb_dq_obj h;
    int kind;
    char *label;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    mb_dq_job *head, *tail;
    mb_dq_job *pending_head, *pending_tail; /* concurrent: waiting for a slot */
    int worker_started;
    int suspended;
    int active;
    int max_concurrent;
    mb_dq_queue *target;
    int is_global;
};

typedef struct mb_dq_notify {
    mb_dq_queue *queue;
    mb_dq_job *job;
    struct mb_dq_notify *next;
} mb_dq_notify;

struct mb_dq_group {
    mb_dq_obj h;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    long count;
    mb_dq_notify *notifies;
};

struct mb_dq_semaphore {
    mb_dq_obj h;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    long value;
};

struct mb_dq_source {
    mb_dq_obj h;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    mb_dispatch_queue_t queue;
    uint64_t start, interval, next_fire;
    int armed, canceled, suspended, thread_started;
    uint64_t handler_fn;
    void *handler_block;
    int handler_block_owned;
    pthread_t thread;
};

struct mb_dq_job {
    uint64_t fn, x0, x1;
    void *block;
    int own_block;
    void (*done_fn)(void *);
    void *done_ctx;
    mb_dq_group *group;
    mb_dq_wait *wait;
    mb_dq_wait *forward_wait;
    mb_dq_source *guard;
    mb_dq_queue *queue; /* concurrent queue accounting */
    mb_dq_job *next;
};

/* ---------------------------------------------------------------- globals */

static void *g_link_ctx;
static uint64_t g_outer_lo, g_outer_hi;
static int g_outer_seg_installed;
static int g_arena_primed;
static int g_inited;
static pthread_mutex_t g_init_lock = PTHREAD_MUTEX_INITIALIZER;

static mb_dq_queue g_main_queue_storage;
static mb_dq_queue g_global_queue_storage;
static mb_dq_queue *g_main_queue;
static mb_dq_queue *g_global_queue;

static pthread_mutex_t g_pool_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_pool_cond = PTHREAD_COND_INITIALIZER;
static mb_dq_job *g_ready_head, *g_ready_tail;
static pthread_once_t g_pool_once = PTHREAD_ONCE_INIT;
static int g_pool_started;

static pthread_mutex_t g_once_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_once_cond = PTHREAD_COND_INITIALIZER;

static pthread_once_t g_interp_once = PTHREAD_ONCE_INIT;

static long g_test_queue_count;
static long g_test_nsop_completed;
static long g_test_nsopqueue_count;

static const void *g_attr_concurrent_obj;
static const void *g_source_timer_obj;

/* self-referential objects: both the address of the symbol and its loaded
 * value equal the same pointer (Darwin's DISPATCH_QUEUE_CONCURRENT is the
 * address of _dispatch_queue_attr_concurrent). */
typedef struct { const void *self; } mb_dq_self_obj;
static mb_dq_self_obj g_attr_concurrent = { &g_attr_concurrent };
static mb_dq_self_obj g_source_timer = { &g_source_timer };

static void dispatch_api_enter(void);
static int dq_guest_call(uint64_t fn, uint64_t x0, uint64_t x1);
static int dq_run_job_blocking(mb_dq_job *j);
static void dq_job_execute(mb_dq_job *j);
static void dq_job_finish(mb_dq_job *j);
static void dq_submit_job(mb_dq_queue *q, mb_dq_job *j);
static mb_dq_queue *dq_queue_for(uint64_t handle);
static void dq_wait_signal(mb_dq_wait *w);
static void dq_group_enter_obj(mb_dq_group *g);
static void dq_group_leave_obj(mb_dq_group *g);
static int dq_group_wait_obj(mb_dq_group *g, uint64_t timeout);
static long mb_dq_now_ns(void);
static void mb_dq_timespec_abs(uint64_t ns, struct timespec *ts);

/* ------------------------------------------------------------------ time */

static long mb_dq_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000000000L + (long)ts.tv_nsec;
}

static void mb_dq_timespec_abs(uint64_t ns, struct timespec *ts) {
    ts->tv_sec = (time_t)(ns / 1000000000ULL);
    ts->tv_nsec = (long)(ns % 1000000000ULL);
}

static void mb_dq_cond_init_mono(pthread_cond_t *c) {
    pthread_condattr_t a;
    if (pthread_condattr_init(&a) == 0) {
        (void)pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
        (void)pthread_cond_init(c, &a);
        pthread_condattr_destroy(&a);
    } else {
        (void)pthread_cond_init(c, NULL);
    }
}

static void mb_dq_sleep_until(uint64_t deadline_ns) {
    struct timespec ts;
    mb_dq_timespec_abs(deadline_ns, &ts);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) { }
}

/* ------------------------------------------------------------------ wait */

static void dq_wait_init(mb_dq_wait *w) {
    memset(w, 0, sizeof(*w));
    pthread_mutex_init(&w->m, NULL);
    pthread_cond_init(&w->c, NULL);
}

static void dq_wait_destroy(mb_dq_wait *w) {
    pthread_mutex_destroy(&w->m);
    pthread_cond_destroy(&w->c);
}

static void dq_wait_signal(mb_dq_wait *w) {
    if (!w) return;
    pthread_mutex_lock(&w->m);
    w->done = 1;
    pthread_cond_broadcast(&w->c);
    pthread_mutex_unlock(&w->m);
}

static void dq_wait_wait(mb_dq_wait *w) {
    if (!w) return;
    pthread_mutex_lock(&w->m);
    while (!w->done) pthread_cond_wait(&w->c, &w->m);
    pthread_mutex_unlock(&w->m);
}

/* ------------------------------------------------------------- blocks */

static void *dq_block_copy(void *block) {
    if (!block) return NULL;
#ifdef MB_DISP_HAVE_BLOCKS
    return _Block_copy(block);
#else
    return block;
#endif
}

static int dq_blocks_available(void) {
#ifdef MB_DISP_HAVE_BLOCKS
    return 1;
#else
    return 0;
#endif
}

static void dq_block_release(void *block) {
    if (!block) return;
#ifdef MB_DISP_HAVE_BLOCKS
    _Block_release(block);
#else
    (void)block;
#endif
}

static uint64_t dq_block_invoke(void *block) {
    void *invoke = NULL;
    if (!block) return 0;
    memcpy(&invoke, (const unsigned char *)block + 16, sizeof(invoke));
    return (uint64_t)(uintptr_t)invoke;
}

/* ------------------------------------------------ guest call (mb_a64_run) */

static void dq_force_interp_once(void) {
    /* Workers run interpreter-only: the main run keeps the mode it started
     * with (it already read MB_JIT) while all dispatch workers avoid the
     * unlocked JIT cache.  Mirrors agent A's worker policy. */
    setenv("MB_JIT", "0", 1);
}

static void dq_snapshot_outer(void) {
    if (g_outer_lo) return;
    uint64_t lo = 0, hi = 0;
    mb_stack_bounds(&lo, &hi);
    if (lo && hi > lo) {
        g_outer_lo = lo;
        g_outer_hi = hi;
    }
}

static void dq_prime_arena(void) {
#ifdef MB_DISP_HAVE_OBJC_INTERNAL
    if (g_arena_primed || !g_outer_lo) return;
    g_arena_primed = 1;
    (void)mb_objc_guest_alloc(32);
#else
    (void)g_arena_primed;
#endif
}

static void dq_segname(char dst[17], const char *src) {
    size_t n = strlen(src);
    if (n > 16) n = 16;
    memset(dst, 0, 17);
    memcpy(dst, src, n);
}

/* Keep the outer (main) stack window valid for mem_ok() after dispatch
 * workers re-enter mb_a64_run() and mb_build_stack() moves the
 * process-wide stack bounds.  The worker's fake image already carries an
 * outer-stack segment; installing the same segment on the main image
 * keeps C's FP snapshot and guest arena valid on the main thread too. */
static void dq_install_outer_segment(void) {
    if (g_outer_seg_installed || !g_outer_lo || !g_link_ctx) return;
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)g_link_ctx;
    if (!ctx->img) return;
    mb_image_t *img = ctx->img;
    size_t n = img->nsegs;
    mb_seg_map_t *segs = (mb_seg_map_t *)realloc(img->segs,
                                                 (n + 1) * sizeof(*segs));
    if (!segs) return;
    img->segs = segs;
    mb_seg_map_t *os = &segs[n];
    memset(os, 0, sizeof(*os));
    dq_segname(os->segname, "__MB_DISP_OSTK");
    os->vmaddr = g_outer_lo;
    os->vmsize = g_outer_hi - g_outer_lo;
    os->maxprot = 3;
    os->initprot = 3;
    os->mapped = 1;
    img->nsegs = n + 1;
    g_outer_seg_installed = 1;
}

static int dq_guest_call(uint64_t fn, uint64_t x0, uint64_t x1) {
    if (!fn) return 0;
    if (!g_link_ctx) {
        fprintf(stderr, "mb-dispatch: no link context (main.c hook missing) for guest call 0x%llx\n",
                (unsigned long long)fn);
        return 0;
    }
    mb_link_ctx_t *ctx = (mb_link_ctx_t *)g_link_ctx;
    if (!ctx->img) return 0;
    pthread_once(&g_interp_once, dq_force_interp_once);

    void *stk = mmap(NULL, MB_DQ_GUEST_STACK, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stk == MAP_FAILED) return 0;

    mb_image_t *src = ctx->img;
    size_t base = src->nsegs;
    int add_outer = !g_outer_seg_installed && g_outer_lo &&
                    g_outer_hi > g_outer_lo;
    size_t extra = add_outer ? 2 : 1;
    mb_seg_map_t *segs = (mb_seg_map_t *)calloc(base + extra, sizeof(*segs));
    if (!segs) {
        munmap(stk, MB_DQ_GUEST_STACK);
        return 0;
    }
    if (base && src->segs)
        memcpy(segs, src->segs, base * sizeof(*segs));
    mb_seg_map_t *ss = &segs[base];
    memset(ss, 0, sizeof(*ss));
    dq_segname(ss->segname, "__MB_DISP_STK");
    ss->vmaddr = (uint64_t)(uintptr_t)stk;
    ss->vmsize = MB_DQ_GUEST_STACK;
    ss->maxprot = 3;
    ss->initprot = 3;
    ss->mapped = 1;
    if (add_outer) {
        mb_seg_map_t *os = &segs[base + 1];
        memset(os, 0, sizeof(*os));
        dq_segname(os->segname, "__MB_DISP_OSTK");
        os->vmaddr = g_outer_lo;
        os->vmsize = g_outer_hi - g_outer_lo;
        os->maxprot = 3;
        os->initprot = 3;
        os->mapped = 1;
    }

    mb_image_t fake = *src;
    fake.segs = segs;
    fake.nsegs = base + extra;
    fake.entry_kind = MB_ENTRY_UNIXTHREAD;
    fake.entry = fn;
    memset(&fake.thread, 0, sizeof(fake.thread));
    fake.thread.x[0] = x0;
    fake.thread.x[1] = x1;
    fake.thread.x[30] = MB_SHIM_RETURN_PC;
    uint64_t sp = ((uint64_t)(uintptr_t)stk + MB_DQ_GUEST_STACK - 16) & ~(uint64_t)15;
    fake.thread.sp = sp;
    fake.thread.pc = fn;
    fake.thread.cpsr = 0;

    mb_link_ctx_t fctx = *ctx;
    fctx.img = &fake;
    int exit_code = 0;
    char err[256] = {0};
    int rc = mb_a64_run(&fctx, 0, NULL, NULL, 0, &exit_code, err, sizeof(err));
    if (rc != MB_OK)
        fprintf(stderr, "mb-dispatch: guest call 0x%llx failed: %s\n",
                (unsigned long long)fn, err[0] ? err : "engine error");
    free(segs);
    munmap(stk, MB_DQ_GUEST_STACK);
    return rc == MB_OK;
}

/* Invoke a guest block/fn on the current host thread.  Only called from
 * our own host worker threads (never directly on the main guest thread). */
int mb_dispatch_guest_call(uint64_t fn, uint64_t x0, uint64_t x1) {
    return dq_guest_call(fn, x0, x1);
}

/* ------------------------------------------------------------------ jobs */

static void dq_job_execute(mb_dq_job *j) {
    if (!j) return;
    if (j->guard && j->guard->canceled) return;
    if (j->fn) {
        dq_guest_call(j->fn, j->x0, j->x1);
    } else if (j->block) {
        uint64_t invoke = dq_block_invoke(j->block);
        if (invoke)
            dq_guest_call(invoke, (uint64_t)(uintptr_t)j->block, j->x1);
        else
            fprintf(stderr, "mb-dispatch: block %p has no invoke\n", j->block);
    }
}

static void dq_job_finish(mb_dq_job *j) {
    if (!j) return;
    mb_dq_group *g = j->group;
    mb_dq_wait *w = j->wait;
    mb_dq_wait *fw = j->forward_wait;
    void *block = j->block;
    int own = j->own_block;
    void (*done_fn)(void *) = j->done_fn;
    void *done_ctx = j->done_ctx;
    if (done_fn) done_fn(done_ctx);
    if (g) dq_group_leave_obj(g);
    if (w) dq_wait_signal(w);
    if (fw) dq_wait_signal(fw);
    if (own && block) dq_block_release(block);
    free(j);
}

static void *dq_job_thread(void *p) {
    mb_dq_job *j = (mb_dq_job *)p;
    dq_job_execute(j);
    dq_job_finish(j);
    return NULL;
}

/* Run a job on a helper host pthread and block until it finished. */
static int dq_run_job_blocking(mb_dq_job *j) {
    if (!j) return 0;
    pthread_t th;
    if (pthread_create(&th, NULL, dq_job_thread, j) != 0) {
        dq_job_finish(j);
        return 0;
    }
    pthread_join(th, NULL);
    return 1;
}

/* ---------------------------------------------------------------- queues */

static mb_dq_queue *dq_queue_alloc(int kind, const char *label, int maxc) {
    mb_dq_queue *q = (mb_dq_queue *)calloc(1, sizeof(*q));
    if (!q) return NULL;
    q->h.magic = MB_DQ_MAGIC_Q;
    q->h.refs = 1;
    q->kind = kind;
    q->label = label ? strdup(label) : NULL;
    q->max_concurrent = maxc > 0 ? maxc : MB_DQ_POOL_WORKERS;
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->cond, NULL);
    return q;
}

static void dq_init_queue_storage(mb_dq_queue *q, int kind,
                                  const char *label, int maxc) {
    memset(q, 0, sizeof(*q));
    q->h.magic = MB_DQ_MAGIC_Q;
    q->h.refs = 1;
    q->kind = kind;
    q->label = label ? strdup(label) : NULL;
    q->max_concurrent = maxc > 0 ? maxc : MB_DQ_POOL_WORKERS;
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->cond, NULL);
}

static void dq_ensure_init(void) {
    if (g_inited) return;
    pthread_mutex_lock(&g_init_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_init_lock);
        return;
    }
    dq_init_queue_storage(&g_main_queue_storage, MB_DQ_MAIN,
                          "com.apple.main-thread", 1);
    g_main_queue = &g_main_queue_storage;
    dq_init_queue_storage(&g_global_queue_storage, MB_DQ_CONCURRENT,
                          "com.apple.root.default-qos", MB_DQ_POOL_WORKERS);
    g_global_queue_storage.is_global = 1;
    g_global_queue = &g_global_queue_storage;
    g_attr_concurrent_obj = &g_attr_concurrent;
    g_source_timer_obj = &g_source_timer;
    g_inited = 1;
    __sync_synchronize();
    pthread_mutex_unlock(&g_init_lock);
}

static void dispatch_api_enter(void) {
    dq_ensure_init();
    dq_snapshot_outer();
    dq_install_outer_segment();
    dq_prime_arena();
}

void mb_dispatch_init(void) {
    dq_ensure_init();
}

void mb_dispatch_set_link_ctx(void *link_ctx) {
    g_link_ctx = link_ctx;
}

static mb_dq_queue *dq_queue_for(uint64_t handle) {
    mb_dq_queue *q = (mb_dq_queue *)(uintptr_t)handle;
    if (!q || q->h.magic != MB_DQ_MAGIC_Q) return NULL;
    return q;
}

/* --------------------------------------------------------- concurrent pool */

static void *dq_pool_worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_pool_lock);
        while (!g_ready_head) pthread_cond_wait(&g_pool_cond, &g_pool_lock);
        mb_dq_job *j = g_ready_head;
        g_ready_head = j->next;
        if (!g_ready_head) g_ready_tail = NULL;
        j->next = NULL;
        pthread_mutex_unlock(&g_pool_lock);

        dq_job_execute(j);
        mb_dq_queue *jq = j->queue;
        dq_job_finish(j);
        if (jq) {
            pthread_mutex_lock(&jq->lock);
            if (jq->active > 0) jq->active--;
            /* Move waiting jobs into the ready list while slots are free. */
            while (!jq->suspended && jq->pending_head &&
                   jq->active < jq->max_concurrent) {
                mb_dq_job *nj = jq->pending_head;
                jq->pending_head = nj->next;
                if (!jq->pending_head) jq->pending_tail = NULL;
                nj->next = NULL;
                nj->queue = jq;
                jq->active++;
                pthread_mutex_lock(&g_pool_lock);
                if (g_ready_tail) g_ready_tail->next = nj;
                else g_ready_head = nj;
                g_ready_tail = nj;
                pthread_cond_signal(&g_pool_cond);
                pthread_mutex_unlock(&g_pool_lock);
            }
            pthread_mutex_unlock(&jq->lock);
        }
    }
    return NULL;
}

static void dq_pool_start(void) {
    if (g_pool_started) return;
    g_pool_started = 1;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    for (int i = 0; i < MB_DQ_POOL_WORKERS; i++) {
        pthread_t th;
        if (pthread_create(&th, &a, dq_pool_worker, NULL) != 0) break;
    }
    pthread_attr_destroy(&a);
}

static void dq_pool_ensure(void) {
    pthread_once(&g_pool_once, dq_pool_start);
}

/* ---------------------------------------------------------- serial worker */

static void *dq_serial_worker(void *arg) {
    mb_dq_queue *q = (mb_dq_queue *)arg;
    for (;;) {
        pthread_mutex_lock(&q->lock);
        while ((!q->head || q->suspended) && q->h.magic == MB_DQ_MAGIC_Q)
            pthread_cond_wait(&q->cond, &q->lock);
        mb_dq_job *j = q->head;
        if (j) {
            q->head = j->next;
            if (!q->head) q->tail = NULL;
            j->next = NULL;
        }
        mb_dq_queue *target = q->target;
        pthread_mutex_unlock(&q->lock);
        if (!j) continue;
        if (target && target != q) {
            mb_dq_wait fw;
            dq_wait_init(&fw);
            j->forward_wait = &fw;
            dq_submit_job(target, j);
            dq_wait_wait(&fw);
            dq_wait_destroy(&fw);
        } else {
            dq_job_execute(j);
            dq_job_finish(j);
        }
    }
    return NULL;
}

static void dq_serial_ensure_worker(mb_dq_queue *q) {
    if (q->worker_started) return;
    q->worker_started = 1;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    if (pthread_create(&th, &a, dq_serial_worker, q) != 0) {
        q->worker_started = 0;
    }
    pthread_attr_destroy(&a);
}

/* ------------------------------------------------------------- submission */

static void dq_submit_job(mb_dq_queue *q, mb_dq_job *j) {
    if (!q || !j) { dq_job_finish(j); return; }
    /* Forward to the target queue: a serial/main source keeps its own
     * FIFO worker (it waits for the forwarded job to finish); a concurrent
     * source has no ordering of its own and hands the job straight over. */
    if (q->target && q->target != q) {
        if (q->kind == MB_DQ_CONCURRENT) {
            dq_submit_job(q->target, j);
            return;
        }
        /* serial / main worker forwards below when it pops the job */
    }
    if (q->kind == MB_DQ_SERIAL) {
        pthread_mutex_lock(&q->lock);
        if (q->tail) q->tail->next = j;
        else q->head = j;
        q->tail = j;
        dq_serial_ensure_worker(q);
        pthread_cond_signal(&q->cond);
        pthread_mutex_unlock(&q->lock);
        return;
    }
    if (q->kind == MB_DQ_MAIN) {
        pthread_mutex_lock(&q->lock);
        if (q->tail) q->tail->next = j;
        else q->head = j;
        q->tail = j;
        pthread_mutex_unlock(&q->lock);
        return;
    }
    /* concurrent / global: queue locally, the shared pool runs it when a
     * slot under max_concurrent is free. */
    dq_pool_ensure();
    pthread_mutex_lock(&q->lock);
    if (q->pending_tail) q->pending_tail->next = j;
    else q->pending_head = j;
    q->pending_tail = j;
    j->next = NULL;
    while (!q->suspended && q->pending_head &&
           q->active < q->max_concurrent) {
        mb_dq_job *nj = q->pending_head;
        q->pending_head = nj->next;
        if (!q->pending_head) q->pending_tail = NULL;
        nj->next = NULL;
        nj->queue = q;
        q->active++;
        pthread_mutex_lock(&g_pool_lock);
        if (g_ready_tail) g_ready_tail->next = nj;
        else g_ready_head = nj;
        g_ready_tail = nj;
        pthread_cond_signal(&g_pool_cond);
        pthread_mutex_unlock(&g_pool_lock);
    }
    pthread_mutex_unlock(&q->lock);
}

static mb_dq_job *dq_job_new(uint64_t fn, uint64_t x0, uint64_t x1) {
    mb_dq_job *j = (mb_dq_job *)calloc(1, sizeof(*j));
    if (!j) return NULL;
    j->fn = fn;
    j->x0 = x0;
    j->x1 = x1;
    return j;
}

static mb_dq_job *dq_job_new_block(uint64_t block, int copy_block,
                                    uint64_t index, int has_index) {
    void *b = (void *)(uintptr_t)block;
    mb_dq_job *j = dq_job_new(0, 0, has_index ? index : 0);
    if (!j) return NULL;
    if (copy_block) {
        j->block = dq_block_copy(b);
        j->own_block = j->block != NULL && dq_blocks_available();
        if (!j->block) j->block = b;
    } else {
        j->block = b;
        j->own_block = 0;
    }
    return j;
}

/* ------------------------------------------------------------ semaphores */

static mb_dq_semaphore *dq_sema_for(uint64_t handle) {
    mb_dq_semaphore *s = (mb_dq_semaphore *)(uintptr_t)handle;
    if (!s || s->h.magic != MB_DQ_MAGIC_SEMA) return NULL;
    return s;
}

uint64_t mb_dispatch_semaphore_create(uint64_t value) {
    dispatch_api_enter();
    mb_dq_semaphore *s = (mb_dq_semaphore *)calloc(1, sizeof(*s));
    if (!s) return 0;
    s->h.magic = MB_DQ_MAGIC_SEMA;
    s->h.refs = 1;
    s->value = (long)value;
    if (s->value < 0) s->value = 0;
    pthread_mutex_init(&s->lock, NULL);
    mb_dq_cond_init_mono(&s->cond);
    return (uint64_t)(uintptr_t)s;
}

uint64_t mb_dispatch_semaphore_signal(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_semaphore *s = dq_sema_for(handle);
    if (!s) return 1;
    pthread_mutex_lock(&s->lock);
    s->value++;
    pthread_cond_signal(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return 0;
}

uint64_t mb_dispatch_semaphore_wait(uint64_t handle, uint64_t timeout) {
    dispatch_api_enter();
    mb_dq_semaphore *s = dq_sema_for(handle);
    if (!s) return 1;
    pthread_mutex_lock(&s->lock);
    if (s->value > 0) {
        s->value--;
        pthread_mutex_unlock(&s->lock);
        return 0;
    }
    if (timeout == MB_DISPATCH_TIME_NOW) {
        pthread_mutex_unlock(&s->lock);
        return 1;
    }
    if (timeout == MB_DISPATCH_TIME_FOREVER) {
        while (s->value <= 0) pthread_cond_wait(&s->cond, &s->lock);
    } else {
        struct timespec ts;
        mb_dq_timespec_abs(timeout, &ts);
        int rc = 0;
        while (s->value <= 0 && rc != ETIMEDOUT)
            rc = pthread_cond_timedwait(&s->cond, &s->lock, &ts);
        if (s->value <= 0) {
            pthread_mutex_unlock(&s->lock);
            return 1;
        }
    }
    s->value--;
    pthread_mutex_unlock(&s->lock);
    return 0;
}

/* ---------------------------------------------------------------- groups */

static mb_dq_group *dq_group_for(uint64_t handle) {
    mb_dq_group *g = (mb_dq_group *)(uintptr_t)handle;
    if (!g || g->h.magic != MB_DQ_MAGIC_GROUP) return NULL;
    return g;
}

static mb_dq_group *dq_group_create_obj(void) {
    mb_dq_group *g = (mb_dq_group *)calloc(1, sizeof(*g));
    if (!g) return NULL;
    g->h.magic = MB_DQ_MAGIC_GROUP;
    g->h.refs = 1;
    pthread_mutex_init(&g->lock, NULL);
    mb_dq_cond_init_mono(&g->cond);
    return g;
}

uint64_t mb_dispatch_group_create(void) {
    dispatch_api_enter();
    mb_dq_group *g = dq_group_create_obj();
    return (uint64_t)(uintptr_t)g;
}

static void dq_group_enter_obj(mb_dq_group *g) {
    if (!g || g->h.magic != MB_DQ_MAGIC_GROUP) return;
    pthread_mutex_lock(&g->lock);
    g->count++;
    pthread_mutex_unlock(&g->lock);
}

static void dq_group_leave_obj(mb_dq_group *g) {
    if (!g || g->h.magic != MB_DQ_MAGIC_GROUP) return;
    mb_dq_notify *list = NULL;
    pthread_mutex_lock(&g->lock);
    if (g->count > 0) g->count--;
    if (g->count == 0) {
        list = g->notifies;
        g->notifies = NULL;
        pthread_cond_broadcast(&g->cond);
    }
    pthread_mutex_unlock(&g->lock);
    while (list) {
        mb_dq_notify *n = list;
        list = n->next;
        if (n->queue && n->job) dq_submit_job(n->queue, n->job);
        else dq_job_finish(n->job);
        free(n);
    }
}

static int dq_group_wait_obj(mb_dq_group *g, uint64_t timeout) {
    if (!g || g->h.magic != MB_DQ_MAGIC_GROUP) return 1;
    pthread_mutex_lock(&g->lock);
    if (g->count <= 0) {
        pthread_mutex_unlock(&g->lock);
        return 0;
    }
    if (timeout == MB_DISPATCH_TIME_NOW) {
        pthread_mutex_unlock(&g->lock);
        return 1;
    }
    if (timeout == MB_DISPATCH_TIME_FOREVER) {
        while (g->count > 0) pthread_cond_wait(&g->cond, &g->lock);
    } else {
        struct timespec ts;
        mb_dq_timespec_abs(timeout, &ts);
        int rc = 0;
        while (g->count > 0 && rc != ETIMEDOUT)
            rc = pthread_cond_timedwait(&g->cond, &g->lock, &ts);
        if (g->count > 0) {
            pthread_mutex_unlock(&g->lock);
            return 1;
        }
    }
    pthread_mutex_unlock(&g->lock);
    return 0;
}

uint64_t mb_dispatch_group_enter(uint64_t handle) {
    dispatch_api_enter();
    dq_group_enter_obj(dq_group_for(handle));
    return 0;
}

uint64_t mb_dispatch_group_leave(uint64_t handle) {
    dispatch_api_enter();
    dq_group_leave_obj(dq_group_for(handle));
    return 0;
}

uint64_t mb_dispatch_group_wait(uint64_t handle, uint64_t timeout) {
    dispatch_api_enter();
    return (uint64_t)dq_group_wait_obj(dq_group_for(handle), timeout);
}

uint64_t mb_dispatch_group_notify(uint64_t handle, uint64_t queue,
                                  uint64_t block) {
    dispatch_api_enter();
    mb_dq_group *g = dq_group_for(handle);
    mb_dq_queue *q = dq_queue_for(queue);
    if (!g || !q || !block) return 0;
    mb_dq_job *j = dq_job_new_block(block, 1, 0, 0);
    if (!j) return 0;
    mb_dq_notify *n = (mb_dq_notify *)calloc(1, sizeof(*n));
    if (!n) { dq_job_finish(j); return 0; }
    n->queue = q;
    n->job = j;
    pthread_mutex_lock(&g->lock);
    if (g->count == 0) {
        pthread_mutex_unlock(&g->lock);
        dq_submit_job(q, j);
        free(n);
        return 0;
    }
    n->next = g->notifies;
    g->notifies = n;
    pthread_mutex_unlock(&g->lock);
    return 0;
}

uint64_t mb_dispatch_group_notify_f(uint64_t handle, uint64_t queue,
                                    uint64_t context, uint64_t fn) {
    dispatch_api_enter();
    mb_dq_group *g = dq_group_for(handle);
    mb_dq_queue *q = dq_queue_for(queue);
    if (!g || !q || !fn) return 0;
    mb_dq_job *j = dq_job_new(fn, context, 0);
    if (!j) return 0;
    mb_dq_notify *n = (mb_dq_notify *)calloc(1, sizeof(*n));
    if (!n) { dq_job_finish(j); return 0; }
    n->queue = q;
    n->job = j;
    pthread_mutex_lock(&g->lock);
    if (g->count == 0) {
        pthread_mutex_unlock(&g->lock);
        dq_submit_job(q, j);
        free(n);
        return 0;
    }
    n->next = g->notifies;
    g->notifies = n;
    pthread_mutex_unlock(&g->lock);
    return 0;
}

uint64_t mb_dispatch_group_async(uint64_t ghandle, uint64_t qhandle,
                                 uint64_t block) {
    dispatch_api_enter();
    mb_dq_group *g = dq_group_for(ghandle);
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!g || !q || !block) return 0;
    mb_dq_job *j = dq_job_new_block(block, 1, 0, 0);
    if (!j) return 0;
    j->group = g;
    dq_group_enter_obj(g);
    dq_submit_job(q, j);
    return 0;
}

uint64_t mb_dispatch_group_async_f(uint64_t ghandle, uint64_t qhandle,
                                   uint64_t context, uint64_t fn) {
    dispatch_api_enter();
    mb_dq_group *g = dq_group_for(ghandle);
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!g || !q || !fn) return 0;
    mb_dq_job *j = dq_job_new(fn, context, 0);
    if (!j) return 0;
    j->group = g;
    dq_group_enter_obj(g);
    dq_submit_job(q, j);
    return 0;
}

/* ---------------------------------------------------------------- queues */

uint64_t mb_dispatch_queue_create(uint64_t label, uint64_t attr) {
    dispatch_api_enter();
    int kind = MB_DQ_SERIAL;
    if (attr && attr == (uint64_t)(uintptr_t)&g_attr_concurrent)
        kind = MB_DQ_CONCURRENT;
    mb_dq_queue *q = dq_queue_alloc(kind, (const char *)(uintptr_t)label,
                                    MB_DQ_POOL_WORKERS);
    if (!q) return 0;
    __sync_add_and_fetch(&g_test_queue_count, 1);
    return (uint64_t)(uintptr_t)q;
}

uint64_t mb_dispatch_queue_create_internal(int max_concurrent) {
    dq_ensure_init();
    int kind = max_concurrent <= 1 ? MB_DQ_SERIAL : MB_DQ_CONCURRENT;
    mb_dq_queue *q = dq_queue_alloc(kind, "mb.nsoperationqueue",
                                    max_concurrent > 0 ? max_concurrent
                                                       : MB_DQ_POOL_WORKERS);
    if (!q) return 0;
    return (uint64_t)(uintptr_t)q;
}

uint64_t mb_dispatch_get_main_queue(void) {
    dispatch_api_enter();
    return (uint64_t)(uintptr_t)g_main_queue;
}

uint64_t mb_dispatch_get_global_queue(uint64_t identifier, uint64_t flags) {
    dispatch_api_enter();
    (void)identifier;
    (void)flags;
    return (uint64_t)(uintptr_t)g_global_queue;
}

uint64_t mb_dispatch_queue_get_label(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(handle);
    return (uint64_t)(uintptr_t)(q && q->label ? q->label : "");
}

uint64_t mb_dispatch_set_target_queue(uint64_t object, uint64_t target) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(object);
    mb_dq_queue *t = dq_queue_for(target);
    if (q && t) {
        if (q == t) return 0;
        pthread_mutex_lock(&q->lock);
        q->target = t;
        pthread_cond_broadcast(&q->cond);
        pthread_mutex_unlock(&q->lock);
        return 0;
    }
    /* source target queue */
    mb_dq_source *s = (mb_dq_source *)(uintptr_t)object;
    if (s && s->h.magic == MB_DQ_MAGIC_SOURCE && t) {
        pthread_mutex_lock(&s->lock);
        s->queue = t;
        pthread_mutex_unlock(&s->lock);
        return 0;
    }
    return 0;
}

uint64_t mb_dispatch_async(uint64_t qhandle, uint64_t block) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!q || !block) return 0;
    mb_dq_job *j = dq_job_new_block(block, 1, 0, 0);
    if (!j) return 0;
    dq_submit_job(q, j);
    return 0;
}

uint64_t mb_dispatch_async_f(uint64_t qhandle, uint64_t context,
                             uint64_t fn) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!q || !fn) return 0;
    mb_dq_job *j = dq_job_new(fn, context, 0);
    if (!j) return 0;
    dq_submit_job(q, j);
    return 0;
}

uint64_t mb_dispatch_sync(uint64_t qhandle, uint64_t block) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!q || !block) return 0;
    mb_dq_job *j = dq_job_new_block(block, 0, 0, 0);
    if (!j) return 0;
    mb_dq_wait w;
    dq_wait_init(&w);
    j->wait = &w;
    dq_submit_job(q, j);
    dq_wait_wait(&w);
    dq_wait_destroy(&w);
    return 0;
}

uint64_t mb_dispatch_sync_f(uint64_t qhandle, uint64_t context,
                            uint64_t fn) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!q || !fn) return 0;
    mb_dq_job *j = dq_job_new(fn, context, 0);
    if (!j) return 0;
    mb_dq_wait w;
    dq_wait_init(&w);
    j->wait = &w;
    dq_submit_job(q, j);
    dq_wait_wait(&w);
    dq_wait_destroy(&w);
    return 0;
}

/* ---------------------------------------------------------------- after */

typedef struct {
    mb_dq_queue *queue;
    mb_dq_job *job;
    uint64_t deadline;
} mb_dq_after_arg;

static void *dq_after_thread(void *p) {
    mb_dq_after_arg *a = (mb_dq_after_arg *)p;
    if (!a) return NULL;
    uint64_t now = (uint64_t)mb_dq_now_ns();
    if (a->deadline > now) mb_dq_sleep_until(a->deadline);
    dq_submit_job(a->queue, a->job);
    free(a);
    return NULL;
}

static uint64_t dq_dispatch_after(uint64_t when, uint64_t qhandle,
                                  mb_dq_job *j) {
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!q || !j) { dq_job_finish(j); return 0; }
    if (when == MB_DISPATCH_TIME_FOREVER) {
        dq_job_finish(j);
        return 0;
    }
    uint64_t deadline = when == MB_DISPATCH_TIME_NOW
                            ? (uint64_t)mb_dq_now_ns()
                            : when;
    uint64_t now = (uint64_t)mb_dq_now_ns();
    if (deadline <= now) {
        dq_submit_job(q, j);
        return 0;
    }
    mb_dq_after_arg *a = (mb_dq_after_arg *)calloc(1, sizeof(*a));
    if (!a) { dq_job_finish(j); return 0; }
    a->queue = q;
    a->job = j;
    a->deadline = deadline;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    if (pthread_create(&th, &attr, dq_after_thread, a) != 0) {
        free(a);
        dq_job_finish(j);
    }
    pthread_attr_destroy(&attr);
    return 0;
}

uint64_t mb_dispatch_after(uint64_t when, uint64_t qhandle, uint64_t block) {
    dispatch_api_enter();
    if (!block) return 0;
    mb_dq_job *j = dq_job_new_block(block, 1, 0, 0);
    if (!j) return 0;
    return dq_dispatch_after(when, qhandle, j);
}

uint64_t mb_dispatch_after_f(uint64_t when, uint64_t qhandle, uint64_t context,
                             uint64_t fn) {
    dispatch_api_enter();
    if (!fn) return 0;
    mb_dq_job *j = dq_job_new(fn, context, 0);
    if (!j) return 0;
    return dq_dispatch_after(when, qhandle, j);
}

/* ---------------------------------------------------------------- apply */

static uint64_t dq_apply_jobs(uint64_t iterations, uint64_t qhandle,
                               uint64_t fn, uint64_t context,
                               uint64_t block, int use_block) {
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!q || iterations == 0) return 0;
    mb_dq_group *g = dq_group_create_obj();
    if (!g) return 0;
    void *shared = NULL;
    int shared_own = 0;
    if (use_block) {
        shared = dq_block_copy((void *)(uintptr_t)block);
        shared_own = shared != NULL && dq_blocks_available();
        if (!shared) shared = (void *)(uintptr_t)block;
    }
    for (uint64_t i = 0; i < iterations; i++) {
        mb_dq_job *j = NULL;
        if (use_block) {
            j = dq_job_new(0, 0, i);
            if (j) { j->block = shared; j->own_block = 0; }
        } else {
            j = dq_job_new(fn, context, i);
        }
        if (!j) continue;
        j->group = g;
        dq_group_enter_obj(g);
        dq_submit_job(q, j);
    }
    dq_group_wait_obj(g, MB_DISPATCH_TIME_FOREVER);
    if (shared_own) dq_block_release(shared);
    return 0;
}

uint64_t mb_dispatch_apply(uint64_t iterations, uint64_t qhandle,
                           uint64_t block) {
    dispatch_api_enter();
    if (!block) return 0;
    return dq_apply_jobs(iterations, qhandle, 0, 0, block, 1);
}

uint64_t mb_dispatch_apply_f(uint64_t iterations, uint64_t qhandle,
                             uint64_t context, uint64_t fn) {
    dispatch_api_enter();
    if (!fn) return 0;
    return dq_apply_jobs(iterations, qhandle, fn, context, 0, 0);
}

/* ---------------------------------------------------------------- once */

static uint64_t dq_dispatch_once(uint64_t pred_addr, uint64_t fn,
                                  uint64_t context, uint64_t block,
                                  int use_block) {
    dispatch_api_enter();
    if (!pred_addr) return 0;
    volatile uint64_t *pred = (volatile uint64_t *)(uintptr_t)pred_addr;
    pthread_mutex_lock(&g_once_lock);
    for (;;) {
        uint64_t v = *pred;
        if (v == 2) {
            pthread_mutex_unlock(&g_once_lock);
            return 0;
        }
        if (v == 1) {
            pthread_cond_wait(&g_once_cond, &g_once_lock);
            continue;
        }
        break;
    }
    *pred = 1;
    pthread_mutex_unlock(&g_once_lock);

    if (use_block) {
        if (block) {
            mb_dq_job *j = dq_job_new_block(block, 1, 0, 0);
            if (j) dq_run_job_blocking(j);
        }
    } else if (fn) {
        mb_dq_job *j = dq_job_new(fn, context, 0);
        if (j) dq_run_job_blocking(j);
    }

    pthread_mutex_lock(&g_once_lock);
    *pred = 2;
    pthread_cond_broadcast(&g_once_cond);
    pthread_mutex_unlock(&g_once_lock);
    return 0;
}

uint64_t mb_dispatch_once(uint64_t predicate, uint64_t block) {
    return dq_dispatch_once(predicate, 0, 0, block, 1);
}

uint64_t mb_dispatch_once_f(uint64_t predicate, uint64_t context,
                            uint64_t fn) {
    return dq_dispatch_once(predicate, fn, context, 0, 0);
}

/* -------------------------------------------------------------- sources */

static mb_dq_source *dq_source_for(uint64_t handle) {
    mb_dq_source *s = (mb_dq_source *)(uintptr_t)handle;
    if (!s || s->h.magic != MB_DQ_MAGIC_SOURCE) return NULL;
    return s;
}

static void *dq_timer_thread(void *p) {
    mb_dq_source *s = (mb_dq_source *)p;
    for (;;) {
        uint64_t deadline = 0, interval = 0;
        pthread_mutex_lock(&s->lock);
        while (!s->canceled &&
               (s->suspended > 0 || !s->armed || s->next_fire == MB_DISPATCH_TIME_FOREVER))
            pthread_cond_wait(&s->cond, &s->lock);
        if (s->canceled) { pthread_mutex_unlock(&s->lock); break; }
        deadline = s->next_fire;
        interval = s->interval;
        pthread_mutex_unlock(&s->lock);

        uint64_t now = (uint64_t)mb_dq_now_ns();
        if (deadline > now) mb_dq_sleep_until(deadline);

        pthread_mutex_lock(&s->lock);
        if (s->canceled) { pthread_mutex_unlock(&s->lock); break; }
        if (s->suspended > 0 || !s->armed || s->next_fire != deadline) {
            pthread_mutex_unlock(&s->lock);
            continue;
        }
        mb_dq_job *j = NULL;
        if (s->handler_block) {
            void *hb = dq_block_copy(s->handler_block);
            j = dq_job_new(0, 0, 0);
            if (j) {
                j->block = hb ? hb : s->handler_block;
                j->own_block = hb != NULL && dq_blocks_available();
            }
        } else if (s->handler_fn) {
            j = dq_job_new(s->handler_fn, (uint64_t)(uintptr_t)s->h.context, 0);
        }
        if (j) j->guard = s;
        mb_dispatch_queue_t tq = s->queue;
        if (interval == 0 || interval == MB_DISPATCH_TIME_FOREVER) {
            s->armed = 0;
        } else {
            uint64_t next = deadline + interval;
            now = (uint64_t)mb_dq_now_ns();
            if (next <= now) next = now + interval;
            s->next_fire = next;
        }
        pthread_mutex_unlock(&s->lock);
        if (j) {
            mb_dq_queue *q = dq_queue_for((uint64_t)(uintptr_t)tq);
            if (q) dq_submit_job(q, j);
            else dq_job_finish(j);
        }
    }
    return NULL;
}

static void dq_source_ensure_thread(mb_dq_source *s) {
    if (s->thread_started) return;
    s->thread_started = 1;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&s->thread, &attr, dq_timer_thread, s) != 0)
        s->thread_started = 0;
    pthread_attr_destroy(&attr);
}

uint64_t mb_dispatch_source_create(uint64_t type, uint64_t handle,
                                    uint64_t mask, uint64_t qhandle) {
    dispatch_api_enter();
    (void)handle;
    (void)mask;
    if (type != (uint64_t)(uintptr_t)&g_source_timer) {
        errno = ENOTSUP;
        return 0;
    }
    mb_dq_queue *q = dq_queue_for(qhandle);
    if (!q) q = g_global_queue;
    mb_dq_source *s = (mb_dq_source *)calloc(1, sizeof(*s));
    if (!s) return 0;
    s->h.magic = MB_DQ_MAGIC_SOURCE;
    s->h.refs = 1;
    s->queue = (mb_dispatch_queue_t)q;
    s->suspended = 1; /* created suspended; dispatch_resume activates */
    s->interval = MB_DISPATCH_TIME_FOREVER;
    s->next_fire = MB_DISPATCH_TIME_FOREVER;
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cond, NULL);
    return (uint64_t)(uintptr_t)s;
}

uint64_t mb_dispatch_source_set_timer(uint64_t handle, uint64_t start,
                                       uint64_t interval, uint64_t leeway) {
    dispatch_api_enter();
    mb_dq_source *s = dq_source_for(handle);
    if (!s) return 0;
    (void)leeway;
    pthread_mutex_lock(&s->lock);
    s->start = start;
    s->interval = interval;
    uint64_t now = (uint64_t)mb_dq_now_ns();
    if (start == MB_DISPATCH_TIME_NOW) s->next_fire = now;
    else s->next_fire = start;
    s->armed = 1;
    if (s->thread_started) pthread_cond_broadcast(&s->cond);
    else if (s->suspended == 0) dq_source_ensure_thread(s);
    pthread_mutex_unlock(&s->lock);
    return 0;
}

uint64_t mb_dispatch_source_set_event_handler(uint64_t handle,
                                                uint64_t block) {
    dispatch_api_enter();
    mb_dq_source *s = dq_source_for(handle);
    if (!s) return 0;
    void *old = NULL;
    int old_own = 0;
    void *newb = dq_block_copy((void *)(uintptr_t)block);
    int new_own = newb != NULL && dq_blocks_available();
    if (!newb) newb = (void *)(uintptr_t)block;
    pthread_mutex_lock(&s->lock);
    old = s->handler_block;
    old_own = s->handler_block_owned;
    s->handler_block = newb;
    s->handler_block_owned = new_own;
    s->handler_fn = 0;
    pthread_mutex_unlock(&s->lock);
    if (old && old_own) dq_block_release(old);
    return 0;
}

uint64_t mb_dispatch_source_set_event_handler_f(uint64_t handle,
                                                  uint64_t fn) {
    dispatch_api_enter();
    mb_dq_source *s = dq_source_for(handle);
    if (!s) return 0;
    void *old = NULL;
    int old_own = 0;
    pthread_mutex_lock(&s->lock);
    old = s->handler_block;
    old_own = s->handler_block_owned;
    s->handler_block = NULL;
    s->handler_block_owned = 0;
    s->handler_fn = fn;
    pthread_mutex_unlock(&s->lock);
    if (old && old_own) dq_block_release(old);
    return 0;
}

uint64_t mb_dispatch_source_cancel(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_source *s = dq_source_for(handle);
    if (!s) return 0;
    pthread_mutex_lock(&s->lock);
    s->canceled = 1;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return 0;
}

uint64_t mb_dispatch_source_testcancel(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_source *s = dq_source_for(handle);
    return (uint64_t)(s && s->canceled ? 1 : 0);
}

uint64_t mb_dispatch_suspend(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(handle);
    if (q) {
        pthread_mutex_lock(&q->lock);
        q->suspended++;
        pthread_mutex_unlock(&q->lock);
        return 0;
    }
    mb_dq_source *s = dq_source_for(handle);
    if (s) {
        pthread_mutex_lock(&s->lock);
        s->suspended++;
        pthread_mutex_unlock(&s->lock);
    }
    return 0;
}

uint64_t mb_dispatch_resume(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(handle);
    if (q) {
        pthread_mutex_lock(&q->lock);
        if (q->suspended > 0) q->suspended--;
        if (q->suspended == 0 && q->kind == MB_DQ_SERIAL)
            pthread_cond_broadcast(&q->cond);
        int flush = q->suspended == 0 && q->kind == MB_DQ_CONCURRENT;
        pthread_mutex_unlock(&q->lock);
        if (flush) {
            pthread_mutex_lock(&q->lock);
            while (!q->suspended && q->pending_head &&
                   q->active < q->max_concurrent) {
                mb_dq_job *nj = q->pending_head;
                q->pending_head = nj->next;
                if (!q->pending_head) q->pending_tail = NULL;
                nj->next = NULL;
                nj->queue = q;
                q->active++;
                pthread_mutex_lock(&g_pool_lock);
                if (g_ready_tail) g_ready_tail->next = nj;
                else g_ready_head = nj;
                g_ready_tail = nj;
                pthread_cond_signal(&g_pool_cond);
                pthread_mutex_unlock(&g_pool_lock);
            }
            pthread_mutex_unlock(&q->lock);
        }
        return 0;
    }
    mb_dq_source *s = dq_source_for(handle);
    if (s) {
        pthread_mutex_lock(&s->lock);
        if (s->suspended > 0) s->suspended--;
        if (s->suspended == 0) {
            if (!s->thread_started && s->armed) dq_source_ensure_thread(s);
            pthread_cond_broadcast(&s->cond);
        }
        pthread_mutex_unlock(&s->lock);
    }
    return 0;
}

/* ------------------------------------------------------------- main pump */

uint64_t mb_dispatch_set_context(uint64_t handle, uint64_t context) {
    dispatch_api_enter();
    mb_dq_obj *o = (mb_dq_obj *)(uintptr_t)handle;
    if (o && (o->magic == MB_DQ_MAGIC_Q || o->magic == MB_DQ_MAGIC_SEMA ||
              o->magic == MB_DQ_MAGIC_GROUP || o->magic == MB_DQ_MAGIC_SOURCE))
        o->context = (void *)(uintptr_t)context;
    return 0;
}

uint64_t mb_dispatch_get_context(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_obj *o = (mb_dq_obj *)(uintptr_t)handle;
    if (o && (o->magic == MB_DQ_MAGIC_Q || o->magic == MB_DQ_MAGIC_SEMA ||
              o->magic == MB_DQ_MAGIC_GROUP || o->magic == MB_DQ_MAGIC_SOURCE))
        return (uint64_t)(uintptr_t)o->context;
    return 0;
}

uint64_t mb_dispatch_retain(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_obj *o = (mb_dq_obj *)(uintptr_t)handle;
    if (o && (o->magic == MB_DQ_MAGIC_Q || o->magic == MB_DQ_MAGIC_SEMA ||
              o->magic == MB_DQ_MAGIC_GROUP || o->magic == MB_DQ_MAGIC_SOURCE))
        __sync_add_and_fetch(&o->refs, 1);
    return handle;
}

uint64_t mb_dispatch_release(uint64_t handle) {
    dispatch_api_enter();
    mb_dq_obj *o = (mb_dq_obj *)(uintptr_t)handle;
    if (o && (o->magic == MB_DQ_MAGIC_Q || o->magic == MB_DQ_MAGIC_SEMA ||
              o->magic == MB_DQ_MAGIC_GROUP || o->magic == MB_DQ_MAGIC_SOURCE)) {
        int r = __sync_sub_and_fetch(&o->refs, 1);
        /* Objects are process-lifetime: workers may still reference them. */
        (void)r;
    }
    return 0;
}

int mb_dispatch_main_queue_pump(void) {
    dispatch_api_enter();
    mb_dq_queue *q = g_main_queue;
    if (!q) return 0;
    mb_dq_job *list = NULL;
    pthread_mutex_lock(&q->lock);
    if (q->suspended == 0) {
        list = q->head;
        q->head = q->tail = NULL;
    }
    pthread_mutex_unlock(&q->lock);
    int n = 0;
    while (list) {
        mb_dq_job *j = list;
        list = j->next;
        j->next = NULL;
        dq_run_job_blocking(j);
        n++;
    }
    return n;
}

uint64_t mb_dispatch_main(void) {
    dispatch_api_enter();
    for (;;) {
        int n = mb_dispatch_main_queue_pump();
        if (n == 0) break;
    }
    return 0;
}

/* ------------------------------------------------------------------ time */

uint64_t mb_dispatch_time(uint64_t when, int64_t delta) {
    dispatch_api_enter();
    if (when == MB_DISPATCH_TIME_FOREVER) return MB_DISPATCH_TIME_FOREVER;
    uint64_t base = when == MB_DISPATCH_TIME_NOW
                        ? (uint64_t)mb_dq_now_ns()
                        : when;
    if (delta < 0) {
        uint64_t d = (uint64_t)(-delta);
        return base > d ? base - d : 0;
    }
    return base + (uint64_t)delta;
}

uint64_t mb_dispatch_walltime(uint64_t when, int64_t delta) {
    return mb_dispatch_time(when, delta);
}

/* --------------------------------------------------------- NSOperation API */

int mb_dispatch_submit_guest(uint64_t qhandle, uint64_t fn, uint64_t x0,
                             uint64_t x1, void (*done)(void *), void *ctx) {
    dispatch_api_enter();
    mb_dq_queue *q = dq_queue_for(qhandle);
    mb_dq_job *j = dq_job_new(fn, x0, x1);
    if (!j) return 0;
    j->done_fn = done;
    j->done_ctx = ctx;
    if (!q) { dq_job_finish(j); return 0; }
    dq_submit_job(q, j);
    return 1;
}

long mb_dispatch_test_queue_count(void) { return g_test_queue_count; }
long mb_dispatch_test_nsop_completed(void) { return g_test_nsop_completed; }
long mb_dispatch_test_nsopqueue_count(void) { return g_test_nsopqueue_count; }
int mb_dispatch_test_blocks_available(void) { return dq_blocks_available(); }

/* NSOperationQueue file calls these internal updaters. */
void mb_dispatch_test_note_nsop_completed(void) {
    __sync_add_and_fetch(&g_test_nsop_completed, 1);
}
void mb_dispatch_test_note_nsopqueue(void) {
    __sync_add_and_fetch(&g_test_nsopqueue_count, 1);
}

/* ----------------------------------------------------------- symbol table */

typedef struct { const char *name; void *fn; } mb_dq_sym_t;

#define DF(name, fn) { name, (void *)(fn) }

static const mb_dq_sym_t g_dq_syms[] = {
    DF("_dispatch_queue_create", mb_dispatch_queue_create),
    DF("_dispatch_get_main_queue", mb_dispatch_get_main_queue),
    DF("_dispatch_get_global_queue", mb_dispatch_get_global_queue),
    DF("_dispatch_queue_get_label", mb_dispatch_queue_get_label),
    DF("_dispatch_async", mb_dispatch_async),
    DF("_dispatch_async_f", mb_dispatch_async_f),
    DF("_dispatch_sync", mb_dispatch_sync),
    DF("_dispatch_sync_f", mb_dispatch_sync_f),
    DF("_dispatch_after", mb_dispatch_after),
    DF("_dispatch_after_f", mb_dispatch_after_f),
    DF("_dispatch_once", mb_dispatch_once),
    DF("_dispatch_once_f", mb_dispatch_once_f),
    DF("_dispatch_apply", mb_dispatch_apply),
    DF("_dispatch_apply_f", mb_dispatch_apply_f),
    DF("_dispatch_semaphore_create", mb_dispatch_semaphore_create),
    DF("_dispatch_semaphore_wait", mb_dispatch_semaphore_wait),
    DF("_dispatch_semaphore_signal", mb_dispatch_semaphore_signal),
    DF("_dispatch_group_create", mb_dispatch_group_create),
    DF("_dispatch_group_enter", mb_dispatch_group_enter),
    DF("_dispatch_group_leave", mb_dispatch_group_leave),
    DF("_dispatch_group_wait", mb_dispatch_group_wait),
    DF("_dispatch_group_notify", mb_dispatch_group_notify),
    DF("_dispatch_group_notify_f", mb_dispatch_group_notify_f),
    DF("_dispatch_group_async", mb_dispatch_group_async),
    DF("_dispatch_group_async_f", mb_dispatch_group_async_f),
    DF("_dispatch_source_create", mb_dispatch_source_create),
    DF("_dispatch_source_set_timer", mb_dispatch_source_set_timer),
    DF("_dispatch_source_set_event_handler",
       mb_dispatch_source_set_event_handler),
    DF("_dispatch_source_set_event_handler_f",
       mb_dispatch_source_set_event_handler_f),
    DF("_dispatch_source_cancel", mb_dispatch_source_cancel),
    DF("_dispatch_source_testcancel", mb_dispatch_source_testcancel),
    DF("_dispatch_suspend", mb_dispatch_suspend),
    DF("_dispatch_resume", mb_dispatch_resume),
    DF("_dispatch_set_target_queue", mb_dispatch_set_target_queue),
    DF("_dispatch_set_context", mb_dispatch_set_context),
    DF("_dispatch_get_context", mb_dispatch_get_context),
    DF("_dispatch_retain", mb_dispatch_retain),
    DF("_dispatch_release", mb_dispatch_release),
    DF("_dispatch_main", mb_dispatch_main),
    DF("_dispatch_time", mb_dispatch_time),
    DF("_dispatch_walltime", mb_dispatch_walltime),
    DF("_mb_dispatch_main_queue_pump", mb_dispatch_main_queue_pump),
    DF("_mb_dispatch_test_queue_count", mb_dispatch_test_queue_count),
    DF("_mb_dispatch_test_nsop_completed", mb_dispatch_test_nsop_completed),
    DF("_mb_dispatch_test_nsopqueue_count", mb_dispatch_test_nsopqueue_count),
    DF("_mb_dispatch_test_blocks_available",
       mb_dispatch_test_blocks_available),
    { NULL, NULL }
};

/* NSOperation class lookup is implemented in src/foundation/
 * ns_operation_queue.c (returns a class or metaclass pointer for
 * _OBJC_CLASS_$_NSOperation[Queue] / _OBJC_METACLASS_$_NSOperation[Queue]). */

void *mb_dispatch_shim_lookup(const char *name) {
    if (!name) return NULL;
    if (strcmp(name, "_dispatch_queue_attr_concurrent") == 0 ||
        strcmp(name, "__dispatch_queue_attr_concurrent") == 0)
        return (void *)&g_attr_concurrent;
    if (strcmp(name, "_dispatch_source_type_timer") == 0 ||
        strcmp(name, "__dispatch_source_type_timer") == 0)
        return (void *)&g_source_timer;
    if (strncmp(name, "_OBJC_CLASS_$_NSOperation",
                sizeof("_OBJC_CLASS_$_NSOperation") - 1) == 0 ||
        strncmp(name, "_OBJC_METACLASS_$_NSOperation",
                sizeof("_OBJC_METACLASS_$_NSOperation") - 1) == 0) {
        void *c = mb_dispatch_nsoperation_lookup(name);
        if (c) return c;
    }
    for (size_t i = 0; g_dq_syms[i].name; i++)
        if (strcmp(g_dq_syms[i].name, name) == 0)
            return g_dq_syms[i].fn;
    return NULL;
}

int mb_dispatch_shim_call(void *fn, const uint64_t args[6], uint64_t *ret) {
    if (!fn) return 0;
    for (size_t i = 0; g_dq_syms[i].name; i++) {
        if (g_dq_syms[i].fn == fn) {
            typedef uint64_t (*gen6_t)(uint64_t, uint64_t, uint64_t,
                                       uint64_t, uint64_t, uint64_t);
            gen6_t f;
            memcpy(&f, &g_dq_syms[i].fn, sizeof(f));
            *ret = f(args[0], args[1], args[2], args[3], args[4], args[5]);
            return 1;
        }
    }
    return 0;
}
