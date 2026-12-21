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
	sub	sp, sp, #208
	stp	x29, x30, [sp, #192]            ; 16-byte Folded Spill
	add	x29, sp, #192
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
	stur	xzr, [x29, #-24]
	ldur	x0, [x29, #-16]
	str	x0, [sp, #80]                   ; 8-byte Folded Spill
	bl	_objc_retainAutorelease
	ldr	x0, [sp, #80]                   ; 8-byte Folded Reload
Ltmp0:
	bl	_objc_exception_throw
Ltmp1:
	b	LBB0_1
LBB0_1:
	brk	#0x1
LBB0_2:
Ltmp2:
	stur	x0, [x29, #-32]
	mov	x8, x1
	stur	w8, [x29, #-36]
	b	LBB0_3
LBB0_3:
	ldur	w8, [x29, #-36]
	subs	w8, w8, #1
	b.ne	LBB0_33
	b	LBB0_4
LBB0_4:
	ldur	x0, [x29, #-32]
	bl	_objc_begin_catch
	str	x0, [sp, #64]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x0, [sp, #64]                   ; 8-byte Folded Reload
	stur	x0, [x29, #-48]
	ldur	x0, [x29, #-48]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.4@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.4@PAGEOFF]
Ltmp3:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
	str	x0, [sp, #72]                   ; 8-byte Folded Spill
Ltmp4:
	b	LBB0_5
LBB0_5:
	ldr	x0, [sp, #72]                   ; 8-byte Folded Reload
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	mov	x8, x0
	ldur	x0, [x29, #-24]
	stur	x8, [x29, #-24]
	adrp	x8, _objc_release@GOTPAGE
	ldr	x8, [x8, _objc_release@GOTPAGEOFF]
	blr	x8
	ldur	x9, [x29, #-48]
	ldur	x10, [x29, #-16]
	mov	w8, #0                          ; =0x0
	and	w8, w8, #0x1
	and	w8, w8, #0x1
	sturb	w8, [x29, #-57]
	mov	w8, #0                          ; =0x0
	subs	x9, x9, x10
	str	w8, [sp, #60]                   ; 4-byte Folded Spill
	b.ne	LBB0_9
	b	LBB0_6
LBB0_6:
	ldur	x0, [x29, #-48]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.6@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.6@PAGEOFF]
Ltmp5:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
	str	x0, [sp, #48]                   ; 8-byte Folded Spill
Ltmp6:
	b	LBB0_7
LBB0_7:
	ldr	x0, [sp, #48]                   ; 8-byte Folded Reload
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	mov	x8, x0
	stur	x8, [x29, #-56]
	mov	w8, #1                          ; =0x1
	and	w8, w8, #0x1
	and	w8, w8, #0x1
	sturb	w8, [x29, #-57]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.8@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.8@PAGEOFF]
Ltmp7:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	adrp	x2, l__unnamed_nsstring_.2@PAGE
	add	x2, x2, l__unnamed_nsstring_.2@PAGEOFF
	blr	x8
	str	w0, [sp, #44]                   ; 4-byte Folded Spill
Ltmp8:
	b	LBB0_8
LBB0_8:
	ldr	w8, [sp, #44]                   ; 4-byte Folded Reload
	subs	w8, w8, #0
	cset	w8, ne
	str	w8, [sp, #60]                   ; 4-byte Folded Spill
	b	LBB0_9
LBB0_9:
	ldr	w8, [sp, #60]                   ; 4-byte Folded Reload
	and	w8, w8, #0x1
	stur	w8, [x29, #-4]
	ldurb	w8, [x29, #-57]
	tbz	w8, #0, LBB0_11
	b	LBB0_10
LBB0_10:
	ldur	x0, [x29, #-56]
	adrp	x8, _objc_release@GOTPAGE
	ldr	x8, [x8, _objc_release@GOTPAGEOFF]
	blr	x8
	b	LBB0_11
LBB0_11:
	sub	x0, x29, #48
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB0_13
LBB0_12:
Ltmp9:
	stur	x0, [x29, #-32]
	mov	x8, x1
	stur	w8, [x29, #-36]
	bl	_objc_end_catch
	b	LBB0_33
LBB0_13:
	ldur	x8, [x29, #-24]
	mov	w9, #0                          ; =0x0
	str	w9, [sp, #40]                   ; 4-byte Folded Spill
	cbz	x8, LBB0_15
	b	LBB0_14
LBB0_14:
	ldur	x0, [x29, #-24]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.8@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.8@PAGEOFF]
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	adrp	x2, l__unnamed_nsstring_@PAGE
	add	x2, x2, l__unnamed_nsstring_@PAGEOFF
	blr	x8
	subs	w8, w0, #0
	cset	w8, ne
	str	w8, [sp, #40]                   ; 4-byte Folded Spill
	b	LBB0_15
LBB0_15:
	ldr	w8, [sp, #40]                   ; 4-byte Folded Reload
	and	w8, w8, #0x1
	stur	w8, [x29, #-64]
	stur	wzr, [x29, #-68]
	adrp	x8, _OBJC_CLASSLIST_REFERENCES_$_@PAGE
	ldr	x0, [x8, _OBJC_CLASSLIST_REFERENCES_$_@PAGEOFF]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_@PAGEOFF]
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	adrp	x2, l__unnamed_nsstring_.10@PAGE
	add	x2, x2, l__unnamed_nsstring_.10@PAGEOFF
	adrp	x3, l__unnamed_nsstring_.12@PAGE
	add	x3, x3, l__unnamed_nsstring_.12@PAGEOFF
	mov	x4, #0                          ; =0x0
	blr	x8
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	stur	x0, [x29, #-80]
	ldur	x0, [x29, #-80]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.14@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.14@PAGEOFF]
Ltmp10:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
Ltmp11:
	b	LBB0_16
LBB0_16:
	mov	w8, #-1                         ; =0xffffffff
	stur	w8, [x29, #-68]
	b	LBB0_17
LBB0_17:
	ldur	w8, [x29, #-4]
	cbz	w8, LBB0_31
	b	LBB0_18
LBB0_18:
	ldur	w8, [x29, #-64]
	cbz	w8, LBB0_31
	b	LBB0_19
LBB0_19:
	ldur	w8, [x29, #-68]
	cbz	w8, LBB0_31
	b	LBB0_20
LBB0_20:
	adrp	x0, l_.str.15@PAGE
	add	x0, x0, l_.str.15@PAGEOFF
	bl	_mb_puts
	b	LBB0_32
LBB0_21:
Ltmp12:
	stur	x0, [x29, #-32]
	mov	x8, x1
	stur	w8, [x29, #-36]
	b	LBB0_22
LBB0_22:
	ldur	w8, [x29, #-36]
	subs	w8, w8, #1
	b.ne	LBB0_33
	b	LBB0_23
LBB0_23:
	ldur	x0, [x29, #-32]
	bl	_objc_begin_catch
	str	x0, [sp, #24]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x0, [sp, #24]                   ; 8-byte Folded Reload
	stur	x0, [x29, #-88]
	ldur	x9, [x29, #-88]
	ldur	x10, [x29, #-80]
	mov	w8, #0                          ; =0x0
	and	w8, w8, #0x1
	and	w8, w8, #0x1
	strb	w8, [sp, #95]
	mov	w8, #0                          ; =0x0
	subs	x9, x9, x10
	str	w8, [sp, #36]                   ; 4-byte Folded Spill
	b.ne	LBB0_27
	b	LBB0_24
LBB0_24:
	ldur	x0, [x29, #-88]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.4@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.4@PAGEOFF]
Ltmp13:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
	str	x0, [sp, #16]                   ; 8-byte Folded Spill
Ltmp14:
	b	LBB0_25
LBB0_25:
	ldr	x0, [sp, #16]                   ; 8-byte Folded Reload
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	mov	x8, x0
	str	x8, [sp, #96]
	mov	w8, #1                          ; =0x1
	and	w8, w8, #0x1
	and	w8, w8, #0x1
	strb	w8, [sp, #95]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.8@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.8@PAGEOFF]
Ltmp15:
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	adrp	x2, l__unnamed_nsstring_.10@PAGE
	add	x2, x2, l__unnamed_nsstring_.10@PAGEOFF
	blr	x8
	str	w0, [sp, #12]                   ; 4-byte Folded Spill
Ltmp16:
	b	LBB0_26
LBB0_26:
	ldr	w8, [sp, #12]                   ; 4-byte Folded Reload
	subs	w8, w8, #0
	cset	w8, ne
	str	w8, [sp, #36]                   ; 4-byte Folded Spill
	b	LBB0_27
LBB0_27:
	ldr	w8, [sp, #36]                   ; 4-byte Folded Reload
	and	w8, w8, #0x1
	stur	w8, [x29, #-68]
	ldrb	w8, [sp, #95]
	tbz	w8, #0, LBB0_29
	b	LBB0_28
LBB0_28:
	ldr	x0, [sp, #96]
	adrp	x8, _objc_release@GOTPAGE
	ldr	x8, [x8, _objc_release@GOTPAGEOFF]
	blr	x8
	b	LBB0_29
LBB0_29:
	sub	x0, x29, #88
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB0_17
LBB0_30:
Ltmp17:
	stur	x0, [x29, #-32]
	mov	x8, x1
	stur	w8, [x29, #-36]
	bl	_objc_end_catch
	b	LBB0_33
LBB0_31:
	adrp	x0, l_.str.16@PAGE
	add	x0, x0, l_.str.16@PAGEOFF
	mov	w1, #1                          ; =0x1
	bl	_mb_fail
	b	LBB0_32
LBB0_32:
	sub	x0, x29, #80
	mov	x1, #0                          ; =0x0
	str	x1, [sp]                        ; 8-byte Folded Spill
	bl	_objc_storeStrong
	ldr	x1, [sp]                        ; 8-byte Folded Reload
	sub	x0, x29, #24
	bl	_objc_storeStrong
	ldr	x1, [sp]                        ; 8-byte Folded Reload
	sub	x0, x29, #16
	bl	_objc_storeStrong
	mov	w0, #0                          ; =0x0
	ldp	x29, x30, [sp, #192]            ; 16-byte Folded Reload
	add	sp, sp, #208
	ret
LBB0_33:
	ldur	x0, [x29, #-32]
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
	.uleb128 Ltmp9-Lfunc_begin0             ;     jumps to Ltmp9
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp4-Lfunc_begin0             ; >> Call Site 5 <<
	.uleb128 Ltmp5-Ltmp4                    ;   Call between Ltmp4 and Ltmp5
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp5-Lfunc_begin0             ; >> Call Site 6 <<
	.uleb128 Ltmp6-Ltmp5                    ;   Call between Ltmp5 and Ltmp6
	.uleb128 Ltmp9-Lfunc_begin0             ;     jumps to Ltmp9
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp6-Lfunc_begin0             ; >> Call Site 7 <<
	.uleb128 Ltmp7-Ltmp6                    ;   Call between Ltmp6 and Ltmp7
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp7-Lfunc_begin0             ; >> Call Site 8 <<
	.uleb128 Ltmp8-Ltmp7                    ;   Call between Ltmp7 and Ltmp8
	.uleb128 Ltmp9-Lfunc_begin0             ;     jumps to Ltmp9
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp8-Lfunc_begin0             ; >> Call Site 9 <<
	.uleb128 Ltmp10-Ltmp8                   ;   Call between Ltmp8 and Ltmp10
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp10-Lfunc_begin0            ; >> Call Site 10 <<
	.uleb128 Ltmp11-Ltmp10                  ;   Call between Ltmp10 and Ltmp11
	.uleb128 Ltmp12-Lfunc_begin0            ;     jumps to Ltmp12
	.byte	1                               ;   On action: 1
	.uleb128 Ltmp11-Lfunc_begin0            ; >> Call Site 11 <<
	.uleb128 Ltmp13-Ltmp11                  ;   Call between Ltmp11 and Ltmp13
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp13-Lfunc_begin0            ; >> Call Site 12 <<
	.uleb128 Ltmp14-Ltmp13                  ;   Call between Ltmp13 and Ltmp14
	.uleb128 Ltmp17-Lfunc_begin0            ;     jumps to Ltmp17
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp14-Lfunc_begin0            ; >> Call Site 13 <<
	.uleb128 Ltmp15-Ltmp14                  ;   Call between Ltmp14 and Ltmp15
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp15-Lfunc_begin0            ; >> Call Site 14 <<
	.uleb128 Ltmp16-Ltmp15                  ;   Call between Ltmp15 and Ltmp16
	.uleb128 Ltmp17-Lfunc_begin0            ;     jumps to Ltmp17
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp16-Lfunc_begin0            ; >> Call Site 15 <<
	.uleb128 Lfunc_end0-Ltmp16              ;   Call between Ltmp16 and Lfunc_end0
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
Lcst_end0:
	.byte	1                               ; >> Action Record 1 <<
                                        ;   Catch TypeInfo 1
	.byte	0                               ;   No further actions
	.p2align	2, 0x0
                                        ; >> Catch TypeInfos <<
Ltmp18:                                 ; TypeInfo 1
	.long	_OBJC_EHTYPE_$_NSException@GOT-Ltmp18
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
	adrp	x0, l_.str.17@PAGE
	add	x0, x0, l_.str.17@PAGEOFF
	bl	_mb_puts
	ldur	x0, [x29, #-8]
	bl	_mb_puts
	adrp	x0, l_.str.18@PAGE
	add	x0, x0, l_.str.18@PAGEOFF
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
	.asciz	"CatchName"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_
l__unnamed_nsstring_:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str
	.long	9                               ; 0x9
	.space	4

	.section	__TEXT,__cstring,cstring_literals
l_.str.1:                               ; @.str.1
	.asciz	"CatchReason"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_.2
l__unnamed_nsstring_.2:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str.1
	.long	11                              ; 0xb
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
	.asciz	"reason"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_.6
_OBJC_SELECTOR_REFERENCES_.6:
	.quad	l_OBJC_METH_VAR_NAME_.5

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_.7:                ; @OBJC_METH_VAR_NAME_.7
	.asciz	"isEqualToString:"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_.8
_OBJC_SELECTOR_REFERENCES_.8:
	.quad	l_OBJC_METH_VAR_NAME_.7

	.section	__TEXT,__cstring,cstring_literals
l_.str.9:                               ; @.str.9
	.asciz	"RaiseName"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_.10
l__unnamed_nsstring_.10:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str.9
	.long	9                               ; 0x9
	.space	4

	.section	__TEXT,__cstring,cstring_literals
l_.str.11:                              ; @.str.11
	.asciz	"RaiseReason"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_.12
l__unnamed_nsstring_.12:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str.11
	.long	11                              ; 0xb
	.space	4

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_.13:               ; @OBJC_METH_VAR_NAME_.13
	.asciz	"raise"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_.14
_OBJC_SELECTOR_REFERENCES_.14:
	.quad	l_OBJC_METH_VAR_NAME_.13

	.section	__TEXT,__cstring,cstring_literals
l_.str.15:                              ; @.str.15
	.asciz	"OK agent-g-nsexception-catch\n"

l_.str.16:                              ; @.str.16
	.asciz	"nsexception-catch"

l_.str.17:                              ; @.str.17
	.asciz	"FAIL "

l_.str.18:                              ; @.str.18
	.asciz	" "

	.section	__DATA,__objc_imageinfo,regular,no_dead_strip
L_OBJC_IMAGE_INFO:
	.long	0
	.long	64

.subsections_via_symbols
