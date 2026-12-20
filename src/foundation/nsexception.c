/*
 * nsexception.c — NSException, NSError and single-threaded NSThread /
 * NSRunLoop placeholders.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include "../objc_internal.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

typedef struct {
    mb_class_t *isa;
    void *name;
    void *reason;
    void *userInfo;
} mb_exception_t;

typedef struct {
    mb_class_t *isa;
    void *domain;
    int64_t code;
    void *userInfo;
} mb_error_t;

static void mb_retain_field(void *obj) { if (obj) objc_retain(obj); }
static void mb_release_field(void *obj) { if (obj) mb_objc_release_internal(obj); }

void mb_nsexception_cleanup(void *obj) {
    if (!obj) return;
    mb_class_t *err_cls = mb_foundation_class_named("NSError");
    mb_class_t *cls = *(mb_class_t **)obj;
    if (cls == err_cls) {
        mb_error_t *e = (mb_error_t *)obj;
        mb_release_field(e->domain);
        mb_release_field(e->userInfo);
        e->domain = NULL; e->userInfo = NULL;
        return;
    }
    if (mb_nsexception_is_obj(obj)) {
        mb_exception_t *e = (mb_exception_t *)obj;
        mb_release_field(e->name);
        mb_release_field(e->reason);
        mb_release_field(e->userInfo);
        e->name = e->reason = e->userInfo = NULL;
    }
}

/* ------------------------------------------------------------- NSException */

static u64 ne_init(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_exception_t *e = (mb_exception_t *)P(self);
    if (!e) return 0;
    e->name = P(a2);
    e->reason = P(a3);
    mb_retain_field(e->name);
    mb_retain_field(e->reason);
    return self;
}
static u64 ne_class_exception(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    mb_class_t *cls = mb_foundation_nsexception_class();
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return 0;
    mb_exception_t *e = (mb_exception_t *)obj;
    e->name = P(a2); e->reason = P(a3); e->userInfo = P(a4);
    mb_retain_field(e->name);
    mb_retain_field(e->reason);
    mb_retain_field(e->userInfo);
    return U(objc_autorelease(obj));
}
static u64 ne_name(ARGS6) { UNUSED6; return U(((mb_exception_t *)P(self))->name); }
static u64 ne_reason(ARGS6) { UNUSED6; return U(((mb_exception_t *)P(self))->reason); }
static u64 ne_userInfo(ARGS6) { UNUSED6; return U(((mb_exception_t *)P(self))->userInfo); }
static u64 ne_raise(ARGS6) {
    UNUSED6;
    extern void mb_objc_exception_throw_host(void *exc);
    mb_objc_exception_throw_host(P(self));
    return 0;
}

const mb_host_method_t *mb_nsexception_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"initWithName:reason:userInfo:", "@40@0:8@16@24@32", (void *)ne_init},
        {"name", "@16@0:8", (void *)ne_name},
        {"reason", "@16@0:8", (void *)ne_reason},
        {"userInfo", "@16@0:8", (void *)ne_userInfo},
        {"raise", "v16@0:8", (void *)ne_raise},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nsexception_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"exceptionWithName:reason:userInfo:", "@40@0:8@16@24@32",
         (void *)ne_class_exception},
        {NULL, NULL, NULL}
    };
    return m;
}

/* ----------------------------------------------------------------- NSError */

static u64 nerr_class_error(ARGS6) {
    (void)sel; (void)a5;
    mb_class_t *cls = mb_foundation_nserror_class();
    void *obj = mb_objc_alloc_raw(cls, 0);
    if (!obj) return 0;
    mb_error_t *e = (mb_error_t *)obj;
    e->domain = P(a2);
    e->code = (int64_t)a3;
    e->userInfo = P(a4);
    mb_retain_field(e->domain);
    mb_retain_field(e->userInfo);
    return U(objc_autorelease(obj));
}
static u64 nerr_domain(ARGS6) { UNUSED6; return U(((mb_error_t *)P(self))->domain); }
static u64 nerr_code(ARGS6) { UNUSED6; return (u64)((mb_error_t *)P(self))->code; }
static u64 nerr_userInfo(ARGS6) { UNUSED6; return U(((mb_error_t *)P(self))->userInfo); }
static u64 nerr_description(ARGS6) {
    UNUSED6;
    mb_error_t *e = (mb_error_t *)P(self);
    char buf[256];
    const char *dom = "";
    if (e->domain && mb_nsstring_is_obj(e->domain))
        dom = mb_nsstring_cstr(e->domain, NULL);
    snprintf(buf, sizeof(buf), "<NSError %s %lld>", dom, (long long)e->code);
    return U(mb_nsstring_from_cstr(buf));
}

const mb_host_method_t *mb_nserror_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"domain", "@16@0:8", (void *)nerr_domain},
        {"code", "q16@0:8", (void *)nerr_code},
        {"userInfo", "@16@0:8", (void *)nerr_userInfo},
        {"description", "@16@0:8", (void *)nerr_description},
        {NULL, NULL, NULL}
    };
    return m;
}

const mb_host_method_t *mb_nserror_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"errorWithDomain:code:userInfo:", "@40@0:8@16q24@32",
         (void *)nerr_class_error},
        {NULL, NULL, NULL}
    };
    return m;
}

/* -------------------------------------------------- NSThread / NSRunLoop */

static void *g_thread_singleton;
static void *g_runloop_singleton;

static void *mb_singleton(mb_class_t *cls, void **slot) {
    if (!*slot) *slot = mb_objc_alloc_raw(cls, 0);
    return *slot;
}

static u64 nst_current(ARGS6) {
    UNUSED6;
    return U(mb_singleton(mb_foundation_nsthread_class(), &g_thread_singleton));
}
static u64 nst_isMain(ARGS6) { UNUSED6; return 1; }

static u64 nsl_current(ARGS6) {
    UNUSED6;
    return U(mb_singleton(mb_foundation_nsrunloop_class(), &g_runloop_singleton));
}
static u64 nsl_run(ARGS6) { UNUSED6; return 0; }
static u64 nsl_runMode(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a5;
    (void)a4;
    return 1;
}
static u64 nsl_runUntilDate(ARGS6) {
    (void)sel; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}

const mb_host_method_t *mb_nsthread_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"isMainThread", "c16@0:8", (void *)nst_isMain},
        {NULL, NULL, NULL}
    };
    return m;
}
const mb_host_method_t *mb_nsthread_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"currentThread", "@16@0:8", (void *)nst_current},
        {"mainThread", "@16@0:8", (void *)nst_current},
        {"isMainThread", "c16@0:8", (void *)nst_isMain},
        {NULL, NULL, NULL}
    };
    return m;
}
const mb_host_method_t *mb_nsrunloop_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"run", "v16@0:8", (void *)nsl_run},
        {"runMode:beforeDate:", "c32@0:8@16@24", (void *)nsl_runMode},
        {"runUntilDate:", "v24@0:8@16", (void *)nsl_runUntilDate},
        {NULL, NULL, NULL}
    };
    return m;
}
const mb_host_method_t *mb_nsrunloop_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"currentRunLoop", "@16@0:8", (void *)nsl_current},
        {"mainRunLoop", "@16@0:8", (void *)nsl_current},
        {NULL, NULL, NULL}
    };
    return m;
}
