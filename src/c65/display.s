;;; Display of the C65: replaces the display set-up of gfx.c, `gfx_init` keeps its name
;;; (gfx.h). PAL, one frame: text rows 0-1, room rows 2-17 as 4 bitplanes, text rows 18-23, the raster splits in irq.s.
;;;
;;; The VIC window of the REC (blocks rec_vic_a, rec_vic_b of c65-sputm.scm; `$d0a0` set by start.s): bank A is what the
;;; VIC sees at $0000-$ffff for even planes and text, bank B for odd planes and colour data. DMA banks WIN_A, WIN_B.
;;;   A: $0800 text matrix (40 x 25) | $3000 font normal | $3800 font shifted a line | plane 0 and 2 slots | $e000 char RAM
;;;      (the 4 KB block rec_char: charset.c's `0xff7e000`, made by charset_init through far.s and charset_copy_rom)
;;;   B: plane 1 and 3 slots | $f800 colour data
;;;   plane slots (8 KB): buffer 0 $4000 (planes 0, 1), $6000 (planes 2, 3); buffer 1 $8000, $a000
;;;   the room is bytes 960-6079 of a slot (128 lines of 40 bytes), the rest is zero: black lines.

		.rtmodel	cpu, "*"

		.extern		dma_trigger, _Zp, room_palette, room_palette_changed

		.section	rec_vic_a
		.section	rec_vic_b
win_a_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000	; DMA addresses of the blocks ($440000, $450000)
win_b_dma:	.equ		.sectionStart rec_vic_b - 0x80000 + 0x400000

FONT_TMP:	.equ		0x6000			; chip RAM of bss_init, free during start-up: both fonts are built here
CHAR_RAM:	.equ		0xe000			; window A: char RAM, the set charset_init makes (2 KB of it are the normal font)
FONT_N:		.equ		0x3000			; window A: ROM lower-case set; $d018 $2c
FONT_S:		.equ		0x3800			; the same shifted down a line; $d018 $2e
MATRIX:		.equ		0x0800			; window A: 40 x 25 screen codes
COLOURS:	.equ		0xf800			; window B: colour data
FONT_TOP:	.equ		0x2c			; $d018 of text rows 0-1: matrix $0800, FONT_N

		.section	zzpage,bss
font_src:	.space		2			; make_fonts' pointers
font_dst:	.space		2

		.section	zdata,bss
		.public		display_flip_request, display_shown_buffer, display_top_font, display_blank_request
display_flip_request: .space	1			; non-zero: the line 252 handler shows the other plane set (irq.s)
display_blank_request: .space	1			; non-zero: the line 252 handler blanks the room (gfx2_fade_out)
display_shown_buffer: .space	1			; 0 or 1
display_top_font: .space	1			; $d018 of rows 0-1 (line 244 handler)

;;; void gfx2_fade_out(void);   (gfx.c:620) A plain blank: the planes and the complement off ($d032, $d03b), so the
;;; bitplane rows show entry 0 and fetch nothing (80 more CPU cycles a line). The next flip ends it. A flip still
;;; pending comes first: it would bring the old room back. Returns when the handler has blanked: the caller may load or
;;; switch the interrupts off. Interrupts on.  Uses: A.  Cycles: up to 2 frames.
		.section	code
		.public		gfx2_fade_out
gfx2_fade_out:
1$:		lda		display_flip_request
		bne		1$
		inc		display_blank_request
2$:		lda		display_blank_request	; the line 252 handler clears it
		bne		2$
		; falls through

;;; void gfx2_fade_in(void);   (gfx.c:591) Nothing to do: the first flip has ended the blank.
		.public		gfx2_fade_in
gfx2_fade_in:	rts

;;; void gfx_init(void);   (gfx.h, code_init) Fonts, window areas cleared, palette, VIC-III plane registers; display on,
;;; text only until the splits run (irq_setup_handlers). Display off and interrupts off on entry; the dispatcher runs
;;; every job whole (splits off). Uses: A, X, Y, Z, _Zp 0-1.
		.section	code_init
		.public		gfx_init
gfx_init:	lda		#.byte0 char_job	; the char RAM (charset.c made it) to FONT_TMP
		sta		zp:_Zp
		lda		#.byte1 char_job
		sta		zp:_Zp+1
		jsr		dma_trigger
		jsr		make_fonts
		ldx		#0			; the jobs of init_jobs, 12 bytes each
1$:		phx
		lda		#.byte0 init_jobs
		clc
		adc		job_offset,x
		sta		zp:_Zp
		lda		#.byte1 init_jobs
		adc		#0
		sta		zp:_Zp+1
		jsr		dma_trigger
		plx
		inx
		cpx		#JOBS
		bne		1$
		lda		0xdd02			; VIC bank 0 (CIA 2 port A bits 1-0 = 11, output)
		ora		#0x03
		sta		0xdd02
		lda		0xdd00
		ora		#0x03
		sta		0xdd00
		ldx		#15			; the 16 colours of the engine as palette entries 16-31
2$:		lda		palette_red,x
		sta		0xd110,x
		lda		palette_green,x
		sta		0xd210,x
		lda		palette_blue,x
		sta		0xd310,x
		txa
		sta		room_palette,x		; the engine's copy (palette.s)
		dex
		bpl		2$
		lda		#0
		sta		0xd020			; border and background black
		sta		0xd021
		sta		0xd015			; no sprites
		sta		display_flip_request
		sta		display_blank_request
		sta		room_palette_changed
		sta		display_shown_buffer
		lda		#FONT_TOP
		sta		display_top_font
		sta		0xd018
		lda		#0xc8			; 40 columns
		sta		0xd016
		lda		#0x0f			; four bitplanes
		sta		0xd032
		lda		#0x04			; buffer 0: planes 0 and 1 at $4000, planes 2 and 3 at $6000
		sta		0xd033
		sta		0xd034
		lda		#0x06
		sta		0xd035
		sta		0xd036
		lda		#0x10			; room colours: palette entries 16-31
		sta		0xd03b
		lda		#0x40			; FAST, BPM off
		sta		0xd031
		lda		#0x1b			; display on, text, YSCROLL 3
		sta		0xd011
		rts

;;; make_fonts (private): FONT_S = FONT_N (at FONT_TMP, from the char RAM) shifted down a line (the blank line 0 is the
;;; black line above rows 18-23), built behind it at FONT_TMP + $800; init_jobs copies both to the window.
;;; Interrupts off. Uses: A, X, Z, font_src, font_dst.
make_fonts:	lda		#0			; shifted: 256 glyphs of 8 lines
		sta		zp:font_src
		sta		zp:font_dst
		lda		#.byte1 FONT_TMP
		sta		zp:font_src+1
		lda		#.byte1 FONT_TMP + 8
		sta		zp:font_dst+1
		ldx		#0
2$:		ldz		#6			; lines 6..0 of the glyph to lines 7..1
3$:		lda		(zp:font_src),z
		inz
		sta		(zp:font_dst),z
		dez
		dez
		bpl		3$
		ldz		#0
		lda		#0
		sta		(zp:font_dst),z		; line 0 blank
		lda		zp:font_src
		clc
		adc		#8
		sta		zp:font_src
		sta		zp:font_dst
		bcc		4$
		inc		zp:font_src+1
		inc		zp:font_dst+1
4$:		inx
		bne		2$
		rts

;;; void charset_copy_rom(uint16_t rom_offset, uint16_t char_ram_offset, uint16_t num_bytes);   (charset.c copy_chars)
;;; Bytes of the character ROM's lower case set ($d800 + rom_offset; the CPU sees the ROM at $d000 with $01 = $33) to the
;;; char RAM (window A $e000 + char_ram_offset): read into FONT_TMP, then one DMA job. Arguments _Zp[0-1], [2-3], [4-5].
;;; Interrupts off (the ROM covers $e000 and up meanwhile). Uses: A, Z, _Zp 0-5, font_src, font_dst, charset_list.
		.public		charset_copy_rom
charset_copy_rom:
		lda		zp:_Zp+4		; the job: COPY num_bytes from FONT_TMP to the char RAM
		sta		charset_list+1
		lda		zp:_Zp+5
		sta		charset_list+2
		lda		zp:_Zp+2
		sta		charset_list+6
		lda		zp:_Zp+3
		clc
		adc		#.byte1 CHAR_RAM
		sta		charset_list+7
		lda		#0			; COPY, source bank 0, no hold, no modulo
		sta		charset_list
		sta		charset_list+3
		sta		charset_list+5
		sta		charset_list+9
		sta		charset_list+10
		sta		charset_list+11
		lda		#.byte1 FONT_TMP
		sta		charset_list+4
		lda		#.byte2 win_a_dma
		sta		charset_list+8
		lda		zp:_Zp			; font_src = $d800 + rom_offset, font_dst = FONT_TMP
		sta		zp:font_src
		lda		zp:_Zp+1
		clc
		adc		#0xd8
		sta		zp:font_src+1
		lda		#0
		sta		zp:font_dst
		lda		#.byte1 FONT_TMP
		sta		zp:font_dst+1
		lda		#0x33			; character ROM at $d000
		sta		0x01
		ldz		#0
1$:		lda		(zp:font_src),z
		sta		(zp:font_dst),z
		inw		zp:font_src
		inw		zp:font_dst
		dew		zp:_Zp+4
		bne		1$			; (dew sets N and Z from the word)
		lda		#0x35			; RAM and I/O again
		sta		0x01
		lda		#.byte0 charset_list
		sta		zp:_Zp
		lda		#.byte1 charset_list
		sta		zp:_Zp+1
		jmp		dma_trigger

		.section	zdata,bss
charset_list:	.space		12			; the job of charset_copy_rom

;;; Tables of gfx_init (cdata_init). The jobs: F018B lists, each 12 bytes.
		.section	cdata_init
LIST:		.macro		cmd, count, src, srcbank, dst, dstbank
		.byte		\cmd
		.word		\count
		.word		\src
		.byte		\srcbank
		.word		\dst
		.byte		\dstbank
		.byte		0
		.word		0
		.endm
char_job:	LIST		0, 0x0800, CHAR_RAM, .byte2 win_a_dma, FONT_TMP, 0			; char RAM to FONT_TMP (gfx_init)
init_jobs:
		LIST		0, 0x1000, FONT_TMP, 0, FONT_N, .byte2 win_a_dma		; both fonts to the window
		LIST		3, 0x8000, 0, 0, 0x4000, .byte2 win_a_dma			; planes 0 and 2 of both buffers: zero
		LIST		3, 0x8000, 0, 0, 0x4000, .byte2 win_b_dma			; planes 1 and 3
		LIST		3, 1000, 0x20, 0, MATRIX, .byte2 win_a_dma			; matrix: spaces
		LIST		3, 1000, 0x07, 0, COLOURS, .byte2 win_b_dma		; colour data: yellow
		LIST		3, 80, 0x01, 0, COLOURS, .byte2 win_b_dma			; rows 0-1: white
JOBS:		.equ		6
job_offset:	.byte		0, 12, 24, 36, 48, 60

;;; The engine's 16 colours (gfx.c palette_red/green/blue, as 4 bit values: 0xbb is 11, 0x77 is 7, 0xff is 15).
palette_red:	.byte		0, 0, 0, 0, 11, 11, 11, 11, 7, 7, 0, 0, 15, 15, 15, 15
palette_green:	.byte		0, 0, 11, 11, 0, 0, 7, 11, 7, 7, 15, 15, 8, 0, 15, 15
palette_blue:	.byte		0, 11, 0, 11, 0, 11, 0, 11, 7, 15, 0, 15, 8, 15, 0, 15
