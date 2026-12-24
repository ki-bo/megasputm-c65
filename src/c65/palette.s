;;; The room colours: palette entries 16-31. The game's room palette is `room_palette`
;;; (gfx_bg.c, vm.c); it goes into the pixels of the canvas, or for an effect into `display_palette`, the copy of the
;;; entries (gfx_obj.c, apply_room_palette). The entries come to the screen with the picture made for them: the line 252
;;; handler (irq.s) that flips the planes also calls `palette_write`, after its frame work.
;;; A palette write shows as one pixel of the written entry, in the display and in the border: the writes
;;; wait for the vertical blanking.

		.rtmodel	cpu, "*"

BLANK_LINE_LO:	.equ		0x28			; line 296 - 256: the blanking starts at 295 (PAL) and ends at 3
VBLANK_LINE:	.equ		252			; irq.s: the handler's line

		.section	zdata,bss
		.public		room_palette, display_palette, room_palette_changed
room_palette:	.space		16			; the engine colour (0-15) the game shows a room colour in; display.s: 0-15
display_palette: .space		16			; the engine colour of the entries 16-31; display.s: 0-15
room_palette_changed: .space	1			; 0 the VIC has them, 1 changed: to be shown by the next flip, 2 flipped: to be written

		.section	code			; the runtime: always mapped, as the handler needs it

;;; palette_write: private, called from irq.s at the end of the line 252 handler, I/O visible, B = 0.
;;; Waits for the blanking (from line 252 at most 44 lines), then writes all 16 entries. After a frame work that ended
;;; behind the blanking it writes at once: still in the border, before the first text row.
;;; In, out: -.  Clobbers: A, X, Y.  Cycles: about 800 for the writes (4 lines).
		.public		palette_write
palette_write:
1$:		lda		0xd011			; line bit 8
		bmi		2$
		lda		0xd012
		cmp		#VBLANK_LINE
		bcs		1$			; 252-255
		lda		0xd011			; (line 256 between the two reads: low byte 0)
		bpl		3$			; the next frame has begun
2$:		lda		0xd012			; 256-311
		cmp		#BLANK_LINE_LO
		bcc		2$
3$:		ldx		#15
4$:		ldy		display_palette,x
		lda		engine_red,y
		sta		0xd110,x
		lda		engine_green,y
		sta		0xd210,x
		lda		engine_blue,y
		sta		0xd310,x
		dex
		bpl		4$
		lda		#0
		sta		room_palette_changed
		rts

;;; The 16 colours of the engine (gfx.c palette_red/green/blue, 4 bit). display.s holds the same numbers for the
;;; start-up (its section is gone when the game runs).
		.section	cdata_main
engine_red:	.byte		0, 0, 0, 0, 11, 11, 11, 11, 7, 7, 0, 0, 15, 15, 15, 15
engine_green:	.byte		0, 0, 11, 11, 0, 0, 7, 11, 7, 7, 15, 15, 8, 0, 15, 15
engine_blue:	.byte		0, 11, 0, 11, 0, 11, 0, 11, 7, 15, 0, 15, 8, 15, 0, 15
