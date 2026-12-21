;;; void __far *__memset_far(void __far *s, int c, size_t n)   (replaces memset_far.o)
;;; Calypsi's byte loop on flat pointers; ours: one DMA job. s in _Zp[0-3], c in _Zp[4-5], n in _Zp[6-7].
;;; Returns s in _Zp[0-3].  Uses: A, X, Y, Z, _Zp 0-23.

		.rtmodel	version, "1"
		.rtmodel	cpu, "*"

		.extern		_Zp
		.extern		far_fill_core

		.section	code
		.pubweak	__memset_far
__memset_far:	lda		zp:_Zp+3		; s: the job's C call clobbers it
		pha
		lda		zp:_Zp+2
		pha
		lda		zp:_Zp+1
		pha
		lda		zp:_Zp
		pha
		jsr		far_fill_core
		pla
		sta		zp:_Zp
		pla
		sta		zp:_Zp+1
		pla
		sta		zp:_Zp+2
		pla
		sta		zp:_Zp+3
		rts
