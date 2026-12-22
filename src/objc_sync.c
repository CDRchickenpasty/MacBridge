/*
 * objc_sync.c — @synchronized support (agent C, Wave 3, DC3.4 a).
 *
 * objc_sync_enter/objc_sync_exit use a fixed table of per-object
 * PTHREAD_MUTEX_RECURSIVE mutexes under a table lock, matching Apple's
 * re-entrant per-thread semantics (nested @synchronized on the same
 * object does not deadlock) and serialising different threads on the
 * same object.  A nil object is a no-op.  Entries persist for the
 * process (the table is bounded at 1024 objects; an object's mutex is
 * identified by its pointer).
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "mb_objc.h"

#define MB_SYNC_MAX 1024

typedef struct {
    void *obj;
    pthread_mutex_t m;
} mb_sync_entry_t;

static mb_sync_entry_t g_sync[MB_SYNC_MAX];
static int g_nsync;
static pthread_mutex_t g_sync_lock = PTHREAD_MUTEX_INITIALIZER;

static pthread_mutex_t *mb_sync_mutex_for(void *obj) {
    pthread_mutex_t *m = NULL;
    pthread_mutex_lock(&g_sync_lock);
    for (int i = 0; i < g_nsync; i++) {
        if (g_sync[i].obj == obj) { m = &g_sync[i].m; break; }
    }
    if (!m && g_nsync < MB_SYNC_MAX) {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        if (pthread_mutex_init(&g_sync[g_nsync].m, &attr) == 0) {
            g_sync[g_nsync].obj = obj;
            m = &g_sync[g_nsync].m;
            g_nsync++;
        }
        pthread_mutexattr_destroy(&attr);
    }
    pthread_mutex_unlock(&g_sync_lock);
    return m;
}

int objc_sync_enter(void *obj) {
    if (!obj) return 0;
    pthread_mutex_t *m = mb_sync_mutex_for(obj);
    return m ? (pthread_mutex_lock(m) == 0 ? 0 : 1) : 1;
}

int objc_sync_exit(void *obj) {
    if (!obj) return 0;
    pthread_mutex_t *m = mb_sync_mutex_for(obj);
    if (!m) return 1;
    pthread_mutex_unlock(m);
    return 0;
}
