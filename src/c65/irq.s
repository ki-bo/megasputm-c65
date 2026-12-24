;;; Interrupts of the C65: replaces irq.c, same names.
;;; Every handler saves A, X, Y, Z and B, sets B = 0, touches no `_Zp`, calls no C, and restores the MAP from the
;;; `map_regs` shadow before RTI. The routines it calls (`input_update`, `gfx_update_cursor` in the input bank;
;;; `c64_sound_update` in the sound bank) are asm of ours with the same rule: no `_Zp`, no C.
;;; Raster interrupts per frame: line 60 turns the planes on, line 188 the text rows below the room (registers
;;; and the next line only), line 252 (vblank) sets the top of the next frame, flips the planes if asked and does the
;;; frame work. One vector, a state machine.
;;; Catch-up: a handler held back by a DMA job or an IRQ-off section can start after the next state's line; the
;;; compare then never matches in this frame, the chain would slip a whole frame per state. So after
;;; arming, a handler that finds the armed line passed runs the next state at once: every state, the frame counter
;;; too, runs once a frame as long as no hold lasts a frame.
;;; Late-IRQ trap (IRQ_LATE_CHECK, development builds; `make c65 RELEASE=1` leaves it out): a handler that
;;; starts more than LATE_TOLERANCE lines after its armed line fills `irq_late`, turns the border red, says "error: late irq n" and
;;; spins.
;;; Work map: the strip decoders map the REC over $8000-$dfff with interrupts on (strip.s); block 6 then hides the I/O.
;;; A handler that finds block 6 in map_regs (bit 6 of its Z byte) maps the upper region out on entry (code, vector,
;;; zdata and stack stay visible: $0000-$7fff and $e000-$ffff are not in the work map) and maps it back on leaving.

		.rtmodel	cpu, "*"

		.extern		input_update, gfx_update_cursor, input_ready, c64_sound_update, sound_busy
		.extern		script_watchdog, ntsc
#ifdef IRQ_LATE_CHECK
		.extern		dma_trigger, _Zp
#endif
#if defined(IRQ_LATE_CHECK) || defined(PICTURE_CHECK)
		.extern		picture_open, picture_flip_waits
		.extern		error_stop, error_show, error_frame, ERROR_TEXT_LATE_IRQ, ERROR_TEXT_PICTURE
#endif
#ifdef PICTURE_CHECK
		.extern		picture_checks, picture_check_skipped
#endif
		.extern		palette_write, room_palette_changed
		.extern		dma_splits_on, display_flip_request, display_flip_hold, display_shown_buffer, display_picture_shown
		.extern		display_blank_request

WATCHDOG_TIMEOUT:	.equ	100			; vm.h
LINE_ON:		.equ	60			; BPM on, the first line of text row 1
LINE_OFF:		.equ	188			; BPM off, YSCROLL 5: the first line of the last room row (one line earlier cuts it)
VBLANK_LINE:		.equ	252			; YSCROLL 4, flip and frame work
SPLITS:			.equ	3			; the handlers (states) of a frame
PLANES_ON:		.equ	0x0f			; $d032: four bitplanes (display.s)
ROOM_COLOURS:		.equ	0x10			; $d03b: room colours, palette entries 16-31
LATE_TOLERANCE:		.equ	5			; lines a handler may start after its armed line (entry and catch-up)
TEXT_TOP:		.equ	0x2c			; $d018 (display.s): matrix $0800 (dialog), font $3000
TEXT_BOTTOM:		.equ	0xec			; $d018: matrix $3800 (the rows below the room), font $3000

		.section	zzpage,bss
		.extern		util_flags, map_regs	; util_flags bit 7 = UTIL_FLAGS_IS_IRQ (util.h)

		.section	zdata,bss
		.public		raster_irq_counter, jiffy_quarters
raster_irq_counter:	.space	1			; increased every frame by the raster interrupt
jiffy_quarters:		.space	1
last_raster_irq_counter: .space	1			; irq_wait_for_jiffy_timer's static
		.public		split_next_line, irq_state, irq_max_delay
split_next_line: .space	1			; the line the next raster interrupt is armed for (the dispatcher reads it)
irq_state:	.space		1			; 0 line 60, 1 line 188, 2 line 252
irq_max_delay:	.space		SPLITS			; most lines a handler started late, per state (measuring)
#ifdef IRQ_LATE_CHECK
		.public		vblank_max_lines
vblank_max_lines: .space	1			; most lines from line 252 to the end of its handler (120: line 60)
		.public		irq_late, irq_check_skip
irq_late:	.space		8			; the late-IRQ trap's record (irq_late_trap), byte 0 written last
		.public		object_keep0_last, object_keep0_count
object_keep0_last: .space	1			; gfx_obj.c record: the last object of the room whose image has a keep run in column 0 ...
object_keep0_count: .space	1			; ... and how many; $ff / 0 at a room start
irq_check_skip:	.space		1			; non-zero: no check (start-up, host stop: the host pokes 2); each line 252 handler decrements it
#endif
#if defined(IRQ_LATE_CHECK) || defined(PICTURE_CHECK)
		.public		picture_fault
picture_fault:	.space		1			; picture_stop: the number of the broken rule, 0 = none
#endif
catch_lo:	.space		2			; irq_catch_up: the line now, then the lines to the armed line

;;; void irq_setup_handlers(void);   (irq.c:33) Vectors in RAM ($01 = $35), raster interrupt at line 60 (the first
;;; split), the CIA interrupts off. Interrupts stay disabled (I set) until the VM starts. After gfx_init (display.s).
;;; Uses: A, X.
		.section	code_init
		.public		irq_setup_handlers
irq_setup_handlers:
		lda		#.byte0 irq_nmi_handler	; NMI vector
		sta		0xfffa
		lda		#.byte1 irq_nmi_handler
		sta		0xfffb
		lda		#.byte0 irq_main_handler	; IRQ vector
		sta		0xfffe
		lda		#.byte1 irq_main_handler
		sta		0xffff
		lda		#LINE_ON
		sta		0xd012			; raster line, bit 8 clear
		sta		split_next_line
		lda		#0
		sta		irq_state
#ifdef IRQ_LATE_CHECK
		sta		vblank_max_lines
#endif
		lda		#1
		sta		sound_busy		; no sound before c64_sound_init
		lda		#0
#if defined(IRQ_LATE_CHECK) || defined(PICTURE_CHECK)
		sta		picture_fault		; nothing clears the bss
		sta		picture_open
		sta		picture_flip_waits
#endif
#ifdef PICTURE_CHECK
		sta		picture_checks
		sta		picture_checks+1
		sta		picture_check_skipped
#endif
#ifdef IRQ_LATE_CHECK
		lda		#2
		sta		irq_check_skip		; no check before the first line 252 handler (interrupts start at any line)
		lda		#.byte0 irq_late_clear	; the record cleared by DMA: a CPU store would fire the host's watchpoint
		sta		zp:_Zp
		lda		#.byte1 irq_late_clear
		sta		zp:_Zp+1
		jsr		dma_trigger
		lda		#0
#endif
		ldx		#SPLITS-1
1$:		sta		irq_max_delay,x
		dex
		bpl		1$
		lda		0xd011
		and		#0x7f
		sta		0xd011
		lda		#0x01
		sta		0xd01a			; raster interrupt only
		lda		0xd019			; acknowledge what is pending
		sta		0xd019
		lda		#0x7f
		sta		0xdd0d			; CIA 2 interrupts off
		lda		0xdc0d			; reads acknowledge CIA 1 and 2
		lda		0xdd0d
		rts

#ifdef IRQ_LATE_CHECK
		.section	cdata_init
irq_late_clear:	.byte		3			; FILL 8 bytes of 0 at irq_late (F018B list)
		.word		8, 0
		.byte		0
		.word		irq_late
		.byte		0, 0
		.word		0
#endif

		.section	code_main

;;; uint8_t irq_wait_for_jiffy_timer(void);   (irq.c:67) Waits for the next frame count; returns the jiffies passed
;;; since the last call (A).  Uses: A, X.
		.public		irq_wait_for_jiffy_timer
irq_wait_for_jiffy_timer:
1$:		lda		raster_irq_counter
		cmp		last_raster_irq_counter
		beq		1$			; no new frame
		tax					; the counter as seen
		sec
		sbc		last_raster_irq_counter	; elapsed
		stx		last_raster_irq_counter
		rts

;;; void irq_wait_vsync(void);   (irq.c:82) Waits for the next frame.  Uses: A.
		.public		irq_wait_vsync
irq_wait_vsync:
		lda		raster_irq_counter
1$:		cmp		raster_irq_counter
		beq		1$
		rts

;;; void irq_main_handler(void);   (irq.c:103) The raster interrupt: the display splits and, every frame at
;;; line 252, the frame counter, jiffies, script watchdog, cursor, sound. Stays in code_main: always visible.
;;; Entry: save, the I/O mapped in under the work map, acknowledge, note how many lines late (irq_max_delay), jump by state. A split handler writes registers,
;;; arms the next line and leaves: the MAP is not touched there.
;;; Cycles: entry 62 + split 12..26 + catch-up 45 + exit 24, the registers written by cycle 92, + about 5 each on entry
;;; and exit for the work map test (+ about 15 each under the work map); vblank: see the units behind the hooks.
		.public		irq_main_handler
irq_main_handler:
		pha
		phx
		phy
		phz
		tba					; B saved, then B = 0: base page operands below are page 0
		pha
		lda		#0
		tab
		bbr6		zp:map_regs+3,1$	; block 6 mapped (the work map): out with the upper region, I/O back
		lda		zp:map_regs
		ldx		zp:map_regs+1
		ldy		#0
		ldz		#0
		map
		eom
1$:		lda		0xd019
		and		#0x01
		lbeq		irq_leave		; not a raster interrupt: ignore (the MAP is untouched)
		lda		#0x01
		sta		0xd019			; acknowledge
irq_dispatch:	ldx		irq_state
		lda		0xd012			; lines late: the line now - the armed line
		sec
		sbc		split_next_line
		cmp		irq_max_delay,x
		bcc		1$
		sta		irq_max_delay,x
1$:
#ifdef IRQ_LATE_CHECK
		cmp		#LATE_TOLERANCE+1	; A = lines late (armed lines are below 256: a later line wraps to a larger value)
		lbcs		irq_late_trap
#endif
irq_go:		txa
		asl		a
		tax
		jmp		(split_table,x)

		.section	data_main
split_table:	.word		split_on, split_off, split_vblank
gap_in:		.byte		120, 128, 64		; lines from the state before to each state's line (252-60, 60-188, 188-252)

		.section	code_main
;;; Line 60: BPM on, taken at the end of line 67, the last of the dialog. Armed next: 188.
split_on:	lda		#0x50			; FAST, BPM on
		sta		0xd031
		lda		#LINE_OFF
		ldx		#1
		bra		arm

;;; Line 188: BPM off (taken at the end of line 195, the last of the room), YSCROLL 5: line 196 is the last pixel line of
;;; the blank matrix row 18, black, and the text rows start at 197. $d018 acts at once, the planes do not use it.
;;; Armed next: 252.
split_off:	lda		#0x40			; FAST, BPM off
		sta		0xd031
		lda		#0x1d
		sta		0xd011
		lda		#TEXT_BOTTOM
		sta		0xd018
		lda		#VBLANK_LINE
		ldx		#2
arm:		sta		0xd012			; the next split line (bit 8 stays clear)
		sta		split_next_line
		stx		irq_state
		; falls through

;;; irq_catch_up: the armed line passed (the lines to it, 0-311, more than from the state before to it): acknowledge
;;; (a write of the current line sets the flag too) and run the armed state now. Else leave.
irq_catch_up:
1$:		lda		0xd011			; the line now, bit 8 first: read until it holds
		and		#0x80
		sta		catch_lo+1
		ldy		0xd012
		lda		0xd011
		and		#0x80
		cmp		catch_lo+1
		bne		1$
		asl		a			; bit 8 to 0/1
		rol		a
		sta		catch_lo+1
		sty		catch_lo
		sec					; lines to go = armed - now (+ 312 if negative)
		lda		split_next_line
		sbc		catch_lo
		sta		catch_lo
		lda		#0
		sbc		catch_lo+1
		bpl		2$
		tax
		clc
		lda		catch_lo
		adc		#.byte0 312
		sta		catch_lo
		txa
		adc		#.byte1 312
2$:		bne		3$			; 256 or more: passed (no gap is that long)
		ldx		irq_state
		lda		gap_in,x
		cmp		catch_lo
		bcs		irq_leave		; within the gap from the state before: ahead or now (the flag is set)
3$:		lda		#0x01
		sta		0xd019			; a flag set by the write is stale
		lbra		irq_dispatch
irq_leave:	bbr6		zp:map_regs+3,1$	; the work map: back to it
		lda		zp:map_regs
		ldx		zp:map_regs+1
		ldy		zp:map_regs+2
		ldz		map_regs+3
		map
		eom
1$:		pla
		tab					; B back
		plz
		ply
		plx
		pla
		rti

;;; Line 252 (vblank): blank the room (gfx2_fade_out, display.s) or flip the planes if asked, then the frame work, then
;;; the room colours that go with the flip (palette.s). The next line (60) is armed first: a long frame hook makes the
;;; split late, not lost.
split_vblank:
#ifdef IRQ_LATE_CHECK
		lda		irq_check_skip		; the frame after a stop or start-up: the host pokes 2, this frame's line 252
		beq		9$			; handler counts it down (a late 252 handler runs line 60 at once, still unchecked)
		dec		irq_check_skip
9$:
#endif
		lda		#0x1c			; YSCROLL 4: the next frame's rows start at line 52
		sta		0xd011
		lda		#TEXT_TOP		; the dialog's matrix
		sta		0xd018
		lda		#LINE_ON
		sta		0xd012
		sta		split_next_line
		lda		#0
		sta		irq_state
		lda		display_blank_request
		beq		11$
		lda		#0			; no plane, no complement: every pixel has the index 0, black
		sta		0xd032
		sta		0xd03b
		sta		display_blank_request
11$:		lda		display_flip_hold	; the picture's frame of the cycle has not come yet (display_start_cycle)
		beq		12$
		dec		display_flip_hold
		bne		2$
12$:		lda		display_flip_request	; show the other plane set
		beq		2$
		lda		display_shown_buffer
		eor		#1
		sta		display_shown_buffer
		tax
		lda		plane_regs_01,x
		sta		0xd033
		sta		0xd034
		lda		plane_regs_23,x
		sta		0xd035
		sta		0xd036
		lda		#PLANES_ON		; the end of a blank
		sta		0xd032
		lda		#ROOM_COLOURS
		sta		0xd03b
		sta		display_picture_shown	; not 0: the mouse cursor may show
		lda		#0
		sta		display_flip_request
		asl		room_palette_changed	; 1 to 2: the room colours of this picture, written below
2$:		smb7		zp:dma_splits_on	; code_main is here: the dispatcher cuts jobs from now on
		smb7		zp:util_flags		; UTIL_FLAGS_IS_IRQ
		inc		raster_irq_counter
		lda		jiffy_quarters
		cmp		#0xf0
		bcs		3$			; saturated
		lda		#5			; PAL: 5 quarters per frame
		ldx		ntsc
		beq		4$
		lda		#4			; NTSC
4$:		clc
		adc		jiffy_quarters
		sta		jiffy_quarters
3$:		lda		script_watchdog
		cmp		#WATCHDOG_TIMEOUT
		bcs		5$
		inc		script_watchdog
5$:		lda		input_ready		; the input bank is there once input_init ran
		beq		6$
		lda		#0xe2			; MAP: input bank (chip $10200) in the code window
		ldx		#0x20
		ldy		#0
		ldz		#0
		map
		eom
		jsr		input_update
		jsr		gfx_update_cursor
6$:		jsr		c64_sound_update	; maps the sound bank and its data
		rmb7		zp:util_flags
		lda		zp:map_regs		; MAP back from the shadow, the upper region out under the work map (the
		ldx		zp:map_regs+1		; catch-up reads the VIC; irq_leave maps it back)
		ldy		zp:map_regs+2
		ldz		map_regs+3
		bbr6		zp:map_regs+3,8$
		ldy		#0
		ldz		#0
8$:		map
		eom
		lda		room_palette_changed
		cmp		#2
		bne		10$
		jsr		palette_write		; in the blanking, behind the frame work
10$:
#ifdef IRQ_LATE_CHECK
		jsr		vblank_measure
#endif
		lbra		irq_catch_up		; line 60 passed in a late frame work: run it now

#ifdef IRQ_LATE_CHECK
;;; A handler started more than LATE_TOLERANCE lines late. A = lines late, X = state. No trap while irq_check_skip is
;;; set (the host poked it before a stop's resume). Record irq_late: +1 armed line, +2 line seen (low 8 bits), +3 lines
;;; late, +4 P, +5 PCL, +6 PCH of the interrupted code (the stack under the 5 bytes this handler pushed), +7 SP, +0
;;; handler state + 1, the last store (the host's watchpoint). Then the text (error_screen.s), and the CPU spins with I set.
irq_late_trap:	ldy		irq_check_skip
		lbne		irq_go
		sta		irq_late+3
		txa
		tay
		iny					; Y = state + 1
		lda		split_next_line
		sta		irq_late+1
		clc
		adc		irq_late+3
		sta		irq_late+2
		tsx
		stx		irq_late+7
		lda		0x0106,x		; P (E = 1: 5 pushes of the handler on top of P, PCL, PCH)
		sta		irq_late+4
		lda		0x0107,x
		sta		irq_late+5
		lda		0x0108,x
		sta		irq_late+6
		lda		#2
		sta		0xd020
		sty		irq_late
		sei
		tya
		ldx		#ERROR_TEXT_LATE_IRQ	; "error: late irq", the state + 1 (error_screen.s)
		jsr		error_show
		.public		irq_late_spin
irq_late_spin:	jsr		error_frame
		bra		irq_late_spin
;;; Host only (a test that goes on after a trap jumps here from the watchpoint's stop, before the text ends a suspended
;;; job; Y = state + 1): clears the record and the border and goes on with the handler.
		.public		irq_late_resume
irq_late_resume: ldx		irq_late+7
		txs
		dey
		tya
		tax
		lda		#0
		sta		irq_late
		sta		0xd020
		lbra		irq_go
#endif

#if defined(IRQ_LATE_CHECK) || defined(PICTURE_CHECK)
;;; void picture_stop(uint8_t rule);   (gfx_c65.h) A rule of the drawing is broken: its
;;; number (A) to picture_fault, red border and text, I set, as the late-IRQ trap. In the runtime: every bank calls it.
		.section	code
		.public		picture_stop
picture_stop:	sei
		sta		picture_fault
		ldx		#ERROR_TEXT_PICTURE
		jmp		error_stop		; "error: picture", the number (error_screen.s)
#endif

#ifdef IRQ_LATE_CHECK
;;; The most lines from line 252 to the end of the frame work (line 60, the next split, is 120).
		.section	code
vblank_measure:	ldx		0xd011			; the line now, bit 8 first: read until it holds
		lda		0xd012
		cpx		0xd011
		bne		vblank_measure
		cpx		#0x80
		bcs		1$
		cmp		#VBLANK_LINE
		bcs		2$			; 252-255
		adc		#312 - 256		; 0-251, C = 0: as if the count went on behind 311
1$:		clc
		adc		#256 - VBLANK_LINE
		bra		3$
2$:		sbc		#VBLANK_LINE		; C = 1
3$:		cmp		vblank_max_lines
		bcc		4$
		sta		vblank_max_lines
4$:		rts
#endif

		.section	data_main
;;; $d033-$d036 of the plane set shown: even planes bank A, odd bank B, 8 KB slots of the VIC window (display.s)
plane_regs_01:	.byte		0x04, 0x08		; planes 0 and 1: slot $4000 (buffer 0), $8000 (buffer 1)
plane_regs_23:	.byte		0x06, 0x0a		; planes 2 and 3: slot $6000, $a000

;;; void irq_nmi_handler(void);   (irq.c:191)
		.public		irq_nmi_handler
irq_nmi_handler:
		rti
