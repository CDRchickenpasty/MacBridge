/*
 * cfport_stub.S — guest trampoline for CFMessagePortSendRequest.
 *
 * The ARM64 engine's generic shim bridge forwards only x0..x5 to host shims
 * (no d0/d1).  CFMessagePortSendRequest takes two doubles and two pointers
 * after x2, so this trampoline spills x0..x7 and d0/d1 into a 10-slot array
 * and calls the MacBridge-private host helper mb_xpc_cf_send_request7 with
 * x0 = pointer to the array.  The helper writes *returnData and returns the
 * SInt32 status, which this trampoline returns in x0.
 */
.text
.globl _CFMessagePortSendRequest
.align 2
_CFMessagePortSendRequest:
    stp x29, x30, [sp, #-16]!
    sub sp, sp, #96
    stp x0, x1, [sp]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    str d0, [sp, #64]
    str d1, [sp, #72]
    str x8, [sp, #80]
    mov x0, sp
    bl _mb_xpc_cf_send_request7
    add sp, sp, #96
    ldp x29, x30, [sp], #16
    ret
