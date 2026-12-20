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
extern int pthread_rwlock_wrlock(pthread_rwlock_t *rw);
extern int pthread_rwlock_trywrlock(pthread_rwlock_t *rw);
extern int pthread_rwlock_unlock(pthread_rwlock_t *rw);
extern unsigned int getuid(void);
extern unsigned int getgid(void);

#define AA_EBUSY 16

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

    if (pthread_mutex_destroy(&g_mutex) != 0) aa_fail("agent-a-pthread-basic", 50);
    if (pthread_cond_destroy(&g_cond) != 0) aa_fail("agent-a-pthread-basic", 51);
    if (pthread_rwlock_destroy(&g_rwlock) != 0) aa_fail("agent-a-pthread-basic", 52);

    return aa_pass("agent-a-pthread-basic");
}
