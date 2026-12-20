/*
 * agent-a-tls.c — __thread (Darwin TLV) and pthread key TLS per-thread checks.
 * Verifies per-thread values, template initialisation, key isolation and
 * guest key destructors.  Prints "OK agent-a-tls" on success.
 */
#include "agent_a_thread_test.h"

typedef void *pthread_t;
extern int pthread_create(pthread_t *t, const void *attr,
                          void *(*start)(void *), void *arg);
extern int pthread_join(pthread_t t, void **retval);
extern int pthread_key_create(unsigned *key, void (*dtor)(void *));
extern int pthread_key_delete(unsigned key);
extern void *pthread_getspecific(unsigned key);
extern int pthread_setspecific(unsigned key, const void *value);

static __thread int g_tls_counter;
static __thread int g_tls_init = 0x1234;

static volatile int g_results[4];
static volatile int g_init_results[4];
static volatile int g_key_state[4];
static volatile int g_dtor_seen[4];
static int g_payloads[4];
static int g_main_payload;
static unsigned g_key;

static void key_dtor(void *v) {
    int *p = (int *)v;
    for (int i = 0; i < 4; i++)
        if (p == &g_payloads[i]) g_dtor_seen[i] = 1;
}

static void *tls_thread(void *arg) {
    int id = (int)(long)arg;
    if (pthread_getspecific(g_key) == 0) g_key_state[id] = 1;
    else g_key_state[id] = 2;

    if (g_tls_init != 0x1234) g_init_results[id] = -1;
    g_tls_counter = 0;
    for (int i = 0; i < 5; i++) g_tls_counter++;
    g_results[id] = g_tls_counter;
    if (g_init_results[id] != -1) g_init_results[id] = g_tls_init;
    g_tls_init = 0x100 + id;
    if (g_tls_init != 0x100 + id) g_init_results[id] = -2;

    if (pthread_setspecific(g_key, &g_payloads[id]) != 0)
        return (void *)(long)(id + 100);
    if (pthread_getspecific(g_key) != (void *)&g_payloads[id])
        return (void *)(long)(id + 200);
    return (void *)(long)(id + 1);
}

int aa_main(void) {
    pthread_t t[4];
    void *rv = 0;

    for (int i = 0; i < 4; i++) {
        g_payloads[i] = 110 + i;
        g_results[i] = 0;
        g_init_results[i] = 0;
        g_key_state[i] = 0;
        g_dtor_seen[i] = 0;
    }
    g_main_payload = 0x55;

    if (pthread_key_create(&g_key, key_dtor) != 0) aa_fail("agent-a-tls", 11);
    if (pthread_setspecific(g_key, &g_main_payload) != 0)
        aa_fail("agent-a-tls", 12);
    if (pthread_getspecific(g_key) != (void *)&g_main_payload)
        aa_fail("agent-a-tls", 13);

    /* Main thread's own TLV values must survive worker exits. */
    g_tls_counter = 7;
    g_tls_init = 0x4444;
    if (g_tls_counter != 7 || g_tls_init != 0x4444)
        aa_fail("agent-a-tls", 14);

    for (int i = 0; i < 4; i++) {
        if (pthread_create(&t[i], 0, tls_thread, (void *)(long)i) != 0)
            aa_fail("agent-a-tls", 15);
    }
    for (int i = 0; i < 4; i++) {
        rv = 0;
        if (pthread_join(t[i], &rv) != 0) aa_fail("agent-a-tls", 16);
        if (rv != (void *)(long)(i + 1)) aa_fail("agent-a-tls", 17);
        if (g_results[i] != 5) aa_fail("agent-a-tls", 18);
        if (g_init_results[i] != 0x1234) aa_fail("agent-a-tls", 19);
        if (g_key_state[i] != 1) aa_fail("agent-a-tls", 20);
        if (g_dtor_seen[i] != 1) aa_fail("agent-a-tls", 21);
    }

    if (g_tls_counter != 7) aa_fail("agent-a-tls", 22);
    if (g_tls_init != 0x4444) aa_fail("agent-a-tls", 23);
    if (pthread_getspecific(g_key) != (void *)&g_main_payload)
        aa_fail("agent-a-tls", 24);
    if (pthread_setspecific(g_key, 0) != 0) aa_fail("agent-a-tls", 25);
    if (pthread_getspecific(g_key) != 0) aa_fail("agent-a-tls", 26);
    if (pthread_key_delete(g_key) != 0) aa_fail("agent-a-tls", 27);

    return aa_pass("agent-a-tls");
}
