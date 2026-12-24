;;; Strip decoders of the C65: no counterpart in MEGASPUTM (it draws with RRB and
;;; character screens), so the names are ours. Formats: src/gfx.c:1740-1792
;;; (image RLE) and :961-1018, :1907-1975 (mask RLE). Plain bytes: the loader undid the XOR.
;;;
;;; The decode work area is the REC block rec_decode (c65-sputm.scm, DMA bank $41, CPU $90000), mapped over
;;; $8000-$dfff while a decoder runs (upper MAP region, blocks 4-6; the lower region keeps the code window, so this
;;; code runs on). Everything in it is addressed by the CPU at $8000 + offset, by the DMAgic at $410000 + offset:
;;;   $0000-$42ff  pixel rows, two rows per page (page TOP + r / 2; plane p of an even row in byte 2p, of an odd row in
;;;                byte 2p + 1), rows 128-133 are scratch (runs with an in-line length are not clipped at the column end)
;;;   $4400  SRCBUF   RLE bytes of the strip, up to SRCMAX (a strip has at most 1026)
;;;   $4900  MSRC     mask bytes of the strip, up to MSRCMAX
;;;   $4b00  LIN      Out of the gather (DMA, gfx_bg.c): 4 planes x 128 bytes
;;;   $4d00  MLIN     Out of strip_decode_mask: the mask column, 128 bytes
;;; The strip table (gfx_bg.c, CPU-visible RAM of the gfx bank) has 8 bytes per strip; a decoder copies the entries of the
;;; strip and the next one to ENT (zdata) and writes the results back through the pointer in _Zp[0-1]:
;;;   +0 RLE offset (16 bit) | +2 rows left of the run crossing into the strip | +3 its routine index |
;;;   +4 mask offset (16 bit) | +6 mask count byte left (bit 7 fill) | +7 flag: keep run in column 0 (needs the strip to
;;;   its left); +8-15 the same of the next strip, written here
;;; Interrupts: on. Blocks 4-6 hide the I/O at $d000-$dfff; the raster handler maps them out while it runs (irq.s).
;;; A decoder sets B to row pages: variables are absolute (zdata, above the window).
;;; Pixels: a pixel of colour c in column x sets or clears bits 7-x .. 0 of the row's four bytes (TSB/TRB on the base page
;;; B = page, mask in A = $ff >> x): the colour smears to the right, so a keep run (the pixel repeated to the left: 75 %
;;; of all pixels) only moves the row. Column 0 writes all 8 bits. A keep run in column 0 takes bit 0 of the strip
;;; decoded before: strip_decode_image's A = 1 says the work area holds it (room strips; objects: strip_clear_rows).

		.rtmodel	cpu, "*"

		.extern		map_regs, _Zp, dma_direct

		.section	rec_decode
work_dma:	.equ		.sectionStart rec_decode - 0x80000 + 0x400000	; DMA address of the work area ($410000)

TOP:		.equ		0x80			; first page of the pixel rows (the window start)
NROWS:		.equ		128			; pixel rows of a strip
SRCBUF:		.equ		0x8000 + 0x4400
MSRC:		.equ		0x8000 + 0x4900
MLIN:		.equ		0x8000 + 0x4d00
PADRAW:		.equ		0x8000 + 0x5000		; raw RLE of an object image (strip_pad_strip), up to PADEND
PADEND:		.equ		0x8000 + 0x6000		; the end of the mapped work area
WORK_Y:		.equ		0x80			; upper MAP region: offset $88000 (CPU $8000 -> $90000), blocks 4, 5, 6
WORK_Z:		.equ		0x78

		.section	zzpage,bss
strip_mask_ptr:	.space		2
pad_ptr:	.space		2			; strip_pad_strip: read pointer in PADRAW, write pointer in SRCBUF
pad_out:	.space		2

		.section	zdata,bss
ENT:		.space		16			; the table entries of the strip and the next
strip_pixel_mask: .space	1			; $ff >> pixel column
strip_columns_left: .space	1
strip_extra_rows_left: .space	1		; rows of a clipped run still to draw
strip_rows_todo: .space		1
strip_carry_routine: .space	1
strip_ext_routine: .space	1
strip_run_length: .space	1
strip_temp:	.space		1
strip_seeded:	.space		1			; In: 1 = the work area holds the strip to the left
strip_keep0:	.space		1			; 1 = the strip has a keep run in column 0
wk_save:	.space		4			; the caller's MAP while the work area is mapped
mask_run_count:	.space		1
mask_fill_flag:	.space		1
mask_temp:	.space		2
mask_any:	.space		1			; all bytes of the column ORed
pad_rows:	.space		1			; strip_pad_*: rows of an object column (h * 8) and the pad to 128
pad_pad:	.space		1
pad_columns_left: .space	1
pad_rows_left:	.space		1
pad_run_lo:	.space		1			; the run being split: rows left (16 bit, 256 is possible), kind, colour
pad_run_hi:	.space		1
pad_run_kind:	.space		1			; 0x80 keep run, 0 colour run
pad_run_colour:	.space		1
pad_take:	.space		1
pad_in:		.space		2			; read pointer in PADRAW between two strips
		.public		strip_pad_used, strip_pad_status
strip_pad_used:	.space		2			; Out: RLE bytes read so far
strip_pad_status: .space	1			; Out: 0 = ok, 1 = the RLE runs past PADRAW + 4 KB or the stream is too long
		.public		strip_mask_rows
strip_mask_rows: .space		2			; Out of strip_decode_mask: bit r = cell row r of the column has a mask bit
		.public		strip_image_limit
strip_image_limit: .space	1			; In to strip_decode_image, strip_gather: rows of a column: 128, an object's h * 8
		.public		strip_mask_limit
strip_mask_limit: .space	1			; In to strip_decode_mask: rows of a column: 128, an object's h * 8

;;; workmap: the work area over $8000-$dfff (upper MAP region), the caller's map saved. Interrupts stay on: a handler
;;; that finds block 6 in map_regs maps it out for the I/O (irq.s); shadow and MAP change together under SEI, so the
;;; handler never sees one without the other. B = 0. Uses A, X, Y, Z.
workmap:	.macro
		php
		sei				; map_regs and the MAP change as one (irq.s reads the shadow)
		ldx		#3
1$:		lda		zp:map_regs,x
		sta		wk_save,x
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
		plp				; the caller's interrupt flag
		.endm

;;; workunmap: the caller's map again. B = 0. Uses A, X, Y, Z.
workunmap:	.macro
		php
		sei				; map_regs and the MAP change as one
		ldx		#3
1$:		lda		wk_save,x
		sta		zp:map_regs,x
		dex
		bpl		1$
		lda		zp:map_regs
		ldx		zp:map_regs+1
		ldy		zp:map_regs+2
		ldz		map_regs+3
		map
		eom
		plp				; the caller's interrupt flag
		.endm

;;; The run routine of colour c. In: Y = pixel row, Z = rows (1-128). o0-o3: TSB (colour bit set) or TRB per plane.
;;; Cycles: 12 (odd start: 14) + 20 per even row, 24 per odd row + 5 (to `next`).
colour:		.macro		c, o0, o1, o2, o3
rc\c:		ldx		strip_pixel_mask	; X = bit mask of this column and those to its right
		tya				; row ...
		lsr		a			; ... / 2 = its page in the work area, C = odd row
		bcs		od\c
		adc		#TOP			; even row (C = 0): A = page
		tab				; it becomes the base page
		txa				; A = mask (TSB/TRB take it from A)
le\c:		\o0		zp:0			; even row: plane p in byte 2p
		\o1		zp:2
		\o2		zp:4
		\o3		zp:6
		iny				; next pixel row
		dez				; one row of the run less
		beq		ov\c
lo\c:		\o0		zp:1			; odd row: plane p in byte 2p + 1
		\o1		zp:3
		\o2		zp:5
		\o3		zp:7
		iny				; next pixel row: an even one, in the next page
		tba
		inc		a
		tab				; base page + 1
		txa				; A = mask again
		dez				; one row of the run less
		bne		le\c
ov\c:		cpy		#NROWS			; run over: still inside the column?
		lbcc		next			; yes: fetch the next run
		tya				; no: A = rows drawn behind the column end ...
		sbc		#NROWS			; ... (C = 1 from the CPY), 0 = ended exactly on it
		ldx		strip_carry_index+\c	; X = routine index of this colour for the next column
		jmp		colend
od\c:		adc		#TOP - 1		; run starts in an odd row (C = 1): A = page
		tab				; it becomes the base page
		txa				; A = mask
		bra		lo\c
		.endm

;;; void strip_decode_image(uint8_t seeded, uint8_t *entry);   Decodes the 8 pixel columns of a strip into the work area rows. In: A =
;;; strip_seeded, _Zp[0-1] = entry of the strip; SRCBUF = RLE bytes from the strip's offset. Out: pixel rows; the entry:
;;; +8-11 (RLE offset and run state of the next strip), +7 (keep run in column 0). B = 0, the caller's map back.
;;; Uses: A, X, Y, Z (the C convention), no _Zp. Cycles: about 230 + 46 per run + 23 per colour pixel + 60 per column (t7).
		.section	code_gfx
		.public		strip_decode_image
strip_decode_image:
		sta		strip_seeded
		ldy		#15			; the entries to ENT
1$:		lda		(zp:_Zp),y
		sta		ENT,y
		dey
		bpl		1$
		workmap
		lda		#8			; 8 pixel columns to decode
		sta		strip_columns_left
		lda		#0xff			; column 0: a pixel writes all 8 bits of the row byte
		sta		strip_pixel_mask
		lda		#.byte0 k0		; keep runs in column 0 go to k0 (dispatch entry 16)
		sta		strip_run_dispatch+32
		lda		#.byte1 k0
		sta		strip_run_dispatch+33
		lda		#.byte0 SRCBUF		; RLE pointer = operand of the LDX at `next` ...
		sta		next+1
		lda		#.byte1 SRCBUF		; ... (self-modified: 4 cycles per fetch)
		sta		next+2
		lda		#0
		sta		strip_extra_rows_left	; no clipped run pending
		sta		strip_keep0		; no keep run in column 0 seen yet
		lda		ENT+3			; the run that crosses in from the strip before: its routine index
		sta		strip_carry_routine
		lda		ENT+2
		sta		strip_rows_todo		; and its rows left (0 = none)
		ldy		#0			; Y = pixel row 0
		jmp		cerun			; draw the crossing run first

;;; Next run. 27 cycles to the routine.
next:		ldx		0xffff			; X = RLE byte (operand = RLE pointer)
		inc		next+1			; pointer + 1, low byte
		beq		srcpg			; wrapped: carry into the high byte
got:		ldz		strip_length_table,x	; Z = run length from the byte's length bits
		beq		ext			; 0: the length is in the next byte
		lda		strip_index_table,x	; A = routine index: 2 * colour, 32 = keep
		tax
		jmp		(strip_run_dispatch,x)	; to the run routine: Y = pixel row, Z = rows
srcpg:		inc		next+2			; pointer high byte + 1
		bra		got

;;; Length in the next byte (0 = 256): clip at the column end, the rest goes to strip_extra_rows_left.
ext:		lda		strip_index_table,x	; keep the routine index while the length is read
		sta		strip_ext_routine
		lda		next+1			; copy the RLE pointer into the LDA at ex1
		sta		ex1+1
		lda		next+2
		sta		ex1+2
ex1:		lda		0xffff			; A = length byte
		sta		strip_run_length	; 0 = 256
		inc		next+1			; RLE pointer + 1 (16 bit)
		bne		ex2
		inc		next+2
ex2:		tya				; rows left in the column = NROWS - Y:
		eor		#0xff			; not Y ...
		sec				; ... + 1 ...
		adc		#NROWS			; ... + NROWS
		sta		strip_temp
		lda		strip_run_length
		beq		exbig			; 256 rows: always longer than the column
		cmp		strip_temp		; does the run fit into the column?
		bcc		exgo			; yes (shorter than the rest): draw all of it
exbig:		sec				; no: rows behind the column = length - rows left ...
		sbc		strip_temp		; ... (for 256: 0 - rows left, the same modulo 256)
		sta		strip_extra_rows_left	; they are drawn in the next column(s)
		lda		strip_temp		; here: just up to the column end
exgo:		taz				; Z = rows to draw now
		ldx		strip_ext_routine	; X = routine index
		jmp		(strip_run_dispatch,x)

;;; Keep run in columns 1-7: the row moves, nothing else. In: Y, Z = rows (1-128).
kskip:		tza				; A = rows of the run
		sty		strip_temp
		clc
		adc		strip_temp		; A = row behind the run
		bcs		kover			; beyond 255: certainly behind the column
		tay				; Y = new row
		cpy		#NROWS			; still inside the column?
		lbcc		next			; yes: next run
		sbc		#NROWS			; no: A = rows behind the column end (C = 1)
		ldx		#32			; they belong to a keep run
		bra		colend
kover:		adc		#0x100 - NROWS - 1	; C = 1: sum + 256 - NROWS = rows behind the column end
		ldx		#32			; of a keep run
		bra		colend

;;; Keep run in column 0: every bit of the row = bit 0 of the strip decoded before.
k0:		cpy		strip_image_limit	; a run starting behind the object's rows is the pad: only the row moves
		bcs		kskip
		lda		#1
		sta		strip_keep0		; flag for the strip table: needs the strip to the left
k0l:		tya				; row ...
		lsr		a			; ... / 2 = its page in the work area, C = odd row
		ldx		#0			; X = 0 even row, 1 odd row: offset of its bytes
		bcc		k0p
		inx
		clc
k0p:		adc		#TOP			; A = page
		tab				; it becomes the base page
		lda		zp:0,x			; plane 0 of the old row: its rightmost pixel ...
		and		#1
		neg		a			; ... spread to all 8 bits (0 -> $00, 1 -> $ff)
		sta		zp:0,x
		lda		zp:2,x
		and		#1
		neg		a
		sta		zp:2,x
		lda		zp:4,x
		and		#1
		neg		a
		sta		zp:4,x
		lda		zp:6,x
		and		#1
		neg		a
		sta		zp:6,x
		iny				; next pixel row
		dez				; one row of the run less
		beq		k0e			; run over
		cpy		#NROWS			; column end reached?
		bne		k0l			; no: next row
		tza				; yes: A = rows left behind the column
		ldx		#32			; of a keep run
		bra		colend
k0e:		cpy		#NROWS			; run over: still inside the column?
		lbcc		next			; yes: next run
		lda		#0			; no: ended exactly on the column end, nothing behind
		ldx		#32
		; falls through
;;; Column end. In: A = rows of the run behind the column, X = its routine index.
colend:		stx		strip_carry_routine	; the run that goes on in the next column
		clc
		adc		strip_extra_rows_left	; its rows: those behind the column + the clipped rest
		sta		strip_rows_todo
		lda		#0
		sta		strip_extra_rows_left	; clipped rest used up
		dec		strip_columns_left	; one column less
		beq		done			; that was column 7: strip finished
		lsr		strip_pixel_mask	; next column: one bit further right
		lda		#.byte0 kskip		; from column 1 on a keep run only moves the row
		sta		strip_run_dispatch+32
		lda		#.byte1 kskip
		sta		strip_run_dispatch+33
		ldy		#0			; back to pixel row 0
cerun:		lda		strip_rows_todo		; rows of a run that crosses into this column
		lbeq		next			; none: fetch the next run
		cmp		#129			; the rest of the run, at most one column of it
		bcc		ceall			; 128 or less: all of it
		sbc		#128			; more: what is left behind this column (C = 1) ...
		sta		strip_extra_rows_left	; ... waits for the column after
		lda		#128			; and this column is filled
ceall:		taz				; Z = rows to draw
		ldx		strip_carry_routine	; X = routine index of the run
		jmp		(strip_run_dispatch,x)

;;; Strip finished: the entry of the next strip into ENT+8-11, the flag into ENT+7. B = 0 again.
done:		lda		#0
		tab
		sec				; RLE bytes used = pointer - SRCBUF (16 bit)
		lda		next+1
		sbc		#.byte0 SRCBUF
		sta		strip_temp
		lda		next+2
		sbc		#.byte1 SRCBUF
		tax				; X = high byte
		clc				; next RLE offset = this + used
		lda		ENT
		adc		strip_temp
		sta		ENT+8
		lda		ENT+1
		stx		strip_temp
		adc		strip_temp
		sta		ENT+9
		lda		strip_rows_todo		; run state behind the strip: rows left of the run crossing into the next strip
		sta		ENT+10
		lda		strip_carry_routine	; and its routine index
		sta		ENT+11
		lda		strip_keep0
		sta		ENT+7
		workunmap
		ldy		#7			; flag of the strip and the next strip's offset and run state back to the table
1$:		lda		ENT,y
		sta		(zp:_Zp),y
		iny
		cpy		#12
		bne		1$
		rts

		colour		0, trb, trb, trb, trb
		colour		1, tsb, trb, trb, trb
		colour		2, trb, tsb, trb, trb
		colour		3, tsb, tsb, trb, trb
		colour		4, trb, trb, tsb, trb
		colour		5, tsb, trb, tsb, trb
		colour		6, trb, tsb, tsb, trb
		colour		7, tsb, tsb, tsb, trb
		colour		8, trb, trb, trb, tsb
		colour		9, tsb, trb, trb, tsb
		colour		10, trb, tsb, trb, tsb
		colour		11, tsb, tsb, trb, tsb
		colour		12, trb, trb, tsb, tsb
		colour		13, tsb, trb, tsb, tsb
		colour		14, trb, tsb, tsb, tsb
		colour		15, tsb, tsb, tsb, tsb

;;; void strip_set_colours(const uint8_t *colours);   The colours of the strips decoded from now on: RLE colour c is drawn as
;;; colours[c] (0-15), by the run routine of that colour, so a decode takes no longer. The index of a run that goes on in the next
;;; column is that of an RLE colour, so it becomes one that has the drawn colour now: a next entry made by strip_decode_image
;;; holds only until the colours change. In: _Zp[0-1] = colours. Uses: A, X, Y, Z. Cycles: about 900.
		.public		strip_set_colours
strip_set_colours:
		ldz		#15			; Z = RLE colour
1$:		tza
		asl		a
		tay					; Y = its routine index
		lda		(zp:_Zp),z		; the colour it is drawn in
		tax
		tya
		sta		strip_carry_index,x
		txa
		asl		a
		tax
		lda		strip_routines,x
		sta		strip_run_dispatch,y
		lda		strip_routines+1,x
		sta		strip_run_dispatch+1,y
		dez
		bpl		1$
		rts

;;; void strip_decode_mask(uint8_t *entry);   One mask column (128 bytes) into MLIN. In: MSRC = mask bytes from the strip's offset;
;;; entry +4-6 (offset, count byte left: bit 7 fill; a fill left over: the offset points at its data byte). Out: MLIN;
;;; entry +12-14 (the next strip's mask offset and count byte); strip_mask_rows (cell rows with a set bit). Uses: A, X, Y, Z,
;;; strip_mask_ptr. Cycles: about 400 + 65 per run + 9 per fill byte, 25 per literal byte + 930 if a mask bit is set.
		.public		strip_decode_mask
strip_decode_mask:
		ldy		#6			; the entry of the strip: mask offset and count byte left (ENT+4-6)
1$:		lda		(zp:_Zp),y
		sta		ENT,y
		dey
		cpy		#3
		bne		1$
		workmap
		lda		#.byte0 MSRC		; strip_mask_ptr = start of the mask bytes
		sta		zp:strip_mask_ptr
		lda		#.byte1 MSRC
		sta		zp:strip_mask_ptr+1
		ldy		#0			; Y stays 0: (strip_mask_ptr),y reads at the pointer
		ldx		#0			; X = row in MLIN, 0-127
		stx		mask_any
		lda		ENT+6			; count byte left over from the strip before:
		and		#0x80
		sta		mask_fill_flag		; bit 7 = it is a fill
		lda		ENT+6
		and		#0x7f
		sta		mask_run_count		; bits 6-0 = bytes still to come
		bne		mgo			; some left: go on with that run
mrun:		lda		(zp:strip_mask_ptr),y	; new run: count byte
		inw		zp:strip_mask_ptr	; pointer to the data
		pha
		and		#0x80
		sta		mask_fill_flag		; bit 7: fill (one data byte) or literal (n data bytes)
		pla
		and		#0x7f
		sta		mask_run_count		; n
mgo:		bit		mask_fill_flag
		bmi		mfill
mlit:		lda		(zp:strip_mask_ptr),y	; literal: one data byte per row
		sta		MLIN,x
		tsb		mask_any
		inw		zp:strip_mask_ptr
		dec		mask_run_count		; one byte of the run less
		inx				; next row
		cpx		strip_mask_limit
		bcs		mend			; column full (mask_run_count = what is left over)
		lda		mask_run_count
		bne		mlit			; run goes on
		bra		mrun			; run over: next count byte
mfill:		stx		mask_temp
		lda		strip_mask_limit	; fill: rows left in the column ...
		sec
		sbc		mask_temp
		cmp		mask_run_count
		bcc		mfpart
		lda		mask_run_count		; ... or the run, if it ends in the column
mfpart:		taz				; Z = rows to fill (1-128)
		eor		#0xff			; the run less these rows
		sec
		adc		mask_run_count
		sta		mask_run_count
		lda		(zp:strip_mask_ptr),y	; the one data byte into all of them
		tsb		mask_any
mf:		sta		MLIN,x
		inx
		dez
		bne		mf
		lda		mask_run_count
		bne		mend			; fill left over: the pointer stays at its data byte
		inw		zp:strip_mask_ptr	; fill over: skip its data byte
		cpx		strip_mask_limit
		bcc		mrun			; column not full: next count byte
mend:		sec				; bytes used = pointer - MSRC (16 bit)
		lda		zp:strip_mask_ptr
		sbc		#.byte0 MSRC
		sta		mask_temp
		lda		zp:strip_mask_ptr+1
		sbc		#.byte1 MSRC
		sta		mask_temp+1
		clc				; the next strip's offset
		lda		ENT+4
		adc		mask_temp
		sta		ENT+12
		lda		ENT+5
		adc		mask_temp+1
		sta		ENT+13
		lda		mask_run_count		; and its count byte: bit 7 = fill left over
		ora		mask_fill_flag
		sta		ENT+14
		lda		mask_any
		bne		3$
		sta		strip_mask_rows		; an empty column
		sta		strip_mask_rows+1
		bra		4$
3$:		jsr		mask_cells		; cell rows with a set bit
4$:		workunmap
		ldy		#12			; the next strip's mask offset and count byte (entry +8 + 4-6) back to the table
1$:		lda		ENT,y
		sta		(zp:_Zp),y
		iny
		cpy		#15
		bne		1$
		rts

;;; mask_cells: strip_mask_rows = the cell rows of MLIN with a set bit (the 8 bytes of a cell row ORed). Work area mapped.
;;; Uses: A, X, Y.
mask_cells:
		ldx		#0
		ldy		#16
mrow:		lda		MLIN,x
		ora		MLIN+1,x
		ora		MLIN+2,x
		ora		MLIN+3,x
		ora		MLIN+4,x
		ora		MLIN+5,x
		ora		MLIN+6,x
		ora		MLIN+7,x
		cmp		#1			; C = 1 if any bit set
		ror		strip_mask_rows+1	; into the 16 bit set, the first row ends in bit 0
		ror		strip_mask_rows
		txa
		clc
		adc		#8
		tax
		dey
		bne		mrow
		rts

;;; void strip_mask_cells(void);   strip_mask_rows of the 128 bytes in MLIN (the caller put a mask column there, e.g. by DMA
;;; after objects were stamped). Uses: A, X, Y, Z.
		.public		strip_mask_cells
strip_mask_cells:
		workmap
		jsr		mask_cells
		workunmap
		rts

;;; void strip_clear_rows(uint8_t rows);   Colour 0 in the first `rows` pixel rows of the work area (all that a keep run in column 0 of
;;; an object image reads, strip_image_limit = rows): 8 bytes in each of rows / 2 pages. In: A = rows (even, 8-128). Uses: A, X, Y, Z.
;;; Cycles: about 50 per page (rows 64: 1.6k). The other bytes of the pages and the rows behind are not read.
		.public		strip_clear_rows
strip_clear_rows:
		lsr		a
		sta		strip_temp		; pages
		workmap
		ldy		strip_temp
cl1:		tya
		clc
		adc		#TOP - 1		; A = page Y - 1
		tab				; base page
		lda		#0
		sta		zp:0
		sta		zp:1
		sta		zp:2
		sta		zp:3
		sta		zp:4
		sta		zp:5
		sta		zp:6
		sta		zp:7
		dey
		bne		cl1
		lda		#0
		tab				; B = 0
		workunmap
		rts

;;; void strip_pad_start(uint8_t rows);   Starts the padding of an object image: A = rows of a column (h * 8, 8-128). The RLE
;;; of the image is in the work area at PADRAW (DMA, gfx_obj.c). Uses: A.
		.public		strip_pad_start
strip_pad_start:
		sta		pad_rows
		lda		#128
		sec
		sbc		pad_rows
		sta		pad_pad
		lda		#.byte0 PADRAW
		sta		pad_in
		lda		#.byte1 PADRAW
		sta		pad_in+1
		lda		#0
		sta		pad_run_lo
		sta		pad_run_hi
		sta		strip_pad_used
		sta		strip_pad_used+1
		sta		strip_pad_status
		rts

;;; void strip_pad_strip(void);   The next strip (8 columns) of the object image RLE (gfx.c:1740, runs go on across columns of
;;; h * 8 rows) into SRCBUF as 8 columns of 128 rows in the format of strip_decode_image: every run is cut at the column end,
;;; the column is filled up to 128 rows by a keep run. Out: SRCBUF, strip_pad_used, strip_pad_status. Uses: A, X, Y, Z.
;;; Cycles: about 60 per run and 40 per column.
		.public		strip_pad_strip
strip_pad_strip:
		workmap
		lda		pad_in
		sta		zp:pad_ptr
		lda		pad_in+1
		sta		zp:pad_ptr+1
		lda		#.byte0 SRCBUF
		sta		zp:pad_out
		lda		#.byte1 SRCBUF
		sta		zp:pad_out+1
		lda		#8
		sta		pad_columns_left
pcolumn:	lda		pad_rows
		sta		pad_rows_left
prun:		lda		zp:pad_out+1		; stream too long for SRCBUF: stop making it (the strip is wrong, status 1)
		cmp		#.byte1 (SRCBUF + 0x500)
		bcc		proom
		lda		#1
		sta		strip_pad_status
		lda		#.byte1 SRCBUF
		sta		zp:pad_out+1
proom:		lda		pad_run_lo
		ora		pad_run_hi
		bne		phave
		jsr		pad_fetch
phave:		lda		pad_run_hi		; rows taken = the run, or what is left of the column
		bne		prows
		lda		pad_run_lo
		cmp		pad_rows_left
		bcc		ptaken
prows:		lda		pad_rows_left
ptaken:		sta		pad_take
		jsr		pad_emit
		sec
		lda		pad_run_lo
		sbc		pad_take
		sta		pad_run_lo
		bcs		1$
		dec		pad_run_hi
1$:		sec
		lda		pad_rows_left
		sbc		pad_take
		sta		pad_rows_left
		bne		prun
		lda		pad_pad			; column done: a keep run up to row 128
		beq		pnopad
		ora		#0x80
		ldy		#0
		sta		(zp:pad_out),y
		inw		zp:pad_out
pnopad:		dec		pad_columns_left
		bne		pcolumn
		lda		zp:pad_ptr
		sta		pad_in
		lda		zp:pad_ptr+1
		sta		pad_in+1
		sec				; used = pointer - PADRAW
		lda		zp:pad_ptr
		sbc		#.byte0 PADRAW
		sta		strip_pad_used
		lda		zp:pad_ptr+1
		sbc		#.byte1 PADRAW
		sta		strip_pad_used+1
		workunmap
		rts

;;; pad_fetch: the next run of the image RLE: a byte with bit 7 is a keep run of bits 6-0 rows, else a colour run of bits 6-4
;;; rows in colour bits 3-0; 0 rows: the count is in the next byte (0 = 256). Out: pad_run_*. Uses: A, X, Y.
pad_fetch:
		jsr		pad_next
		tax
		bpl		pcolour
		and		#0x7f
		ldy		#0x80
		bra		plength
pcolour:	and		#0x0f
		sta		pad_run_colour
		txa
		lsr		a
		lsr		a
		lsr		a
		lsr		a
		ldy		#0
plength:	sty		pad_run_kind
		sta		pad_run_lo
		lda		#0
		sta		pad_run_hi
		lda		pad_run_lo
		bne		2$
		jsr		pad_next
		sta		pad_run_lo
		bne		2$
		lda		#1			; 0 = 256
		sta		pad_run_hi
2$:		rts

;;; pad_next: A = the next RLE byte. A read past PADEND sets the status. Uses: A, Y.
pad_next:
		ldy		#0
		lda		(zp:pad_ptr),y
		inw		zp:pad_ptr
		ldy		zp:pad_ptr+1
		cpy		#.byte1 PADEND
		bcc		1$
		ldy		#1
		sty		strip_pad_status
1$:		rts

;;; pad_emit: A = rows (1-128) of the run in pad_run_kind: the run into the stream at pad_out in the format of the strip decoder
;;; (a length of 1-7 in the byte, else 0 and the length in the next byte; keep: 1-127 in the byte, else 0x80 and the length).
;;; Uses: A, X, Y.
pad_emit:
		ldy		#0
		ldx		pad_run_kind
		bmi		pkeep
		cmp		#8
		bcs		plong
		asl		a			; colour run, 1-7 rows: one byte
		asl		a
		asl		a
		asl		a
		ora		pad_run_colour
		sta		(zp:pad_out),y
		inw		zp:pad_out
		rts
plong:		pha				; the colour, then the rows
		lda		pad_run_colour
		sta		(zp:pad_out),y
		inw		zp:pad_out
		pla
		sta		(zp:pad_out),y
		inw		zp:pad_out
		rts
pkeep:		cmp		#128
		bcs		pkeeplong
		ora		#0x80
		sta		(zp:pad_out),y
		inw		zp:pad_out
		rts
pkeeplong:	pha				; 128 rows: 0x80, then the rows
		lda		#0x80
		sta		(zp:pad_out),y
		inw		zp:pad_out
		pla
		sta		(zp:pad_out),y
		inw		zp:pad_out
		rts

;;; By the RLE byte: run length (0 = in the next byte), routine index (generated: colour run = 2 * colour, keep run 32).
;;; In the runtime ($0200-$1fff, always mapped): the gfx bank is full.
		.section	cdata
strip_length_table:
		.byte	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
		.byte	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1
		.byte	2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2
		.byte	3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3
		.byte	4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4
		.byte	5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5
		.byte	6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6
		.byte	7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7
		.byte	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
		.byte	16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
		.byte	32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47
		.byte	48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63
		.byte	64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79
		.byte	80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95
		.byte	96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111
		.byte	112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127
strip_index_table:
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32
		.byte	32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32

;;; The run routine that draws a colour (strip_set_colours).
strip_routines:
		.word		rc0, rc1, rc2, rc3, rc4, rc5, rc6, rc7, rc8, rc9, rc10, rc11, rc12, rc13, rc14, rc15

;;; Dispatch table of the run routines, indexed by 2 * RLE colour; entry 16 = keep run (k0 in column 0, then kskip).
		.section	data_gfx
strip_run_dispatch:
		.word		rc0, rc1, rc2, rc3, rc4, rc5, rc6, rc7, rc8, rc9, rc10, rc11, rc12, rc13, rc14, rc15
		.word		k0
;;; By the colour drawn: the routine index of an RLE colour that is drawn so.
strip_carry_index:
		.byte		0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30

;;; void strip_gather(void);   The pixel rows of the work area (strip_image_limit of them) into LIN (4 planes x 128 bytes,
;;; linear): per plane one DMA job, the source with modulo (2 bytes, an even and an odd row, x 64 pages), through the dispatcher.
;;; Uses: A, X, _Zp 0-1, the dispatcher's.
		.section	code_gfx
		.public		strip_gather
strip_gather:	lda		strip_image_limit	; pages of the source = rows / 2, in the count of each job
		lsr		a
		sta		gather_jobs + 2
		sta		gather_jobs + 14
		sta		gather_jobs + 26
		sta		gather_jobs + 38
		ldx		#0			; plane 0-3: the lists are in bank 0 (cdata_main, chip $e000 up)
1$:		phx
		lda		gather_offset,x
		clc
		adc		#.byte0 gather_jobs
		sta		zp:_Zp
		lda		#.byte1 gather_jobs
		adc		#0
		sta		zp:_Zp+1
		jsr		dma_direct
		plx
		inx
		cpx		#4
		bne		1$
		rts
gather_offset:	.byte		0, 12, 24, 36

		.section	cdata_main
gather_jobs:
GATHER:		.macro		p
		.byte		0x00			; COPY
		.word		(2 | (64 << 8))		; 2 bytes x 64 pages
		.word		2 * \p			; source: byte 2p of the first page
		.byte		.byte2 work_dma
		.word		0x4b00 + 128 * \p	; destination: plane p of LIN
		.byte		.byte2 work_dma
		.byte		0x01			; source modulo
		.word		255			; stride 256 - 2 columns + 1
		.endm
		GATHER		0
		GATHER		1
		GATHER		2
		GATHER		3
