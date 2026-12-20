/*
 * mb_thread.h — threading substrate for MacBridge (agent A).
 *
 * Scope decision DA1 (option c, hybrid):
 *   - Host API (mb_pthread_*) is a thin wrapper over the host Linux pthreads.
 *   - Darwin/ARM64 pthread objects live in guest memory as fixed-size opaque
 *     unions matching Darwin's arm64 object sizes.  A per-object handle
 *     (magic + host pointer) is stored in the object's opaque bytes and is
 *     keyed by the object's address; zero/static-initialised objects are
 *     initialised lazily on first use.
 *
 * Error convention (matches Darwin pthread): functions return 0 on success or
 * an errno value (EINVAL, EAGAIN, EDEADLK, ESRCH, ...) on failure.
 *
 * External Darwin pthread_* symbols used by guest code are resolved through
 * the thin shims registered in src/shims.c (see mb_thread_shim_lookup):
 *   _pthread_create         -> mb_darwin_pthread_create
 *   _pthread_join           -> mb_darwin_pthread_join
 *   _pthread_exit           -> mb_darwin_pthread_exit
 *   _pthread_detach/self    -> mb_darwin_pthread_detach/self
 *   _pthread_mutex_*        -> mb_darwin_pthread_mutex_*
 *   _pthread_cond_*         -> mb_darwin_pthread_cond_*
 *   _pthread_rwlock_*       -> mb_darwin_pthread_rwlock_*
 *   _pthread_once           -> mb_darwin_pthread_once
 *   _pthread_key_* / _pthread_getspecific / _pthread_setspecific
 *                           -> mb_darwin_pthread_key_* ...
 *   __tlv_bootstrap         -> mb_darwin_tlv_bootstrap -> mb_tlv_bootstrap()
 */
#ifndef MB_THREAD_H
#define MB_THREAD_H

#include <stdint.h>
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque handle to a host thread record (also used as Darwin pthread_t). */
typedef struct mb_thread_impl *mb_pthread_t;
typedef void *(*mb_thread_start_t)(void *);

/* Fixed-size opaque objects.  Sizes match Darwin arm64 pthread objects so a
 * guest Darwin struct can be passed directly to the mb_pthread_* functions. */
typedef union mb_pthread_mutex  { uint64_t opaque[8];  } mb_pthread_mutex_t;  /* 64 */
typedef union mb_pthread_cond   { uint64_t opaque[6];  } mb_pthread_cond_t;   /* 48 */
typedef union mb_pthread_rwlock { uint64_t opaque[25]; } mb_pthread_rwlock_t; /* 200 */
typedef union mb_pthread_once   { uint64_t opaque[1];  } mb_pthread_once_t;   /* 8  */

#define MB_PTHREAD_MUTEX_INITIALIZER  { { 0 } }
#define MB_PTHREAD_COND_INITIALIZER   { { 0 } }
#define MB_PTHREAD_RWLOCK_INITIALIZER { { 0 } }
#define MB_PTHREAD_ONCE_INIT          { { 0 } }

/* ---------------------------------------------------------------- threads */

/* attr is accepted for ABI compatibility; NULL (default attributes) is the
 * supported configuration at this milestone. */
int          mb_pthread_create(mb_pthread_t *thread, const void *attr,
                               mb_thread_start_t start, void *arg);
int          mb_pthread_join(mb_pthread_t thread, void **retval);
void         mb_pthread_exit(void *retval) __attribute__((noreturn));
int          mb_pthread_detach(mb_pthread_t thread);
mb_pthread_t mb_pthread_self(void);
int          mb_pthread_equal(mb_pthread_t a, mb_pthread_t b);

/* ---------------------------------------------------------------- mutexes */

int mb_pthread_mutex_init(mb_pthread_mutex_t *m, const void *attr);
int mb_pthread_mutex_destroy(mb_pthread_mutex_t *m);
int mb_pthread_mutex_lock(mb_pthread_mutex_t *m);
int mb_pthread_mutex_trylock(mb_pthread_mutex_t *m);
int mb_pthread_mutex_unlock(mb_pthread_mutex_t *m);

/* ----------------------------------------------------- condition variables */

int mb_pthread_cond_init(mb_pthread_cond_t *c, const void *attr);
int mb_pthread_cond_destroy(mb_pthread_cond_t *c);
int mb_pthread_cond_wait(mb_pthread_cond_t *c, mb_pthread_mutex_t *m);
int mb_pthread_cond_timedwait(mb_pthread_cond_t *c, mb_pthread_mutex_t *m,
                              const struct timespec *abstime);
int mb_pthread_cond_signal(mb_pthread_cond_t *c);
int mb_pthread_cond_broadcast(mb_pthread_cond_t *c);

/* --------------------------------------------------------------- rwlocks */

int mb_pthread_rwlock_init(mb_pthread_rwlock_t *rw, const void *attr);
int mb_pthread_rwlock_destroy(mb_pthread_rwlock_t *rw);
int mb_pthread_rwlock_rdlock(mb_pthread_rwlock_t *rw);
int mb_pthread_rwlock_tryrdlock(mb_pthread_rwlock_t *rw);
int mb_pthread_rwlock_wrlock(mb_pthread_rwlock_t *rw);
int mb_pthread_rwlock_trywrlock(mb_pthread_rwlock_t *rw);
int mb_pthread_rwlock_unlock(mb_pthread_rwlock_t *rw);

/* ------------------------------------------------------------------- once */

int mb_pthread_once(mb_pthread_once_t *once, void (*init_routine)(void));

/* ------------------------------------------------- errno and thread ids */

/* Per-thread Darwin errno location (same storage as host errno). */
int *mb_thread_errno_location(void);

/* Darwin gettid-equivalent (286): returns the host Linux tid and, when the
 * guest pointers are non-NULL, stores the effective uid and gid there. */
long mb_thread_gettid(uint32_t *uidp, uint32_t *gidp);

/* Darwin thread_selfid (372): unique 64-bit thread identifier. */
uint64_t mb_thread_selfid(void);

/* ---------------------------------------------- Darwin ABI bridges (guest) */
/*
 * These functions are called by src/shims.c when guest ARM64 code calls a
 * Darwin pthread/TLV symbol.  All guest pointers are 64-bit ARM64 addresses;
 * mapped guest memory is host memory so they are used directly.
 */

uint64_t mb_darwin_pthread_create(uint64_t thread_out, uint64_t attr,
                                  uint64_t start, uint64_t arg);
uint64_t mb_darwin_pthread_join(uint64_t thread, uint64_t retval_out);
uint64_t mb_darwin_pthread_exit(uint64_t retval);
uint64_t mb_darwin_pthread_detach(uint64_t thread);
uint64_t mb_darwin_pthread_self(void);
uint64_t mb_darwin_pthread_equal(uint64_t a, uint64_t b);

uint64_t mb_darwin_pthread_mutex_init(uint64_t m, uint64_t attr);
uint64_t mb_darwin_pthread_mutex_destroy(uint64_t m);
uint64_t mb_darwin_pthread_mutex_lock(uint64_t m);
uint64_t mb_darwin_pthread_mutex_trylock(uint64_t m);
uint64_t mb_darwin_pthread_mutex_unlock(uint64_t m);

uint64_t mb_darwin_pthread_cond_init(uint64_t c, uint64_t attr);
uint64_t mb_darwin_pthread_cond_destroy(uint64_t c);
uint64_t mb_darwin_pthread_cond_wait(uint64_t c, uint64_t m);
uint64_t mb_darwin_pthread_cond_timedwait(uint64_t c, uint64_t m,
                                          uint64_t abstime);
uint64_t mb_darwin_pthread_cond_signal(uint64_t c);
uint64_t mb_darwin_pthread_cond_broadcast(uint64_t c);

uint64_t mb_darwin_pthread_rwlock_init(uint64_t rw, uint64_t attr);
uint64_t mb_darwin_pthread_rwlock_destroy(uint64_t rw);
uint64_t mb_darwin_pthread_rwlock_rdlock(uint64_t rw);
uint64_t mb_darwin_pthread_rwlock_tryrdlock(uint64_t rw);
uint64_t mb_darwin_pthread_rwlock_wrlock(uint64_t rw);
uint64_t mb_darwin_pthread_rwlock_trywrlock(uint64_t rw);
uint64_t mb_darwin_pthread_rwlock_unlock(uint64_t rw);

uint64_t mb_darwin_pthread_once(uint64_t once, uint64_t fn);
uint64_t mb_darwin_pthread_key_create(uint64_t key_out, uint64_t dtor);
uint64_t mb_darwin_pthread_key_delete(uint64_t key);
uint64_t mb_darwin_pthread_getspecific(uint64_t key);
uint64_t mb_darwin_pthread_setspecific(uint64_t key, uint64_t value);

/* Look up a Darwin pthread/Mach-O symbol name (with leading underscores).
 * Registered in src/shims.c as a fallback from mb_shim_lookup(). */
void *mb_thread_shim_lookup(const char *name);

/* Linker helper referenced by ld64.lld's dynamic_lookup stub helper.  The
 * loader binds lazy streams eagerly, so the stub helper is not expected to
 * call this; the symbol must still resolve at link time. */
uint64_t mb_darwin_dyld_stub_binder(uint64_t a0, uint64_t a1);

/* Called by do_svc() for the Darwin thread syscalls (registration request).
 * Helpers return 0 or -1 with errno set (the same convention as the existing
 * do_svc cases); mb_thread_bsdthread_terminate never returns. */
long mb_thread_bsdthread_create(uint64_t fn, uint64_t arg, uint64_t stack,
                                uint64_t pthread_out, uint64_t flags);
void mb_thread_bsdthread_terminate(uint64_t stackaddr, uint64_t freesize,
                                   uint64_t port, uint64_t sema);
long mb_thread_psynch_mutexwait(uint64_t mutex, uint64_t mgen, uint64_t ugen,
                                uint64_t tid, uint64_t flags);
long mb_thread_psynch_mutexdrop(uint64_t mutex, uint64_t mgen, uint64_t ugen,
                                uint64_t tid, uint64_t flags);
long mb_thread_psynch_cvwait(uint64_t cv, uint64_t cvlsgen, uint64_t cvugen,
                             uint64_t mutex, uint64_t mugen, uint64_t flags,
                             int64_t sec, uint32_t nsec);
long mb_thread_psynch_cvsignal(uint64_t cv, uint64_t cvlsgen, uint64_t cvugen,
                               uint64_t thread_port, uint64_t mutex,
                               uint64_t mugen, uint64_t tid, uint64_t flags);
long mb_thread_psynch_cvbroad(uint64_t cv, uint64_t cvlsgen, uint64_t cvugen,
                              uint64_t flags, uint64_t mutex, uint64_t mugen,
                              uint64_t tid);
long mb_thread_psynch_rwlock(uint64_t op, uint64_t rwlock, uint64_t lgen,
                             uint64_t ugen, uint64_t rw_wc, uint64_t flags);
long mb_thread_semwait_signal(int cond_sem, int mutex_sem, int timeout,
                              int relative, int64_t tv_sec, int32_t tv_nsec);

/* MacBridge semaphore objects used by __semwait_signal (no Mach trap
 * semaphore_create is present yet).  Values are counted; handles are small
 * positive integers. */
int  mb_thread_sem_alloc(uint32_t value);
int  mb_thread_sem_signal(int name);
int  mb_thread_sem_wait(int name, int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* MB_THREAD_H */
