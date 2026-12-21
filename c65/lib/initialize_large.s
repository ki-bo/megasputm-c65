;;; void __initialize_sections(struct __init_data *p, struct __init_data *end)   (replaces initialize_large.o)
;;; The start-up table: 12-byte entries { flat dest, flat src, 32-bit size }; src 0 = fill with zero. Calypsi's byte
;;; loop on flat pointers; ours: DMA jobs of at most $8000 bytes. p in _Zp[0-1], end in _Zp[2-3].
;;; Uses: A, X, Y, Z, _Zp 0-23, far_ptr (base page scratch of far.s).

		.rtmodel	version, "1"
		.rtmodel	cpu, "*"
		.rtmodel	initialize, "large"	; the 12-byte table of the MEGA65 start-up (selects this object)

		.extern		_Zp
		.extern		far_ptr
		.extern		far_copy_core, far_fill_core

		.section	zdata,bss
init_end:	.space		2
init_dest:	.space		4			; the entry: dest, src, size, in this order
init_src:	.space		4
init_size:	.space		4
init_chunk:	.space		2
init_fill:	.space		1			; 1 = fill entry

		.section	code
		.pubweak	__initialize_sections
__initialize_sections:
		lda		zp:_Zp			; p in far_ptr (a base page pointer), end in init_end
		sta		zp:far_ptr
		lda		zp:_Zp+1
		sta		zp:far_ptr+1
		lda		zp:_Zp+2
		sta		init_end
		lda		zp:_Zp+3
		sta		init_end+1
next_entry:	lda		zp:far_ptr		; p < end?
		cmp		init_end
		lda		zp:far_ptr+1
		sbc		init_end+1
		lbcs		finish
		ldy		#11			; the entry to dest, src, size
1$:		lda		(far_ptr),y
		sta		init_dest,y
		dey
		bpl		1$
		clc					; p += 12
		lda		zp:far_ptr
		adc		#12
		sta		zp:far_ptr
		bcc		2$
		inc		zp:far_ptr+1
2$:		lda		init_src		; src 0: fill
		ora		init_src+1
		ora		init_src+2
		ora		init_src+3
		beq		3$
		lda		#1
3$:		eor		#1
		sta		init_fill
chunk:		lda		init_size		; size 0: next entry
		ora		init_size+1
		ora		init_size+2
		ora		init_size+3
		beq		next_entry
		lda		init_size+2		; chunk = size, at most $8000
		ora		init_size+3
		beq		4$
		ldx		#0
		ldy		#0x80
		bra		5$
4$:		ldx		init_size
		ldy		init_size+1
5$:		stx		init_chunk
		sty		init_chunk+1
		ldx		#3			; dest to _Zp[0-3]
6$:		lda		init_dest,x
		sta		zp:_Zp,x
		dex
		bpl		6$
		lda		init_fill
		bne		fill
		ldx		#3			; src to _Zp[4-7], n to _Zp[8-9]
7$:		lda		init_src,x
		sta		zp:_Zp+4,x
		dex
		bpl		7$
		lda		init_chunk
		sta		zp:_Zp+8
		lda		init_chunk+1
		sta		zp:_Zp+9
		jsr		far_copy_core
		bra		advance
fill:		lda		#0			; value 0, n to _Zp[6-7]
		sta		zp:_Zp+4
		lda		init_chunk
		sta		zp:_Zp+6
		lda		init_chunk+1
		sta		zp:_Zp+7
		jsr		far_fill_core
advance:	clc					; dest += chunk
		lda		init_dest
		adc		init_chunk
		sta		init_dest
		lda		init_dest+1
		adc		init_chunk+1
		sta		init_dest+1
		lda		init_dest+2
		adc		#0
		sta		init_dest+2
		lda		init_dest+3
		adc		#0
		sta		init_dest+3
		lda		init_fill		; src += chunk (a fill entry keeps src 0)
		bne		8$
		clc
		lda		init_src
		adc		init_chunk
		sta		init_src
		lda		init_src+1
		adc		init_chunk+1
		sta		init_src+1
		lda		init_src+2
		adc		#0
		sta		init_src+2
		lda		init_src+3
		adc		#0
		sta		init_src+3
8$:		sec					; size -= chunk
		lda		init_size
		sbc		init_chunk
		sta		init_size
		lda		init_size+1
		sbc		init_chunk+1
		sta		init_size+1
		lda		init_size+2
		sbc		#0
		sta		init_size+2
		lda		init_size+3
		sbc		#0
		sta		init_size+3
		lbra		chunk
finish:		rts
