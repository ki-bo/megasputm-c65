;;; DMA dispatcher of the C65: replaces dma.c; `dma_init` and `dma_trigger` keep their names. The
;;; list is an F018B list of 12 bytes in bank 0 (the MEGA65 builders of `dma.h` are not used on the C65: far.s and our
;;; units build F018B lists).
;;;
;;; A non-INT job holds the CPU and with it the raster interrupts. While the raster splits run (`dma_splits_on`), a
;;; plain job is cut into parts that end at most DMA_SLACK lines after the next split line (`split_next_line`, irq.s):
;;; at least 3 lines of bytes (COPY 192, MIX 96, SWAP 96, FILL 384), a long window gives longer parts. A job with
;;; modulo on a side is cut by rows (at most 255 bytes a part, at least one row). Run as given: INT, CHAIN, a down
;;; side, XY mode (the units that use INT or XY see to their size themselves), and every job
;;; while the splits are off (start-up, display off).  The caller's list is not changed.  Jobs of a size known at compile
;;; time (the gfx units) skip the cutter: dma_run_whole, and dma_series for jobs that differ by constant steps.

		.rtmodel	cpu, "*"

		.extern		_Zp
		.extern		split_next_line, irq_state

DMA_SLACK:	.equ		3			; lines a part may end after the next split line

		.section	zzpage,bss			; the flag and what the part loop touches per part or row
		.public		dma_splits_on
dma_splits_on:	.space		1			; bit 7: raster splits run (smb7 by the line 252 handler, irq.s)
dma_rest:	.space		2			; bytes (linear) or rows (modulo) left; 0 at the start: 65,536
dma_job:	.space		2			; units of this part; dma_run_whole: count - 1 for the repair
dma_limit:	.space		2			; units one part may take now
dma_kind:	.space		1			; 0 linear, else modulo (rows)
dma_moves:	.space		1			; bit 0 the source moves on, bit 1 the destination (hold, FILL)
dma_tmp:	.space		1

		.section	zdata,bss
dma_list:	.space		12			; working copy of the list
dma_step_src:	.space		2			; source and destination step per unit (per row on a modulo side)
dma_step_dst:	.space		2
		.public		dma_int_repairs
dma_int_repairs: .space	1			; dma_run_whole, dma_series: INT jobs stuck with one byte left (measuring)
		.public		dma_series_list, dma_series_step_src, dma_series_step_dst, dma_series_rows
dma_series_list: .space	12			; dma_series: the caller's list, its count and addresses move on with the jobs
dma_series_step_src: .space	2			; added to the source address after each job (16 bits, no carry into the bank)
dma_series_step_dst: .space	2			; the same for the destination
dma_series_rows: .space	1			; dma_series_chunked: rows of a full job

;;; void dma_init(void);   (dma.c) Splits off; never writes $d703. Uses: -. B = 0.
		.section	code_init
		.public		dma_init
dma_init:	rmb7		zp:dma_splits_on
		rts

;;; void dma_trigger(const void *dma_list);   (dma.c) The list at _Zp[0-1] (bank 0) runs as a whole job, or in parts
;;; (dma_split_run). $d702, $d701, $d700 last. In the runtime: far.s calls it at start-up, before
;;; code_main is loaded.  Uses: A (direct); the parts: A, X, Y, Z, dma_* variables, no _Zp. B = 0.
;;; Cycles: 22 direct. Split path: about 330 once, +95 per further part, besides the jobs (12 + 1..4 per byte each).
		.section	code
		.public		dma_trigger, dma_direct
dma_trigger:	bbs7		zp:dma_splits_on,dma_dispatch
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

SERIES_INT_BYTES: .equ		192			; a linear COPY of this many bytes or more runs as an INT job

;;; void dma_series(uint8_t jobs);   (gfx_c65.h) `jobs` jobs (A) of fixed size from dma_series_list, which the caller
;;; wrote in full: all with its count, the addresses moved on by the steps after each job. dma_series_list keeps the
;;; addresses behind the last job. A linear COPY (CMD_LO 0, CMD_HI 0) of SERIES_INT_BYTES or more runs as INT jobs,
;;; resumed here by reads of $d703 so that the raster handlers get in (as dma_run_whole); any other list, and every one
;;; under SEI, runs plain. In the runtime, its variables in zdata: every bank may call it.
;;; Uses: A, X, Z. B = 0.
;;; Cycles: 40 + 80 a job (INT: 110) besides the jobs, +40 per suspend.
		.section	code
		.public		dma_series
dma_series:	tax					; X = jobs left
		beq		series_done
		lda		dma_series_list
		ora		dma_series_list+9
		bne		1$			; not a linear COPY
		lda		dma_series_list+2
		bne		2$			; 256 bytes or more
		lda		dma_series_list+1
		cmp		#SERIES_INT_BYTES
		bcc		1$
2$:		php
		pla
		and		#0x04			; I set: no handler would resume the jobs
		beq		series_int
1$:		jsr		series_trigger
		dex
		beq		series_done
		jsr		series_step
		bra		1$
series_done:	rts

;;; The INT jobs. An IRQ handler that ran changes irq_state (irq.s).
series_int:	lda		#0x80			; INT, for all jobs
		sta		dma_series_list
1$:		jsr		series_trigger		; the job runs until a raster interrupt, which is taken behind it
2$:		ldz		irq_state
		lda		0xd703			; status; a suspended job resumes
		bpl		3$			; done
		lda		0xd703			; again, after the handler of the suspend ran
		bpl		3$
		cpz		irq_state
		bne		2$			; suspended by another interrupt: on
		sta		0xd703			; stuck with one byte left: cancel
		jsr		series_last_byte
3$:		dex
		beq		4$
		jsr		series_step
		bra		1$
4$:		lda		#0
		sta		dma_series_list		; CMD_LO: plain COPY again
		rts

;;; void dma_series_chunked(uint8_t rows);   (gfx_c65.h) Modulo or XY jobs over `rows` rows (A): jobs of dma_series_rows
;;; rows (the high byte of the count), the last one with the rest; the steps are those of a full job.
;;; Uses: A, X. B = 0.  Cycles: 30 + 95 a job besides the jobs.
		.public		dma_series_chunked
dma_series_chunked:
		tax					; X = rows left
		beq		series_done
		lda		dma_series_rows
		sta		dma_series_list+2
1$:		cpx		dma_series_rows
		bcc		2$
		beq		2$			; the last job
		jsr		series_trigger
		jsr		series_step
		txa
		sec
		sbc		dma_series_rows
		tax
		bra		1$
2$:		stx		dma_series_list+2
		; falls through

;;; series_trigger (private): dma_series_list runs. Uses: A.
series_trigger:	lda		#0
		sta		0xd702
		lda		#.byte1 dma_series_list
		sta		0xd701
		lda		#.byte0 dma_series_list
		sta		0xd700
		rts

;;; series_step (private): both addresses += their steps. Uses: A.
series_step:	clc
		lda		dma_series_list+3
		adc		dma_series_step_src
		sta		dma_series_list+3
		lda		dma_series_list+4
		adc		dma_series_step_src+1
		sta		dma_series_list+4
		clc
		lda		dma_series_list+6
		adc		dma_series_step_dst
		sta		dma_series_list+6
		lda		dma_series_list+7
		adc		dma_series_step_dst+1
		sta		dma_series_list+7
		rts

;;; series_last_byte (private): the last byte of the job in dma_series_list by a plain COPY. The list is copied to the
;;; cutter's dma_list (no cutter runs here), so the series goes on from its own.  Uses: A, Z.
series_last_byte: inc		dma_int_repairs
		lda		dma_series_list+5	; the banks
		sta		dma_list+5
		lda		dma_series_list+8
		sta		dma_list+8
		lda		#0
		sta		dma_list		; plain COPY
		sta		dma_list+2
		sta		dma_list+9
		sta		dma_list+10
		sta		dma_list+11
		inc		a
		sta		dma_list+1		; 1 byte
		clc					; count - 1
		lda		dma_series_list+1
		adc		#0xff
		taz					; Z = low byte of count - 1
		lda		dma_series_list+2
		adc		#0xff
		pha					; its high byte
		tza
		clc
		adc		dma_series_list+3
		sta		dma_list+3
		pla
		pha
		adc		dma_series_list+4
		sta		dma_list+4
		tza
		clc
		adc		dma_series_list+6
		sta		dma_list+6
		pla
		adc		dma_series_list+7
		sta		dma_list+7
		lda		#0
		sta		0xd702
		lda		#.byte1 dma_list
		sta		0xd701
		lda		#.byte0 dma_list
		sta		0xd700
		rts

		.section	code_main

;;; void dma_run_whole(void *dma_list);   A job of fixed size that the caller knows not to need the cutter:
;;; a linear COPY (CMD_LO 0, CMD_HI 0) runs as one INT job, resumed here by reads of $d703, so the raster
;;; handlers get in; any other job, and every job under SEI (an INT job would crawl a byte per read), runs plain and
;;; whole (dma_direct). Stuck with one byte left (busy twice with no raster handler between):
;;; cancel, the last byte by a plain job. The list at _Zp[0-1] (bank 0) is changed: CMD_LO, and on a repair count and
;;; addresses.  Uses: A, X, Z. B = 0.
;;; Cycles: about 45 besides the job, +40 per suspend (the handler not counted).
		.public		dma_run_whole
dma_run_whole:	ldz		#9
		lda		(zp:_Zp),z		; CMD_HI: modulo or hold on a side
		bne		dma_whole_plain
		ldz		#0
		lda		(zp:_Zp),z		; CMD_LO: COPY, no flags
		bne		dma_whole_plain
		php
		pla
		and		#0x04			; I set: no handler would resume it
		bne		dma_whole_plain
		lda		#0x80			; INT
		sta		(zp:_Zp),z
		jsr		dma_direct		; the job runs until a raster interrupt, which is taken behind it
1$:		ldx		irq_state		; a handler run changes the state (irq.s)
		lda		0xd703			; status; a suspended job resumes
		bpl		dma_whole_done	; done
		lda		0xd703			; again, after the handler of the suspend ran
		bpl		dma_whole_done
		cpx		irq_state
		bne		1$			; suspended by another interrupt: on
		sta		0xd703			; stuck with one byte left: cancel
		inc		dma_int_repairs
		ldz		#1			; dma_job = count - 1
		lda		(zp:_Zp),z
		sec
		sbc		#1
		sta		zp:dma_job
		inz
		lda		(zp:_Zp),z
		sbc		#0
		sta		zp:dma_job+1
		ldz		#3
		jsr		dma_add_job		; source + count - 1
		ldz		#6
		jsr		dma_add_job		; destination + count - 1, Z = 8
		ldz		#2
		lda		#0
		sta		(zp:_Zp),z		; count 1 (Z = 2: its high byte)
		dez
		inc		a
		sta		(zp:_Zp),z
		ldz		#0
		dec		a
		sta		(zp:_Zp),z		; CMD_LO: plain COPY
dma_whole_plain: jmp		dma_direct
dma_whole_done:	ldz		#0
		lda		#0
		sta		(zp:_Zp),z		; CMD_LO: plain COPY again
		rts

;;; dma_add_job (private): the address at _Zp[0-1] + Z (16 bits) += dma_job. Out: Z + 1. Uses: A, Z.
dma_add_job:	clc
		lda		(zp:_Zp),z
		adc		zp:dma_job
		sta		(zp:_Zp),z
		inz
		lda		(zp:_Zp),z
		adc		zp:dma_job+1
		sta		(zp:_Zp),z
		rts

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
		sta		zp:dma_kind
		and		#0x03
		cmp		#0x03			; hold and modulo on the source: XY
		lbeq		dma_direct
		lda		zp:dma_kind
		and		#0x0c
		cmp		#0x0c			; the same on the destination
		lbeq		dma_direct
		lda		#3			; both sides move on, unless hold, or FILL (no source)
		sta		zp:dma_moves
		lda		dma_list+9
		and		#0x02
		bne		2$
		lda		dma_list
		and		#0x03
		cmp		#0x03
		bne		3$
2$:		dec		zp:dma_moves		; source stays
3$:		lda		dma_list+9
		and		#0x08
		beq		4$
		lda		zp:dma_moves
		and		#0x01
		sta		zp:dma_moves		; destination stays
4$:		lda		zp:dma_kind
		and		#0x05			; a modulo side?
		sta		zp:dma_kind
		bne		5$
		lda		dma_list+1		; linear: the bytes left (0: 65,536)
		sta		zp:dma_rest
		lda		dma_list+2
		sta		zp:dma_rest+1
		bra		dma_next
5$:		lda		dma_list+2		; modulo: the rows left (0: 256)
		sta		zp:dma_rest
		lda		#0
		sta		zp:dma_rest+1
		lda		zp:dma_rest
		bne		6$
		inc		zp:dma_rest+1
6$:		ldx		#0			; step per row of the source, then of the destination
		ldy		#0x01
		jsr		dma_row_step
		ldx		#2
		ldy		#0x04
		jsr		dma_row_step
		; falls through

;;; The part loop: units a part may take now, this part, trigger, step the addresses.
dma_next:	jsr		dma_units
		lda		zp:dma_rest		; the whole rest if it fits (rest 0 = 65,536 never does)
		ora		zp:dma_rest+1
		beq		1$
		lda		zp:dma_rest
		cmp		zp:dma_limit
		lda		zp:dma_rest+1
		sbc		zp:dma_limit+1
		bcs		1$			; rest >= limit
		lda		zp:dma_rest
		sta		zp:dma_job
		lda		zp:dma_rest+1
		sta		zp:dma_job+1
		bra		2$
1$:		lda		zp:dma_limit
		sta		zp:dma_job
		lda		zp:dma_limit+1
		sta		zp:dma_job+1
2$:		lda		zp:dma_kind
		bne		3$
		lda		zp:dma_job			; linear: bytes
		sta		dma_list+1
		lda		zp:dma_job+1
		sta		dma_list+2
		bra		4$
3$:		lda		zp:dma_job			; modulo: rows
		sta		dma_list+2
4$:		lda		#0
		sta		0xd702
		lda		#.byte1 dma_list
		sta		0xd701
		lda		#.byte0 dma_list
		sta		0xd700			; the part runs
		sec					; rest -= part
		lda		zp:dma_rest
		sbc		zp:dma_job
		sta		zp:dma_rest
		lda		zp:dma_rest+1
		sbc		zp:dma_job+1
		sta		zp:dma_rest+1
		ora		zp:dma_rest
		beq		dma_done
		lda		zp:dma_kind
		bne		5$
		lda		zp:dma_job			; linear: both sides step by the part, once
		sta		dma_step_src
		sta		dma_step_dst
		lda		zp:dma_job+1
		sta		dma_step_src+1
		sta		dma_step_dst+1
		ldx		#1
		bra		6$
5$:		ldx		zp:dma_job			; modulo: the row steps, once per row of the part
6$:		lda		zp:dma_moves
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
7$:		lda		zp:dma_moves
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
		sta		zp:dma_tmp
		ldx		0xd012
		lda		0xd011
		and		#0x80
		cmp		zp:dma_tmp
		bne		1$
		lda		zp:dma_tmp
		bne		5$			; line 256-311
		lda		split_next_line
		stx		zp:dma_tmp
		sec
		sbc		zp:dma_tmp			; lines to go
		bcs		8$
		cmp		#0xf0			; the split line passed by up to 16: it is due
		bcs		7$
		adc		#56			; next frame: split + 312 - X = (split - X) + 56 (carry clear here)
		bcc		8$
		bra		6$			; 256 or more: far away
5$:		lda		split_next_line		; line 256 + X: next + 312 - (256 + X)
		clc
		adc		#56
		bcs		6$
		stx		zp:dma_tmp
		sec
		sbc		zp:dma_tmp
		bra		8$
6$:		lda		#255			; far away
		bra		8$
7$:		lda		#0
8$:		clc
		adc		#DMA_SLACK
		sta		zp:dma_limit
		lda		#0
		rol		a			; carry of the sum
		sta		zp:dma_limit+1
		lda		dma_list
		and		#0x03
		tax
		ldy		dma_shift,x
9$:		asl		zp:dma_limit
		rol		zp:dma_limit+1
		dey
		bne		9$
		lda		zp:dma_kind
		beq		dma_units_end
		lda		zp:dma_limit+1		; modulo: rows = bytes (at most 255) / columns, at least 1
		beq		10$
		lda		#255
		sta		zp:dma_limit
10$:		lda		dma_list+1
		beq		13$			; 256 columns: one row
		ldx		#8
		lda		#0
11$:		asl		zp:dma_limit
		rol		a
		bcs		12$
		cmp		dma_list+1
		bcc		14$
12$:		sbc		dma_list+1
		inc		zp:dma_limit
14$:		dex
		bne		11$
		lda		zp:dma_limit
		bne		15$
13$:		lda		#1
15$:		sta		zp:dma_limit
		lda		#0
		sta		zp:dma_limit+1
dma_units_end:	rts

		.section	data_main
dma_shift:	.byte		6, 5, 5, 7		; COPY, MIX, SWAP, FILL: 128 / bytes per cycle, in lines of bytes
