/*
 * objc_assoc.c — associated objects: objc_setAssociatedObject /
 * objc_getAssociatedObject / objc_removeAssociatedObjects.
 *
 * Policy low bits: 0 assign (no retain), 1 retain, 3 copy.  The table is
 * serialised with the runtime mutex; retain/copy/release of values happens
 * outside the lock so dealloc hooks cannot deadlock.  Associations are
 * dropped when the object is destroyed (objc_runtime.c destroy path).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_assoc.h"

typedef struct {
    void *object;
    const void *key;
    void *value;
    int policy;
} mb_assoc_entry_t;

#define MB_ASSOC_MAX 4096
static mb_assoc_entry_t g_assoc[MB_ASSOC_MAX];
static int g_nassoc;

static int mb_assoc_is_retained(int policy) { return (policy & 3) != 0; }

static void *mb_assoc_acquire(void *value, int policy) {
    if (!value) return NULL;
    if ((policy & 3) == 1) return objc_retain(value);
    if ((policy & 3) == 3) return mb_objc_copy_value(value);
    return value; /* assign: not retained */
}

void objc_setAssociatedObject(void *object, const void *key, void *value,
                              int policy) {
    if (!object || !key) return;
    void *newv = mb_assoc_acquire(value, policy);
    void *old = NULL;
    int old_policy = 0;
    mb_objc_lock();
    int i;
    for (i = 0; i < g_nassoc; i++)
        if (g_assoc[i].object == object && g_assoc[i].key == key) break;
    if (value) {
        if (i < g_nassoc) {
            old = g_assoc[i].value;
            old_policy = g_assoc[i].policy;
            g_assoc[i].value = newv;
            g_assoc[i].policy = policy;
        } else if (g_nassoc < MB_ASSOC_MAX) {
            g_assoc[g_nassoc].object = object;
            g_assoc[g_nassoc].key = key;
            g_assoc[g_nassoc].value = newv;
            g_assoc[g_nassoc].policy = policy;
            g_nassoc++;
        } else {
            /* Table full: keep the previous association; release the new
             * value so the retain/copy balance is unchanged. */
            old = newv;
            old_policy = policy;
        }
    } else if (i < g_nassoc) {
        old = g_assoc[i].value;
        old_policy = g_assoc[i].policy;
        g_assoc[i] = g_assoc[g_nassoc - 1];
        g_nassoc--;
    }
    mb_objc_unlock();
    if (old && mb_assoc_is_retained(old_policy)) mb_objc_release_internal(old);
}

void *objc_getAssociatedObject(void *object, const void *key) {
    if (!object || !key) return NULL;
    void *v = NULL;
    mb_objc_lock();
    for (int i = 0; i < g_nassoc; i++) {
        if (g_assoc[i].object == object && g_assoc[i].key == key) {
            v = g_assoc[i].value;
            break;
        }
    }
    mb_objc_unlock();
    return v;
}

void objc_removeAssociatedObjects(void *object) {
    if (!object) return;
    for (;;) {
        int found = 0;
        void *value = NULL;
        int policy = 0;
        mb_objc_lock();
        for (int i = 0; i < g_nassoc; i++) {
            if (g_assoc[i].object == object) {
                value = g_assoc[i].value;
                policy = g_assoc[i].policy;
                g_assoc[i] = g_assoc[g_nassoc - 1];
                g_nassoc--;
                found = 1;
                break;
            }
        }
        mb_objc_unlock();
        if (!found) return;
        if (value && mb_assoc_is_retained(policy)) mb_objc_release_internal(value);
    }
}

void mb_objc_assoc_remove_all(void *object) {
    objc_removeAssociatedObjects(object);
}
