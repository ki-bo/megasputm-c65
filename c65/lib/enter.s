;;; Frame entry and exit of the Calypsi C runtime for the C65 (replaces enter.o of clib-45gs02-mega65.a).
;;; Same interface and frame layout as the library's enter.s, no php/sei/plp
;;; (no interrupt handler touches _Vsp), the pseudo-register copy unrolled with a jump table, Z kept by the
;;; routines that run at a function's exit.
;;;
;;; Frame layout (as the library): the saved _Zp[24 ..] bytes lie at (_Vsp)+0 ..; locals below the caller's _Vsp.
;;; Entry: Y = registers to save - 1 (0 to 23), X = amount of stack to allocate, negated (0 = none), A = parameter.
;;; Exit:  Y = registers to restore - 1, X = amount of stack to deallocate, A = return value.
;;; Both preserve A. Entry clobbers X, Y, Z (a prologue: Z is the caller's scratch). Exit clobbers X, Y; Z is kept.

		.rtmodel	version, "1"
		.rtmodel	cpu, "*"

		.extern		_Vsp
		.extern		_Zp

;;; _AllocStackSave, _AllocStack (C: called by the compiler's prologue).
;;; Uses: A (kept), X, Y, Z.  Cycles: with _DeallocStackRestore 93 + 18 per saved register.
		.section	code
		.public		_AllocStackSave, _AllocStack
_AllocStackSave:
		pha				; keep the parameter
		tya				; _Vsp -= Y + 1 (A = ~Y, carry clear)
		eor	#0xff
		clc
		adc	zp:_Vsp
		sta	zp:_Vsp
		bcs	1$
		dec	zp:_Vsp+1
1$:		txa				; X (the local size) waits in Z
		taz
		tya				; jump to the block that saves byte Y
		asl	a
		tax
		jmp	(save_table,x)
save_23:
		lda	zp:_Zp+47		; save _Zp[47]
		sta	(_Vsp),y		; to the frame, byte 23
		dey
save_22:
		lda	zp:_Zp+46		; save _Zp[46]
		sta	(_Vsp),y		; to the frame, byte 22
		dey
save_21:
		lda	zp:_Zp+45		; save _Zp[45]
		sta	(_Vsp),y		; to the frame, byte 21
		dey
save_20:
		lda	zp:_Zp+44		; save _Zp[44]
		sta	(_Vsp),y		; to the frame, byte 20
		dey
save_19:
		lda	zp:_Zp+43		; save _Zp[43]
		sta	(_Vsp),y		; to the frame, byte 19
		dey
save_18:
		lda	zp:_Zp+42		; save _Zp[42]
		sta	(_Vsp),y		; to the frame, byte 18
		dey
save_17:
		lda	zp:_Zp+41		; save _Zp[41]
		sta	(_Vsp),y		; to the frame, byte 17
		dey
save_16:
		lda	zp:_Zp+40		; save _Zp[40]
		sta	(_Vsp),y		; to the frame, byte 16
		dey
save_15:
		lda	zp:_Zp+39		; save _Zp[39]
		sta	(_Vsp),y		; to the frame, byte 15
		dey
save_14:
		lda	zp:_Zp+38		; save _Zp[38]
		sta	(_Vsp),y		; to the frame, byte 14
		dey
save_13:
		lda	zp:_Zp+37		; save _Zp[37]
		sta	(_Vsp),y		; to the frame, byte 13
		dey
save_12:
		lda	zp:_Zp+36		; save _Zp[36]
		sta	(_Vsp),y		; to the frame, byte 12
		dey
save_11:
		lda	zp:_Zp+35		; save _Zp[35]
		sta	(_Vsp),y		; to the frame, byte 11
		dey
save_10:
		lda	zp:_Zp+34		; save _Zp[34]
		sta	(_Vsp),y		; to the frame, byte 10
		dey
save_9:
		lda	zp:_Zp+33		; save _Zp[33]
		sta	(_Vsp),y		; to the frame, byte 9
		dey
save_8:
		lda	zp:_Zp+32		; save _Zp[32]
		sta	(_Vsp),y		; to the frame, byte 8
		dey
save_7:
		lda	zp:_Zp+31		; save _Zp[31]
		sta	(_Vsp),y		; to the frame, byte 7
		dey
save_6:
		lda	zp:_Zp+30		; save _Zp[30]
		sta	(_Vsp),y		; to the frame, byte 6
		dey
save_5:
		lda	zp:_Zp+29		; save _Zp[29]
		sta	(_Vsp),y		; to the frame, byte 5
		dey
save_4:
		lda	zp:_Zp+28		; save _Zp[28]
		sta	(_Vsp),y		; to the frame, byte 4
		dey
save_3:
		lda	zp:_Zp+27		; save _Zp[27]
		sta	(_Vsp),y		; to the frame, byte 3
		dey
save_2:
		lda	zp:_Zp+26		; save _Zp[26]
		sta	(_Vsp),y		; to the frame, byte 2
		dey
save_1:
		lda	zp:_Zp+25		; save _Zp[25]
		sta	(_Vsp),y		; to the frame, byte 1
		dey
save_0:
		lda	zp:_Zp+24		; save _Zp[24]
		sta	(_Vsp),y		; to the frame, byte 0
		dey
		tza				; the saved registers are in, X again
		tax
		bra	alloc_locals

_AllocStack:
		pha				; keep the parameter
alloc_locals:	txa				; _Vsp += X (negative: the locals)
		beq	1$			; nothing to allocate
		clc
		adc	zp:_Vsp
		sta	zp:_Vsp
		bcs	1$
		dec	zp:_Vsp+1
1$:		pla
		rts

;;; _AllocStackLarge, _DeallocStackLarge: X * 256 more bytes (after _AllocStack*, unchanged from the library).
		.public		_AllocStackLarge, _DeallocStackLarge
_AllocStackLarge:
_DeallocStackLarge:
		pha
		txa
		clc
		adc	zp:_Vsp+1
		sta	zp:_Vsp+1
		pla
		rts

;;; _DeallocStackRestore, _RestoreRegisters, _DeallocStack (C: called by the compiler's epilogue).
;;; Uses: A (kept), X, Y.  Z kept.
		.public		_DeallocStackRestore, _RestoreRegisters, _DeallocStack
_DeallocStackRestore:
		pha
		txa				; _Vsp += X (the locals)
		beq	1$
		clc
		adc	zp:_Vsp
		sta	zp:_Vsp
		bcc	1$
		inc	zp:_Vsp+1
1$:		bra	restore_start

_DeallocStack:
		pha
		txa
		beq	2$
		clc
		adc	zp:_Vsp
		sta	zp:_Vsp
		bcc	2$
		inc	zp:_Vsp+1
2$:		pla
		rts

_RestoreRegisters:
		pha
restore_start:	tya				; jump to the block that restores byte Y
		asl	a
		tax
		jmp	(restore_table,x)
restore_23:
		lda	(_Vsp),y		; frame byte 23
		sta	zp:_Zp+47		; back to _Zp[47]
		dey
restore_22:
		lda	(_Vsp),y		; frame byte 22
		sta	zp:_Zp+46		; back to _Zp[46]
		dey
restore_21:
		lda	(_Vsp),y		; frame byte 21
		sta	zp:_Zp+45		; back to _Zp[45]
		dey
restore_20:
		lda	(_Vsp),y		; frame byte 20
		sta	zp:_Zp+44		; back to _Zp[44]
		dey
restore_19:
		lda	(_Vsp),y		; frame byte 19
		sta	zp:_Zp+43		; back to _Zp[43]
		dey
restore_18:
		lda	(_Vsp),y		; frame byte 18
		sta	zp:_Zp+42		; back to _Zp[42]
		dey
restore_17:
		lda	(_Vsp),y		; frame byte 17
		sta	zp:_Zp+41		; back to _Zp[41]
		dey
restore_16:
		lda	(_Vsp),y		; frame byte 16
		sta	zp:_Zp+40		; back to _Zp[40]
		dey
restore_15:
		lda	(_Vsp),y		; frame byte 15
		sta	zp:_Zp+39		; back to _Zp[39]
		dey
restore_14:
		lda	(_Vsp),y		; frame byte 14
		sta	zp:_Zp+38		; back to _Zp[38]
		dey
restore_13:
		lda	(_Vsp),y		; frame byte 13
		sta	zp:_Zp+37		; back to _Zp[37]
		dey
restore_12:
		lda	(_Vsp),y		; frame byte 12
		sta	zp:_Zp+36		; back to _Zp[36]
		dey
restore_11:
		lda	(_Vsp),y		; frame byte 11
		sta	zp:_Zp+35		; back to _Zp[35]
		dey
restore_10:
		lda	(_Vsp),y		; frame byte 10
		sta	zp:_Zp+34		; back to _Zp[34]
		dey
restore_9:
		lda	(_Vsp),y		; frame byte 9
		sta	zp:_Zp+33		; back to _Zp[33]
		dey
restore_8:
		lda	(_Vsp),y		; frame byte 8
		sta	zp:_Zp+32		; back to _Zp[32]
		dey
restore_7:
		lda	(_Vsp),y		; frame byte 7
		sta	zp:_Zp+31		; back to _Zp[31]
		dey
restore_6:
		lda	(_Vsp),y		; frame byte 6
		sta	zp:_Zp+30		; back to _Zp[30]
		dey
restore_5:
		lda	(_Vsp),y		; frame byte 5
		sta	zp:_Zp+29		; back to _Zp[29]
		dey
restore_4:
		lda	(_Vsp),y		; frame byte 4
		sta	zp:_Zp+28		; back to _Zp[28]
		dey
restore_3:
		lda	(_Vsp),y		; frame byte 3
		sta	zp:_Zp+27		; back to _Zp[27]
		dey
restore_2:
		lda	(_Vsp),y		; frame byte 2
		sta	zp:_Zp+26		; back to _Zp[26]
		dey
restore_1:
		lda	(_Vsp),y		; frame byte 1
		sta	zp:_Zp+25		; back to _Zp[25]
		dey
restore_0:
		lda	(_Vsp),y		; frame byte 0
		sta	zp:_Zp+24		; back to _Zp[24]
		dey
		txa				; X = 2 * (Y + 1) - 2: _Vsp += Y + 1
		lsr	a
		sec
		adc	zp:_Vsp
		sta	zp:_Vsp
		bcc	1$
		inc	zp:_Vsp+1
1$:		pla
		rts

		.section	switch
save_table:
		.word	save_0		; 1 byte
		.word	save_1		; 2 bytes
		.word	save_2		; 3 bytes
		.word	save_3		; 4 bytes
		.word	save_4		; 5 bytes
		.word	save_5		; 6 bytes
		.word	save_6		; 7 bytes
		.word	save_7		; 8 bytes
		.word	save_8		; 9 bytes
		.word	save_9		; 10 bytes
		.word	save_10		; 11 bytes
		.word	save_11		; 12 bytes
		.word	save_12		; 13 bytes
		.word	save_13		; 14 bytes
		.word	save_14		; 15 bytes
		.word	save_15		; 16 bytes
		.word	save_16		; 17 bytes
		.word	save_17		; 18 bytes
		.word	save_18		; 19 bytes
		.word	save_19		; 20 bytes
		.word	save_20		; 21 bytes
		.word	save_21		; 22 bytes
		.word	save_22		; 23 bytes
		.word	save_23		; 24 bytes
restore_table:
		.word	restore_0		; 1 byte
		.word	restore_1		; 2 bytes
		.word	restore_2		; 3 bytes
		.word	restore_3		; 4 bytes
		.word	restore_4		; 5 bytes
		.word	restore_5		; 6 bytes
		.word	restore_6		; 7 bytes
		.word	restore_7		; 8 bytes
		.word	restore_8		; 9 bytes
		.word	restore_9		; 10 bytes
		.word	restore_10		; 11 bytes
		.word	restore_11		; 12 bytes
		.word	restore_12		; 13 bytes
		.word	restore_13		; 14 bytes
		.word	restore_14		; 15 bytes
		.word	restore_15		; 16 bytes
		.word	restore_16		; 17 bytes
		.word	restore_17		; 18 bytes
		.word	restore_18		; 19 bytes
		.word	restore_19		; 20 bytes
		.word	restore_20		; 21 bytes
		.word	restore_21		; 22 bytes
		.word	restore_22		; 23 bytes
		.word	restore_23		; 24 bytes

;;; _StackSaveScratchZP, _StackRestoreScratchZP: for interrupts that call C. Not used (no interrupt handler calls C),
;;; kept so the library's other objects link; unchanged from the library.
		.section	code
		.public		_StackSaveScratchZP
_StackSaveScratchZP:
		tya
		eor	#0xff
		clc
		adc	zp:_Vsp
		sta	zp:_Vsp
		bcs	10$
		dec	zp:_Vsp+1
10$:		lda	_Zp,y
		sta	(_Vsp),y
		dey
		bpl	10$
		rts

		.public		_StackRestoreScratchZP
_StackRestoreScratchZP:
		txa
		tay
10$:		lda	(_Vsp),y
		sta	_Zp,y
		dey
		bpl	10$
		txa
		sec
		adc	zp:_Vsp
		sta	zp:_Vsp
		bcc	15$
		inc	zp:_Vsp+1
15$:		rts
