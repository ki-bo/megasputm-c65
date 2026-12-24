;;; Blit of an actor image for gfx_actor.c: no counterpart in MEGASPUTM (the MEGA65 draws
;;; actors as character rows). An image is 5 planes (4 + mask) of S x H bytes, linear in the scratch bank: a cel of
;;; the cel cache or a pose of the pose cache. Per plane of the destination two series of MIX jobs with an XY
;;; destination and the barrel shifter: the destination AND NOT the image's mask, then OR the image's plane; plane 4 of
;;; the scratch planes (the pose's mask) only OR. The jobs are plain, at most 128 bytes, and
;;; triggered here: the loop of dma_series_chunked (dma.s) without its calls, on the same list.
;;; hidden_planes: the cells of a masked draw, saved and put back.

		.rtmodel	cpu, "*"

		.extern		_Zp
		.extern		dma_series_list

		.section	rec_vic_a
win_a_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000
		.section	rec_vic_b
win_b_dma:	.equ		.sectionStart rec_vic_b - 0x80000 + 0x400000
		.section	rec_actor_scratch
scratch_dma:	.equ		.sectionStart rec_actor_scratch - 0x80000 + 0x400000

DMA_MIX:	.equ		0x01
AND_NOT_XY:	.equ		0x4c			; CMD_HI: minterms destination AND NOT source, XY destination
OR_XY:		.equ		0xec			; destination OR source, XY destination
SCRATCH_MASK:	.equ		12			; index of the scratch's plane 4 in the destination tables

blit_src:	.equ		_Zp+0			; the arguments (blit_planes); src moves on by a plane
blit_height:	.equ		_Zp+2
blit_shift:	.equ		_Zp+3
blit_xy:	.equ		_Zp+4
blit_target:	.equ		_Zp+6
plane_size:	.equ		_Zp+8			; S x H
mask_src:	.equ		_Zp+10			; the image's plane 4
job_rows:	.equ		_Zp+12			; rows of a full job
job_bytes:	.equ		_Zp+13			; its bytes: the step of the source
xy_step:	.equ		_Zp+14			; job_rows << 7: the step of the destination
planes_left:	.equ		_Zp+16
factor:		.equ		_Zp+17

SAVED_MASK:	.equ		0x2800			; the room mask of a masked draw, in the decode area (as gfx_actor.c)
MOD_BOTH:	.equ		0x05			; CMD_HI: both sides modulo; with the minterms destination AND source,
AND_MOD:	.equ		0x85			; destination AND NOT source, destination OR source
AND_NOT_MOD:	.equ		0x45
OR_MOD:		.equ		0xe5

hidden_rows:	.equ		_Zp+0			; the arguments of hidden_planes
put_back:	.equ		_Zp+1
hidden_slot:	.equ		_Zp+2			; 16-bit arguments are at even offsets

;;; void blit_planes(uint16_t src, uint8_t row_bytes, uint8_t height, uint16_t xy, uint8_t shift, uint8_t target);
;;; row_bytes (S, 2-16) in A, src _Zp[0-1], height (1 or more) _Zp[2], shift _Zp[3], xy _Zp[4-5], target _Zp[6].
;;; The image at src (in the bank image_bank) with its first byte at xy = pixel row << 7 | byte column, moved right by shift (0-7)
;;; pixels, into the plane set `target` (0, 1) or into the scratch planes (2).
;;; Uses: A, X, Y, _Zp 0-17, dma_series_list. B = 0.
;;; Cycles: 330 + 110 a plane + 65 a series + 85 a job besides the jobs.
		.section	bss_actor, bss
		.public		image_bank
image_bank:	.space		1			; DMA bank of the image: the cel cache or the pose cache

		.section	code_actor
		.public		blit_planes
blit_planes:	tax
		sta		dma_series_list+1	; columns
		lda		#DMA_MIX
		sta		dma_series_list
		lda		image_bank
		sta		dma_series_list+5
		lda		#129			; XY modulo: 128 - S + 1
		sec
		sbc		dma_series_list+1
		sta		dma_series_list+10
		lda		blit_rows,x
		sta		zp:job_rows
		lsr		a			; << 7
		sta		zp:xy_step+1
		lda		#0
		ror		a
		sta		zp:xy_step
		lda		blit_bytes,x
		sta		zp:job_bytes
		txa					; plane_size = S * height: the 5 bits of S from the top
		asl		a
		asl		a
		asl		a
		sta		zp:factor
		lda		#0
		sta		zp:plane_size+1
		ldx		#5
1$:		asl		a
		rol		zp:plane_size+1
		asl		zp:factor
		bcc		2$
		clc
		adc		zp:blit_height
		bcc		2$
		inc		zp:plane_size+1
2$:		dex
		bne		1$
		sta		zp:plane_size
		sta		zp:mask_src		; mask_src = src + 4 * plane_size
		lda		zp:plane_size+1
		sta		zp:mask_src+1
		asl		zp:mask_src
		rol		zp:mask_src+1
		asl		zp:mask_src
		rol		zp:mask_src+1
		clc
		lda		zp:mask_src
		adc		zp:blit_src
		sta		zp:mask_src
		lda		zp:mask_src+1
		adc		zp:blit_src+1
		sta		zp:mask_src+1
		ldx		#4
		lda		zp:blit_target
		cmp		#2
		bne		3$
		inx					; the scratch has a mask plane
3$:		stx		zp:planes_left
		asl		a
		asl		a
		tay					; Y = index of the destination plane
4$:		lda		blit_block,y
		ora		zp:blit_shift
		sta		dma_series_list+11
		lda		blit_bank,y
		sta		dma_series_list+8
		cpy		#SCRATCH_MASK
		beq		5$
		lda		zp:mask_src
		sta		dma_series_list+3
		lda		zp:mask_src+1
		sta		dma_series_list+4
		lda		#AND_NOT_XY
		bsr		blit_series
5$:		lda		zp:blit_src
		sta		dma_series_list+3
		lda		zp:blit_src+1
		sta		dma_series_list+4
		lda		#OR_XY
		bsr		blit_series
		clc
		lda		zp:blit_src
		adc		zp:plane_size
		sta		zp:blit_src
		lda		zp:blit_src+1
		adc		zp:plane_size+1
		sta		zp:blit_src+1
		iny
		dec		zp:planes_left
		bne		4$
		rts

;;; blit_series (private): the jobs of one plane and minterm, A = CMD_HI, the source in the list.
;;; Uses: A, X.  Keeps Y.
blit_series:	sta		dma_series_list+9
		lda		zp:blit_xy
		sta		dma_series_list+6
		lda		zp:blit_xy+1
		sta		dma_series_list+7
		lda		zp:job_rows
		sta		dma_series_list+2
		ldx		zp:blit_height		; X = rows left
1$:		cpx		zp:job_rows
		bcc		3$
		beq		3$			; the last job
		lda		#0
		sta		0xd702
		lda		#.byte1 dma_series_list
		sta		0xd701
		lda		#.byte0 dma_series_list
		sta		0xd700			; a full job runs
		clc
		lda		dma_series_list+3
		adc		zp:job_bytes
		sta		dma_series_list+3
		bcc		2$
		inc		dma_series_list+4
2$:		clc
		lda		dma_series_list+6
		adc		zp:xy_step
		sta		dma_series_list+6
		lda		dma_series_list+7
		adc		zp:xy_step+1
		sta		dma_series_list+7
		txa
		sec
		sbc		zp:job_rows
		tax
		bra		1$
3$:		stx		dma_series_list+2
		lda		#0
		sta		0xd702
		lda		#.byte1 dma_series_list
		sta		0xd701
		lda		#.byte0 dma_series_list
		sta		0xd700
		rts

;;; void hidden_planes(uint8_t put_back, uint8_t rows, uint16_t slot);   put_back in A, rows _Zp[0], slot _Zp[2-3].
;;; The cells of a masked draw, `rows` cell rows of the region in the list (region_start, gfx_actor.c), slot = the first byte
;;; in plane 0 of the back set. put_back 0 (the list's command is COPY): the 4 planes into the decode area. 1 (MIX): the set
;;; gets back what the room mask at SAVED_MASK covers: saved AND mask, set AND NOT mask, set OR saved.
;;; Uses: A, X, Y, _Zp 0-3, dma_series_list. B = 0.
;;; Cycles: a series 130 + 95 a job besides the jobs; 4 series, put back 12.
		.section	code_actor
		.public		hidden_planes
		.extern		dma_series_chunked, actor_bank_work
hidden_planes:	sta		zp:put_back
		ldy		#0			; plane
1$:		lda		zp:put_back
		bne		2$
		bsr		src_slot
		bsr		dst_saved
		lda		#MOD_BOTH
		bsr		hidden_series
		bra		3$
2$:		bsr		src_mask
		bsr		dst_saved
		lda		#AND_MOD
		bsr		hidden_series
		bsr		src_mask
		bsr		dst_slot
		lda		#AND_NOT_MOD
		bsr		hidden_series
		lda		saved_lo,y
		sta		dma_series_list+3
		lda		saved_hi,y
		sta		dma_series_list+4
		bsr		dst_slot
		lda		#OR_MOD
		bsr		hidden_series
3$:		iny
		cpy		#4
		bne		1$
		rts

hidden_series:	sta		dma_series_list+9	; A = CMD_HI
		lda		zp:hidden_rows
		jmp		dma_series_chunked	; keeps Y

;;; Private: a side of the list for plane Y. Uses: A.
src_slot:	lda		zp:hidden_slot
		sta		dma_series_list+3
		lda		zp:hidden_slot+1
		clc
		adc		slot_page,y
		sta		dma_series_list+4
		lda		blit_bank,y
		sta		dma_series_list+5
		rts
dst_slot:	lda		zp:hidden_slot
		sta		dma_series_list+6
		lda		zp:hidden_slot+1
		clc
		adc		slot_page,y
		sta		dma_series_list+7
		lda		blit_bank,y
		sta		dma_series_list+8
		rts
src_mask:	lda		#.byte0 SAVED_MASK
		sta		dma_series_list+3
		lda		#.byte1 SAVED_MASK
		sta		dma_series_list+4
		lda		actor_bank_work
		sta		dma_series_list+5
		rts
dst_saved:	lda		saved_lo,y
		sta		dma_series_list+6
		lda		saved_hi,y
		sta		dma_series_list+7
		lda		actor_bank_work
		sta		dma_series_list+8
		rts

		.section	cdata_actor
;;; By plane: the saved cells in the decode area, rows of 320 bytes as in a plane set: planes 0 and 1 side by side (a region
;;; has 16 cells at most), 2 and 3 below them (16 cell rows), then the mask (SAVED_MASK). The page of the plane in its set.
saved_lo:	.byte		0x00, 0xa0, 0x00, 0xa0
saved_hi:	.byte		0x00, 0x00, 0x14, 0x14
slot_page:	.byte		0x00, 0x00, 0x20, 0x20
;;; By S: rows of a job of at most 128 bytes (128 / S), and its bytes.
blit_rows:	.byte		0, 128, 64, 42, 32, 25, 21, 18, 16, 14, 12, 11, 10, 9, 9, 8, 8
blit_bytes:	.byte		0, 128, 128, 126, 128, 125, 126, 126, 128, 126, 120, 121, 120, 117, 126, 120, 128
;;; By destination plane, 4 a plane set, then the 5 scratch planes: the 8 KB block in its bank << 4, and the bank.
blit_block:	.byte		0x20, 0x20, 0x30, 0x30, 0x40, 0x40, 0x50, 0x50, 0x00, 0x10, 0x20, 0x30, 0x40
blit_bank:	.byte		.byte2 win_a_dma, .byte2 win_b_dma, .byte2 win_a_dma, .byte2 win_b_dma
		.byte		.byte2 win_a_dma, .byte2 win_b_dma, .byte2 win_a_dma, .byte2 win_b_dma
		.byte		.byte2 scratch_dma, .byte2 scratch_dma, .byte2 scratch_dma, .byte2 scratch_dma
		.byte		.byte2 scratch_dma
