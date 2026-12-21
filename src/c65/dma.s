;;; DMA dispatcher of the C65: replaces dma.c; `dma_init` and `dma_trigger` keep their names. The
;;; list is an F018B list of 12 bytes in bank 0 (the MEGA65 builders of `dma.h` are not used on the C65: far.s and our
;;; units build F018B lists).
;;;
;;; A non-INT job holds the CPU and with it the raster interrupts. While the raster splits run (`dma_splits_on`), a
;;; plain job is cut into parts that end at most DMA_SLACK lines after the next split line (`split_next_line`, irq.s):
;;; at least 3 lines of bytes (COPY 192, MIX 96, SWAP 96, FILL 384), a long window gives longer parts. A job with
;;; modulo on a side is cut by rows (at most 255 bytes a part, at least one row). Run as given: INT, CHAIN, a down
;;; side, XY mode (the units that use INT or XY see to their size themselves), and every job
;;; while the splits are off (start-up, display off).  The caller's list is not changed.

		.rtmodel	cpu, "*"

		.extern		_Zp
		.extern		split_next_line

DMA_SLACK:	.equ		3			; lines a part may end after the next split line

		.section	zdata,bss
		.public		dma_splits_on
dma_splits_on:	.space		1			; bit 7: raster splits run (set by the line 252 handler, irq.s)
dma_list:	.space		12			; working copy of the list
dma_rest:	.space		2			; bytes (linear) or rows (modulo) left; 0 at the start: 65,536
dma_job:	.space		2			; units of this part
dma_limit:	.space		2			; units one part may take now
dma_step_src:	.space		2			; source and destination step per unit (per row on a modulo side)
dma_step_dst:	.space		2
dma_kind:	.space		1			; 0 linear, else modulo (rows)
dma_moves:	.space		1			; bit 0 the source moves on, bit 1 the destination (hold, FILL)
dma_tmp:	.space		1

;;; void dma_init(void);   (dma.c) Splits off; never writes $d703. Uses: A.
		.section	code_init
		.public		dma_init
dma_init:	lda		#0
		sta		dma_splits_on
		rts

;;; void dma_trigger(const void *dma_list);   (dma.c) The list at _Zp[0-1] (bank 0) runs as a whole job, or in parts
;;; (dma_split_run). $d702, $d701, $d700 last. In the runtime: far.s calls it at start-up, before
;;; code_main is loaded.  Uses: A (direct); the parts: A, X, Y, Z, dma_* variables, no _Zp.
;;; Cycles: 22 direct. Split path: about 330 once, +95 per further part, besides the jobs (12 + 1..4 per byte each).
		.section	code
		.public		dma_trigger, dma_direct
dma_trigger:	bit		dma_splits_on
		bmi		dma_dispatch
dma_direct:	lda		#0			; the job as given
		sta		0xd702
		lda		zp:_Zp+1
		sta		0xd701
		lda		zp:_Zp
		sta		0xd700			; the job runs; the CPU continues behind it
		rts
dma_dispatch:	jmp		dma_split_run

;;; memcpy_chipram (util.c): flat copy through the far access of far.s, the dispatcher cuts it.
		.public		memcpy_chipram
		.extern		memcpy_far
memcpy_chipram:	jmp		memcpy_far

		.section	code_main

;;; dma_split_run: dma_trigger while the splits run. In: the list at _Zp[0-1]. Uses: A, X, Y, Z.
dma_split_run:	ldx		#0			; copy the list: the parts change count and addresses
		ldz		#0
1$:		lda		(zp:_Zp),z
		sta		dma_list,x
		inx
		inz
		cpx		#12
		bne		1$
		lda		dma_list		; CMD_LO: INT (7), CHAIN (6), a down side (5, 4): as given
		and		#0xf0
		lbne		dma_direct
		lda		dma_list+9		; CMD_HI: modulo and hold bits of both sides
		and		#0x0f
		sta		dma_kind
		and		#0x03
		cmp		#0x03			; hold and modulo on the source: XY
		lbeq		dma_direct
		lda		dma_kind
		and		#0x0c
		cmp		#0x0c			; the same on the destination
		lbeq		dma_direct
		lda		#3			; both sides move on, unless hold, or FILL (no source)
		sta		dma_moves
		lda		dma_list+9
		and		#0x02
		bne		2$
		lda		dma_list
		and		#0x03
		cmp		#0x03
		bne		3$
2$:		dec		dma_moves		; source stays
3$:		lda		dma_list+9
		and		#0x08
		beq		4$
		lda		dma_moves
		and		#0x01
		sta		dma_moves		; destination stays
4$:		lda		dma_kind
		and		#0x05			; a modulo side?
		sta		dma_kind
		bne		5$
		lda		dma_list+1		; linear: the bytes left (0: 65,536)
		sta		dma_rest
		lda		dma_list+2
		sta		dma_rest+1
		bra		dma_next
5$:		lda		dma_list+2		; modulo: the rows left (0: 256)
		sta		dma_rest
		lda		#0
		sta		dma_rest+1
		lda		dma_rest
		bne		6$
		inc		dma_rest+1
6$:		ldx		#0			; step per row of the source, then of the destination
		ldy		#0x01
		jsr		dma_row_step
		ldx		#2
		ldy		#0x04
		jsr		dma_row_step
		; falls through

;;; The part loop: units a part may take now, this part, trigger, step the addresses.
dma_next:	jsr		dma_units
		lda		dma_rest		; the whole rest if it fits (rest 0 = 65,536 never does)
		ora		dma_rest+1
		beq		1$
		lda		dma_rest
		cmp		dma_limit
		lda		dma_rest+1
		sbc		dma_limit+1
		bcs		1$			; rest >= limit
		lda		dma_rest
		sta		dma_job
		lda		dma_rest+1
		sta		dma_job+1
		bra		2$
1$:		lda		dma_limit
		sta		dma_job
		lda		dma_limit+1
		sta		dma_job+1
2$:		lda		dma_kind
		bne		3$
		lda		dma_job			; linear: bytes
		sta		dma_list+1
		lda		dma_job+1
		sta		dma_list+2
		bra		4$
3$:		lda		dma_job			; modulo: rows
		sta		dma_list+2
4$:		lda		#0
		sta		0xd702
		lda		#.byte1 dma_list
		sta		0xd701
		lda		#.byte0 dma_list
		sta		0xd700			; the part runs
		sec					; rest -= part
		lda		dma_rest
		sbc		dma_job
		sta		dma_rest
		lda		dma_rest+1
		sbc		dma_job+1
		sta		dma_rest+1
		ora		dma_rest
		beq		dma_done
		lda		dma_kind
		bne		5$
		lda		dma_job			; linear: both sides step by the part, once
		sta		dma_step_src
		sta		dma_step_dst
		lda		dma_job+1
		sta		dma_step_src+1
		sta		dma_step_dst+1
		ldx		#1
		bra		6$
5$:		ldx		dma_job			; modulo: the row steps, once per row of the part
6$:		lda		dma_moves
		lsr		a			; bit 0: the source moves on
		bcc		7$
		clc
		lda		dma_list+3
		adc		dma_step_src
		sta		dma_list+3
		lda		dma_list+4
		adc		dma_step_src+1
		sta		dma_list+4
		bcc		7$
		inc		dma_list+5
7$:		lda		dma_moves
		and		#0x02
		beq		8$
		clc
		lda		dma_list+6
		adc		dma_step_dst
		sta		dma_list+6
		lda		dma_list+7
		adc		dma_step_dst+1
		sta		dma_list+7
		bcc		8$
		inc		dma_list+8
8$:		dex
		bne		6$
		lbra		dma_next
dma_done:	rts

;;; dma_row_step (private): step per row of one modulo side. In: X = 0 source, 2 destination (index into dma_step_src
;;; and dma_step_dst), Y = CMD_HI bit of its modulo (1, 4). Out: columns, plus modulo - 1 on a modulo side.
;;; Uses: A.
dma_row_step:	lda		dma_list+1		; columns (0 = 256)
		sta		dma_step_src,x
		lda		#0
		sta		dma_step_src+1,x
		lda		dma_list+1
		bne		1$
		inc		dma_step_src+1,x
1$:		tya
		and		dma_list+9
		beq		3$
		clc					; modulo side: row step = columns + modulo - 1
		lda		dma_step_src,x
		adc		dma_list+10
		sta		dma_step_src,x
		lda		dma_step_src+1,x
		adc		dma_list+11
		sta		dma_step_src+1,x
		lda		dma_step_src,x
		bne		2$
		dec		dma_step_src+1,x
2$:		dec		dma_step_src,x
3$:		rts

;;; dma_units (private): units one part may take now: dma_limit = (lines to the next split + DMA_SLACK) << shift
;;; (COPY 192 bytes per 3 lines at the least: 12 + 2 * 192 = 396 cycles, 2.8 lines of 141; FILL 384, MIX and SWAP 96).
;;; Modulo: rows, at most 255 bytes a part. In: dma_list. Uses: A, X, Y.
dma_units:
1$:		lda		0xd011			; the raster line, bit 8 first: read until it holds
		and		#0x80
		sta		dma_tmp
		ldx		0xd012
		lda		0xd011
		and		#0x80
		cmp		dma_tmp
		bne		1$
		lda		dma_tmp
		bne		5$			; line 256-311
		lda		split_next_line
		stx		dma_tmp
		sec
		sbc		dma_tmp			; lines to go
		bcs		8$
		cmp		#0xf0			; the split line passed by up to 16: it is due
		bcs		7$
		bra		6$			; next frame
5$:		lda		split_next_line		; line 256 + X: next + 312 - (256 + X)
		clc
		adc		#56
		bcs		6$
		stx		dma_tmp
		sec
		sbc		dma_tmp
		bra		8$
6$:		lda		#255			; far away
		bra		8$
7$:		lda		#0
8$:		clc
		adc		#DMA_SLACK
		sta		dma_limit
		lda		#0
		rol		a			; carry of the sum
		sta		dma_limit+1
		lda		dma_list
		and		#0x03
		tax
		ldy		dma_shift,x
9$:		asl		dma_limit
		rol		dma_limit+1
		dey
		bne		9$
		lda		dma_kind
		beq		dma_units_end
		lda		dma_limit+1		; modulo: rows = bytes (at most 255) / columns, at least 1
		beq		10$
		lda		#255
		sta		dma_limit
10$:		lda		dma_list+1
		beq		13$			; 256 columns: one row
		ldx		#8
		lda		#0
11$:		asl		dma_limit
		rol		a
		bcs		12$
		cmp		dma_list+1
		bcc		14$
12$:		sbc		dma_list+1
		inc		dma_limit
14$:		dex
		bne		11$
		lda		dma_limit
		bne		15$
13$:		lda		#1
15$:		sta		dma_limit
		lda		#0
		sta		dma_limit+1
dma_units_end:	rts

		.section	data_main
dma_shift:	.byte		6, 5, 5, 7		; COPY, MIX, SWAP, FILL: 128 / bytes per cycle, in lines of bytes
