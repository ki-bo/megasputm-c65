;;; Far access of the C65: what the rewrite tool turns MEGASPUTM's flat 28-bit accesses into.
;;; A flat pointer is MEGASPUTM's address as the C computes it (memory.h unchanged). It is translated here:
;;;   $00000-$17fff   chip RAM bank 0 and the low half of bank 1, as is
;;;   $18000-$27fff   the resource heap: REC card offset far_heap_card + (address - $18000)
;;;   $ffd6c00-$ffd6dff  the F011 sector buffer: chip RAM at far_fdc_buf
;;;   $ff7e000-$ff7efff  the char RAM of charset_init: REC card offset far_char_card (the VIC window)
;;; Anything else is a bug: far_fatal. far_heap_card, far_char_card (card offsets, REC half 0) and far_fdc_buf (chip
;;; address) come from the memory map file.
;;;
;;; Single access (rewrite rule `lda/sta/and/ora/eor [_Zp+n],z`): a window of the 4510 MAP over $8000-$9fff
;;; (the upper offset, map_regs shadow written first as map.s does, restored before return), then the access.
;;; Bulk (`__memcpy_far`, `__memset_far`, `__initialize_sections`): one DMA job through dma_trigger.
;;; A bulk range must lie inside one class above.
;;;
;;; Site contract (rewrite4510.py): `php / stx far_save_x / ldx #.byte0 (_Zp+n) / jsr far_<op> / plp`, a load then
;;; `ora #0` (N, Z from the result). In: X = base page address of the pointer, Z = index, A = the value of a store, or
;;; the other operand of and/ora/eor. Out: A = result of a load. Preserved: X, Y, Z, A of a store; flags are the
;;; site's. Base page scratch: 12 bytes.

		.rtmodel	version, "1"
		.rtmodel	cpu, "*"

		.extern		map_regs

;;; The places come from the blocks of the memory map file (c65-sputm.scm): `.sectionStart` of the block,
;;; the REC at CPU $80000 + card offset. Not exported symbols (the linker takes no such symbol from an .equ).
		.section	rec_heap_level1		; the flat heap base: REC card offset far_heap_card
		.section	rec_char		; the flat char RAM base: REC card offset far_char_card
		.section	fdc_buffer		; the F011 sector buffer: chip address far_fdc_buf
far_heap_card:	.equ		.sectionStart rec_heap_level1 - 0x80000
far_char_card:	.equ		.sectionStart rec_char - 0x80000
far_fdc_buf:	.equ		.sectionStart fdc_buffer
		.extern		dma_trigger
		.extern		_Zp

		.section	zzpage,bss
		.public		far_save_x, far_ptr
far_a0:		.space		1			; the address, then (after far_resolve) R: chip address or card offset
far_a1:		.space		1
far_a2:		.space		1
far_a3:		.space		1			; megabyte, then after far_resolve: 0 chip, 1 REC card
far_ptr:	.space		2			; the window address of the access
far_save_x:	.space		1			; the caller's X, Y, Z
far_save_y:	.space		1
far_save_z:	.space		1
far_old_y:	.space		1			; the upper MAP registers before the access
far_old_z:	.space		1
far_value:	.space		1			; the value of a store

		.section	zdata,bss
		.public		far_dma_list
far_dma_list:	.space		12			; F018B list, bank 0

		.section	code

;;; far_fatal: an address the table has no class for (a missing rule or a C change).
;;; Platform: replace by fatal_error when ours exists.
		.public		far_fatal
far_fatal:	bra		far_fatal

;;; far_resolve (private): far_a0-3 = flat address -> far_a0-2 = chip address (far_a3 = 0) or REC card offset
;;; (far_a3 = 1). In: far_a0-3.  Out: far_a0-3.  Clobbers: A, Y.  Cycles: 25 (chip), 50 (heap), 60 (F011 buffer, char RAM).
far_resolve:	lda		zp:far_a3
		bne		resolve_io		; megabyte != 0: only the F011 buffer
		lda		zp:far_a2
		beq		resolve_chip		; bank 0
		cmp		#1
		beq		resolve_bank1
		cmp		#2
		bne		far_fatal
		lda		zp:far_a1		; $20000-$27fff: heap offset $8000 + a1:a0
		bmi		far_fatal
		clc
		adc		#0x80
		tay
		bra		resolve_heap
resolve_bank1:	lda		zp:far_a1
		bmi		resolve_rec1
resolve_chip:	lda		#0			; chip as is
		sta		zp:far_a3
		rts
resolve_rec1:	and		#0x7f			; $18000-$1ffff: heap offset a1 - $80
		tay
resolve_heap:	clc
		lda		#.byte0 far_heap_card	; card offset + heap offset (Y:a0)
		adc		zp:far_a0
		sta		zp:far_a0
		tya
		adc		#.byte1 far_heap_card
		sta		zp:far_a1
		lda		#.byte2 far_heap_card
		adc		#0
		sta		zp:far_a2
		lda		#1			; REC
		sta		zp:far_a3
		rts
resolve_io:	cmp		#0x0f			; $ffd6c00-$ffd6dff, $ff7e000-$ff7efff
		bne		far_fatal
		lda		zp:far_a2
		cmp		#0xf7
		beq		resolve_char
		cmp		#0xfd
		bne		far_fatal
		lda		zp:far_a1
		sec
		sbc		#0x6c
		cmp		#2
		bcs		far_fatal
		tay
		clc
		lda		#.byte0 far_fdc_buf
		adc		zp:far_a0
		sta		zp:far_a0
		tya
		adc		#.byte1 far_fdc_buf
		sta		zp:far_a1
		lda		#.byte2 far_fdc_buf
		adc		#0
		sta		zp:far_a2
		lda		#0			; chip
		sta		zp:far_a3
		rts
resolve_char:	lda		zp:far_a1
		sec
		sbc		#0xe0
		cmp		#0x10
		bcs		far_fatal
		tay
		clc
		lda		#.byte0 far_char_card
		adc		zp:far_a0
		sta		zp:far_a0
		tya
		adc		#.byte1 far_char_card
		sta		zp:far_a1
		lda		#.byte2 far_char_card
		adc		#0
		sta		zp:far_a2
		lda		#1			; REC
		sta		zp:far_a3
		rts

;;; far_open (private): translate X -> pointer + Z and open the MAP window. Saves Y, Z.
;;; In: X = base page address of the 32-bit flat pointer, Z = index.  Out: far_ptr = window address, Z = 0.
;;; Clobbers: A, X, Y.  Cycles: 100 (chip), 125 (heap).
far_open:	sty		zp:far_save_y
		stz		zp:far_save_z		; (stz stores Z)
		tza
		clc
		adc		zp:0,x			; address = pointer + index
		sta		zp:far_a0
		lda		zp:1,x
		adc		#0
		sta		zp:far_a1
		lda		zp:2,x
		adc		#0
		sta		zp:far_a2
		lda		zp:3,x
		adc		#0
		sta		zp:far_a3
		jsr		far_resolve
		lda		zp:far_a2		; CPU address: chip as is, REC card at $80000
		ldy		zp:far_a3
		beq		1$
		ora		#0x08
1$:		pha
		lda		zp:far_a1		; offset = address - $8000: the window is $8000 + low byte
		sec
		sbc		#0x80
		tay					; offset bits 8-15
		pla
		sbc		#0
		and		#0x0f
		ora		#0x10			; block $8000-$9fff, offset bits 16-19
		taz
		lda		zp:map_regs+2		; shadow first, then the MAP
		sta		zp:far_old_y
		sty		zp:map_regs+2
		lda		zp:map_regs+3
		sta		zp:far_old_z
		stz		zp:map_regs+3
		lda		zp:map_regs
		ldx		zp:map_regs+1
		map
		eom
		lda		zp:far_a0
		sta		zp:far_ptr
		lda		#0x80
		sta		zp:far_ptr+1
		ldz		#0
		rts

;;; far_close (private, jumped to): MAP and registers back, return. In: A = result.
;;; Clobbers: the flags.  Cycles: 55.
far_close:	pha
		lda		zp:far_old_y		; shadow first, then the MAP
		sta		zp:map_regs+2
		lda		zp:far_old_z
		sta		zp:map_regs+3
		lda		zp:map_regs
		ldx		zp:map_regs+1
		ldy		zp:far_old_y
		ldz		far_old_z		; (ldz has no base page form)
		map
		eom
		ldx		zp:far_save_x
		ldy		zp:far_save_y
		ldz		far_save_z
		pla
		rts

;;; Entries of the rewrite rule.  far_lda: A = [pointer + Z].  far_and, far_ora, far_eor: A = A op [pointer + Z].
;;; far_sta: [pointer + Z] = A (A kept).
		.public		far_lda, far_and, far_ora, far_eor, far_sta
far_lda:	jsr		far_open
		lda		(far_ptr),z
		jmp		far_close

far_op:		.macro		name, op
\name:		sta		zp:far_value		; far_open clobbers A
		jsr		far_open
		lda		zp:far_value
		\op		(far_ptr),z
		jmp		far_close
		.endm
		far_op		far_and, and
		far_op		far_ora, ora
		far_op		far_eor, eor

far_sta:	sta		zp:far_value
		jsr		far_open
		lda		zp:far_value
		sta		(far_ptr),z
		jmp		far_close

;;; Bulk: one DMA job per call. The cores take the C arguments of the library functions in _Zp and
;;; clobber what a C call does; the wrappers (memcpy_far.s, memset_far.s, initialize_large.s) keep the result.

;;; far_list_address (private): the flat pointer at base page X into the list at far_dma_list + Y (3 bytes: address
;;; low, high, bank; the bank byte $40 + card bank for the REC).  Clobbers: A, X, Y.
far_list_address:
		lda		zp:0,x
		sta		zp:far_a0
		lda		zp:1,x
		sta		zp:far_a1
		lda		zp:2,x
		sta		zp:far_a2
		lda		zp:3,x
		sta		zp:far_a3
		phy
		jsr		far_resolve
		ply
		lda		zp:far_a0
		sta		far_dma_list,y
		iny
		lda		zp:far_a1
		sta		far_dma_list,y
		iny
		lda		zp:far_a2
		ldx		zp:far_a3
		beq		1$
		ora		#0x40			; REC: DMA bank $40 + card bank
1$:		sta		far_dma_list,y
		rts

;;; far_run (private, jumped to): dma_trigger on far_dma_list.
far_run:	lda		#.byte0 far_dma_list
		sta		zp:_Zp
		lda		#.byte1 far_dma_list
		sta		zp:_Zp+1
		jmp		dma_trigger

;;; far_copy_core: copy _Zp[8-9] bytes from the flat _Zp[4-7] to the flat _Zp[0-3] (0: nothing).
;;; Clobbers: as a C call.  Cycles: 12 + 2 per byte for the job, about 230 for the list.
		.public		far_copy_core
far_copy_core:	lda		zp:_Zp+8
		ora		zp:_Zp+9
		beq		1$
		lda		#0			; COPY
		sta		far_dma_list
		lda		zp:_Zp+8
		sta		far_dma_list+1
		lda		zp:_Zp+9
		sta		far_dma_list+2
		lda		#0			; bytes 9-11 always written
		sta		far_dma_list+9
		sta		far_dma_list+10
		sta		far_dma_list+11
		ldx		#.byte0 (_Zp+4)
		ldy		#3
		jsr		far_list_address
		ldx		#.byte0 _Zp
		ldy		#6
		jsr		far_list_address
		bra		far_run
1$:		rts

;;; far_fill_core: fill _Zp[6-7] bytes at the flat _Zp[0-3] with the byte _Zp[4] (0: nothing).
;;; Clobbers: as a C call.  Cycles: 12 + 1 per byte for the job, about 150 for the list.
		.public		far_fill_core
far_fill_core:	lda		zp:_Zp+6
		ora		zp:_Zp+7
		beq		1$
		lda		#3			; FILL
		sta		far_dma_list
		lda		zp:_Zp+6
		sta		far_dma_list+1
		lda		zp:_Zp+7
		sta		far_dma_list+2
		lda		zp:_Zp+4		; the fill byte is the low source byte
		sta		far_dma_list+3
		lda		#0
		sta		far_dma_list+4
		sta		far_dma_list+5
		sta		far_dma_list+9
		sta		far_dma_list+10
		sta		far_dma_list+11
		ldx		#.byte0 _Zp
		ldy		#6
		jsr		far_list_address
		bra		far_run
1$:		rts
