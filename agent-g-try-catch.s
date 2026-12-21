	.build_version macos, 11, 0
	.section	__TEXT,__text,regular,pure_instructions
	.globl	_main                           ; -- Begin function main
	.p2align	2
_main:                                  ; @main
	.cfi_startproc
; %bb.0:
	sub	sp, sp, #80
	stp	x29, x30, [sp, #64]             ; 16-byte Folded Spill
	add	x29, sp, #64
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	adrp	x8, _OBJC_CLASSLIST_REFERENCES_$_@PAGE
	ldr	x0, [x8, _OBJC_CLASSLIST_REFERENCES_$_@PAGEOFF]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_@PAGEOFF]
	adrp	x2, l__unnamed_nsstring_@PAGE
	add	x2, x2, l__unnamed_nsstring_@PAGEOFF
	adrp	x3, l__unnamed_nsstring_.2@PAGE
	add	x3, x3, l__unnamed_nsstring_.2@PAGEOFF
	mov	x4, #0                          ; =0x0
	str	x4, [sp, #8]                    ; 8-byte Folded Spill
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	ldr	x4, [sp, #8]                    ; 8-byte Folded Reload
	stur	x0, [x29, #-8]
	adrp	x8, _OBJC_CLASSLIST_REFERENCES_$_.3@PAGE
	ldr	x0, [x8, _OBJC_CLASSLIST_REFERENCES_$_.3@PAGEOFF]
	adrp	x8, _OBJC_SELECTOR_REFERENCES_.7@PAGE
	ldr	x1, [x8, _OBJC_SELECTOR_REFERENCES_.7@PAGEOFF]
	adrp	x2, l__unnamed_nsstring_.5@PAGE
	add	x2, x2, l__unnamed_nsstring_.5@PAGEOFF
	mov	x3, #9                          ; =0x9
	adrp	x8, _objc_msgSend@GOTPAGE
	ldr	x8, [x8, _objc_msgSend@GOTPAGEOFF]
	blr	x8
	; InlineAsm Start
	mov	x29, x29	; marker for objc_retainAutoreleaseReturnValue
	; InlineAsm End
	bl	_objc_retainAutoreleasedReturnValue
	stur	x0, [x29, #-16]
	bl	_no_throw
	stur	w0, [x29, #-20]
	ldur	x0, [x29, #-8]
	bl	_typed_first
	stur	w0, [x29, #-24]
	ldur	x0, [x29, #-8]
	bl	_id_first
	stur	w0, [x29, #-28]
	ldur	x0, [x29, #-16]
	bl	_skip_to_id
	str	w0, [sp, #32]
	ldur	w8, [x29, #-20]
	subs	w8, w8, #7
	b.ne	LBB0_5
	b	LBB0_1
LBB0_1:
	ldur	w8, [x29, #-24]
	subs	w8, w8, #1
	b.ne	LBB0_5
	b	LBB0_2
LBB0_2:
	ldur	w8, [x29, #-28]
	subs	w8, w8, #3
	b.ne	LBB0_5
	b	LBB0_3
LBB0_3:
	ldr	w8, [sp, #32]
	subs	w8, w8, #6
	b.ne	LBB0_5
	b	LBB0_4
LBB0_4:
	adrp	x0, l_.str.8@PAGE
	add	x0, x0, l_.str.8@PAGEOFF
	bl	_mb_puts
	b	LBB0_6
LBB0_5:
	adrp	x0, l_.str.9@PAGE
	add	x0, x0, l_.str.9@PAGEOFF
	bl	_mb_puts
	ldur	w8, [x29, #-20]
	add	w8, w8, #48
	add	x0, sp, #30
	strb	w8, [sp, #30]
	strb	wzr, [sp, #31]
	bl	_mb_puts
	adrp	x0, l_.str.10@PAGE
	add	x0, x0, l_.str.10@PAGEOFF
	bl	_mb_puts
	ldur	w8, [x29, #-24]
	add	w8, w8, #48
	add	x0, sp, #28
	strb	w8, [sp, #28]
	strb	wzr, [sp, #29]
	bl	_mb_puts
	adrp	x0, l_.str.11@PAGE
	add	x0, x0, l_.str.11@PAGEOFF
	bl	_mb_puts
	ldur	w8, [x29, #-28]
	add	w8, w8, #48
	add	x0, sp, #26
	strb	w8, [sp, #26]
	strb	wzr, [sp, #27]
	bl	_mb_puts
	adrp	x0, l_.str.12@PAGE
	add	x0, x0, l_.str.12@PAGEOFF
	bl	_mb_puts
	ldr	w8, [sp, #32]
	add	w8, w8, #48
	add	x0, sp, #23
	strb	w8, [sp, #23]
	mov	w8, #10                         ; =0xa
	strb	w8, [sp, #24]
	strb	wzr, [sp, #25]
	bl	_mb_puts
	mov	w0, #1                          ; =0x1
	bl	_mb_exit
	b	LBB0_6
LBB0_6:
	sub	x0, x29, #16
	mov	x1, #0                          ; =0x0
	str	x1, [sp]                        ; 8-byte Folded Spill
	bl	_objc_storeStrong
	ldr	x1, [sp]                        ; 8-byte Folded Reload
	sub	x0, x29, #8
	bl	_objc_storeStrong
	mov	w0, #0                          ; =0x0
	ldp	x29, x30, [sp, #64]             ; 16-byte Folded Reload
	add	sp, sp, #80
	ret
	.cfi_endproc
                                        ; -- End function
	.p2align	2                               ; -- Begin function no_throw
_no_throw:                              ; @no_throw
; %bb.0:
	sub	sp, sp, #32
	str	wzr, [sp, #28]
	mov	w8, #7                          ; =0x7
	str	w8, [sp, #28]
	b	LBB1_1
LBB1_1:
	ldr	w0, [sp, #28]
	add	sp, sp, #32
	ret
                                        ; -- End function
	.p2align	2                               ; -- Begin function typed_first
_typed_first:                           ; @typed_first
Lfunc_begin0:
	.cfi_startproc
	.cfi_personality 155, ___objc_personality_v0
	.cfi_lsda 16, Lexception0
; %bb.0:
	sub	sp, sp, #112
	stp	x29, x30, [sp, #96]             ; 16-byte Folded Spill
	add	x29, sp, #96
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	mov	x1, x0
	sub	x0, x29, #8
                                        ; kill: def $x8 killed $xzr
	stur	xzr, [x29, #-8]
	bl	_objc_storeStrong
	stur	wzr, [x29, #-12]
	ldur	x0, [x29, #-8]
	str	x0, [sp, #40]                   ; 8-byte Folded Spill
	bl	_objc_retainAutorelease
	ldr	x0, [sp, #40]                   ; 8-byte Folded Reload
Ltmp0:
	bl	_objc_exception_throw
Ltmp1:
	b	LBB2_1
LBB2_1:
	brk	#0x1
LBB2_2:
Ltmp2:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	b	LBB2_3
LBB2_3:
	ldur	w8, [x29, #-28]
	str	w8, [sp, #36]                   ; 4-byte Folded Spill
	subs	w8, w8, #2
	b.eq	LBB2_5
	b	LBB2_4
LBB2_4:
	ldr	w8, [sp, #36]                   ; 4-byte Folded Reload
	subs	w8, w8, #1
	b.eq	LBB2_6
	b	LBB2_8
LBB2_5:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #24]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x8, [sp, #24]                   ; 8-byte Folded Reload
	sub	x0, x29, #40
	stur	x8, [x29, #-40]
	ldur	x9, [x29, #-40]
	ldur	x10, [x29, #-8]
	mov	w8, #0                          ; =0x0
	subs	x9, x9, x10
	csinc	w8, w8, wzr, ne
	stur	w8, [x29, #-12]
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB2_7
LBB2_6:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #16]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x8, [sp, #16]                   ; 8-byte Folded Reload
	add	x0, sp, #48
	str	x8, [sp, #48]
	mov	w8, #2                          ; =0x2
	stur	w8, [x29, #-12]
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB2_7
LBB2_7:
	ldur	w8, [x29, #-12]
	str	w8, [sp, #12]                   ; 4-byte Folded Spill
	sub	x0, x29, #8
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	ldr	w0, [sp, #12]                   ; 4-byte Folded Reload
	ldp	x29, x30, [sp, #96]             ; 16-byte Folded Reload
	add	sp, sp, #112
	ret
LBB2_8:
	ldur	x0, [x29, #-24]
	bl	__Unwind_Resume
Lfunc_end0:
	.cfi_endproc
	.section	__TEXT,__gcc_except_tab
	.p2align	2, 0x0
GCC_except_table2:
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
	.byte	3                               ;   On action: 2
	.uleb128 Ltmp1-Lfunc_begin0             ; >> Call Site 3 <<
	.uleb128 Lfunc_end0-Ltmp1               ;   Call between Ltmp1 and Lfunc_end0
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
Lcst_end0:
	.byte	1                               ; >> Action Record 1 <<
                                        ;   Catch TypeInfo 1
	.byte	0                               ;   No further actions
	.byte	2                               ; >> Action Record 2 <<
                                        ;   Catch TypeInfo 2
	.byte	125                             ;   Continue to action 1
	.p2align	2, 0x0
                                        ; >> Catch TypeInfos <<
Ltmp3:                                  ; TypeInfo 2
	.long	_OBJC_EHTYPE_$_NSException@GOT-Ltmp3
Ltmp4:                                  ; TypeInfo 1
	.long	_OBJC_EHTYPE_id@GOT-Ltmp4
Lttbase0:
	.p2align	2, 0x0
                                        ; -- End function
	.section	__TEXT,__text,regular,pure_instructions
	.p2align	2                               ; -- Begin function id_first
_id_first:                              ; @id_first
Lfunc_begin1:
	.cfi_startproc
	.cfi_personality 155, ___objc_personality_v0
	.cfi_lsda 16, Lexception1
; %bb.0:
	sub	sp, sp, #112
	stp	x29, x30, [sp, #96]             ; 16-byte Folded Spill
	add	x29, sp, #96
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	mov	x1, x0
	sub	x0, x29, #8
                                        ; kill: def $x8 killed $xzr
	stur	xzr, [x29, #-8]
	bl	_objc_storeStrong
	stur	wzr, [x29, #-12]
	ldur	x0, [x29, #-8]
	str	x0, [sp, #40]                   ; 8-byte Folded Spill
	bl	_objc_retainAutorelease
	ldr	x0, [sp, #40]                   ; 8-byte Folded Reload
Ltmp5:
	bl	_objc_exception_throw
Ltmp6:
	b	LBB3_1
LBB3_1:
	brk	#0x1
LBB3_2:
Ltmp7:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	b	LBB3_3
LBB3_3:
	ldur	w8, [x29, #-28]
	str	w8, [sp, #36]                   ; 4-byte Folded Spill
	subs	w8, w8, #2
	b.eq	LBB3_5
	b	LBB3_4
LBB3_4:
	ldr	w8, [sp, #36]                   ; 4-byte Folded Reload
	subs	w8, w8, #1
	b.eq	LBB3_6
	b	LBB3_8
LBB3_5:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #24]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x8, [sp, #24]                   ; 8-byte Folded Reload
	sub	x0, x29, #40
	stur	x8, [x29, #-40]
	ldur	x10, [x29, #-40]
	ldur	x11, [x29, #-8]
	mov	w8, #3                          ; =0x3
	mov	w9, #0                          ; =0x0
	subs	x10, x10, x11
	csel	w8, w8, w9, eq
	stur	w8, [x29, #-12]
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB3_7
LBB3_6:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #16]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x8, [sp, #16]                   ; 8-byte Folded Reload
	add	x0, sp, #48
	str	x8, [sp, #48]
	mov	w8, #4                          ; =0x4
	stur	w8, [x29, #-12]
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB3_7
LBB3_7:
	ldur	w8, [x29, #-12]
	str	w8, [sp, #12]                   ; 4-byte Folded Spill
	sub	x0, x29, #8
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	ldr	w0, [sp, #12]                   ; 4-byte Folded Reload
	ldp	x29, x30, [sp, #96]             ; 16-byte Folded Reload
	add	sp, sp, #112
	ret
LBB3_8:
	ldur	x0, [x29, #-24]
	bl	__Unwind_Resume
Lfunc_end1:
	.cfi_endproc
	.section	__TEXT,__gcc_except_tab
	.p2align	2, 0x0
GCC_except_table3:
Lexception1:
	.byte	255                             ; @LPStart Encoding = omit
	.byte	155                             ; @TType Encoding = indirect pcrel sdata4
	.uleb128 Lttbase1-Lttbaseref1
Lttbaseref1:
	.byte	1                               ; Call site Encoding = uleb128
	.uleb128 Lcst_end1-Lcst_begin1
Lcst_begin1:
	.uleb128 Lfunc_begin1-Lfunc_begin1      ; >> Call Site 1 <<
	.uleb128 Ltmp5-Lfunc_begin1             ;   Call between Lfunc_begin1 and Ltmp5
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp5-Lfunc_begin1             ; >> Call Site 2 <<
	.uleb128 Ltmp6-Ltmp5                    ;   Call between Ltmp5 and Ltmp6
	.uleb128 Ltmp7-Lfunc_begin1             ;     jumps to Ltmp7
	.byte	3                               ;   On action: 2
	.uleb128 Ltmp6-Lfunc_begin1             ; >> Call Site 3 <<
	.uleb128 Lfunc_end1-Ltmp6               ;   Call between Ltmp6 and Lfunc_end1
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
Lcst_end1:
	.byte	1                               ; >> Action Record 1 <<
                                        ;   Catch TypeInfo 1
	.byte	0                               ;   No further actions
	.byte	2                               ; >> Action Record 2 <<
                                        ;   Catch TypeInfo 2
	.byte	125                             ;   Continue to action 1
	.p2align	2, 0x0
                                        ; >> Catch TypeInfos <<
Ltmp8:                                  ; TypeInfo 2
	.long	_OBJC_EHTYPE_id@GOT-Ltmp8
Ltmp9:                                  ; TypeInfo 1
	.long	_OBJC_EHTYPE_$_NSException@GOT-Ltmp9
Lttbase1:
	.p2align	2, 0x0
                                        ; -- End function
	.section	__TEXT,__text,regular,pure_instructions
	.p2align	2                               ; -- Begin function skip_to_id
_skip_to_id:                            ; @skip_to_id
Lfunc_begin2:
	.cfi_startproc
	.cfi_personality 155, ___objc_personality_v0
	.cfi_lsda 16, Lexception2
; %bb.0:
	sub	sp, sp, #112
	stp	x29, x30, [sp, #96]             ; 16-byte Folded Spill
	add	x29, sp, #96
	.cfi_def_cfa w29, 16
	.cfi_offset w30, -8
	.cfi_offset w29, -16
	mov	x1, x0
	sub	x0, x29, #8
                                        ; kill: def $x8 killed $xzr
	stur	xzr, [x29, #-8]
	bl	_objc_storeStrong
	stur	wzr, [x29, #-12]
	ldur	x0, [x29, #-8]
	str	x0, [sp, #40]                   ; 8-byte Folded Spill
	bl	_objc_retainAutorelease
	ldr	x0, [sp, #40]                   ; 8-byte Folded Reload
Ltmp10:
	bl	_objc_exception_throw
Ltmp11:
	b	LBB4_1
LBB4_1:
	brk	#0x1
LBB4_2:
Ltmp12:
	stur	x0, [x29, #-24]
	mov	x8, x1
	stur	w8, [x29, #-28]
	b	LBB4_3
LBB4_3:
	ldur	w8, [x29, #-28]
	str	w8, [sp, #36]                   ; 4-byte Folded Spill
	subs	w8, w8, #2
	b.eq	LBB4_5
	b	LBB4_4
LBB4_4:
	ldr	w8, [sp, #36]                   ; 4-byte Folded Reload
	subs	w8, w8, #1
	b.eq	LBB4_6
	b	LBB4_8
LBB4_5:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #24]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x8, [sp, #24]                   ; 8-byte Folded Reload
	sub	x0, x29, #40
	stur	x8, [x29, #-40]
	mov	w8, #5                          ; =0x5
	stur	w8, [x29, #-12]
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB4_7
LBB4_6:
	ldur	x0, [x29, #-24]
	bl	_objc_begin_catch
	str	x0, [sp, #16]                   ; 8-byte Folded Spill
	adrp	x8, _objc_retain@GOTPAGE
	ldr	x8, [x8, _objc_retain@GOTPAGEOFF]
	blr	x8
	ldr	x8, [sp, #16]                   ; 8-byte Folded Reload
	add	x0, sp, #48
	str	x8, [sp, #48]
	ldr	x10, [sp, #48]
	ldur	x11, [x29, #-8]
	mov	w8, #6                          ; =0x6
	mov	w9, #0                          ; =0x0
	subs	x10, x10, x11
	csel	w8, w8, w9, eq
	stur	w8, [x29, #-12]
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	bl	_objc_end_catch
	b	LBB4_7
LBB4_7:
	ldur	w8, [x29, #-12]
	str	w8, [sp, #12]                   ; 4-byte Folded Spill
	sub	x0, x29, #8
	mov	x1, #0                          ; =0x0
	bl	_objc_storeStrong
	ldr	w0, [sp, #12]                   ; 4-byte Folded Reload
	ldp	x29, x30, [sp, #96]             ; 16-byte Folded Reload
	add	sp, sp, #112
	ret
LBB4_8:
	ldur	x0, [x29, #-24]
	bl	__Unwind_Resume
Lfunc_end2:
	.cfi_endproc
	.section	__TEXT,__gcc_except_tab
	.p2align	2, 0x0
GCC_except_table4:
Lexception2:
	.byte	255                             ; @LPStart Encoding = omit
	.byte	155                             ; @TType Encoding = indirect pcrel sdata4
	.uleb128 Lttbase2-Lttbaseref2
Lttbaseref2:
	.byte	1                               ; Call site Encoding = uleb128
	.uleb128 Lcst_end2-Lcst_begin2
Lcst_begin2:
	.uleb128 Lfunc_begin2-Lfunc_begin2      ; >> Call Site 1 <<
	.uleb128 Ltmp10-Lfunc_begin2            ;   Call between Lfunc_begin2 and Ltmp10
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
	.uleb128 Ltmp10-Lfunc_begin2            ; >> Call Site 2 <<
	.uleb128 Ltmp11-Ltmp10                  ;   Call between Ltmp10 and Ltmp11
	.uleb128 Ltmp12-Lfunc_begin2            ;     jumps to Ltmp12
	.byte	3                               ;   On action: 2
	.uleb128 Ltmp11-Lfunc_begin2            ; >> Call Site 3 <<
	.uleb128 Lfunc_end2-Ltmp11              ;   Call between Ltmp11 and Lfunc_end2
	.byte	0                               ;     has no landing pad
	.byte	0                               ;   On action: cleanup
Lcst_end2:
	.byte	1                               ; >> Action Record 1 <<
                                        ;   Catch TypeInfo 1
	.byte	0                               ;   No further actions
	.byte	2                               ; >> Action Record 2 <<
                                        ;   Catch TypeInfo 2
	.byte	125                             ;   Continue to action 1
	.p2align	2, 0x0
                                        ; >> Catch TypeInfos <<
Ltmp13:                                 ; TypeInfo 2
	.long	_OBJC_EHTYPE_$_NSException@GOT-Ltmp13
Ltmp14:                                 ; TypeInfo 1
	.long	_OBJC_EHTYPE_id@GOT-Ltmp14
Lttbase2:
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
	b	LBB8_1
LBB8_1:                                 ; =>This Inner Loop Header: Depth=1
	ldr	x8, [sp, #8]
	ldr	x9, [sp]
	add	x8, x8, x9
	ldrb	w8, [x8]
	cbz	w8, LBB8_3
	b	LBB8_2
LBB8_2:                                 ;   in Loop: Header=BB8_1 Depth=1
	ldr	x8, [sp]
	add	x8, x8, #1
	str	x8, [sp]
	b	LBB8_1
LBB8_3:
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
	.section	__DATA,__objc_classrefs,regular,no_dead_strip
	.p2align	3, 0x0                          ; @"OBJC_CLASSLIST_REFERENCES_$_"
_OBJC_CLASSLIST_REFERENCES_$_:
	.quad	_OBJC_CLASS_$_NSException

	.section	__TEXT,__cstring,cstring_literals
l_.str:                                 ; @.str
	.asciz	"Multi"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_
l__unnamed_nsstring_:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str
	.long	5                               ; 0x5
	.space	4

	.section	__TEXT,__cstring,cstring_literals
l_.str.1:                               ; @.str.1
	.asciz	"order"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_.2
l__unnamed_nsstring_.2:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str.1
	.long	5                               ; 0x5
	.space	4

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_:                  ; @OBJC_METH_VAR_NAME_
	.asciz	"exceptionWithName:reason:userInfo:"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_
_OBJC_SELECTOR_REFERENCES_:
	.quad	l_OBJC_METH_VAR_NAME_

	.section	__DATA,__objc_classrefs,regular,no_dead_strip
	.p2align	3, 0x0                          ; @"OBJC_CLASSLIST_REFERENCES_$_.3"
_OBJC_CLASSLIST_REFERENCES_$_.3:
	.quad	_OBJC_CLASS_$_NSError

	.section	__TEXT,__cstring,cstring_literals
l_.str.4:                               ; @.str.4
	.asciz	"TestDomain"

	.section	__DATA,__objc_stringobj,regular,no_dead_strip
	.p2align	3, 0x0                          ; @_unnamed_nsstring_.5
l__unnamed_nsstring_.5:
	.quad	_OBJC_CLASS_$_NSConstantString
	.quad	l_.str.4
	.long	10                              ; 0xa
	.space	4

	.section	__TEXT,__objc_methname,cstring_literals
l_OBJC_METH_VAR_NAME_.6:                ; @OBJC_METH_VAR_NAME_.6
	.asciz	"errorWithDomain:code:userInfo:"

	.section	__DATA,__objc_selrefs,literal_pointers,no_dead_strip
	.p2align	3, 0x0                          ; @OBJC_SELECTOR_REFERENCES_.7
_OBJC_SELECTOR_REFERENCES_.7:
	.quad	l_OBJC_METH_VAR_NAME_.6

	.section	__TEXT,__cstring,cstring_literals
l_.str.8:                               ; @.str.8
	.asciz	"OK agent-g-try-catch\n"

l_.str.9:                               ; @.str.9
	.asciz	"FAIL try-catch a="

l_.str.10:                              ; @.str.10
	.asciz	" b="

l_.str.11:                              ; @.str.11
	.asciz	" c="

l_.str.12:                              ; @.str.12
	.asciz	" d="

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

	.section	__DATA,__objc_imageinfo,regular,no_dead_strip
L_OBJC_IMAGE_INFO:
	.long	0
	.long	64

.subsections_via_symbols
