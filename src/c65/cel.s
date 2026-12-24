;;; Cel decoder of the C65: no counterpart in MEGASPUTM (it draws cels pixel by pixel
;;; into char data, gfx.c:1417-1476), so the names are ours. Format:
;;; costume.h:51-58, gfx.c:1445-1476. Plain bytes (the loader undid the XOR).
;;;
;;; The cel (12-byte header, column-major RLE, runs cross columns, colour 0 transparent) is in `cel_stage` (low memory: the
;;; decode window hides the resource heap). The runs are drawn into the decode work area (REC block rec_decode, the same
;;; window as strip.s: CPU $8000-$dfff, DMAgic $410000): one page per cel row, the rows in the pages CEL_END_PAGE - H ..
;;; CEL_END_PAGE - 1 (H up to 96), in each page plane p at byte p * S + byte column (S = (W + 7) / 8 + 1 row bytes, the
;;; last column stays free for the shift of the blit), the 5th plane (4 * S) holds opaque black. The caller clears the
;;; area before and gathers the planes after (gfx_actor.c, DMA).
;;; Method: a run of n pixels of colour c is one base-page store per set plane bit per row (B = the row's
;;; page: `tya`, `tab`, then TSB). 15 run routines, their TSB operands step every 8 pixel columns. A run
;;; is always cut at the column end (there is no room to let it run past into scratch pages: the window has 96
;;; pages, a cel up to 87 rows): 18 cycles more a run.
;;; Mirrored (cel_mirror bit 7): pixel column x goes to W - 1 - x: the column bit starts at (W - 1) AND 7 and moves up,
;;; the operands start at byte column (W - 1) / 8 and step down.
;;; Colour remap: per table (an actor's palette, cmap_value of gfx_cmap.c) costume colour -> pixel
;;; value. The run routine of a colour is picked through `cel_dispatch`, rebuilt from the table at each decode (about 450
;;; cycles). Opaque-ness follows the costume colour; value 0 on an opaque colour = opaque black: a bit in the 5th plane
;;; only, OR-ed into the mask (cel_black_used). A run continuing in the next column uses the routine of its value
;;; (celdec_routine_table), not the remapped one.
;;; B is not 0 while the runs are drawn: every variable is absolute. Interrupts stay on (the raster handlers map the work
;;; window out, irq.s).

		.rtmodel	cpu, "*"

		.extern		map_regs, cmap_value

		.section	rec_decode
work_dma:	.equ		.sectionStart rec_decode - 0x80000 + 0x400000
		.section	rec_vic_a
win_a_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000
		.section	rec_vic_b
win_b_dma:	.equ		.sectionStart rec_vic_b - 0x80000 + 0x400000
		.section	rec_heap_level1
heap_dma:	.equ		.sectionStart rec_heap_level1 - 0x80000 + 0x400000
		.section	rec_room_cache
cache_dma:	.equ		.sectionStart rec_room_cache - 0x80000 + 0x400000
		.section	rec_actor_scratch
scratch_dma:	.equ		.sectionStart rec_actor_scratch - 0x80000 + 0x400000

CEL_END_PAGE:	.equ		0xe0			; the page behind the last row; the work window is $80-$df
STAGE_SIZE:	.equ		768			; header + RLE of a cel (the largest of MM: 650), place: c65-sputm.scm
WORK_Y:		.equ		0x80			; upper MAP region: offset $88000 (CPU $8000 -> $90000), blocks 4, 5, 6
WORK_Z:		.equ		0x78

;;; DMA banks of the REC blocks (bits 16-23 of the DMA address), read by gfx_actor.c (bank $18000) and gfx_cel.c (bank
;;; $1a000: its own copies, the bank's data is what is mapped).
		.section	cdata_actor2
		.public		cel_bank_heap, cel_bank_work, cel_bank_scratch, cel_bank_cache, cel_bank_win_a, cel_bank_win_b
cel_bank_heap:	.byte		.byte2 heap_dma
cel_bank_work:	.byte		.byte2 work_dma
cel_bank_scratch: .byte		.byte2 scratch_dma
cel_bank_cache:	.byte		.byte2 cache_dma	; these for gfx_light.c
cel_bank_win_a:	.byte		.byte2 win_a_dma
cel_bank_win_b:	.byte		.byte2 win_b_dma
		.public		cel_stage_size
cel_stage_size:	.word		STAGE_SIZE
		.section	cdata_actor
		.public		actor_bank_heap, actor_bank_work, actor_bank_cache, actor_bank_win_a, actor_bank_win_b
		.public		actor_bank_scratch
actor_bank_heap: .byte		.byte2 heap_dma
actor_bank_work: .byte		.byte2 work_dma
actor_bank_cache: .byte		.byte2 cache_dma	; room cache (the mask plane: gfx_bg.c cache_init)
actor_bank_win_a: .byte		.byte2 win_a_dma
actor_bank_win_b: .byte		.byte2 win_b_dma
actor_bank_scratch: .byte	.byte2 scratch_dma

		.section	cdata_actor2

;;; Tables by RLE byte: run length (0 = in the next byte), 2 * colour.
celdec_length_table:
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
		.byte		0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f
celdec_colour_table:
colour_row:	.macro		v
		.byte		\v,\v,\v,\v,\v,\v,\v,\v,\v,\v,\v,\v,\v,\v,\v,\v
		.endm
		colour_row	0x00
		colour_row	0x02
		colour_row	0x04
		colour_row	0x06
		colour_row	0x08
		colour_row	0x0a
		colour_row	0x0c
		colour_row	0x0e
		colour_row	0x10
		colour_row	0x12
		colour_row	0x14
		colour_row	0x16
		colour_row	0x18
		colour_row	0x1a
		colour_row	0x1c
		colour_row	0x1e
;;; Run routines by pixel value 0-15 (0 = transparent), 16 = opaque black (rcB), as word table indexed by 2 * value.
celdec_routine_table:
		.word		rc0, rc1, rc2, rc3, rc4, rc5, rc6, rc7, rc8, rc9, rc10, rc11, rc12, rc13, rc14, rc15, rcB
celdec_bit_table:
		.byte		0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01

		.section	cel_stage_bss,bss	; low memory, always visible (c65-sputm.scm)
		.public		cel_stage
cel_stage:	.space		STAGE_SIZE		; In: the cel as in the resource (header, RLE)

		.section	zdata,bss
		.public		cel_width, cel_height, cel_row_bytes, cel_mirror, cel_table, cel_black_used
cel_width:	.space		1			; In: width (1-120), height (1-96), row bytes S = (W + 7) / 8 + 1
cel_height:	.space		1
cel_row_bytes:	.space		1
cel_mirror:	.space		1			; In: bit 7 set = decode mirrored
cel_table:	.space		1			; In: colour table 0-14 (the palette - 1 of the actor, cmap_value)
cel_black_used:	.space		1			; Out: opaque black ran: the 5th plane holds mask bits
cel_wk_save:	.space		4			; the caller's MAP while the work area is mapped
cel_pixel_mask:	.space		1			; bit of the pixel column
cel_pixel_mask0: .space		1			; its start value
cel_columns_left: .space	1
cel_top_page:	.space		1			; page of row 0
cel_extra_pixels_left: .space	1			; pixels of a clipped run still to draw
cel_rows_todo:	.space		1
cel_carry_routine: .space	1
cel_ext_routine: .space		1
cel_run_length:	.space		1
cel_temp:	.space		1
cel_cmap_base:	.space		1
cel_dispatch:	.space		32			; per costume colour: address of its run routine (bss_actor would do as well)

;;; workmap, workunmap: the work area over $8000-$dfff (upper MAP region), the caller's map saved; as strip.s. B = 0.
;;; Uses A, X, Y, Z.
workmap:	.macro
		php
		sei				; map_regs and the MAP change as one (irq.s reads the shadow)
		ldx		#3
1$:		lda		zp:map_regs,x
		sta		cel_wk_save,x
		dex
		bpl		1$
		ldy		#WORK_Y
		sty		zp:map_regs+2
		ldz		#WORK_Z
		stz		zp:map_regs+3
		lda		zp:map_regs
		ldx		zp:map_regs+1
		map
		eom
		plp
		.endm

workunmap:	.macro
		php
		sei
		ldx		#3
1$:		lda		cel_wk_save,x
		sta		zp:map_regs,x
		dex
		bpl		1$
		lda		zp:map_regs
		ldx		zp:map_regs+1
		ldy		zp:map_regs+2
		ldz		map_regs+3
		map
		eom
		plp
		.endm

;;; Operands of the TSB instructions of plane p (the colours with bit p), by `ops p, instr`.
ops0:		.macro		instr
		\instr		p0_1+1
		\instr		p0_3+1
		\instr		p0_5+1
		\instr		p0_7+1
		\instr		p0_9+1
		\instr		p0_11+1
		\instr		p0_13+1
		\instr		p0_15+1
		.endm
ops1:		.macro		instr
		\instr		p1_2+1
		\instr		p1_3+1
		\instr		p1_6+1
		\instr		p1_7+1
		\instr		p1_10+1
		\instr		p1_11+1
		\instr		p1_14+1
		\instr		p1_15+1
		.endm
ops2:		.macro		instr
		\instr		p2_4+1
		\instr		p2_5+1
		\instr		p2_6+1
		\instr		p2_7+1
		\instr		p2_12+1
		\instr		p2_13+1
		\instr		p2_14+1
		\instr		p2_15+1
		.endm
ops3:		.macro		instr
		\instr		p3_8+1
		\instr		p3_9+1
		\instr		p3_10+1
		\instr		p3_11+1
		\instr		p3_12+1
		\instr		p3_13+1
		\instr		p3_14+1
		\instr		p3_15+1
		.endm

;;; bit_on / bit_off: one plane's TSB of a run routine, or nothing.
bit_on:		.macro		name
p\name:		tsb		zp:0
		.endm
bit_off:	.macro		name
		.endm

;;; The run routine of colour c (1-15). In: Y = row page, Z = rows (1 up to the column end). X, A free.
;;; Cycles: 4 + rows * (7 + 4 * plane bits of c) + 7.
colour_routine:	.macro		c, m0, m1, m2, m3
rc\c:		ldx		cel_pixel_mask
lp\c:		tya
		tab				; base page = the row
		txa
		\m0		0_\c
		\m1		1_\c
		\m2		2_\c
		\m3		3_\c
		iny
		dez
		bne		lp\c
		cpy		#CEL_END_PAGE
		lbcc		next
		ldx		#(\c) * 2
		jmp		colend
		.endm

;;; void cel_decode(void);   Draws the runs of cel_stage into the work area (cleared by the caller): the rows in pages
;;; CEL_END_PAGE - H .. CEL_END_PAGE - 1. In: cel_stage, cel_width, cel_height, cel_row_bytes, cel_mirror, cel_table.
;;; Out: cel_black_used. B = 0 and the map as before on exit. Uses: A, X, Y, Z, no _Zp.
;;; Cycles: about 900 + 55 per run + 7 per opaque pixel + 4 per set plane bit + 80 per pixel column.
		.section	code_actor2
		.public		cel_decode
cel_decode:	lda		cel_table		; the dispatch table of the colour table: routine by value
		asl		a
		asl		a
		asl		a
		asl		a
		sta		cel_cmap_base		; 16 colours a table
		ldx		#30			; X = 2 * colour
1$:		txa
		lsr		a
		clc
		adc		cel_cmap_base
		tay
		lda		cmap_value,y		; A = pixel value of the colour
		cpx		#0
		beq		2$			; colour 0 is transparent whatever the table says
		and		#15
		beq		3$			; opaque colour with value 0: opaque black
		asl		a			; routine of the value
		bra		4$
2$:		lda		#0			; rc0
		bra		4$
3$:		lda		#32			; rcB
4$:		tay
		lda		celdec_routine_table,y
		sta		cel_dispatch,x
		lda		celdec_routine_table+1,y
		sta		cel_dispatch+1,x
		dex
		dex
		bpl		1$
		lda		#0
		sta		cel_black_used
		sta		cel_extra_pixels_left
		lda		cel_height
		eor		#0xff
		sec
		adc		#CEL_END_PAGE
		sta		cel_top_page		; page of row 0
		lda		#0			; operands of the run routines: plane p at p * S ...
		ldx		#0x80			; ... forward: byte column 0, bit 7
		bit		cel_mirror
		bpl		5$
		lda		cel_width		; ... mirrored: + (W - 1) / 8, bit (W - 1) AND 7 up to 7
		dec		a
		and		#7
		tax
		lda		celdec_bit_table,x
		tax
		lda		cel_width
		dec		a
		lsr		a
		lsr		a
		lsr		a
5$:		stx		cel_pixel_mask0
		ops0		sta
		clc
		adc		cel_row_bytes
		ops1		sta
		clc
		adc		cel_row_bytes
		ops2		sta
		clc
		adc		cel_row_bytes
		ops3		sta
		clc
		adc		cel_row_bytes
		sta		opB+1			; the 5th plane
		lda		cel_width
		sta		cel_columns_left
		lda		#.byte0 (cel_stage + 12)		; RLE pointer = the operand of the LDX at `next`
		sta		next+1
		lda		#.byte1 (cel_stage + 12)
		sta		next+2
		lda		cel_pixel_mask0
		sta		cel_pixel_mask
		workmap
		ldy		cel_top_page

;;; Next run. 27 cycles to the run routine (+ 18 for the column end test).
next:		ldx		0xffff			; X = RLE byte (operand = RLE pointer)
		inc		next+1
		beq		srcpg
got:		ldz		celdec_length_table,x	; Z = run length
		beq		ext			; 0: the length is in the next byte
		lda		celdec_colour_table,x
		tax				; X = 2 * colour
		tza
		sty		cel_temp
		clc
		adc		cel_temp		; A = row behind the run
		cmp		#CEL_END_PAGE + 1
		bcs		clip			; past the column end
jd1:		jmp		(cel_dispatch,x)
srcpg:		inc		next+2
		bra		got

;;; A run reaches past the column end: the rest (C = 1, A = row behind the run) goes to cel_extra_pixels_left.
clip:		sbc		#CEL_END_PAGE
		sta		cel_extra_pixels_left
		sta		cel_temp
		tza
		sec
		sbc		cel_temp
		taz				; Z = rows up to the column end
		jmp		(cel_dispatch,x)

;;; Length in the next byte (0 = 256): clip at the column end, the rest goes to cel_extra_pixels_left.
ext:		lda		celdec_colour_table,x
		sta		cel_ext_routine
		lda		next+1			; copy the RLE pointer into the LDA at ex1
		sta		ex1+1
		lda		next+2
		sta		ex1+2
ex1:		lda		0xffff			; A = length byte, 0 = 256
		sta		cel_run_length
		inc		next+1
		bne		ex2
		inc		next+2
ex2:		tya
		eor		#0xff
		sec
		adc		#CEL_END_PAGE		; rows left in the column
		sta		cel_temp
		lda		cel_run_length
		beq		exbig
		cmp		cel_temp
		bcc		exgo			; fits
exbig:		sec
		sbc		cel_temp		; (for 256: 0 - rows left, the same modulo 256)
		sta		cel_extra_pixels_left
		lda		cel_temp
exgo:		taz
		ldx		cel_ext_routine
		jmp		(cel_dispatch,x)

;;; Transparent run: Y = Y + Z.
rc0:		tza
		sta		cel_temp
		tya
		clc
		adc		cel_temp
		tay
		cpy		#CEL_END_PAGE
		lbcc		next
		ldx		#0
		; falls through
;;; Column end (Y = CEL_END_PAGE). In: X = 2 * the value of the run that reached it.
colend:		stx		cel_carry_routine
		lda		cel_extra_pixels_left	; what of the run is left for the next columns
		sta		cel_rows_todo
		lda		#0
		sta		cel_extra_pixels_left
		dec		cel_columns_left
		lbeq		done
		bit		cel_mirror
		lbmi		cemir
		lsr		cel_pixel_mask
		bne		cesame
		lda		#0x80
		sta		cel_pixel_mask
		ops0		inc			; next byte column: 32 x 6 cycles
		ops1		inc
		ops2		inc
		ops3		inc
		inc		opB+1
cesame:		ldy		cel_top_page
		lda		cel_rows_todo
		lbeq		next
		cmp		cel_height		; the rest of the run, at most one column of it
		bcc		ceall
		sbc		cel_height
		sta		cel_extra_pixels_left
		lda		cel_height
ceall:		taz
		ldx		cel_carry_routine
		jmp		(celdec_routine_table,x)	; by pixel value

;;; Mirrored: the bit moves up, the byte column down.
cemir:		asl		cel_pixel_mask
		lbne		cesame
		lda		#0x01
		sta		cel_pixel_mask
		ops0		dec
		ops1		dec
		ops2		dec
		ops3		dec
		dec		opB+1
		jmp		cesame

		colour_routine	1, bit_on, bit_off, bit_off, bit_off
		colour_routine	2, bit_off, bit_on, bit_off, bit_off
		colour_routine	3, bit_on, bit_on, bit_off, bit_off
		colour_routine	4, bit_off, bit_off, bit_on, bit_off
		colour_routine	5, bit_on, bit_off, bit_on, bit_off
		colour_routine	6, bit_off, bit_on, bit_on, bit_off
		colour_routine	7, bit_on, bit_on, bit_on, bit_off
		colour_routine	8, bit_off, bit_off, bit_off, bit_on
		colour_routine	9, bit_on, bit_off, bit_off, bit_on
		colour_routine	10, bit_off, bit_on, bit_off, bit_on
		colour_routine	11, bit_on, bit_on, bit_off, bit_on
		colour_routine	12, bit_off, bit_off, bit_on, bit_on
		colour_routine	13, bit_on, bit_off, bit_on, bit_on
		colour_routine	14, bit_off, bit_on, bit_on, bit_on
		colour_routine	15, bit_on, bit_on, bit_on, bit_on

;;; Opaque black (a colour mapped to pixel value 0): a bit in the 5th plane only.
rcB:		lda		#1
		sta		cel_black_used
		ldx		cel_pixel_mask
lpB:		tya
		tab
		txa
opB:		tsb		zp:0
		iny
		dez
		bne		lpB
		cpy		#CEL_END_PAGE
		lbcc		next
		ldx		#32
		jmp		colend

;;; Cel finished: B = 0 and the caller's map back.
done:		lda		#0
		tab
		workunmap
		rts
