/*
 * agent-a-pthread-basic.c — guest threads, mutex, cond, rwlock, join, ordering
 * and Darwin thread syscall checks (bsdthread_create/terminate, gettid,
 * thread_selfid).  Prints "OK agent-a-pthread-basic" on success.
 */
#include "agent_a_thread_test.h"

typedef void *pthread_t;
typedef struct { unsigned long long o[8]; } pthread_mutex_t;
typedef struct { unsigned long long o[6]; } pthread_cond_t;
typedef struct { unsigned long long o[25]; } pthread_rwlock_t;

extern int pthread_create(pthread_t *t, const void *attr,
                          void *(*start)(void *), void *arg);
extern int pthread_join(pthread_t t, void **retval);
extern pthread_t pthread_self(void);
extern int pthread_mutex_init(pthread_mutex_t *m, const void *attr);
extern int pthread_mutex_destroy(pthread_mutex_t *m);
extern int pthread_mutex_lock(pthread_mutex_t *m);
extern int pthread_mutex_trylock(pthread_mutex_t *m);
extern int pthread_mutex_unlock(pthread_mutex_t *m);
extern int pthread_cond_init(pthread_cond_t *c, const void *attr);
extern int pthread_cond_destroy(pthread_cond_t *c);
extern int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m);
extern int pthread_cond_signal(pthread_cond_t *c);
extern int pthread_cond_broadcast(pthread_cond_t *c);
extern int pthread_rwlock_init(pthread_rwlock_t *rw, const void *attr);
extern int pthread_rwlock_destroy(pthread_rwlock_t *rw);
extern int pthread_rwlock_rdlock(pthread_rwlock_t *rw);
extern int pthread_rwlock_tryrdlock(pthread_rwlock_t *rw);
extern int pthread_rwlock_wrlock(pthread_rwlock_t *rw);
extern int pthread_rwlock_trywrlock(pthread_rwlock_t *rw);
extern int pthread_rwlock_unlock(pthread_rwlock_t *rw);
extern unsigned int getuid(void);
extern unsigned int getgid(void);

#define AA_EBUSY 16

/* Darwin arm64 static initializer signatures.  These objects never receive
 * an explicit pthread_*_init call; lock/wait paths must lazily initialise. */
#define AA_PTHREAD_MUTEX_INITIALIZER  { { 0x32AAABA7ULL } }
#define AA_PTHREAD_COND_INITIALIZER   { { 0x3CB0B1BBULL } }
#define AA_PTHREAD_RWLOCK_INITIALIZER { { 0x2DA8B3B4ULL } }

static volatile int g_counter;
static pthread_mutex_t g_mutex;
static pthread_cond_t g_cond;
static volatile int g_turn;
static volatile int g_order[4];
static volatile int g_self_ok[4];
static volatile int g_rw_shared;
static pthread_rwlock_t g_rwlock;
static void *volatile g_main_thread;
static volatile int g_syscall_ran;

/* Static-initializer objects: no explicit init or destroy calls. */
static pthread_mutex_t g_static_mutex = AA_PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_static_cond = AA_PTHREAD_COND_INITIALIZER;
static pthread_rwlock_t g_static_rwlock = AA_PTHREAD_RWLOCK_INITIALIZER;
static volatile int g_static_mutex_count;
static volatile int g_static_phase;
static volatile int g_static_ready;
static volatile int g_static_woke;
static volatile int g_static_readers;
static volatile int g_static_tryrd;
static volatile int g_static_writers;

static void *worker_sum(void *arg) {
    int id = (int)(long)arg;
    g_self_ok[id] = (pthread_self() != 0 && pthread_self() != g_main_thread) ? 1 : 0;
    for (int i = 0; i < 1000; i++) {
        if (pthread_mutex_lock(&g_mutex) != 0) return (void *)(long)0x1000;
        g_counter++;
        if (pthread_mutex_unlock(&g_mutex) != 0) return (void *)(long)0x1001;
    }
    return (void *)(long)(id + 1);
}

static void *worker_order(void *arg) {
    int id = (int)(long)arg;
    if (pthread_mutex_lock(&g_mutex) != 0) return (void *)(long)0x2000;
    while (g_turn != id) {
        if (pthread_cond_wait(&g_cond, &g_mutex) != 0)
            return (void *)(long)0x2001;
    }
    g_order[g_turn] = id;
    g_turn++;
    if (pthread_cond_broadcast(&g_cond) != 0) return (void *)(long)0x2002;
    if (pthread_mutex_unlock(&g_mutex) != 0) return (void *)(long)0x2003;
    return (void *)(long)(id + 10);
}

static void *worker_rw(void *arg) {
    (void)arg;
    if (pthread_rwlock_wrlock(&g_rwlock) != 0) return (void *)(long)0x3000;
    g_rw_shared++;
    if (pthread_rwlock_unlock(&g_rwlock) != 0) return (void *)(long)0x3001;
    return (void *)(long)0x33;
}

static void *worker_static_mutex(void *arg) {
    (void)arg;
    for (int i = 0; i < 25; i++) {
        if (pthread_mutex_lock(&g_static_mutex) != 0)
            return (void *)(long)0x4000;
        g_static_mutex_count++;
        if (pthread_mutex_unlock(&g_static_mutex) != 0)
            return (void *)(long)0x4001;
    }
    return (void *)(long)0x44;
}

/* Worker signals main: main waits on the static-initializer cond. */
static void *worker_static_signal(void *arg) {
    (void)arg;
    if (pthread_mutex_lock(&g_static_mutex) != 0)
        return (void *)(long)0x4100;
    g_static_phase = 1;
    if (pthread_cond_signal(&g_static_cond) != 0)
        return (void *)(long)0x4101;
    if (pthread_mutex_unlock(&g_static_mutex) != 0)
        return (void *)(long)0x4102;
    return (void *)(long)0x45;
}

/* Worker signals ready, then waits until main signals it to proceed. */
static void *worker_static_wait(void *arg) {
    (void)arg;
    if (pthread_mutex_lock(&g_static_mutex) != 0)
        return (void *)(long)0x4200;
    g_static_ready = 1;
    if (pthread_cond_signal(&g_static_cond) != 0)
        return (void *)(long)0x4201;
    while (g_static_phase != 2) {
        if (pthread_cond_wait(&g_static_cond, &g_static_mutex) != 0)
            return (void *)(long)0x4202;
    }
    g_static_woke = 1;
    if (pthread_mutex_unlock(&g_static_mutex) != 0)
        return (void *)(long)0x4203;
    return (void *)(long)0x46;
}

static void *worker_static_rd(void *arg) {
    (void)arg;
    if (pthread_rwlock_rdlock(&g_static_rwlock) != 0)
        return (void *)(long)0x4700;
    g_static_readers++;
    if (pthread_rwlock_unlock(&g_static_rwlock) != 0)
        return (void *)(long)0x4701;
    return (void *)(long)0x47;
}

static void *worker_static_tryrd(void *arg) {
    (void)arg;
    g_static_tryrd = pthread_rwlock_tryrdlock(&g_static_rwlock);
    return (void *)(long)0x48;
}

static void *worker_static_wr(void *arg) {
    (void)arg;
    if (pthread_rwlock_wrlock(&g_static_rwlock) != 0)
        return (void *)(long)0x4900;
    g_static_writers++;
    if (pthread_rwlock_unlock(&g_static_rwlock) != 0)
        return (void *)(long)0x4901;
    return (void *)(long)0x49;
}

static void *sys_thread_fn(void *arg) {
    g_syscall_ran = (int)(long)arg;
    return (void *)(unsigned long)0x1234;
}

int aa_main(void) {
    pthread_t t[4];
    void *rv = 0;

    if (pthread_mutex_init(&g_mutex, 0) != 0) aa_fail("agent-a-pthread-basic", 11);
    if (pthread_cond_init(&g_cond, 0) != 0) aa_fail("agent-a-pthread-basic", 12);
    if (pthread_rwlock_init(&g_rwlock, 0) != 0) aa_fail("agent-a-pthread-basic", 13);

    g_main_thread = pthread_self();
    if (g_main_thread == 0) aa_fail("agent-a-pthread-basic", 14);

    /* mutex: 4 threads x 1000 increments must total 4000 */
    g_counter = 0;
    for (int i = 0; i < 4; i++) {
        g_self_ok[i] = 0;
        if (pthread_create(&t[i], 0, worker_sum, (void *)(long)i) != 0)
            aa_fail("agent-a-pthread-basic", 15);
    }
    for (int i = 0; i < 4; i++) {
        rv = 0;
        if (pthread_join(t[i], &rv) != 0) aa_fail("agent-a-pthread-basic", 16);
        if (rv != (void *)(long)(i + 1)) aa_fail("agent-a-pthread-basic", 17);
        if (g_self_ok[i] != 1) aa_fail("agent-a-pthread-basic", 18);
    }
    if (g_counter != 4000) aa_fail("agent-a-pthread-basic", 19);

    /* mutex trylock while held by this thread */
    if (pthread_mutex_lock(&g_mutex) != 0) aa_fail("agent-a-pthread-basic", 20);
    if (pthread_mutex_trylock(&g_mutex) != AA_EBUSY)
        aa_fail("agent-a-pthread-basic", 21);
    if (pthread_mutex_unlock(&g_mutex) != 0) aa_fail("agent-a-pthread-basic", 22);
    if (pthread_mutex_trylock(&g_mutex) != 0) aa_fail("agent-a-pthread-basic", 23);
    if (pthread_mutex_unlock(&g_mutex) != 0) aa_fail("agent-a-pthread-basic", 24);

    /* cond + join ordering: threads run in the sequence 0,1,2,3 */
    g_turn = 0;
    for (int i = 0; i < 4; i++) g_order[i] = -1;
    for (int i = 0; i < 4; i++) {
        if (pthread_create(&t[i], 0, worker_order, (void *)(long)i) != 0)
            aa_fail("agent-a-pthread-basic", 25);
    }
    for (int i = 0; i < 4; i++) {
        rv = 0;
        if (pthread_join(t[i], &rv) != 0) aa_fail("agent-a-pthread-basic", 26);
        if (rv != (void *)(long)(i + 10)) aa_fail("agent-a-pthread-basic", 27);
    }
    if (g_turn != 4) aa_fail("agent-a-pthread-basic", 28);
    for (int i = 0; i < 4; i++)
        if (g_order[i] != i) aa_fail("agent-a-pthread-basic", 29);

    /* rwlock: exclusive increments from 4 threads, trywrlock EBUSY */
    g_rw_shared = 0;
    for (int i = 0; i < 4; i++) {
        if (pthread_create(&t[i], 0, worker_rw, (void *)0) != 0)
            aa_fail("agent-a-pthread-basic", 30);
    }
    for (int i = 0; i < 4; i++) {
        rv = 0;
        if (pthread_join(t[i], &rv) != 0) aa_fail("agent-a-pthread-basic", 31);
        if (rv != (void *)(long)0x33) aa_fail("agent-a-pthread-basic", 32);
    }
    if (g_rw_shared != 4) aa_fail("agent-a-pthread-basic", 33);
    if (pthread_rwlock_rdlock(&g_rwlock) != 0) aa_fail("agent-a-pthread-basic", 34);
    if (pthread_rwlock_trywrlock(&g_rwlock) != AA_EBUSY)
        aa_fail("agent-a-pthread-basic", 35);
    if (pthread_rwlock_unlock(&g_rwlock) != 0) aa_fail("agent-a-pthread-basic", 36);
    if (pthread_rwlock_wrlock(&g_rwlock) != 0) aa_fail("agent-a-pthread-basic", 37);
    if (pthread_rwlock_unlock(&g_rwlock) != 0) aa_fail("agent-a-pthread-basic", 38);

    /* Darwin syscalls: gettid (286) and thread_selfid (372) agree */
    {
        aa_u32 uid = 0, gid = 0;
        long tid = aa_syscall(286, (long)&uid, (long)&gid, 0, 0, 0, 0);
        long selfid = aa_syscall(372, 0, 0, 0, 0, 0, 0);
        if (tid <= 0 || selfid != tid) aa_fail("agent-a-pthread-basic", 40);
        if (uid != getuid() || gid != getgid())
            aa_fail("agent-a-pthread-basic", 41);
        if (selfid != (long)0) {
            long tid2 = aa_syscall(286, 0, 0, 0, 0, 0, 0);
            if (tid2 != tid) aa_fail("agent-a-pthread-basic", 42);
        }
    }

    /* bsdthread_create syscall (360): the returned pthread_t can be joined */
    {
        aa_u64 out = 0;
        long rc = aa_syscall(360, (long)sys_thread_fn, 77, 0, (long)&out, 0, 0);
        if (rc != 0) aa_fail("agent-a-pthread-basic", 45);
        if (out == 0) aa_fail("agent-a-pthread-basic", 46);
        rv = 0;
        if (pthread_join((pthread_t)(unsigned long)out, &rv) != 0)
            aa_fail("agent-a-pthread-basic", 47);
        if (g_syscall_ran != 77) aa_fail("agent-a-pthread-basic", 48);
        if (rv != (void *)0x1234) aa_fail("agent-a-pthread-basic", 49);
    }

    /* static initializers: no pthread_*_init was called for these globals */
    g_static_mutex_count = 0;
    if (pthread_mutex_lock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 53);   /* main locks static mutex */
    g_static_mutex_count = 1;
    if (pthread_mutex_unlock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 54);
    if (pthread_create(&t[0], 0, worker_static_mutex, 0) != 0)
        aa_fail("agent-a-pthread-basic", 55);
    rv = 0;
    if (pthread_join(t[0], &rv) != 0) aa_fail("agent-a-pthread-basic", 56);
    if (rv != (void *)(long)0x44) aa_fail("agent-a-pthread-basic", 57);
    if (g_static_mutex_count != 26) aa_fail("agent-a-pthread-basic", 58);
    if (pthread_mutex_lock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 59);   /* worker unlock, main lock */
    g_static_mutex_count++;
    if (pthread_mutex_unlock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 60);
    if (g_static_mutex_count != 27) aa_fail("agent-a-pthread-basic", 61);

    /* static cond: main holds the mutex and waits; worker signals */
    g_static_phase = 0;
    if (pthread_mutex_lock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 62);
    if (pthread_create(&t[0], 0, worker_static_signal, 0) != 0)
        aa_fail("agent-a-pthread-basic", 63);
    while (g_static_phase != 1) {
        if (pthread_cond_wait(&g_static_cond, &g_static_mutex) != 0)
            aa_fail("agent-a-pthread-basic", 64);
    }
    if (pthread_mutex_unlock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 65);
    rv = 0;
    if (pthread_join(t[0], &rv) != 0) aa_fail("agent-a-pthread-basic", 66);
    if (rv != (void *)(long)0x45) aa_fail("agent-a-pthread-basic", 67);

    /* static cond: worker waits until main signals it to proceed */
    g_static_phase = 0;
    g_static_ready = 0;
    g_static_woke = 0;
    if (pthread_mutex_lock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 68);
    if (pthread_create(&t[0], 0, worker_static_wait, 0) != 0)
        aa_fail("agent-a-pthread-basic", 69);
    if (pthread_mutex_unlock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 70);
    if (pthread_mutex_lock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 71);
    while (g_static_ready != 1) {
        if (pthread_cond_wait(&g_static_cond, &g_static_mutex) != 0)
            aa_fail("agent-a-pthread-basic", 72);
    }
    g_static_phase = 2;
    if (pthread_cond_signal(&g_static_cond) != 0)
        aa_fail("agent-a-pthread-basic", 73);
    if (pthread_mutex_unlock(&g_static_mutex) != 0)
        aa_fail("agent-a-pthread-basic", 74);
    rv = 0;
    if (pthread_join(t[0], &rv) != 0) aa_fail("agent-a-pthread-basic", 75);
    if (rv != (void *)(long)0x46) aa_fail("agent-a-pthread-basic", 76);
    if (g_static_woke != 1) aa_fail("agent-a-pthread-basic", 77);

    /* static rwlock: concurrent read locks held across threads */
    g_static_readers = 0;
    if (pthread_rwlock_rdlock(&g_static_rwlock) != 0)
        aa_fail("agent-a-pthread-basic", 80);
    for (int i = 0; i < 2; i++) {
        if (pthread_create(&t[i], 0, worker_static_rd, 0) != 0)
            aa_fail("agent-a-pthread-basic", 81);
    }
    for (int i = 0; i < 2; i++) {
        rv = 0;
        if (pthread_join(t[i], &rv) != 0)
            aa_fail("agent-a-pthread-basic", 82);
        if (rv != (void *)(long)0x47) aa_fail("agent-a-pthread-basic", 83);
    }
    if (g_static_readers != 2) aa_fail("agent-a-pthread-basic", 84);
    if (pthread_rwlock_unlock(&g_static_rwlock) != 0)
        aa_fail("agent-a-pthread-basic", 85);

    /* static rwlock: write lock excludes a reader in another thread, then
     * two writers serialise on the same static-initializer rwlock */
    if (pthread_rwlock_wrlock(&g_static_rwlock) != 0)
        aa_fail("agent-a-pthread-basic", 86);
    g_static_tryrd = 0;
    if (pthread_create(&t[0], 0, worker_static_tryrd, 0) != 0)
        aa_fail("agent-a-pthread-basic", 87);
    rv = 0;
    if (pthread_join(t[0], &rv) != 0) aa_fail("agent-a-pthread-basic", 88);
    if (rv != (void *)(long)0x48) aa_fail("agent-a-pthread-basic", 89);
    if (g_static_tryrd != AA_EBUSY) aa_fail("agent-a-pthread-basic", 90);
    if (pthread_rwlock_unlock(&g_static_rwlock) != 0)
        aa_fail("agent-a-pthread-basic", 91);
    g_static_writers = 0;
    for (int i = 0; i < 2; i++) {
        if (pthread_create(&t[i], 0, worker_static_wr, 0) != 0)
            aa_fail("agent-a-pthread-basic", 92);
    }
    for (int i = 0; i < 2; i++) {
        rv = 0;
        if (pthread_join(t[i], &rv) != 0)
            aa_fail("agent-a-pthread-basic", 93);
        if (rv != (void *)(long)0x49) aa_fail("agent-a-pthread-basic", 94);
    }
    if (g_static_writers != 2) aa_fail("agent-a-pthread-basic", 95);

    if (pthread_mutex_destroy(&g_mutex) != 0) aa_fail("agent-a-pthread-basic", 50);
    if (pthread_cond_destroy(&g_cond) != 0) aa_fail("agent-a-pthread-basic", 51);
    if (pthread_rwlock_destroy(&g_rwlock) != 0) aa_fail("agent-a-pthread-basic", 52);

    return aa_pass("agent-a-pthread-basic");
}
