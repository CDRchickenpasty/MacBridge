	.build_version macos, 11, 0
	.section	__TEXT,__text,regular,pure_instructions
	.globl	_main                           ; -- Begin function main
	.p2align	2
_main:                                  ; @main
Lfunc_begin0:
	.cfi_startproc
	.cfi_personality 155, ___objc_personality_v0
	.cfi_lsda 16, Lexception0
; %bb.0:
	sub	sp, sp, #80
	stp	x29, x30, [sp, #64]             ; 16-byte Folded Spill
	add	x29, sp, #64
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	stur	wzr, [x29, #-4]
	adrp	x8, _OBJC_CLASSLIST_REFERENCES_$_@PAGE
	ldr	x0, [x8, _OBJC_CLASSLIST_REFERENCES_$_@PAGEOFF]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_@PAGEOFF]
	adrp	x2, l__unnamed_nsstring_@PAGE
	add	x2, x2, l__unnamed_nsstring_@PAGEOFF
	adrp	x3, l__unnamed_nsstring_.2@PAGE
	add	x3, x3, l__unnamed_nsstring_.2@PAGEOFF
	mov	x4, #0                          ; =0x0
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	stur	x0, [x29, #-16]
	ldur	x0, [x29, #-16]
	str	x0, [sp, #16]                   ; 8-byte Folded Spill
	bl	_objc_retainAutorelease
	ldr	x0, [sp, #16]                   ; 8-byte Folded Reload
Ltmp0:
	bl	_objc_exception_throw
Ltmp1:
	b	LBB0_1
LBB0_1:
	brk	#0x1
LBB0_2:
Ltmp2:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	b	LBB0_3
LBB0_3:
	ldur	w8, [x29, #-28]
	subs	w8, w8, #1
	b.ne	LBB0_9
	b	LBB0_4
LBB0_4:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #8]                    ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x8, [sp, #8]                    ; 8-byte Folded Reload
	add	x0, sp, #24
	str	x8, [sp, #24]
	ldr	x8, [sp, #24]
	ldur	x9, [x29, #-16]
	subs	x8, x8, x9
	cset	w8, eq
	stur	w8, [x29, #-4]
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB0_5
LBB0_5:
	ldur	w8, [x29, #-4]
	cbz	w8, LBB0_7
	b	LBB0_6
LBB0_6:
	adrp	x0, l_.str.3@PAGE
	add	x0, x0, l_.str.3@PAGEOFF
	bl	_mb_puts
	b	LBB0_8
LBB0_7:
	adrp	x0, l_.str.4@PAGE
	add	x0, x0, l_.str.4@PAGEOFF
	mov	w1, #1                          ; =0x1
	bl	_mb_fail
	b	LBB0_8
LBB0_8:
	sub	x0, x29, #16
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	mov	w0, #0                          ; =0x0
	ldp	x29, x30, [sp, #64]             ; 16-byte Folded Reload
	add	sp, sp, #80
	ret
LBB0_9:
	ldur	x0, [x29, #-24]
	bl	__Unwind_Resume
Lfunc_end0:
	.cfi_endproc
	.section	__TEXT,__gcc_except_tab
	.p2align	2, 0x0
GCC_except_table0:
Lexception0:
	.byte	255                             ; @LPStart Encoding = omit
	.byte	155                             ; @TType Encoding = indirect pcrel sdata4
	.uleb128 Lttbase0-Lttbaseref0
Lttbaseref0:
	.byte	1                               ; Call site Encoding = uleb128
	.uleb128 Lcst_end0-Lcst_begin0
Lcst_begin0:
	.uleb128 Lfunc_begin0-Lfunc_begin0      ; >> Call Site 1 <<
	.uleb128 Ltmp0-Lfunc_begin0             ;   Call between Lfunc_begin0 and Ltmp0
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp0-Lfunc_begin0             ; >> Call Site 2 <<
	.uleb128 Ltmp1-Ltmp0                    ;   Call between Ltmp0 and Ltmp1
	.uleb128 Ltmp2-Lfunc_begin0             ;     jumps to Ltmp2
	.byte	1                               ;   On action: 1
	.uleb128 Ltmp1-Lfunc_begin0             ; >> Call Site 3 <<
	.uleb128 Lfunc_end0-Ltmp1               ;   Call between Ltmp1 and Lfunc_end0
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
Lcst_end0:
	.byte	1                               ; >> Action Record 1 <<
                                        ;   Catch TypeInfo 1
	.byte	0                               ;   No further actions
	.p2align	2, 0x0
                                        ; >> Catch TypeInfos <<
Ltmp3:                                  ; TypeInfo 1
	.long	_OBJC_EHTYPE_id@GOT-Ltmp3
Lttbase0:
	.p2align	2, 0x0
                                        ; -- End function
	.section	__TEXT,__text,regular,pure_instructions
	.p2align	2                               ; -- Begin function mb_puts
_mb_puts:                               ; @mb_puts
	.cfi_startproc
; %bb.0:
	sub	sp, sp, #32
	stp	x29, x30, [sp, #16]             ; 16-byte Folded Spill
	add	x29, sp, #16
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	str	x0, [sp, #8]
	ldr	x8, [sp, #8]
	str	x8, [sp]                        ; 8-byte Folded Spill
	ldr	x0, [sp, #8]
	bl	_mb_strlen
	mov	x1, x0
	ldr	x0, [sp]                        ; 8-byte Folded Reload
	bl	_mb_write
	ldp	x29, x30, [sp, #16]             ; 16-byte Folded Reload
	add	sp, sp, #32
	ret
	.cfi_endproc
                                        ; -- End function
	.p2align	2                               ; -- Begin function mb_fail
_mb_fail:                               ; @mb_fail
	.cfi_startproc
; %bb.0:
	sub	sp, sp, #48
	stp	x29, x30, [sp, #32]             ; 16-byte Folded Spill
	add	x29, sp, #32
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	stur	x0, [x29, #-8]
	stur	w1, [x29, #-12]
	adrp	x0, l_.str.5@PAGE
	add	x0, x0, l_.str.5@PAGEOFF
	bl	_mb_puts
	ldur	x0, [x29, #-8]
	bl	_mb_puts
	adrp	x0, l_.str.6@PAGE
	add	x0, x0, l_.str.6@PAGEOFF
	bl	_mb_puts
	ldur	w8, [x29, #-12]
	subs	w8, w8, #10
	b.lt	LBB2_2
	b	LBB2_1
LBB2_1:
	ldur	w8, [x29, #-12]
	mov	w9, #10                         ; =0xa
	sdiv	w8, w8, w9
	add	w8, w8, #48
	sub	x0, x29, #14
	sturb	w8, [x29, #-14]
	sturb	wzr, [x29, #-13]
	bl	_mb_puts
	b	LBB2_2
LBB2_2:
	ldur	w8, [x29, #-12]
	mov	w10, #10                        ; =0xa
	sdiv	w9, w8, w10
	mul	w9, w9, w10
	subs	w8, w8, w9
	add	w8, w8, #48
	add	x0, sp, #15
	strb	w8, [sp, #15]
	mov	w8, #10                         ; =0xa
	strb	w8, [sp, #16]
	strb	wzr, [sp, #17]
	bl	_mb_puts
	ldur	w0, [x29, #-12]
	bl	_mb_exit
	ldp	x29, x30, [sp, #32]             ; 16-byte Folded Reload
	add	sp, sp, #48
	ret
	.cfi_endproc
                                        ; -- End function
	.p2align	2                               ; -- Begin function mb_write
_mb_write:                              ; @mb_write
	.cfi_startproc
; %bb.0:
	sub	sp, sp, #32
	stp	x29, x30, [sp, #16]             ; 16-byte Folded Spill
	add	x29, sp, #16
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	str	x0, [sp, #8]
	str	x1, [sp]
	ldr	x2, [sp, #8]
	ldr	x3, [sp]
	mov	x0, #4                          ; =0x4
	mov	x1, #1                          ; =0x1
	bl	_mb_syscall
	ldp	x29, x30, [sp, #16]             ; 16-byte Folded Reload
	add	sp, sp, #32
	ret
	.cfi_endproc
                                        ; -- End function
	.p2align	2                               ; -- Begin function mb_strlen
_mb_strlen:                             ; @mb_strlen
; %bb.0:
	sub	sp, sp, #16
	str	x0, [sp, #8]
	str	xzr, [sp]
	b	LBB4_1
LBB4_1:                                 ; =>This Inner Loop Header: Depth=1
	ldr	x8, [sp, #8]
	ldr	x9, [sp]
	add	x8, x8, x9
	ldrb	w8, [x8]
	cbz	w8, LBB4_3
	b	LBB4_2
LBB4_2:                                 ;   in Loop: Header=BB4_1 Depth=1
	ldr	x8, [sp]
	add	x8, x8, #1
	str	x8, [sp]
	b	LBB4_1
LBB4_3:
	ldr	x0, [sp]
	add	sp, sp, #16
	ret
                                        ; -- End function
	.p2align	2                               ; -- Begin function mb_syscall
_mb_syscall:                            ; @mb_syscall
; %bb.0:
	sub	sp, sp, #64
	str	x0, [sp, #56]
	str	x1, [sp, #48]
	str	x2, [sp, #40]
	str	x3, [sp, #32]
	ldr	x9, [sp, #56]
	mov	x8, #33554432                   ; =0x2000000
	orr	x8, x8, x9
	str	x8, [sp, #24]
	ldr	x8, [sp, #48]
	str	x8, [sp, #16]
	ldr	x8, [sp, #40]
	str	x8, [sp, #8]
	ldr	x8, [sp, #32]
	str	x8, [sp]
	ldr	x0, [sp, #16]
	ldr	x16, [sp, #24]
	ldr	x1, [sp, #8]
	ldr	x2, [sp]
	; InlineAsm Start
	svc	#0x80
	; InlineAsm End
	str	x0, [sp, #16]
	ldr	x0, [sp, #16]
	add	sp, sp, #64
	ret
                                        ; -- End function
	.p2align	2                               ; -- Begin function mb_exit
_mb_exit:                               ; @mb_exit
; %bb.0:
	sub	sp, sp, #32
	stp	x29, x30, [sp, #16]             ; 16-byte Folded Spill
	add	x29, sp, #16
	stur	w0, [x29, #-4]
	ldursw	x1, [x29, #-4]
	mov	x0, #1                          ; =0x1
	mov	x3, #0                          ; =0x0
	mov	x2, x3
	bl	_mb_syscall
	b	LBB6_1
LBB6_1:                                 ; =>This Inner Loop Header: Depth=1
	b	LBB6_1
                                        ; -- End function
	.section	__DATA,__objc_classrefs,regular,no_dead_strip
	.p2align	3, 0x0                          ; @"OBJC_CLASSLIST_REFERENCES_$_"
_OBJC_CLASSLIST_REFERENCES_$_:
	.quad	_OBJC_CLASS_$_NSException

	.section	__TEXT,__cstring,cstring_literals
l_.str:                                 ; @.str
	.asciz	"Single"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_
l__unnamed_nsstring_:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str
	.long	6                               ; 0x6
	.space	4

	.section	__TEXT,__cstring,cstring_literals
l_.str.1:                               ; @.str.1
	.asciz	"same-frame"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_.2
l__unnamed_nsstring_.2:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str.1
	.long	10                              ; 0xa
	.space	4

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_:                  ; @OBJC_METH_VAR_NAME_
	.asciz	"exceptionWithName:reason:userInfo:"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_
_OBJC_SELECTOR_REFERENCES_:
	.quad	l_OBJC_METH_VAR_NAME_

	.section	__TEXT,__cstring,cstring_literals
l_.str.3:                               ; @.str.3
	.asciz	"OK agent-g-throw-single\n"

l_.str.4:                               ; @.str.4
	.asciz	"throw-single"

l_.str.5:                               ; @.str.5
	.asciz	"FAIL "

l_.str.6:                               ; @.str.6
	.asciz	" "

	.section	__DATA,__objc_imageinfo,regular,no_dead_strip
L_OBJC_IMAGE_INFO:
	.long	0
	.long	64

.subsections_via_symbols
