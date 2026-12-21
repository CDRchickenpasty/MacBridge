/*
 * ns_objc_bridge_returns.h — full-width return capture for guest IMPs
 * called from the host side of AppKit's ObjC bridge (DD-E4 a).
 *
 * The existing AppKit C-shim re-entry (mb_appkit_call_guest_fn) returns only
 * the low byte of x0 because mb_a64_run's exit_code is an int.  The new
 * implementation in ns_objc_bridge_returns.c re-enters the ARM64 engine
 * through a synthetic guest trampoline (its own page, like agent A's
 * thread guest stub) that stores the full x0, x1 and v0 (d0) return
 * registers into guest-mapped memory before returning to the sentinel.
 *
 * Result kinds:
 *   NSInteger/BOOL/int/pointer/object -> x0 (full 64-bit)
 *   16-byte integer/pointer struct    -> x0 (low word) + x1 (high word)
 *   double                            -> v0 (IEEE-754 bits)
 * Gaps (documented, not claimed): HFA struct returns beyond v0 (e.g. a
 * 2-double struct uses v0+v1), long double, and >16-byte structs via the
 * x8 hidden-return pointer.
 */
#ifndef MB_APPKIT_NS_OBJC_BRIDGE_RETURNS_H
#define MB_APPKIT_NS_OBJC_BRIDGE_RETURNS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MB_APPKIT_RET_INT = 0,       /* x0: integer/BOOL/pointer/object */
    MB_APPKIT_RET_DOUBLE = 1,    /* v0: double bits */
    MB_APPKIT_RET_STRUCT2 = 2,   /* x0 + x1: 16-byte integer/pointer struct */
    MB_APPKIT_RET_VOID = 3
} mb_appkit_imp_return_kind_t;

typedef struct {
    uint64_t x0;   /* full 64-bit integer/pointer/object result */
    uint64_t x1;   /* second 8-byte word for 16-byte integer/pointer structs */
    double   v0;   /* floating-point result (d0) */
    int      ok;   /* 1 when the guest IMP ran and the capture succeeded */
} mb_appkit_imp_result_t;

/* Call a guest ARM64 IMP (fn) with the ObjC calling convention
 * (x0=self, x1=selector, x2..x5=args), capturing full x0/x1/v0.
 * `fn` is a guest address; returns 1 on success and fills *out. */
int mb_appkit_guest_imp_call(uint64_t fn, uint64_t self, uint64_t selector,
                             uint64_t a2, uint64_t a3, uint64_t a4,
                             uint64_t a5, mb_appkit_imp_result_t *out);

/* Same call with the expected return kind (selects which captured
 * register is the result; never truncates an integer/pointer to 8 bits). */
int mb_appkit_guest_imp_call_typed(uint64_t fn, uint64_t self,
                                   uint64_t selector, uint64_t a2,
                                   uint64_t a3, uint64_t a4, uint64_t a5,
                                   mb_appkit_imp_return_kind_t kind,
                                   mb_appkit_imp_result_t *out);

/* Bridge-side typed send: looks up selector on obj in the runtime and
 * invokes a host IMP directly or a guest IMP through the full capture.
 * Supported return kinds: INT (x0), DOUBLE (v0), STRUCT2 (x0/x1). */
int mb_appkit_bridge_send_result(void *obj, const char *selector,
                                 uint64_t arg1, uint64_t arg2,
                                 mb_appkit_imp_return_kind_t kind,
                                 mb_appkit_imp_result_t *out);

/* True when the guest re-entry trampoline is available (link context and
 * mapped guest segments present). */
int mb_appkit_guest_imp_call_available(void);

#ifdef __cplusplus
}
#endif

#endif /* MB_APPKIT_NS_OBJC_BRIDGE_RETURNS_H */
