/*
 * objc_proxy.c — minimal NSProxy (agent C, Wave 3).
 *
 * NSProxy is a root class (not an NSObject subclass) implementing the
 * NSObject protocol methods and forwarding: a selector not found on the
 * proxy's class chain is sent to -forwardInvocation: after asking
 * -methodSignatureForSelector: for the NSMethodSignature (the runtime's
 * message dispatch falls back to a forwarding host IMP).  The default
 * methodSignatureForSelector: returns nil and the default
 * forwardInvocation: does nothing (subclasses override both).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "objc_internal.h"
#include "mb_objc_invocation.h"

typedef uint64_t u64;
#define U(x) ((u64)(uintptr_t)(x))
#define P(x) ((void *)(uintptr_t)(x))
#define ARGS6 u64 self, u64 sel, u64 a2, u64 a3, u64 a4, u64 a5
#define UNUSED6 (void)sel; (void)a2; (void)a3; (void)a4; (void)a5

static mb_class_t *g_nsproxy;

static u64 px_dealloc(ARGS6) { UNUSED6; return 0; }
static u64 px_init(ARGS6) { UNUSED6; return self; }
static u64 px_description(ARGS6) {
    UNUSED6;
    return U(mb_objc_object_description(P(self)));
}
static u64 px_hash(ARGS6) {
    UNUSED6;
    uintptr_t x = (uintptr_t)P(self);
    return (u64)((x >> 4) ^ (x >> 20));
}
static u64 px_self(ARGS6) { UNUSED6; return self; }
static u64 px_class(ARGS6) {
    UNUSED6;
    return U(self ? *(void **)P(self) : NULL);
}
static u64 px_superclass(ARGS6) {
    UNUSED6;
    if (!self) return 0;
    mb_class_t *c = *(mb_class_t **)P(self);
    return U(c ? c->superclass : NULL);
}
static u64 px_isEqual(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return self == a2 ? 1 : 0;
}
static u64 px_isKindOfClass(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_class_t *c = self ? *(mb_class_t **)P(self) : NULL;
    mb_class_t *want = (mb_class_t *)P(a2);
    for (int i = 0; c && want && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}
static u64 px_isMemberOfClass(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return (self ? *(void **)P(self) : NULL) == P(a2) ? 1 : 0;
}
static u64 px_respondsToSelector(ARGS6) {
    UNUSED6;
    return (u64)object_respondsToSelector(P(self), P(a2));
}
static u64 px_conformsToProtocol(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return (u64)object_conformsToProtocol(P(self), P(a2));
}
static u64 px_performSelector(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    uint64_t r = 0;
    mb_objc_perform_selector(P(self), P(a2), 0, 0, &r);
    return r;
}
static u64 px_performSelector1(ARGS6) {
    (void)sel; (void)a4; (void)a5;
    uint64_t r = 0;
    mb_objc_perform_selector(P(self), P(a2), a3, 0, &r);
    return r;
}
static u64 px_performSelector2(ARGS6) {
    (void)sel; (void)a5;
    uint64_t r = 0;
    mb_objc_perform_selector(P(self), P(a2), a3, a4, &r);
    return r;
}
static u64 px_methodSignature(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    (void)self; (void)a2;
    return 0;   /* default: no signature; subclasses override */
}
static u64 px_forwardInvocation(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    (void)self; (void)a2;
    return 0;   /* default: nothing (subclasses override) */
}

static u64 px_class_alloc(ARGS6) {
    UNUSED6;
    return U(objc_alloc(P(self)));
}
static u64 px_class_allocWithZone(ARGS6) {
    UNUSED6;
    return U(objc_allocWithZone(P(self)));
}
static u64 px_class_class(ARGS6) { UNUSED6; return self; }
static u64 px_class_superclass(ARGS6) {
    UNUSED6;
    mb_class_t *c = (mb_class_t *)P(self);
    return U(c ? c->superclass : NULL);
}
static u64 px_class_isSubclassOf(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_class_t *c = (mb_class_t *)P(self);
    mb_class_t *want = (mb_class_t *)P(a2);
    for (int i = 0; c && want && i < 256; i++, c = c->superclass)
        if (c == want) return 1;
    return 0;
}
static u64 px_class_isKindOf(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    mb_class_t *c = (mb_class_t *)P(self);
    mb_class_t *want = (mb_class_t *)P(a2);
    return c && want && px_class_isSubclassOf(self, 0, a2, 0, 0, 0);
}
static u64 px_class_instancesRespond(ARGS6) {
    UNUSED6;
    return mb_objc_lookup_method_entry((mb_class_t *)P(self),
                                        (const char *)P(a2)) ? 1 : 0;
}
static u64 px_class_instanceMethodForSelector(ARGS6) {
    UNUSED6;
    return U(class_getMethodImplementation(P(self), P(a2)));
}
static u64 px_class_instanceMethodSignature(ARGS6) {
    UNUSED6;
    void *sig = mb_objc_method_signature_for_object(P(self), P(a2));
    return U(sig);
}
static u64 px_class_respondsToSelector(ARGS6) {
    UNUSED6;
    void *cls = P(self);
    if (!cls) return 0;
    mb_class_t *meta = *(mb_class_t **)cls;
    return mb_objc_lookup_method_entry(meta, (const char *)P(a2)) ? 1 : 0;
}
static u64 px_class_conformsToProtocol(ARGS6) {
    (void)sel; (void)a3; (void)a4; (void)a5;
    return (u64)class_conformsToProtocol(P(self), P(a2));
}

static const mb_host_method_t *proxy_instance_methods(void) {
    static const mb_host_method_t m[] = {
        {"dealloc", "v16@0:8", (void *)px_dealloc},
        {"init", "@16@0:8", (void *)px_init},
        {"description", "@16@0:8", (void *)px_description},
        {"debugDescription", "@16@0:8", (void *)px_description},
        {"hash", "Q16@0:8", (void *)px_hash},
        {"self", "@16@0:8", (void *)px_self},
        {"class", "#16@0:8", (void *)px_class},
        {"superclass", "#16@0:8", (void *)px_superclass},
        {"isEqual:", "c24@0:8@16", (void *)px_isEqual},
        {"isKindOfClass:", "c24@0:8#16", (void *)px_isKindOfClass},
        {"isMemberOfClass:", "c24@0:8#16", (void *)px_isMemberOfClass},
        {"respondsToSelector:", "c24@0:8:16", (void *)px_respondsToSelector},
        {"conformsToProtocol:", "c24@0:8@16", (void *)px_conformsToProtocol},
        {"performSelector:", "@24@0:8:16", (void *)px_performSelector},
        {"performSelector:withObject:", "@32@0:8:16@24",
         (void *)px_performSelector1},
        {"performSelector:withObject:withObject:", "@40@0:8:16@24@32",
         (void *)px_performSelector2},
        {"methodSignatureForSelector:", "@24@0:8:16", (void *)px_methodSignature},
        {"forwardInvocation:", "v24@0:8@16", (void *)px_forwardInvocation},
        {NULL, NULL, NULL}
    };
    return m;
}

static const mb_host_method_t *proxy_class_methods(void) {
    static const mb_host_method_t m[] = {
        {"alloc", "@16@0:8", (void *)px_class_alloc},
        {"allocWithZone:", "@24@0:8^v16", (void *)px_class_allocWithZone},
        {"class", "#16@0:8", (void *)px_class_class},
        {"superclass", "#16@0:8", (void *)px_class_superclass},
        {"isSubclassOfClass:", "c24@0:8#16", (void *)px_class_isSubclassOf},
        {"isKindOfClass:", "c24@0:8#16", (void *)px_class_isKindOf},
        {"instancesRespondToSelector:", "c24@0:8:16",
         (void *)px_class_instancesRespond},
        {"instanceMethodForSelector:", "^16@0:8:16",
         (void *)px_class_instanceMethodForSelector},
        {"instanceMethodSignatureForSelector:", "@24@0:8:16",
         (void *)px_class_instanceMethodSignature},
        {"respondsToSelector:", "c24@0:8:16",
         (void *)px_class_respondsToSelector},
        {"conformsToProtocol:", "c24@0:8@16",
         (void *)px_class_conformsToProtocol},
        {"methodSignatureForSelector:", "@24@0:8:16", (void *)px_methodSignature},
        {"forwardInvocation:", "v24@0:8@16", (void *)px_forwardInvocation},
        {NULL, NULL, NULL}
    };
    return m;
}

void mb_objc_proxy_init(void) {
    if (g_nsproxy) return;
    g_nsproxy = mb_objc_host_class_create("NSProxy", NULL, 8,
                                           proxy_instance_methods());
    if (g_nsproxy)
        mb_objc_host_add_methods(g_nsproxy, 1, proxy_class_methods());
}

void *mb_objc_proxy_class(void) {
    mb_objc_proxy_init();
    return g_nsproxy;
}

/* Forwarding path (called from the runtime's message dispatch when the
 * selector is not found on a proxy's class chain). */
int mb_objc_proxy_forward(void *self, void *sel, uint64_t a2, uint64_t a3,
                          uint64_t a4, uint64_t a5,
                          mb_objc_call_result_t *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!self || !sel || !out) return 0;
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    void *sel_sig = sel_registerName("methodSignatureForSelector:");
    if (!mb_objc_send_result(self, sel_sig, (uint64_t)(uintptr_t)sel, 0, 0, 0,
                             &r) || !r.ok || !r.x0)
        return 0;
    void *sig = (void *)(uintptr_t)r.x0;
    void *inv = mb_objc_invocation_with_signature(sig);
    if (!inv) return 0;
    void *sel_setTarget = sel_registerName("setTarget:");
    void *sel_setSelector = sel_registerName("setSelector:");
    void *sel_setArg = sel_registerName("setArgument:atIndex:");
    mb_objc_send_result(inv, sel_setTarget, (uint64_t)(uintptr_t)self, 0, 0, 0,
                        &r);
    mb_objc_send_result(inv, sel_setSelector, (uint64_t)(uintptr_t)sel, 0, 0, 0,
                        &r);
    uint64_t vals[4] = { a2, a3, a4, a5 };
    for (int i = 0; i < 4; i++)
        mb_objc_send_result(inv, sel_setArg, (uint64_t)(uintptr_t)&vals[i],
                            (uint64_t)(i + 2), 0, 0, &r);
    void *sel_fwd = sel_registerName("forwardInvocation:");
    if (!mb_objc_send_result(self, sel_fwd, (uint64_t)(uintptr_t)inv, 0, 0, 0,
                             &r)) {
        objc_release(inv);
        return 0;
    }
    uint64_t bits = 0;
    if (mb_objc_invocation_get_return_bits(inv, &bits)) out->x0 = bits;
    out->ok = 1;
    objc_release(inv);
    return 1;
}

static uint64_t mb_objc_proxy_forward_fn(uint64_t self, uint64_t sel,
                                          uint64_t a2, uint64_t a3,
                                          uint64_t a4, uint64_t a5) {
    mb_objc_call_result_t r;
    memset(&r, 0, sizeof(r));
    if (!mb_objc_proxy_forward((void *)(uintptr_t)self,
                                (void *)(uintptr_t)sel, a2, a3, a4, a5, &r))
        return 0;
    return r.x0;
}

void *mb_objc_proxy_forward_imp(void) {
    return (void *)(uintptr_t)&mb_objc_proxy_forward_fn;
}
