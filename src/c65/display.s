;;; Display of the C65: replaces the display set-up of gfx.c, `gfx_init` keeps its name
;;; (gfx.h). PAL, one frame: text rows 0-1, room rows 2-17 as 4 bitplanes, a black line, text rows 18-23, the raster splits in irq.s.
;;;
;;; The VIC window of the REC (blocks rec_vic_a, rec_vic_b of c65-sputm.scm; `$d0a0` set by start.s): bank A is what the
;;; VIC sees at $0000-$ffff for even planes and text, bank B for odd planes and colour data. DMA banks WIN_A, WIN_B.
;;;   A: $0800 matrix of the dialog | $3000 font | $3800 matrix of the rows below the room | plane 0 and 2 slots | $e000 char RAM
;;;      (the 4 KB block rec_char: charset.c's `0xff7e000`, made by charset_init through far.s and charset_copy_rom)
;;;   B: plane 1 and 3 slots | $f800 colour data
;;;   plane slots (8 KB): buffer 0 $4000 (planes 0, 1), $6000 (planes 2, 3); buffer 1 $8000, $a000
;;;   the room is bytes 640-5759 of a slot (matrix rows 2-17), the rest is never shown.

		.rtmodel	cpu, "*"

		.extern		dma_trigger, _Zp, room_palette, display_palette, room_palette_changed

		.section	rec_vic_a
		.section	rec_vic_b
win_a_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000	; DMA addresses of the blocks ($440000, $450000)
win_b_dma:	.equ		.sectionStart rec_vic_b - 0x80000 + 0x400000

FONT_TMP:	.equ		0x6000			; chip RAM of bss_init, free during start-up: the ROM's glyphs pass through here
CHAR_RAM:	.equ		0xe000			; window A: char RAM, the set charset_init makes (its first 2 KB are the font)
FONT_N:		.equ		0x3000			; window A: ROM lower-case set with charset.c's glyphs
MATRIX_TOP:	.equ		0x0800			; window A: screen codes, 40 a row: rows 0-1 the dialog
MATRIX_BOTTOM:	.equ		0x3800			; window A: rows 18-24; row 25 (cells 1000-1023, 0-15) stays blank
COLOURS:	.equ		0xf800			; window B: colour data
TEXT_TOP:	.equ		0x2c			; $d018: MATRIX_TOP, FONT_N (irq.s switches to MATRIX_BOTTOM below the room)

		.section	zzpage,bss
font_src:	.space		2			; charset_copy_rom's pointers
font_dst:	.space		2

		.section	zdata,bss
		.public		display_flip_request, display_shown_buffer, display_blank_request, display_picture_shown
display_flip_request: .space	1			; non-zero: the line 252 handler shows the other plane set (irq.s)
		.public		display_flip_hold, display_flip_frame, display_next_flip_frame, display_cycle_paced
display_flip_hold: .space	1			; frames until a flip may come, counted down by the line 252 handler; 0: at once
display_flip_frame: .space	1			; the frame of this cycle from which on its picture may show
display_next_flip_frame: .space	1			; the same for the next cycle (gfx_update_main_screen)
display_cycle_paced: .space	1			; non-zero: the intro's pace made this cycle's length, not VAR_TIMER_NEXT (vm.c)
display_blank_request: .space	1			; non-zero: the line 252 handler blanks the room (gfx2_fade_out)
display_shown_buffer: .space	1			; 0 or 1
display_picture_shown: .space	1			; 0 until the first flip: no mouse cursor on the black screen (input.s)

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
		sta		display_flip_hold	; A = 0: the picture that ends the blank shows at once
		; falls through

;;; void gfx2_fade_in(void);   (gfx.c:591) Nothing to do: the first flip has ended the blank.
		.public		gfx2_fade_in
gfx2_fade_in:	rts

;;; void display_start_cycle(void);   The wait of vm_mainloop has ended: this cycle's picture shows at the line 252 of frame
;;; display_flip_frame of the cycle, not before, so that steps are even. Frame 4 again for the
;;; next cycle, unless this one makes a picture and keeps a later frame (gfx_update_main_screen).  Uses: A.  Cycles: 29.
FLIP_FRAME:	.equ		4
		.public		display_start_cycle
display_start_cycle:
		lda		display_next_flip_frame
		sta		display_flip_frame
		sta		display_flip_hold
		lda		#FLIP_FRAME
		sta		display_next_flip_frame
		rts

;;; void gfx_enable_flashlight(void);  void gfx_disable_flashlight(void);   (gfx.c:1333, 1371) Nothing to do: every picture
;;; looks at the lights variable and the size of the light itself (gfx_picture.c, gfx_light.c).
		.public		gfx_enable_flashlight, gfx_disable_flashlight
gfx_enable_flashlight:
gfx_disable_flashlight:
		rts

;;; void gfx_init(void);   (gfx.h, code_init) Font, window areas cleared, palette, VIC-III plane registers; display on,
;;; text only until the splits run (irq_setup_handlers). Display off and interrupts off on entry; the dispatcher runs
;;; every job whole (splits off). Uses: A, X, Y, Z, _Zp 0-1.
		.section	code_init
		.public		gfx_init
gfx_init:	ldx		#0			; the jobs of init_jobs, 12 bytes each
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
		jsr		wait_blanking		; a palette write shows as a pixel (palette.s)
		ldx		#15			; the 16 colours of the engine as palette entries 16-31
2$:		lda		palette_red,x
		sta		0xd110,x
		lda		palette_green,x
		sta		0xd210,x
		lda		palette_blue,x
		sta		0xd310,x
		txa
		sta		room_palette,x		; the engine's copies (palette.s)
		sta		display_palette,x
		dex
		bpl		2$
		lda		#0
		sta		0xd020			; border and background black
		sta		0xd021
		sta		0xd015			; no sprites
		sta		display_flip_request
		sta		display_flip_hold
		sta		display_next_flip_frame
		sta		display_cycle_paced
		sta		display_blank_request
		sta		room_palette_changed
		sta		display_shown_buffer
		sta		display_picture_shown
		lda		#TEXT_TOP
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
		lda		#0x1c			; display on, text, YSCROLL 4
		sta		0xd011
		rts

;;; wait_blanking: private, called by c65_start and gfx_init. Returns at the start of the next vertical blanking (line 296,
;;; about 12 lines nothing shows), up to a frame later. NTSC: at the end of the frame. I/O visible.
;;; In, out: -.  Clobbers: A.
BLANK_LINE_LO:	.equ		0x28			; line 296 - 256 (palette.s)
		.public		wait_blanking
wait_blanking:
1$:		lda		0xd011			; line bit 8: a blanking that has begun may be too short
		bmi		1$
2$:		lda		0xd011
		bpl		2$
3$:		lda		0xd011			; 256 and up
		bpl		4$			; the next frame has begun (NTSC)
		lda		0xd012
		cmp		#BLANK_LINE_LO
		bcc		3$
4$:		rts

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
init_jobs:
		LIST		0, 0x0800, CHAR_RAM, .byte2 win_a_dma, FONT_N, .byte2 win_a_dma	; the font (charset.c made it in the char RAM)
		LIST		3, 0x8000, 0, 0, 0x4000, .byte2 win_a_dma			; planes 0 and 2 of both buffers: zero
		LIST		3, 0x8000, 0, 0, 0x4000, .byte2 win_b_dma			; planes 1 and 3
		LIST		3, 1000, 0x20, 0, MATRIX_TOP, .byte2 win_a_dma		; matrices: spaces
		LIST		3, 1000, 0x20, 0, MATRIX_BOTTOM, .byte2 win_a_dma
		LIST		3, 1000, 0x07, 0, COLOURS, .byte2 win_b_dma		; colour data: yellow
		LIST		3, 80, 0x01, 0, COLOURS, .byte2 win_b_dma			; rows 0-1: white
		LIST		3, 24, 0x00, 0, COLOURS + 1000, .byte2 win_b_dma		; row 25: black, the sprite pointers show there
JOBS:		.equ		8
job_offset:	.byte		0, 12, 24, 36, 48, 60, 72, 84

;;; The engine's 16 colours (gfx.c palette_red/green/blue, as 4 bit values: 0xbb is 11, 0x77 is 7, 0xff is 15).
palette_red:	.byte		0, 0, 0, 0, 11, 11, 11, 11, 7, 7, 0, 0, 15, 15, 15, 15
palette_green:	.byte		0, 0, 11, 11, 0, 0, 7, 11, 7, 7, 15, 15, 8, 0, 15, 15
palette_blue:	.byte		0, 11, 0, 11, 0, 11, 0, 11, 7, 15, 0, 15, 8, 15, 0, 15
