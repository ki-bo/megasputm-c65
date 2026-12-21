;;; void __far *__memcpy_far(void __far *dest, const void __far *src, size_t n)   (replaces memcpy_far.o)
;;; Calypsi's byte loop on flat pointers; ours: one DMA job. dest in _Zp[0-3], src in _Zp[4-7], n on the
;;; C stack. Returns dest in _Zp[0-3].  Uses: A, X, Y, Z, _Zp 0-23.

		.rtmodel	version, "1"
		.rtmodel	cpu, "*"

		.extern		_Vsp
		.extern		_Zp
		.extern		far_copy_core

		.section	code
		.pubweak	__memcpy_far
		.public		memcpy_far
__memcpy_far:
memcpy_far:	ldy		#0
		lda		(_Vsp),y		; n
		sta		zp:_Zp+8
		iny
		lda		(_Vsp),y
		sta		zp:_Zp+9
		lda		zp:_Zp+3		; dest: the job's C call clobbers it
		pha
		lda		zp:_Zp+2
		pha
		lda		zp:_Zp+1
		pha
		lda		zp:_Zp
		pha
		jsr		far_copy_core
		pla
		sta		zp:_Zp
		pla
		sta		zp:_Zp+1
		pla
		sta		zp:_Zp+2
		pla
		sta		zp:_Zp+3
		rts
