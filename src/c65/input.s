
;;; Input and mouse cursor of the C65: replaces input.c and gfx_update_cursor (gfx.c:1654),
;;; same names and state. Runs in the code window from its own bank (chip $10200, c65-sputm.scm bank1_0200): the vblank
;;; handler (irq.s) maps it and calls `input_update` and `gfx_update_cursor` once a frame: asm, no `_Zp`, no C, no map change.
;;; The state the engine reads (cursor, button, key) and the flags are resident (zdata).
;;;
;;; Keyboard: the matrix (CIA-A port A columns 0-7, port E bit 1 ($d607) column 8, rows on port B), not the MEGA65's
;;; $d610 queue: every frame the nine columns are read, a new press gives its code from two tables (plain, shifted), one
;;; key at a time while `input_key_pressed` is unread. Cursor keys move the cursor (4 pixels a frame; SHIFT inverts: the
;;; C65's up and left keys are down and right with right shift), TAB is the left button (RETURN is a game key).
;;; Cursor: hardware sprite 0, the cross of gfx.c, hotspot 7, 7, or sprite 1, the snail of the C64 version (ScummVM's
;;; c64_dos_snail_cursor, hotspot 11, 10) while the disk is read or the main loop is idle; data and pointers in the VIC window (matrix + $3f8, both matrices).
;;; INPUT_TEST (development builds): `input_test_*` replace what the hardware gives.

		.rtmodel	cpu, "*"

		.extern		ui_state, vm_state, random_state, raster_irq_counter, display_picture_shown
		.extern		dma_trigger, _Zp, script_watchdog

VAR_OVERRIDE_KEY_AT:	.equ		780 + 40		; vm_state.variables_lo[VAR_OVERRIDE_KEY]: NUM_GAME_OBJECTS + 40 (index.h, vm.h)
UI_FLAGS_ENABLE_CURSOR:	.equ		0x10			; vm.h
INPUT_BUTTON_LEFT:	.equ		1			; input.h
HOTSPOT_OFFSET_X:	.equ		7
HOTSPOT_OFFSET_Y:	.equ		7
SNAIL_HOTSPOT_X:	.equ		11			; the snail, sprite 1: ScummVM's setSnailCursor
SNAIL_HOTSPOT_Y:	.equ		10
SPRITE_X_OFFSET:	.equ		24 - HOTSPOT_OFFSET_X	; the left edge of the display is sprite x 24
SPRITE_Y_OFFSET:	.equ		51 - HOTSPOT_OFFSET_Y	; PAL: y 0 is line 52, the first of the dialog
SNAIL_X_OFFSET:		.equ		24 - SNAIL_HOTSPOT_X	; 13: sprite x 13 at cursor x 0, no wrap
SNAIL_Y_OFFSET:		.equ		51 - SNAIL_HOTSPOT_Y
WATCHDOG_TIMEOUT:	.equ		100			; vm.h: frames without a main loop cycle, or a read from the disk (diskio.c), then the snail
KEY_STEP:		.equ		4			; pixels a frame of a cursor key (the joystick: 2)
SPRITE_POINTER_AT:	.equ		0x0bf8			; window A: the sprite pointers of the dialog's matrix ($0800 + $3f8)
SPRITE_POINTER_BOTTOM:	.equ		0x3bf8			; and of the matrix below the room ($3800 + $3f8)
SPRITE_DATA_AT:		.equ		0x0c00			; pointer value $30; the snail at +64 (pointer $31)
KEY_OVERRIDE:		.equ		0xff			; code table value: the override key (RUN/STOP, ESC, F4); no key code is $ff (F5 is 3)

CIA1_PRA:		.equ		0xdc00			; columns 0-7 out (low = selected), joystick 2, bits 7-6 the pots' port
CIA1_PRB:		.equ		0xdc01			; rows in, joystick 1
CIA1_DDRA:		.equ		0xdc02
CIA1_DDRB:		.equ		0xdc03
PORT_E:			.equ		0xd607			; bit 1 column 8 (out, low = selected), bit 0 row 8 (in)
PORT_E_DDR:		.equ		0xd608
POT_X:			.equ		0xd419			; SID 1: the 1351 in port 1
POT_Y:			.equ		0xd41a
VIC_SPRITE_X:		.equ		0xd000
VIC_SPRITE_Y:		.equ		0xd001
VIC_SNAIL_X:		.equ		0xd002			; sprite 1
VIC_SNAIL_Y:		.equ		0xd003
VIC_SPRITE_X_MSB:	.equ		0xd010
VIC_SPRITE_ENABLE:	.equ		0xd015
VIC_SPRITE_EXPAND_Y:	.equ		0xd017
VIC_SPRITE_PRIORITY:	.equ		0xd01b
VIC_SPRITE_MULTI:	.equ		0xd01c
VIC_SPRITE_EXPAND_X:	.equ		0xd01d
VIC_SPRITE_COLOR:	.equ		0xd027
VIC_SNAIL_COLOR:	.equ		0xd028
VIC_RASTER:		.equ		0xd012
VIC_SPEED:		.equ		0xd031			; bit 6 FAST

		.section	rec_vic_a
win_a_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000	; DMA address of window A ($440000)

		.section	zdata,bss
		.public		input_cursor_x, input_cursor_y, input_button_pressed, input_button_clicked, input_key_pressed, input_ready
input_cursor_x:		.space		2			; 0-319
input_cursor_y:		.space		1			; 0-199
input_button_pressed:	.space		1			; INPUT_BUTTON_LEFT or 0
input_button_clicked:	.space		1			; INPUT_BUTTON_LEFT from a press until the VM takes it (sets 0), 0 without one
input_key_pressed:	.space		1			; the code of a key not yet taken; the VM sets 0 when it has
input_ready:		.space		1			; not 0 once input_init ran (the vblank handler calls the bank then)
#ifdef INPUT_TEST
		.public		input_test_flags, input_test_x, input_test_y, input_test_button
		.public		input_test_pot_x, input_test_pot_y, input_test_joy1, input_test_joy2, input_test_matrix
input_test_flags:	.space		1			; bit 0 cursor = test x, y; 1 button = test button; 2 pots = test pots;
								; 3 joysticks = test joy1, joy2; 4 cursor on whatever ui_state says; 5 matrix |= test matrix
input_test_x:		.space		2
input_test_y:		.space		1
input_test_button:	.space		1
input_test_pot_x:	.space		1
input_test_pot_y:	.space		1
input_test_joy1:	.space		1			; as CIA1 port B: a pressed bit is 0
input_test_joy2:	.space		1			; as CIA1 port A
input_test_matrix:	.space		9			; per column, a pressed row is 1
#endif
new_x:			.space		2			; the cursor being moved (int16)
new_y:			.space		2
		.public		old_pot			; (the test sets it)
old_pot:		.space		2			; x, y: the pot values at the last movement
mouse_pot:		.space		1
old_joy1:		.space		1
joy1:			.space		1
joy2:			.space		1
shift_flag:		.space		1			; not 0: a shift key is down
cursor_frames:		.space		1
		.public		seed_mixed		; (the test clears it)
seed_mixed:		.space		1			; not 0 once the first input event went into random_state
matrix_cur:		.space		9			; keys down, per column (bit = row)
matrix_prev:		.space		9			; keys taken (a new press = down, not in here)
matrix_seen:		.space		9			; keys of the last scan, down or not yet confirmed (behind the two above: input_init)
key_column:		.space		1

		.section	code_input

;;; scan_column (private): matrix_cur,X and matrix_seen,X from the rows of the selected column. Port 1 (mouse, joystick)
;;; pulls rows 0-4 low in every column, at any time in the scan: a row low in `joy1` keeps its last state (no key lost or
;;; repeated), and a key is down only when two scans in a row saw it (a press or bounce behind the `joy1` read is gone
;;; or in `joy1` by then).  In: X = column.  Out: -.  Clobbers: A, Y.
scan_column:	.macro
		lda		CIA1_PRB
		eor		#0xff			; down = 1
		eor		matrix_cur,x		; where joy1 is 0: matrix_cur, else the scan
		and		joy1
		eor		matrix_cur,x
		tay
		and		matrix_seen,x
		sta		matrix_cur,x
		tya
		sta		matrix_seen,x
		.endm

;;; void input_update(void);   (input.c:70) The cursor from mouse, joystick and cursor keys, the button, the key. Called
;;; by the vblank handler with this bank mapped; B = 0.  Uses: A, X, Y, Z.
		.public		input_update
input_update:
		lda		input_cursor_x		; new_x, new_y = the cursor
		sta		new_x
		lda		input_cursor_x+1
		sta		new_x+1
		lda		input_cursor_y
		sta		new_y
		lda		#0
		sta		new_y+1
		; handle_mouse (input.c:131): the pots, read in SLOW (a SID read in FAST is lost in the display part)
		lda		VIC_SPEED
		pha
		and		#0xbf
		sta		VIC_SPEED
		ldx		POT_X
		ldy		POT_Y
		pla
		sta		VIC_SPEED
#ifdef INPUT_TEST
		lda		input_test_flags
		and		#0x04
		beq		1$
		ldx		input_test_pot_x
		ldy		input_test_pot_y
1$:
#endif
		phy
		txa
		ldx		#0
		jsr		mouse_delta
		beq		2$
		ldx		#0
		jsr		add16			; new_x += delta
2$:		pla
		ldx		#1
		jsr		mouse_delta
		beq		3$
		eor		#0xff			; new_y -= delta
		inc		a
		ldx		#2
		jsr		add16
3$:		lda		#0xff			; joysticks: no column selected, both ports
		sta		CIA1_PRA
		sta		PORT_E			; column 8 high
		nop
		nop
		lda		CIA1_PRA
		sta		joy2
		lda		CIA1_PRB
		sta		joy1
#ifdef INPUT_TEST
		lda		input_test_flags
		and		#0x08
		beq		4$
		lda		input_test_joy2
		sta		joy2
		lda		input_test_joy1
		sta		joy1
4$:
#endif
		; the keyboard matrix: column 0-7 on port A, rows on port B
		ldx		#0
		lda		#0xfe
5$:		sta		CIA1_PRA
		pha
		nop
		nop
		scan_column
		pla
		sec
		rol		a
		inx
		cpx		#8
		bne		5$
		lda		#0xff
		sta		CIA1_PRA
		lda		#0xfd			; column 8 low
		sta		PORT_E
		nop
		nop
		scan_column				; X = 8
		lda		#0x02
		sta		PORT_E
		lda		#0x40			; the mouse port for the next frame's pots (input.c:94)
		sta		CIA1_PRA
#ifdef INPUT_TEST
		lda		input_test_flags
		and		#0x20
		beq		7$
		ldx		#8
6$:		lda		matrix_cur,x
		ora		input_test_matrix,x
		sta		matrix_cur,x
		dex
		bpl		6$
7$:
#endif
		; shift and the cursor keys: left shift column 1 row 7, right shift column 6 row 4; column 0 row 7 down, row 2 right
		lda		matrix_cur+1
		and		#0x80
		sta		shift_flag
		lda		matrix_cur+6
		and		#0x10
		ora		shift_flag
		sta		shift_flag
		lda		matrix_cur
		and		#0x80
		beq		8$
		lda		#KEY_STEP
		ldx		shift_flag
		beq		9$
		lda		#-KEY_STEP
9$:		ldx		#2
		jsr		add16
8$:		lda		matrix_cur
		and		#0x04
		beq		10$
		lda		#KEY_STEP
		ldx		shift_flag
		beq		11$
		lda		#-KEY_STEP
11$:		ldx		#0
		jsr		add16
10$:		; handle_joystick (input.c:105): port 2 moves 2 pixels
		lda		joy2
		and		#0x01			; bit 0 up
		bne		12$
		lda		#-2
		ldx		#2
		jsr		add16
		bra		13$
12$:		lda		joy2
		and		#0x02			; bit 1 down
		bne		13$
		lda		#2
		ldx		#2
		jsr		add16
13$:		lda		joy2
		and		#0x04			; bit 2 left
		bne		14$
		lda		#-2
		ldx		#0
		jsr		add16
		bra		15$
14$:		lda		joy2
		and		#0x08			; bit 3 right
		bne		15$
		lda		#2
		ldx		#0
		jsr		add16
15$:		jsr		clamp
		lda		new_x
		sta		input_cursor_x
		lda		new_x+1
		sta		input_cursor_x+1
		lda		new_y
		sta		input_cursor_y
		; the button: fire of either joystick, or TAB (column 8 row 1); only while the cursor is on
		jsr		cursor_flags
		and		#UI_FLAGS_ENABLE_CURSOR
		beq		18$
		lda		joy2
		and		joy1
		and		#0x10
		beq		16$
		lda		matrix_cur+8
		and		#0x02
		beq		17$			; A = 0: no button
16$:		lda		#INPUT_BUTTON_LEFT
17$:
#ifdef INPUT_TEST
		tax
		lda		input_test_flags
		and		#0x02
		beq		29$
		ldx		input_test_button
29$:		txa
#endif
		ldx		input_button_pressed	; up in the frame before: a press, kept for the VM, which looks only once a cycle
		bne		30$
		tsb		input_button_clicked
30$:		sta		input_button_pressed
		tax
		beq		18$
		jsr		input_event
18$:		; the keys: a release clears the key from matrix_prev; then the first new press if the last key was taken
		ldx		#8
19$:		lda		matrix_cur,x
		and		matrix_prev,x
		sta		matrix_prev,x
		dex
		bpl		19$
		lda		input_key_pressed
		bne		27$
		ldx		#0
20$:		lda		matrix_prev,x		; new presses of column X: down and not taken
		eor		#0xff
		and		matrix_cur,x
		beq		26$
		stx		key_column
		ldy		#0			; Y = the lowest row of them
21$:		lsr		a
		bcs		22$
		iny
		bra		21$
22$:		lda		bit_mask,y		; taken: matrix_prev |= the bit
		ora		matrix_prev,x
		sta		matrix_prev,x
		jsr		input_event
		txa				; key number = column * 8 + row
		asl		a
		asl		a
		asl		a
		sta		mouse_pot
		tya
		ora		mouse_pot
		tay
		lda		shift_flag
		bne		23$
		lda		key_code,y
		bra		24$
23$:		lda		key_code_shifted,y
24$:		beq		20$			; no code: the same column again (more new presses)
		cmp		#KEY_OVERRIDE
		bne		25$
		lda		vm_state+VAR_OVERRIDE_KEY_AT	; RUN/STOP, ESC, F4: the script's override key
25$:		sta		input_key_pressed
		bra		27$
26$:		inx
		cpx		#9
		bne		20$
27$:		lda		joy1			; joystick 1 bit 0 edge (up to down) = the right button = the override key
		eor		#0xff
		and		old_joy1
		and		#0x01
		beq		28$
		lda		vm_state+VAR_OVERRIDE_KEY_AT
		sta		input_key_pressed
28$:		lda		joy1
		sta		old_joy1
#ifdef INPUT_TEST
		lda		input_test_flags
		lsr		a
		bcc		31$
		lda		input_test_x
		sta		input_cursor_x
		lda		input_test_x+1
		sta		input_cursor_x+1
		lda		input_test_y
		sta		input_cursor_y
31$:
#endif
		rts

;;; add16 (private): new_x (X = 0) or new_y (X = 2) += A, a signed 8 bit value.  In: A, X.  Out: -.  Clobbers: A, Y.
add16:		tay
		clc
		adc		new_x,x
		sta		new_x,x
		tya
		bmi		1$
		lda		new_x+1,x
		adc		#0
		sta		new_x+1,x
		rts
1$:		lda		new_x+1,x
		adc		#0xff
		sta		new_x+1,x
		rts

;;; clamp (private): new_x to 0-319, new_y to 0-199 (input.c:84).  Clobbers: A.
clamp:		lda		new_x+1
		bmi		1$
		cmp		#2
		bcs		2$
		cmp		#1
		bne		3$
		lda		new_x
		cmp		#0x40
		bcc		3$
2$:		lda		#0x3f			; 319
		sta		new_x
		lda		#1
		sta		new_x+1
		bra		3$
1$:		lda		#0
		sta		new_x
		sta		new_x+1
3$:		lda		new_y+1
		bmi		4$
		bne		5$
		lda		new_y
		cmp		#200
		bcc		6$
5$:		lda		#199
		sta		new_y
		rts
4$:		lda		#0
		sta		new_y
6$:		rts

;;; mouse_delta (private): check_mouse_movement and apply_acceleration (input.c:154, 171) of one axis.
;;; In: A = pot, X = axis (0 x, 1 y).  Out: A = signed movement, Z = none (old_pot is kept then).  Clobbers: A, X, Y.
mouse_delta:	sta		mouse_pot
		sec
		sbc		old_pot,x
		and		#0x7f
		cmp		#64
		bcs		1$
		lsr		a			; 0-31
		bra		2$
1$:		ora		#0xc1			; sign bits in, the noise bit out
		cmp		#0xff
		beq		3$
		inc		a
		asr		a
2$:		cmp		#0
		beq		3$
		pha
		lda		mouse_pot
		sta		old_pot,x
		jsr		input_event
		pla
		tay				; apply_acceleration: |v| > 8 times 4, |v| > 3 times 2
		bpl		4$
		neg		a
4$:		cmp		#9
		bcs		5$
		cmp		#4
		bcs		6$
		tya
		rts
5$:		tya
		asl		a
		asl		a
		rts
6$:		tya
		asl		a
		rts
3$:		lda		#0
		rts

;;; input_event (private): the first call stirs `random_state` with the raster line and the frame counter
;;; (test builds without stirring: RANDOM_FIXED).  Keeps X, Y.
input_event:
#ifndef RANDOM_FIXED
		lda		seed_mixed
		bne		1$
		inc		seed_mixed
		lda		random_state
		eor		VIC_RASTER
		sta		random_state
		lda		random_state+1
		eor		raster_irq_counter
		sta		random_state+1
		ora		random_state		; the state must not be 0
		bne		1$
		inc		random_state
1$:
#endif
		rts

;;; cursor_flags (private): A = ui_state, with the test flag bit 4 (cursor on) in test builds.
cursor_flags:	lda		ui_state
#ifdef INPUT_TEST
		ora		input_test_flags
#endif
		rts

;;; void gfx_update_cursor(uint8_t snail_override);   (gfx.c:1654) Sprite 0 at the cursor, off without
;;; UI_FLAGS_ENABLE_CURSOR and before the first picture; the cross's colour goes on every 8 frames as in gfx.c, but fades grey and white (cursor_color).
;;; Both sprites are placed every frame; the enable register chooses: the snail (sprite 1) when script_watchdog has reached
;;; WATCHDOG_TIMEOUT (the argument is not read: irq.s counts the watchdog, a read from the disk sets it), else the cross.  Cycles: about 46 more than the cross alone.  Uses: A, X.
		.public		gfx_update_cursor
gfx_update_cursor:
		jsr		cursor_flags
		and		#UI_FLAGS_ENABLE_CURSOR
		beq		3$
		lda		display_picture_shown	; black until the first picture: the engine starts with the cursor on
		bne		1$
3$:		sta		VIC_SPRITE_ENABLE
		rts
1$:		lda		input_cursor_x
		clc
		adc		#SPRITE_X_OFFSET
		sta		VIC_SPRITE_X
		lda		input_cursor_x+1
		adc		#0
		sta		VIC_SPRITE_X_MSB
		lda		input_cursor_y
		clc
		adc		#SPRITE_Y_OFFSET
		sta		VIC_SPRITE_Y
		lda		input_cursor_x		; the snail: the same position, other hotspot; X MSB of sprite 1 is bit 1
		clc
		adc		#SNAIL_X_OFFSET
		sta		VIC_SNAIL_X
		lda		input_cursor_x+1
		adc		#0
		asl		a
		ora		VIC_SPRITE_X_MSB
		sta		VIC_SPRITE_X_MSB
		lda		input_cursor_y
		clc
		adc		#SNAIL_Y_OFFSET
		sta		VIC_SNAIL_Y
		lda		cursor_frames		; a new colour in one frame of 8
		inc		cursor_frames
		bit		#7
		bne		2$
		lsr		a
		lsr		a
		lsr		a
		and		#3
		tax
		lda		cursor_color,x
		sta		VIC_SPRITE_COLOR
2$:		lda		script_watchdog
		cmp		#WATCHDOG_TIMEOUT
		lda		#1			; the cross; the loads keep the carry
		bcc		4$
		lda		#2			; the snail
4$:		sta		VIC_SPRITE_ENABLE
		rts

		.section	cdata_input
bit_mask:	.byte		0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80
cursor_color:	.byte		12, 15, 1, 15		; grey, light grey, white, light grey of the ROM palette

;;; Key codes by key number (column * 8 + row), as input.c's handle_keyboard gives them: letters $61-$7a, F1 1, F3 2,
;;; F5 3, F7 4, F9 5, SHIFT F7 (F8) 8, HELP $1f, RETURN $0d, SPACE $20, < > $3c $3e (SHIFT , and .), $ff = the override
;;; key (RUN/STOP, ESC, SHIFT F3 = F4). F13 (debug) not ported.
key_code:
		.byte		0, 0x0d, 0, 4, 1, 2, 3, 0		; col 0: DEL RETURN CRSR-RIGHT F7 F1 F3 F5 CRSR-DOWN
		.byte		0, 0x77, 0x61, 0, 0x7a, 0x73, 0x65, 0	; col 1: 3 W A 4 Z S E LSHIFT
		.byte		0, 0x72, 0x64, 0, 0x63, 0x66, 0x74, 0x78 ; col 2: 5 R D 6 C F T X
		.byte		0, 0x79, 0x67, 0, 0x62, 0x68, 0x75, 0x76 ; col 3: 7 Y G 8 B H U V
		.byte		0, 0x69, 0x6a, 0, 0x6d, 0x6b, 0x6f, 0x6e ; col 4: 9 I J 0 M K O N
		.byte		0, 0x70, 0x6c, 0, 0, 0, 0, 0		; col 5: + P L - . : @ ,
		.byte		0, 0, 0, 0, 0, 0, 0, 0			; col 6: pound * ; HOME RSHIFT = ^ /
		.byte		0, 0, 0, 0, 0x20, 0, 0x71, KEY_OVERRIDE	; col 7: 1 <- CTRL 2 SPACE C= Q RUN/STOP
		.byte		0, 0, 0, 0x1f, 5, 0, 0, KEY_OVERRIDE	; col 8: NO-SCROLL TAB ALT HELP F9 F11 F13 ESC
key_code_shifted:
		.byte		0, 0x0d, 0, 8, 0, KEY_OVERRIDE, 0, 0
		.byte		0, 0, 0, 0, 0, 0, 0, 0
		.byte		0, 0, 0, 0, 0, 0, 0, 0
		.byte		0, 0, 0, 0, 0, 0, 0, 0
		.byte		0, 0, 0, 0, 0, 0, 0, 0
		.byte		0, 0, 0, 0, 0x3e, 0, 0, 0x3c		; > (SHIFT .) < (SHIFT ,)
		.byte		0, 0, 0, 0, 0, 0, 0, 0
		.byte		0, 0, 0, 0, 0x20, 0, 0, KEY_OVERRIDE
		.byte		0, 0, 0, 0x1f, 0, 0, 0, KEY_OVERRIDE

;;; void input_init(void);   (input.c:48, code_init) The ports, the sprites (cross, snail and pointers into the VIC window), cursor 0, 0. After gfx_init (it clears the window), the bank loaded.  Uses: A, X, _Zp 0-1.
		.section	code_init
		.public		input_init
input_init:	lda		#0
		sta		input_cursor_x
		sta		input_cursor_x+1
		sta		input_cursor_y
		sta		input_key_pressed
		sta		input_button_pressed
		sta		input_button_clicked
		sta		seed_mixed
		sta		old_joy1
		sta		cursor_frames
		sta		old_pot
		sta		old_pot+1
		ldx		#3 * 9 - 1		; matrix_cur, matrix_prev, matrix_seen
1$:		sta		matrix_cur,x
		dex
		bpl		1$
#ifdef INPUT_TEST
		sta		input_test_flags
#endif
		lda		#0xff
		sta		CIA1_DDRA		; port A out: columns, joystick 2, the pots' port select
		lda		#0
		sta		CIA1_DDRB		; port B in: rows, joystick 1 (input.c sets $ff for the MEGA65)
		lda		#0x02
		sta		PORT_E_DDR		; column 8 out, row 8 in
		sta		PORT_E
		lda		#0x40
		sta		CIA1_PRA		; the 1351 in port 1
		lda		#0
		sta		VIC_SPRITE_ENABLE
		sta		VIC_SPRITE_PRIORITY	; sprites in front
		sta		VIC_SPRITE_MULTI
		sta		VIC_SPRITE_EXPAND_X
		sta		VIC_SPRITE_EXPAND_Y
		sta		VIC_SPRITE_X_MSB
		lda		#1			; the snail stays white, as on the C64
		sta		VIC_SNAIL_COLOR
		lda		#.byte0 sprite_job	; pointers and data to the window by DMA (through the dispatcher)
		sta		zp:_Zp
		lda		#.byte1 sprite_job
		sta		zp:_Zp+1
		jsr		dma_trigger
		lda		#.byte0 pointer_job
		sta		zp:_Zp
		lda		#.byte1 pointer_job
		sta		zp:_Zp+1
		jsr		dma_trigger
		lda		#1
		sta		input_ready
		rts

		.section	cdata_init
sprite_job:	.byte		0			; COPY sprite_image to window A at SPRITE_POINTER_AT (F018B list)
		.word		sprite_image_end - sprite_image
		.word		sprite_image
		.byte		0
		.word		SPRITE_POINTER_AT
		.byte		.byte2 win_a_dma
		.byte		0
		.word		0

pointer_job:	.byte		0			; COPY the 8 pointers to the matrix below the room
		.word		8
		.word		sprite_image
		.byte		0
		.word		SPRITE_POINTER_BOTTOM
		.byte		.byte2 win_a_dma
		.byte		0
		.word		0

sprite_image:	.byte		SPRITE_DATA_AT / 64, SPRITE_DATA_AT / 64 + 1, 0, 0, 0, 0, 0, 0	; the 8 sprite pointers ($30, $31), then sprites 0, 1
		.byte		0b00000001, 0b00000000, 0b00000000	; cursor_cross_init of gfx.c
		.byte		0b00000001, 0b00000000, 0b00000000
		.byte		0b00000101, 0b01000000, 0b00000000
		.byte		0b00000011, 0b10000000, 0b00000000
		.byte		0b00000001, 0b00000000, 0b00000000
		.byte		0b00100000, 0b00001000, 0b00000000
		.byte		0b00010000, 0b00010000, 0b00000000
		.byte		0b11111000, 0b00111110, 0b00000000
		.byte		0b00010000, 0b00010000, 0b00000000
		.byte		0b00100000, 0b00001000, 0b00000000
		.byte		0b00000001, 0b00000000, 0b00000000
		.byte		0b00000011, 0b10000000, 0b00000000
		.byte		0b00000101, 0b01000000, 0b00000000
		.byte		0b00000001, 0b00000000, 0b00000000
		.byte		0b00000001, 0b00000000, 0b00000000
		.byte		0, 0, 0, 0, 0, 0, 0, 0, 0, 0	; the pad to 64 bytes
		.byte		0, 0, 0, 0, 0, 0, 0, 0, 0
snail_image:	; the snail: c64_dos_snail_cursor of ScummVM (cursor.cpp), $0f = a set bit
		.byte		0b00000000, 0b00000000, 0b00000000
		.byte		0b00000000, 0b00000000, 0b00000000
		.byte		0b11001100, 0b00000000, 0b00000000
		.byte		0b10001000, 0b00000000, 0b00000000
		.byte		0b10001000, 0b00000000, 0b00000000
		.byte		0b01001000, 0b00000011, 0b11100000
		.byte		0b01101000, 0b00001111, 0b11111000
		.byte		0b00111000, 0b00011110, 0b00111100
		.byte		0b00111100, 0b00011101, 0b11011110
		.byte		0b00111110, 0b00111101, 0b11101111
		.byte		0b00000011, 0b01011110, 0b01101111
		.byte		0b00000011, 0b11010011, 0b11011111
		.byte		0b00000001, 0b11001000, 0b00111111
		.byte		0b00000001, 0b11101111, 0b11111110
		.byte		0b00000000, 0b11011111, 0b11111101
		.byte		0b00000000, 0b00111111, 0b11111011
		.byte		0b00000000, 0b00000000, 0b00000000
		.byte		0b00000000, 0b00000000, 0b00000000
		.byte		0b00000000, 0b00000000, 0b00000000
		.byte		0b00000000, 0b00000000, 0b00000000
		.byte		0b00000000, 0b00000000, 0b00000000
		.byte		0				; the pad to 64 bytes
sprite_image_end:
