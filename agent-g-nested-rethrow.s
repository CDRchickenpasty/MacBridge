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
	sub	sp, sp, #96
	stp	x29, x30, [sp, #80]             ; 16-byte Folded Spill
	add	x29, sp, #80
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
Ltmp0:
	bl	_inner_rethrow
Ltmp1:
	b	LBB0_1
LBB0_1:
	b	LBB0_2
LBB0_2:
	ldur	w8, [x29, #-4]
	cbz	w8, LBB0_14
	b	LBB0_3
LBB0_3:
	adrp	x0, l_.str.7@PAGE
	add	x0, x0, l_.str.7@PAGEOFF
	bl	_mb_puts
	b	LBB0_15
LBB0_4:
Ltmp2:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	b	LBB0_5
LBB0_5:
	ldur	w8, [x29, #-28]
	subs	w8, w8, #1
	b.ne	LBB0_16
	b	LBB0_6
LBB0_6:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #16]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x0, [sp, #16]                   ; 8-byte Folded Reload
	str	x0, [sp, #40]
	ldr	x9, [sp, #40]
	ldur	x10, [x29, #-16]
	mov	w8, #0                          ; =0x0
	and	w8, w8, #0x1
	and	w8, w8, #0x1
	strb	w8, [sp, #31]
	mov	w8, #0                          ; =0x0
	subs	x9, x9, x10
	str	w8, [sp, #24]                   ; 4-byte Folded Spill
	b.ne	LBB0_10
	b	LBB0_7
LBB0_7:
	ldr	x0, [sp, #40]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.4@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.4@PAGEOFF]
Ltmp3:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
	str	x0, [sp, #8]                    ; 8-byte Folded Spill
Ltmp4:
	b	LBB0_8
LBB0_8:
	ldr	x0, [sp, #8]                    ; 8-byte Folded Reload
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	mov	x8, x0
	str	x8, [sp, #32]
	mov	w8, #1                          ; =0x1
	and	w8, w8, #0x1
	and	w8, w8, #0x1
	strb	w8, [sp, #31]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.6@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.6@PAGEOFF]
Ltmp5:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	adrp	x2, l__unnamed_nsstring_@PAGE
	add	x2, x2, l__unnamed_nsstring_@PAGEOFF
	blr	x8
	str	w0, [sp, #4]                    ; 4-byte Folded Spill
Ltmp6:
	b	LBB0_9
LBB0_9:
	ldr	w8, [sp, #4]                    ; 4-byte Folded Reload
	subs	w8, w8, #0
	cset	w8, ne
	str	w8, [sp, #24]                   ; 4-byte Folded Spill
	b	LBB0_10
LBB0_10:
	ldr	w8, [sp, #24]                   ; 4-byte Folded Reload
	and	w8, w8, #0x1
	stur	w8, [x29, #-4]
	ldrb	w8, [sp, #31]
	tbz	w8, #0, LBB0_12
	b	LBB0_11
LBB0_11:
	ldr	x0, [sp, #32]
	adrp	x8, _objc_release@GOTPAGE
	ldr	x8, [x8, _objc_release@GOTPAGEOFF]
	blr	x8
	b	LBB0_12
LBB0_12:
	add	x0, sp, #40
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB0_2
LBB0_13:
Ltmp7:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	bl	_objc_end_catch
	b	LBB0_16
LBB0_14:
	adrp	x0, l_.str.8@PAGE
	add	x0, x0, l_.str.8@PAGEOFF
	mov	w1, #1                          ; =0x1
	bl	_mb_fail
	b	LBB0_15
LBB0_15:
	sub	x0, x29, #16
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	mov	w0, #0                          ; =0x0
	ldp	x29, x30, [sp, #80]             ; 16-byte Folded Reload
	add	sp, sp, #96
	ret
LBB0_16:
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
	.uleb128 Ltmp3-Ltmp1                    ;   Call between Ltmp1 and Ltmp3
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp3-Lfunc_begin0             ; >> Call Site 4 <<
	.uleb128 Ltmp4-Ltmp3                    ;   Call between Ltmp3 and Ltmp4
	.uleb128 Ltmp7-Lfunc_begin0             ;     jumps to Ltmp7
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp4-Lfunc_begin0             ; >> Call Site 5 <<
	.uleb128 Ltmp5-Ltmp4                    ;   Call between Ltmp4 and Ltmp5
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp5-Lfunc_begin0             ; >> Call Site 6 <<
	.uleb128 Ltmp6-Ltmp5                    ;   Call between Ltmp5 and Ltmp6
	.uleb128 Ltmp7-Lfunc_begin0             ;     jumps to Ltmp7
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp6-Lfunc_begin0             ; >> Call Site 7 <<
	.uleb128 Lfunc_end0-Ltmp6               ;   Call between Ltmp6 and Lfunc_end0
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
Lcst_end0:
	.byte	1                               ; >> Action Record 1 <<
                                        ;   Catch TypeInfo 1
	.byte	0                               ;   No further actions
	.p2align	2, 0x0
                                        ; >> Catch TypeInfos <<
Ltmp8:                                  ; TypeInfo 1
	.long	_OBJC_EHTYPE_$_NSException@GOT-Ltmp8
Lttbase0:
	.p2align	2, 0x0
                                        ; -- End function
	.section	__TEXT,__text,regular,pure_instructions
	.p2align	2                               ; -- Begin function inner_rethrow
_inner_rethrow:                         ; @inner_rethrow
Lfunc_begin1:
	.cfi_startproc
	.cfi_personality 155, ___objc_personality_v0
	.cfi_lsda 16, Lexception1
; %bb.0:
	sub	sp, sp, #80
	stp	x29, x30, [sp, #64]             ; 16-byte Folded Spill
	add	x29, sp, #64
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	mov	x1, x0
	sub	x0, x29, #16
                                        ; kill: def $x8 killed $xzr
	stur	xzr, [x29, #-16]
	bl	_objc_storeStrong
	ldur	x0, [x29, #-16]
	str	x0, [sp, #8]                    ; 8-byte Folded Spill
	bl	_objc_retainAutorelease
	ldr	x0, [sp, #8]                    ; 8-byte Folded Reload
Ltmp9:
	bl	_objc_exception_throw
Ltmp10:
	b	LBB1_1
LBB1_1:
	brk	#0x1
LBB1_2:
Ltmp11:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	b	LBB1_3
LBB1_3:
	ldur	w8, [x29, #-28]
	subs	w8, w8, #1
	b.ne	LBB1_10
	b	LBB1_4
LBB1_4:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp]                        ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x0, [sp]                        ; 8-byte Folded Reload
	str	x0, [sp, #24]
	ldr	x8, [sp, #24]
	ldur	x9, [x29, #-16]
	subs	x8, x8, x9
	b.eq	LBB1_6
	b	LBB1_5
LBB1_5:
	stur	wzr, [x29, #-4]
	mov	w8, #1                          ; =0x1
	str	w8, [sp, #20]
	add	x0, sp, #24
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB1_9
LBB1_6:
Ltmp12:
	bl	_objc_exception_rethrow
Ltmp13:
	b	LBB1_7
LBB1_7:
	brk	#0x1
LBB1_8:
Ltmp14:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	bl	_objc_end_catch
	b	LBB1_10
LBB1_9:
	sub	x0, x29, #16
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	ldur	w0, [x29, #-4]
	ldp	x29, x30, [sp, #64]             ; 16-byte Folded Reload
	add	sp, sp, #80
	ret
LBB1_10:
	ldur	x0, [x29, #-24]
	bl	__Unwind_Resume
Lfunc_end1:
	.cfi_endproc
	.section	__TEXT,__gcc_except_tab
	.p2align	2, 0x0
GCC_except_table1:
Lexception1:
	.byte	255                             ; @LPStart Encoding = omit
	.byte	155                             ; @TType Encoding = indirect pcrel sdata4
	.uleb128 Lttbase1-Lttbaseref1
Lttbaseref1:
	.byte	1                               ; Call site Encoding = uleb128
	.uleb128 Lcst_end1-Lcst_begin1
Lcst_begin1:
	.uleb128 Lfunc_begin1-Lfunc_begin1      ; >> Call Site 1 <<
	.uleb128 Ltmp9-Lfunc_begin1             ;   Call between Lfunc_begin1 and Ltmp9
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp9-Lfunc_begin1             ; >> Call Site 2 <<
	.uleb128 Ltmp10-Ltmp9                   ;   Call between Ltmp9 and Ltmp10
	.uleb128 Ltmp11-Lfunc_begin1            ;     jumps to Ltmp11
	.byte	1                               ;   On action: 1
	.uleb128 Ltmp10-Lfunc_begin1            ; >> Call Site 3 <<
	.uleb128 Ltmp12-Ltmp10                  ;   Call between Ltmp10 and Ltmp12
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp12-Lfunc_begin1            ; >> Call Site 4 <<
	.uleb128 Ltmp13-Ltmp12                  ;   Call between Ltmp12 and Ltmp13
	.uleb128 Ltmp14-Lfunc_begin1            ;     jumps to Ltmp14
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp13-Lfunc_begin1            ; >> Call Site 5 <<
	.uleb128 Lfunc_end1-Ltmp13              ;   Call between Ltmp13 and Lfunc_end1
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
Lcst_end1:
	.byte	1                               ; >> Action Record 1 <<
                                        ;   Catch TypeInfo 1
	.byte	0                               ;   No further actions
	.p2align	2, 0x0
                                        ; >> Catch TypeInfos <<
Ltmp15:                                 ; TypeInfo 1
	.long	_OBJC_EHTYPE_$_NSException@GOT-Ltmp15
Lttbase1:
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
	adrp	x0, l_.str.9@PAGE
	add	x0, x0, l_.str.9@PAGEOFF
	bl	_mb_puts
	ldur	x0, [x29, #-8]
	bl	_mb_puts
	adrp	x0, l_.str.10@PAGE
	add	x0, x0, l_.str.10@PAGEOFF
	bl	_mb_puts
	ldur	w8, [x29, #-12]
	subs	w8, w8, #10
	b.lt	LBB3_2
	b	LBB3_1
LBB3_1:
	ldur	w8, [x29, #-12]
	mov	w9, #10                         ; =0xa
	sdiv	w8, w8, w9
	add	w8, w8, #48
	sub	x0, x29, #14
	sturb	w8, [x29, #-14]
	sturb	wzr, [x29, #-13]
	bl	_mb_puts
	b	LBB3_2
LBB3_2:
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
	b	LBB5_1
LBB5_1:                                 ; =>This Inner Loop Header: Depth=1
	ldr	x8, [sp, #8]
	ldr	x9, [sp]
	add	x8, x8, x9
	ldrb	w8, [x8]
	cbz	w8, LBB5_3
	b	LBB5_2
LBB5_2:                                 ;   in Loop: Header=BB5_1 Depth=1
	ldr	x8, [sp]
	add	x8, x8, #1
	str	x8, [sp]
	b	LBB5_1
LBB5_3:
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
	b	LBB7_1
LBB7_1:                                 ; =>This Inner Loop Header: Depth=1
	b	LBB7_1
                                        ; -- End function
	.section	__DATA,__objc_classrefs,regular,no_dead_strip
	.p2align	3, 0x0                          ; @"OBJC_CLASSLIST_REFERENCES_$_"
_OBJC_CLASSLIST_REFERENCES_$_:
	.quad	_OBJC_CLASS_$_NSException

	.section	__TEXT,__cstring,cstring_literals
l_.str:                                 ; @.str
	.asciz	"Nested"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_
l__unnamed_nsstring_:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str
	.long	6                               ; 0x6
	.space	4

	.section	__TEXT,__cstring,cstring_literals
l_.str.1:                               ; @.str.1
	.asciz	"rethrow"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_.2
l__unnamed_nsstring_.2:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str.1
	.long	7                               ; 0x7
	.space	4

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_:                  ; @OBJC_METH_VAR_NAME_
	.asciz	"exceptionWithName:reason:userInfo:"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_
_OBJC_SELECTOR_REFERENCES_:
	.quad	l_OBJC_METH_VAR_NAME_

	.section	__TEXT,__objc_classname,cstring_literals
l_OBJC_CLASS_NAME_:                     ; @OBJC_CLASS_NAME_
	.asciz	"NSException"

	.section	__DATA,__data
	.globl	_OBJC_EHTYPE_$_NSException      ; @"OBJC_EHTYPE_$_NSException"
	.weak_definition	_OBJC_EHTYPE_$_NSException
	.p2align	3, 0x0
_OBJC_EHTYPE_$_NSException:
	.quad	_objc_ehtype_vtable+16
	.quad	l_OBJC_CLASS_NAME_
	.quad	_OBJC_CLASS_$_NSException

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_.3:                ; @OBJC_METH_VAR_NAME_.3
	.asciz	"name"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_.4
_OBJC_SELECTOR_REFERENCES_.4:
	.quad	l_OBJC_METH_VAR_NAME_.3

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_.5:                ; @OBJC_METH_VAR_NAME_.5
	.asciz	"isEqualToString:"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_.6
_OBJC_SELECTOR_REFERENCES_.6:
	.quad	l_OBJC_METH_VAR_NAME_.5

	.section	__TEXT,__cstring,cstring_literals
l_.str.7:                               ; @.str.7
	.asciz	"OK agent-g-nested-rethrow\n"

l_.str.8:                               ; @.str.8
	.asciz	"nested-rethrow"

l_.str.9:                               ; @.str.9
	.asciz	"FAIL "

l_.str.10:                              ; @.str.10
	.asciz	" "

	.section	__DATA,__objc_imageinfo,regular,no_dead_strip
L_OBJC_IMAGE_INFO:
	.long	0
	.long	64

.subsections_via_symbols
