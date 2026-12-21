/*
 * objc_msgsend_stub.S — ARM64 guest-side objc_msgSend trampoline.
 *
 * The host shim-call interface passes only x0..x5 and returns one x0 value.
 * To invoke guest methods (and preserve FP arguments/returns) we provide the
 * real entry points here.  They call the host lookup helper
 * mb_objc_lookup_imp(self, sel, out) which fills:
 *   out+0  IMP
 *   out+8  kind (0 host int, 1 host double, 2 host float, 3 guest,
 *                4 hook, 5 not found)
 *   out+16 FP snapshot pointer
 *   out+24 receiver (self) to call with
 *   out+32 selector to call with
 * kind 4 runs the hook IMP, then retries dispatch (used for +load,
 * +initialize and dealloc).
 */
.text
.macro MB_MSG_STUB name, lookup
.globl \name
.p2align 2
\name:
    stp x0, x1, [sp, #-192]!
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    str x8, [sp, #64]
    str x30, [sp, #72]
    stp d0, d1, [sp, #80]
    stp d2, d3, [sp, #96]
    stp d4, d5, [sp, #112]
    stp d6, d7, [sp, #128]
1:
    /* Publish the caller's SP (before this frame) in the scratch struct's
     * reserved slot (+40, sp+184): Apple's ARM64 variadic ABI passes
     * variadic arguments on the guest stack at the caller's SP, so the
     * lookup helper hands it to variadic host IMPs (stringWithFormat:). */
    add x9, sp, #192
    str x9, [sp, #184]
    ldr x0, [sp, #0]
    ldr x1, [sp, #8]
    add x2, sp, #144
    adrp x16, \lookup@GOTPAGE
    ldr x16, [x16, \lookup@GOTPAGEOFF]
    blr x16
    ldr x16, [sp, #144]
    cbz x16, 8f
    ldr x9, [sp, #152]
    cmp x9, #4
    b.eq 6f
    ldr x2, [sp, #16]
    ldr x3, [sp, #24]
    ldr x4, [sp, #32]
    ldr x5, [sp, #40]
    ldr x6, [sp, #48]
    ldr x7, [sp, #56]
    ldr x8, [sp, #64]
    ldp d0, d1, [sp, #80]
    ldp d2, d3, [sp, #96]
    ldp d4, d5, [sp, #112]
    ldp d6, d7, [sp, #128]
    ldr x9, [sp, #152]
    cmp x9, #3
    b.eq 3f
    ldr x9, [sp, #160]
    cbz x9, 3f
    stp d0, d1, [x9]
    stp d2, d3, [x9, #16]
    stp d4, d5, [x9, #32]
    stp d6, d7, [x9, #48]
3:
    ldr x0, [sp, #168]
    ldr x1, [sp, #176]
    blr x16
    ldr x9, [sp, #152]
    cmp x9, #1
    b.eq 4f
    cmp x9, #2
    b.eq 5f
    b 9f
4:
    fmov d0, x0
    b 9f
5:
    fmov s0, w0
    b 9f
6:
    ldr x0, [sp, #168]
    ldr x1, [sp, #176]
    blr x16
    adrp x16, _mb_objc_hook_done@GOTPAGE
    ldr x16, [x16, _mb_objc_hook_done@GOTPAGEOFF]
    blr x16
    b 1b
8:
    mov x0, xzr
    fmov d0, xzr
9:
    ldr x30, [sp, #72]
    add sp, sp, #192
    ret
.endm

MB_MSG_STUB _objc_msgSend, _mb_objc_lookup_imp
MB_MSG_STUB _objc_msgSendSuper2, _mb_objc_lookup_super2_imp
MB_MSG_STUB _objc_msgSendSuper, _mb_objc_lookup_super_imp

.globl _objc_msgSend_fpret
.p2align 2
_objc_msgSend_fpret:
    b _objc_msgSend

.globl _objc_msgSend_stret
.p2align 2
_objc_msgSend_stret:
    b _objc_msgSend

/* _NSLog guest trampoline: Apple's ARM64 variadic ABI passes variadic
 * arguments on the guest stack at the caller's SP.  Capture SP into x1 and
 * call the host mb_nslog_va_shim(fmt, sp), which formats from 8-byte stack
 * slots (numeric, %@, %s and %f all read the stack). */
.globl _NSLog
.p2align 2
_NSLog:
    mov x1, sp
    stp x29, x30, [sp, #-16]!
    adrp x16, _mb_nslog_va_shim@GOTPAGE
    ldr x16, [x16, _mb_nslog_va_shim@GOTPAGEOFF]
    blr x16
    ldp x29, x30, [sp], #16
    ret
