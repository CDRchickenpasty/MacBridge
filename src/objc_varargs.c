/*
 * objc_varargs.c — caller SP for direct libSystem C calls (_NSLog).
 *
 * Apple's ARM64 variadic ABI passes variadic arguments on the guest stack
 * at the caller's SP.  src/arm64.c do_branch publishes c->sp through the
 * weak mb_shim_enter hook (registration-script anchor) before running a
 * host shim; mb_nslog_shim reads it so direct _NSLog calls in real apps
 * read the same stack slots.  Test binaries use the guest _NSLog
 * trampoline in objc_msgsend_stub.S, which passes SP explicitly to
 * mb_nslog_va_shim.
 */
#define _GNU_SOURCE
#include <stdint.h>

#include "objc_internal.h"

#if defined(__GNUC__) || defined(__clang__)
static __thread uint64_t g_shim_enter_sp;
#else
static uint64_t g_shim_enter_sp;
#endif

/* Called by the arm64.c do_branch weak hook (registration script anchor)
 * before guest -> host shim calls. */
void mb_shim_enter(uint64_t sp) {
    g_shim_enter_sp = sp;
}

uint64_t mb_objc_shim_call_sp(void) {
    return g_shim_enter_sp;
}
