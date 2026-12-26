;;; Errors that stop the engine, on the screen: replaces fatal_error_int of util.c, which writes the MEGA65's
;;; screen RAM. Red border and one line of text in dialog row 0: "error: 39", the number an ERR_ of error.h; from the traps of a
;;; test build "error: late irq 2" and "error: picture 3" (irq.s).
;;; It takes nothing for granted but the runtime and gfx_init: interrupts off, no bank, no MAP, no C, the text by DMA. The raster
;;; splits (irq.s) go on by polling, so the picture stays, or the black of a blanked room.

		.rtmodel	cpu, "*"

		.extern		msg

		.section	rec_vic_a
		.section	rec_vic_b
dialog_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000 + 0x0800	; display.s, MATRIX_TOP
colour_dma:	.equ		.sectionStart rec_vic_b - 0x80000 + 0x400000 + 0xf800	; display.s, COLOURS

COLUMNS:	.equ		40
WHITE:		.equ		1
RED:		.equ		2
LINE_ON:	.equ		60			; the splits of irq.s and their registers
LINE_OFF:	.equ		188
VBLANK_LINE:	.equ		252
TEXT_TOP:	.equ		0x2c
TEXT_BOTTOM:	.equ		0xec
FDC_CONTROL:	.equ		0xd080			; f011.s
SID1_VOLUME:	.equ		0xd418
SID2_VOLUME:	.equ		0xd438

		.section	code

;;; void fatal_error_int(uint8_t error);   (util.c) Does not return. The stack, _Zp and map_regs stay as the error left them.
		.public		fatal_error_int
fatal_error_int:
		ldx		#.byte0 (text_error - error_texts)
		; falls through

;;; error_stop: jumped to, also by picture_stop (irq.s). In: A = number, X = text (offset in error_texts). Does not return.
		.public		error_stop
error_stop:	sei
		phx
		pha
		lda		#0
		tab					; B = 0
		tax
		tay
		taz
		map					; no bank, no work map over the I/O
		eom
		pla
		plx
		jsr		error_show
1$:		jsr		error_frame
		bra		1$

;;; error_show: private, also for irq_late_trap (irq.s): border, motor off, the text. I set, B = 0, I/O visible.
;;; In: A = number, X = text.  Out: -.  Clobbers: A, X, Y.
		.public		error_show
error_show:	pha
		phx
		lda		#RED
		sta		0xd020
		ldy		#3
0$:		lda		motors_off,y		; motors and LEDs off
		sta		FDC_CONTROL
		ldx		#0			; the F011 is busy for up to 112 us: 256 * 3 cycles, no poll that could hang
11$:		dex
		bne		11$
		dey
		bpl		0$
		plx
		ldy		#0
1$:		lda		error_texts,x
		beq		2$
		sta		msg,y
		inx
		iny
		bra		1$
2$:		pla					; the number, without zeros in front
		ldx		#'0'
3$:		cmp		#100
		bcc		4$
		sbc		#100			; C = 1
		inx
		bra		3$
4$:		cpx		#'0'
		php					; Z: no hundreds
		beq		5$
		jsr		put_digit
5$:		ldx		#'0'
6$:		cmp		#10
		bcc		7$
		sbc		#10			; C = 1
		inx
		bra		6$
7$:		plp
		bne		8$			; a 0 behind the hundreds counts
		cpx		#'0'
		beq		9$
8$:		jsr		put_digit
9$:		clc
		adc		#'0'
		tax
		jsr		put_digit
		lda		#' '
10$:		sta		msg,y
		iny
		cpy		#COLUMNS
		bne		10$
		sta		0xd703			; a job that the interrupt has suspended is given up
		ldx		#.byte0 text_job
		lda		#.byte1 text_job
		jsr		run_job
		ldx		#.byte0 colour_job
		lda		#.byte1 colour_job
run_job:	ldy		#0
		sty		0xd702
		sta		0xd701
		stx		0xd700
		rts

;;; put_digit: private. In: X = character, Y = its place in msg. Out: Y + 1.
put_digit:	pha
		txa
		sta		msg,y
		iny
		pla
		rts

;;; error_frame: private, also for irq_late_trap: one frame of the display, from its next line 252 on. The planes show between
;;; the splits only, so row 0 is text in every state. No sound: what the voices hold would go on. B = 0, I/O visible.
;;; Clobbers: A.
		.public		error_frame
error_frame:	lda		#VBLANK_LINE
		jsr		wait_line
		lda		#0			; SLOW: a SID write in FAST may be lost
		sta		0xd031
		sta		SID1_VOLUME
		sta		SID2_VOLUME
		lda		#0x40			; FAST, BPM off
		sta		0xd031
		lda		#0x1c
		sta		0xd011
		lda		#TEXT_TOP
		sta		0xd018
		lda		#LINE_ON
		jsr		wait_line
		lda		#0x50			; FAST, BPM on
		sta		0xd031
		lda		#LINE_OFF
		jsr		wait_line
		lda		#0x40
		sta		0xd031
		lda		#0x1d
		sta		0xd011
		lda		#TEXT_BOTTOM
		sta		0xd018
		rts
wait_line:	cmp		0xd012			; no line above 255 has the low byte of one of these (PAL 311, NTSC 262)
		bne		wait_line
		rts

		.section	cdata
motors_off:	.byte		0, 2, 1, 2		; from the last on: drive 1 and drive 0, absent drive 2 before each (f011.s)
error_texts:
text_error:	.asciz		"error: "
text_late_irq:	.asciz		"error: late irq "
text_picture:	.asciz		"error: picture "
		.public		ERROR_TEXT_LATE_IRQ, ERROR_TEXT_PICTURE
ERROR_TEXT_LATE_IRQ: .equ	text_late_irq - error_texts
ERROR_TEXT_PICTURE: .equ	text_picture - error_texts

white:		.byte		WHITE
text_job:	.byte		0			; COPY msg to dialog row 0 (F018B lists)
		.word		COLUMNS, msg
		.byte		0
		.word		.word0 dialog_dma
		.byte		.byte2 dialog_dma, 0
		.word		0
colour_job:	.byte		0			; COPY with the source held: a FILL would go through the shift of the last XY job
		.word		COLUMNS, white
		.byte		0
		.word		.word0 colour_dma
		.byte		.byte2 colour_dma, 0x02
		.word		0
