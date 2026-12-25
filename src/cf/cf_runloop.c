/*
 * cf_runloop.c — single-threaded CFRunLoop for MacBridge (agent D, T4).
 *
 * One main-thread run loop owns the wait. It polls the X11 connection fd and
 * AppKit's fd registrations (mb_cf_runloop_add_fd), in-process run-loop
 * sources, timers and a non-blocking self-pipe used by Stop/WakeUp. No
 * pthread dependency: the fallback is a main-thread loop, as selected in the
 * design. Source/timer callbacks are host-function pointers (AppKit uses
 * them host-side); guest-supplied callback functions would need ARM64
 * re-entry and are deferred.
 */
#define _GNU_SOURCE
#define MB_CF_IMPL
#include "../mb_cf.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MB_RL_MAX_FDS 32

typedef struct mb_rl_fd_s {
    int used;
    int fd;
    short events;
    MBRunLoopFDCallBack callback;
    void *info;
} rl_fd_t;

struct __CFRunLoop {
    mb_cf_header_t hdr;
    volatile int stop_requested;
    volatile int waiting;
    int wake_pipe[2];
    CFRunLoopSourceRef *sources;
    size_t nsources, source_cap;
    CFRunLoopTimerRef *timers;
    size_t ntimers, timer_cap;
    rl_fd_t fds[MB_RL_MAX_FDS];
};

struct __CFRunLoopSource {
    mb_cf_header_t hdr;
    CFRunLoopSourceContext ctx;
    void *info;
    int info_owned;
    CFStringRef mode;
    CFIndex order;
    int valid;
    int registered;
    int signaled;
    CFRunLoopRef rl;
};

struct __CFRunLoopTimer {
    mb_cf_header_t hdr;
    CFRunLoopTimerCallBack callout;
    void *info;
    int info_owned;
    CFRunLoopTimerReleaseCallBack info_release;
    CFStringRef mode;
    uint64_t deadline_ms;
    uint64_t interval_ms;
    int valid;
    int registered;
    CFRunLoopRef rl;
};

/* Mode strings are static CFString objects; the public data symbols are
 * pointers to them. They are immortal (CFRelease never frees them). */
static struct __CFString g_default_mode = {
    { MB_CF_MAGIC, MB_CF_KIND_STRING, 0x40000000U, MB_CF_FLAG_IMMORTAL },
    (char *)"kCFRunLoopDefaultMode", 21, 21
};
static struct __CFString g_common_modes = {
    { MB_CF_MAGIC, MB_CF_KIND_STRING, 0x40000000U, MB_CF_FLAG_IMMORTAL },
    (char *)"kCFRunLoopCommonModes", 21, 21
};

const CFStringRef kCFRunLoopDefaultMode = &g_default_mode;
const CFStringRef kCFRunLoopCommonModes = &g_common_modes;

static CFRunLoopRef g_runloop;

/* CFRunLoopRef is a pointer to const (Apple-style); internal mutators need
 * the mutable singleton. */
static struct __CFRunLoop *rl_mut(CFRunLoopRef rl) {
    return (struct __CFRunLoop *)(uintptr_t)rl;
}

static uint64_t mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

CFAbsoluteTime CFAbsoluteTimeGetCurrent(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0.0;
    return (double)(ts.tv_sec - 978307200LL) + (double)ts.tv_nsec / 1000000000.0;
}

static int mode_is(const CFStringRef a, const CFStringRef b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    return CFEqual(a, b) ? 1 : 0;
}

static int mode_matches(CFStringRef source_mode, CFStringRef run_mode) {
    if (!run_mode) run_mode = kCFRunLoopDefaultMode;
    if (!source_mode) source_mode = kCFRunLoopDefaultMode;
    if (mode_is(run_mode, kCFRunLoopCommonModes))
        run_mode = kCFRunLoopDefaultMode;
    if (mode_is(source_mode, kCFRunLoopCommonModes)) return 1;
    return mode_is(source_mode, run_mode) ? 1 : 0;
}

static void rl_wake(CFRunLoopRef rl) {
    if (!rl || rl->wake_pipe[1] < 0) return;
    char b = 0;
    ssize_t r = write(rl->wake_pipe[1], &b, 1);
    (void)r;
}

static void rl_drain_wake(CFRunLoopRef rl) {
    if (!rl || rl->wake_pipe[0] < 0) return;
    char buf[64];
    while (read(rl->wake_pipe[0], buf, sizeof(buf)) > 0) { }
}

CFRunLoopRef CFRunLoopGetCurrent(void) {
    if (g_runloop) return g_runloop;
    struct __CFRunLoop *rl =
        (struct __CFRunLoop *)mb_cf_alloc(MB_CF_KIND_RUNLOOP, sizeof(*rl));
    if (!rl) { mb_cf_set_error("out of memory"); return NULL; }
    rl->hdr.flags |= MB_CF_FLAG_IMMORTAL;
    rl->wake_pipe[0] = -1;
    rl->wake_pipe[1] = -1;
    if (pipe(rl->wake_pipe) == 0) {
        for (int i = 0; i < 2; i++) {
            int fl = fcntl(rl->wake_pipe[i], F_GETFL, 0);
            if (fl >= 0) fcntl(rl->wake_pipe[i], F_SETFL, fl | O_NONBLOCK);
            int fdfl = fcntl(rl->wake_pipe[i], F_GETFD, 0);
            if (fdfl >= 0) fcntl(rl->wake_pipe[i], F_SETFD, fdfl | FD_CLOEXEC);
        }
    }
    g_runloop = rl;
    return rl;
}

CFRunLoopRef CFRunLoopGetMain(void) {
    return CFRunLoopGetCurrent();
}

void mb_cf_runloop_init(void) {
    (void)CFRunLoopGetCurrent();
}

void mb_cf_runloop_free(void *rl) {
    (void)rl; /* process-wide singleton, immortal */
}

static int rl_add_ptr(void ***array, size_t *count, size_t *cap, void *item) {
    if (*count == *cap) {
        size_t ncap = *cap ? *cap * 2 : 8;
        void **n = (void **)realloc(*array, ncap * sizeof(void *));
        if (!n) return -1;
        *array = n;
        *cap = ncap;
    }
    (*array)[(*count)++] = item;
    return 0;
}

static void rl_remove_ptr(void **array, size_t *count, void *item) {
    for (size_t i = 0; i < *count; i++) {
        if (array[i] == item) {
            memmove(&array[i], &array[i + 1], (*count - i - 1) * sizeof(void *));
            (*count)--;
            return;
        }
    }
}

void CFRunLoopWakeUp(CFRunLoopRef rl) {
    if (!rl) rl = CFRunLoopGetCurrent();
    rl_wake(rl);
}

void CFRunLoopStop(CFRunLoopRef rl) {
    if (!rl) rl = CFRunLoopGetCurrent();
    if (!rl) return;
    struct __CFRunLoop *r = rl_mut(rl);
    __atomic_store_n(&r->stop_requested, 1, __ATOMIC_RELEASE);
    rl_wake(rl);
}

Boolean CFRunLoopIsWaiting(CFRunLoopRef rl) {
    if (!rl) rl = CFRunLoopGetCurrent();
    if (!rl) return 0;
    struct __CFRunLoop *r = rl_mut(rl);
    return __atomic_load_n(&r->waiting, __ATOMIC_ACQUIRE);
}

static uint64_t next_timer_due(CFRunLoopRef rl, CFStringRef run_mode,
                               uint64_t now) {
    struct __CFRunLoop *r = rl_mut(rl);
    uint64_t best = UINT64_MAX;
    for (size_t i = 0; i < r->ntimers; i++) {
        struct __CFRunLoopTimer *t = (struct __CFRunLoopTimer *)r->timers[i];
        if (!t->valid || !t->registered) continue;
        if (!mode_matches(t->mode, run_mode)) continue;
        if (t->deadline_ms < now) return now;
        if (t->deadline_ms < best) best = t->deadline_ms;
    }
    return best;
}

static int fire_due_timers(CFRunLoopRef rl, CFStringRef run_mode) {
    struct __CFRunLoop *r = rl_mut(rl);
    uint64_t now = mono_ms();
    int fired = 0;
    for (size_t i = 0; i < r->ntimers; ) {
        struct __CFRunLoopTimer *t = (struct __CFRunLoopTimer *)r->timers[i];
        if (!t->valid || !t->registered || !mode_matches(t->mode, run_mode) ||
            t->deadline_ms > now) {
            i++;
            continue;
        }
        t->callout((CFRunLoopTimerRef)t, t->info);
        fired = 1;
        now = mono_ms();
        if (t->valid && t->registered) {
            if (t->interval_ms > 0) {
                t->deadline_ms += t->interval_ms;
                if (t->deadline_ms <= now) t->deadline_ms = now + t->interval_ms;
            } else {
                t->valid = 0;
                t->registered = 0;
                if (t->mode) { CFRelease(t->mode); t->mode = NULL; }
                t->rl = NULL;
            }
        }
        if (i < r->ntimers && r->timers[i] == (CFRunLoopTimerRef)t &&
            (t->valid && t->registered)) {
            i++;
        }
    }
    return fired;
}

static int fire_sources(CFRunLoopRef rl, CFStringRef run_mode) {
    struct __CFRunLoop *r = rl_mut(rl);
    int fired = 0;
    for (size_t i = 0; i < r->nsources; i++) {
        struct __CFRunLoopSource *s = (struct __CFRunLoopSource *)r->sources[i];
        if (!s->valid || !s->registered || !s->signaled) continue;
        if (!mode_matches(s->mode, run_mode)) continue;
        s->signaled = 0;
        if (s->ctx.perform) s->ctx.perform(s->info);
        fired = 1;
    }
    return fired;
}

CFRunLoopRunResult CFRunLoopRunInMode(CFStringRef mode, CFTimeInterval seconds,
                                      Boolean returnAfterSourceHandled) {
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    if (!rl) return kCFRunLoopRunFinished;
    struct __CFRunLoop *r = rl_mut(rl);
    if (!mode) mode = kCFRunLoopDefaultMode;
    int64_t run_timeout = -1;
    uint64_t run_deadline = 0;
    if (seconds >= 0.0) {
        double ms = seconds * 1000.0;
        if (ms > (double)INT64_MAX / 2.0) ms = (double)INT64_MAX / 2.0;
        run_timeout = (int64_t)ms;
        run_deadline = mono_ms() + (uint64_t)run_timeout;
    }
    if (__atomic_load_n(&r->stop_requested, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&r->stop_requested, 0, __ATOMIC_RELEASE);
        return kCFRunLoopRunStopped;
    }
    for (;;) {
        if (__atomic_load_n(&r->stop_requested, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&r->stop_requested, 0, __ATOMIC_RELEASE);
            return kCFRunLoopRunStopped;
        }
        int fired = fire_due_timers(rl, mode);
        if (fire_sources(rl, mode)) fired = 1;
        if (fired && returnAfterSourceHandled) return kCFRunLoopRunHandledSource;
        if (__atomic_load_n(&r->stop_requested, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&r->stop_requested, 0, __ATOMIC_RELEASE);
            return kCFRunLoopRunStopped;
        }

        uint64_t now = mono_ms();
        if (run_timeout >= 0 && now >= run_deadline) return kCFRunLoopRunTimedOut;

        struct pollfd pfds[2 + MB_RL_MAX_FDS];
        nfds_t nfds = 0;
        int wake_idx = -1;
        if (r->wake_pipe[0] >= 0) {
            wake_idx = (int)nfds;
            pfds[nfds].fd = r->wake_pipe[0];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        int fd_idx[MB_RL_MAX_FDS];
        for (int i = 0; i < MB_RL_MAX_FDS; i++) {
            fd_idx[i] = -1;
            if (!r->fds[i].used) continue;
            fd_idx[i] = (int)nfds;
            pfds[nfds].fd = r->fds[i].fd;
            pfds[nfds].events = r->fds[i].events;
            pfds[nfds].revents = 0;
            nfds++;
        }

        int timeout = -1;
        uint64_t due = next_timer_due(rl, mode, now);
        if (due != UINT64_MAX) {
            uint64_t wait = due > now ? due - now : 0;
            timeout = wait > (uint64_t)INT_MAX ? INT_MAX : (int)wait;
        }
        if (run_timeout >= 0) {
            uint64_t wait = run_deadline > now ? run_deadline - now : 0;
            int t = wait > (uint64_t)INT_MAX ? INT_MAX : (int)wait;
            if (timeout < 0 || t < timeout) timeout = t;
        }

        __atomic_store_n(&r->waiting, 1, __ATOMIC_RELEASE);
        int pr = poll(pfds, nfds, timeout);
        __atomic_store_n(&r->waiting, 0, __ATOMIC_RELEASE);
        if (pr < 0) {
            if (errno == EINTR) continue;
            mb_cf_set_error("CFRunLoop poll failed: %s", strerror(errno));
            return kCFRunLoopRunTimedOut;
        }
        if (wake_idx >= 0 && (pfds[wake_idx].revents & POLLIN)) rl_drain_wake(rl);
        for (int i = 0; i < MB_RL_MAX_FDS; i++) {
            if (fd_idx[i] < 0) continue;
            short rev = pfds[fd_idx[i]].revents;
            if (!rev) continue;
            rl_fd_t *e = &r->fds[i];
            if (e->used && e->callback) e->callback(e->fd, rev, e->info);
        }
        if (__atomic_load_n(&r->stop_requested, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&r->stop_requested, 0, __ATOMIC_RELEASE);
            return kCFRunLoopRunStopped;
        }
        if (run_timeout >= 0 && mono_ms() >= run_deadline)
            return kCFRunLoopRunTimedOut;
        /* loop back: fire any timers/sources that became due or were signaled */
    }
}

void CFRunLoopRun(void) {
    (void)CFRunLoopRunInMode(kCFRunLoopDefaultMode, -1.0, 0);
}

/* --------------------------------------------------- run-loop test probes */

static int g_test_source_fires;
static CFRunLoopSourceRef g_test_source;

static void rl_test_source_perform(void *info) {
    (void)info;
    g_test_source_fires++;
}

int mb_cf_runloop_test_source_arm(void) {
    CFRunLoopRef rl = CFRunLoopGetCurrent();
    if (!rl) return 0;
    if (!g_test_source) {
        CFRunLoopSourceContext ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.info = NULL;
        ctx.perform = rl_test_source_perform;
        g_test_source = CFRunLoopSourceCreate(NULL, 0, &ctx);
        if (!g_test_source) return 0;
        CFRunLoopAddSource(rl, g_test_source, kCFRunLoopDefaultMode);
    }
    CFRunLoopSourceSignal(g_test_source);
    CFRunLoopWakeUp(rl);
    return 1;
}

int mb_cf_runloop_test_source_fires(void) { return g_test_source_fires; }

int mb_cf_runloop_add_fd(CFRunLoopRef rl, int fd, short events,
                         MBRunLoopFDCallBack callback, void *info) {
    if (!rl) rl = CFRunLoopGetCurrent();
    if (!rl || fd < 0 || !callback) return -1;
    struct __CFRunLoop *r = rl_mut(rl);
    for (int i = 0; i < MB_RL_MAX_FDS; i++) {
        if (r->fds[i].used) {
            if (r->fds[i].fd == fd) return -1;
            continue;
        }
        r->fds[i].used = 1;
        r->fds[i].fd = fd;
        r->fds[i].events = events;
        r->fds[i].callback = callback;
        r->fds[i].info = info;
        rl_wake(rl);
        return 0;
    }
    return -1;
}

void mb_cf_runloop_remove_fd(CFRunLoopRef rl, int fd) {
    if (!rl) rl = CFRunLoopGetCurrent();
    if (!rl) return;
    struct __CFRunLoop *r = rl_mut(rl);
    for (int i = 0; i < MB_RL_MAX_FDS; i++) {
        if (r->fds[i].used && r->fds[i].fd == fd) {
            memset(&r->fds[i], 0, sizeof(r->fds[i]));
            rl_wake(rl);
            return;
        }
    }
}

/* ---------------------------------------------------------------- sources */

CFRunLoopSourceRef CFRunLoopSourceCreate(CFAllocatorRef allocator,
                                          CFIndex order,
                                          const CFRunLoopSourceContext *context) {
    (void)allocator;
    if (!context) { mb_cf_set_error("CFRunLoopSourceCreate: NULL context"); return NULL; }
    struct __CFRunLoopSource *s =
        (struct __CFRunLoopSource *)mb_cf_alloc(MB_CF_KIND_SOURCE, sizeof(*s));
    if (!s) { mb_cf_set_error("out of memory"); return NULL; }
    s->ctx = *context;
    s->info = context->info;
    if (context->retain) {
        s->info = (void *)(uintptr_t)context->retain(context->info);
        s->info_owned = 1;
    }
    s->order = order;
    s->valid = 1;
    return s;
}

void CFRunLoopAddSource(CFRunLoopRef rl, CFRunLoopSourceRef source,
                        CFStringRef mode) {
    if (!rl) rl = CFRunLoopGetCurrent();
    struct __CFRunLoopSource *s = (struct __CFRunLoopSource *)(uintptr_t)source;
    if (!rl || !s || CFGetTypeID(source) != MB_CF_KIND_SOURCE || !s->valid) return;
    if (s->registered) return;
    struct __CFRunLoop *r = rl_mut(rl);
    if (rl_add_ptr((void ***)&r->sources, &r->nsources, &r->source_cap, s) != 0) {
        mb_cf_set_error("CFRunLoopAddSource: out of memory");
        return;
    }
    s->mode = mode ? mode : kCFRunLoopDefaultMode;
    CFRetain(s->mode);
    s->registered = 1;
    s->rl = rl;
    if (s->ctx.schedule) s->ctx.schedule(s->info, rl, s->mode);
}

void CFRunLoopRemoveSource(CFRunLoopRef rl, CFRunLoopSourceRef source,
                           CFStringRef mode) {
    (void)mode;
    if (!rl) rl = CFRunLoopGetCurrent();
    struct __CFRunLoopSource *s = (struct __CFRunLoopSource *)(uintptr_t)source;
    if (!rl || !s || CFGetTypeID(source) != MB_CF_KIND_SOURCE || !s->registered)
        return;
    if (s->ctx.cancel) s->ctx.cancel(s->info, rl, s->mode);
    struct __CFRunLoop *r = rl_mut(rl);
    rl_remove_ptr((void **)r->sources, &r->nsources, s);
    if (s->mode) { CFRelease(s->mode); s->mode = NULL; }
    s->registered = 0;
    s->rl = NULL;
}

void CFRunLoopSourceSignal(CFRunLoopSourceRef source) {
    struct __CFRunLoopSource *s = (struct __CFRunLoopSource *)(uintptr_t)source;
    if (!s || CFGetTypeID(source) != MB_CF_KIND_SOURCE || !s->valid) return;
    s->signaled = 1;
    if (s->rl) rl_wake(s->rl);
}

void CFRunLoopSourceInvalidate(CFRunLoopSourceRef source) {
    struct __CFRunLoopSource *s = (struct __CFRunLoopSource *)(uintptr_t)source;
    if (!s || CFGetTypeID(source) != MB_CF_KIND_SOURCE) return;
    if (s->registered && s->rl)
        CFRunLoopRemoveSource(s->rl, source, s->mode);
    s->valid = 0;
}

Boolean CFRunLoopSourceIsValid(CFRunLoopSourceRef source) {
    struct __CFRunLoopSource *s = (struct __CFRunLoopSource *)(uintptr_t)source;
    if (!s || CFGetTypeID(source) != MB_CF_KIND_SOURCE) return 0;
    return s->valid ? 1 : 0;
}

void mb_cf_source_free(void *src) {
    struct __CFRunLoopSource *s = (struct __CFRunLoopSource *)(uintptr_t)src;
    if (!s) return;
    if (s->registered && s->rl) CFRunLoopRemoveSource(s->rl, (CFRunLoopSourceRef)s, s->mode);
    if (s->mode) CFRelease(s->mode);
    if (s->info_owned && s->ctx.release) s->ctx.release(s->info);
    free(s);
}

/* ---------------------------------------------------------------- timers */

CFRunLoopTimerRef CFRunLoopTimerCreate(CFAllocatorRef allocator,
                                       CFAbsoluteTime fireDate,
                                       CFTimeInterval interval,
                                       CFOptionFlags flags, CFIndex order,
                                       CFRunLoopTimerCallBack callout,
                                       CFRunLoopTimerContext *context) {
    (void)allocator;
    (void)flags;
    (void)order;
    if (!callout) { mb_cf_set_error("CFRunLoopTimerCreate: NULL callout"); return NULL; }
    struct __CFRunLoopTimer *t =
        (struct __CFRunLoopTimer *)mb_cf_alloc(MB_CF_KIND_TIMER, sizeof(*t));
    if (!t) { mb_cf_set_error("out of memory"); return NULL; }
    t->callout = callout;
    t->info = context ? context->info : NULL;
    if (context && context->retain) {
        t->info = (void *)(uintptr_t)context->retain(context->info);
        t->info_owned = 1;
        t->info_release = context->release;
    }
    double delta = (fireDate - CFAbsoluteTimeGetCurrent()) * 1000.0;
    if (delta < 0.0) delta = 0.0;
    if (delta > 9.0e15) delta = 9.0e15;
    t->deadline_ms = mono_ms() + (uint64_t)delta;
    double iv = interval > 0.0 ? interval * 1000.0 : 0.0;
    if (iv > 9.0e15) iv = 9.0e15;
    t->interval_ms = (uint64_t)iv;
    t->valid = 1;
    return t;
}

void CFRunLoopAddTimer(CFRunLoopRef rl, CFRunLoopTimerRef timer,
                       CFStringRef mode) {
    if (!rl) rl = CFRunLoopGetCurrent();
    struct __CFRunLoopTimer *t = (struct __CFRunLoopTimer *)(uintptr_t)timer;
    if (!rl || !t || CFGetTypeID(timer) != MB_CF_KIND_TIMER || !t->valid) return;
    if (t->registered) return;
    struct __CFRunLoop *r = rl_mut(rl);
    if (rl_add_ptr((void ***)&r->timers, &r->ntimers, &r->timer_cap, t) != 0) {
        mb_cf_set_error("CFRunLoopAddTimer: out of memory");
        return;
    }
    t->mode = mode ? mode : kCFRunLoopDefaultMode;
    CFRetain(t->mode);
    t->registered = 1;
    t->rl = rl;
    rl_wake(rl);
}

void CFRunLoopRemoveTimer(CFRunLoopRef rl, CFRunLoopTimerRef timer,
                          CFStringRef mode) {
    (void)mode;
    if (!rl) rl = CFRunLoopGetCurrent();
    struct __CFRunLoopTimer *t = (struct __CFRunLoopTimer *)(uintptr_t)timer;
    if (!rl || !t || CFGetTypeID(timer) != MB_CF_KIND_TIMER || !t->registered)
        return;
    struct __CFRunLoop *r = rl_mut(rl);
    rl_remove_ptr((void **)r->timers, &r->ntimers, t);
    if (t->mode) { CFRelease(t->mode); t->mode = NULL; }
    t->registered = 0;
    t->rl = NULL;
    rl_wake(rl);
}

void CFRunLoopTimerInvalidate(CFRunLoopTimerRef timer) {
    struct __CFRunLoopTimer *t = (struct __CFRunLoopTimer *)(uintptr_t)timer;
    if (!t || CFGetTypeID(timer) != MB_CF_KIND_TIMER) return;
    if (t->registered && t->rl) CFRunLoopRemoveTimer(t->rl, timer, t->mode);
    t->valid = 0;
}

Boolean CFRunLoopTimerIsValid(CFRunLoopTimerRef timer) {
    struct __CFRunLoopTimer *t = (struct __CFRunLoopTimer *)(uintptr_t)timer;
    if (!t || CFGetTypeID(timer) != MB_CF_KIND_TIMER) return 0;
    return t->valid ? 1 : 0;
}

void mb_cf_timer_free(void *timer) {
    struct __CFRunLoopTimer *t = (struct __CFRunLoopTimer *)(uintptr_t)timer;
    if (!t) return;
    if (t->registered && t->rl) CFRunLoopRemoveTimer(t->rl, (CFRunLoopTimerRef)t, t->mode);
    if (t->mode) CFRelease(t->mode);
    if (t->info_owned && t->info_release) t->info_release(t->info);
    free(t);
}
