;;; F011 layer of the C65: replaces the MEGA65 sector access below diskio.c. A physical sector
;;; (512 bytes) is read into `fdc_buffer` (chip $10000, memory map file) by the CPU: it takes each byte from DATA while
;;; the sector comes in (EQ poll, 20 FAST cycles between a DATA read and the next EQ poll), no DMA drain, no F011
;;; interrupt, no DOS. A write goes the other way. diskio.c reads the buffer through `fdc_data` (the MEGA65's FDC.data) and `fdc_take`.
;;; The buffer is reached through the data window ($8000-$9fff) of the MAP, which is shown over it only while a routine
;;; here runs (map_regs shadow written first, restored on exit).
;;;
;;; A sector is given as cylinder * 256 + side * 10 + sector - 1. TRACK = cylinder, SECTOR 1-10, SIDE,
;;; CONTROL bit 3 = 1 - side. STEP 47 (3 ms), settle 24 ms after a seek, spin-up 500 ms if the motor was off (it runs
;;; while the caller works and the head steps: only the rest is waited for, in front of the first sector), 4 tries
;;; (RNF, CRC, LOST, short read: CLB `$01`, repeat; the head goes to track 0 and back in front of the third one). Every
;;; wait ends: BUSY that stays is a status too (wait_not_busy). Everything here is in the diskio bank (code window).
;;;
;;; Status of a sector, A: 0 good, else of the last try: RNF $10, CRC $08, LOST $04, write protected $02 as
;;; the F011's STAT A, no disk in the drive $20, BUSY that does not end $40, a short read $80.
;;; Test builds (INPUT_TEST) can make tries fail: f011_test_*.
;;;
;;; Two drives: f011_motor_on takes the number (0, 1) of the one that all calls after it mean. Each has its motor, spin-up and
;;; head position. The F011 protects CONTROL while the drive select changes: absent drive 2 is selected in between (set_control).

		.rtmodel	cpu, "*"

		.extern		map_regs, _Zp, raster_irq_counter

		.section	fdc_buffer			; the sector buffer block: its chip address is the map offset below
FDC_CONTROL:	.equ		0xd080
FDC_COMMAND:	.equ		0xd081
FDC_STATA:	.equ		0xd082
FDC_STATB:	.equ		0xd083
FDC_TRACK:	.equ		0xd084
FDC_SECTOR:	.equ		0xd085
FDC_SIDE:	.equ		0xd086
FDC_DATA:	.equ		0xd087
FDC_STEP:	.equ		0xd089
VIC_RASTER:	.equ		0xd012

STEP_TIME:	.equ		47			; 3 ms per step (64 us per count)
SETTLE_LINES:	.equ		375			; head settle after a seek: 24 ms, raster lines of 64 us
SPINUP_LINES:	.equ		7800			; motor spin-up when the motor was off: 500 ms
FRAME_LINES:	.equ		312			; raster lines of a PAL frame
TRIES:		.equ		4
BUSY_LIMIT:	.equ		6			; * 256 * 256 polls, about 4 s: a search ends by itself after 1.2 s; 1 without a
							; disk in drive 1
NO_DISK:	.equ		0x20
TIMEOUT:	.equ		0x40
SHORT_READ:	.equ		0x80
WINDOW:		.equ		0x8000			; the data window of the MAP: shows the sector buffer
FDC_BUFFER:	.equ		.sectionStart fdc_buffer
WINDOW_OFFSET:	.equ		FDC_BUFFER - WINDOW	; MAP offset that shows the buffer at the window
		.section	zzpage,bss
		.public		fdc_ptr
fdc_ptr:	.space		2			; read position in the window: WINDOW + byte of the sector
saved_y:	.space		1			; the data half of the MAP shadow while the buffer is shown
saved_z:	.space		1

		.section	zdata,bss
cylinder:	.space		1
side:		.space		1
sector:		.space		1			; 1-10
drive:		.space		1			; 0, 1: the drive in use
		.public		f011_drive_1
f011_drive_1:	.space		1			; 1: there is a drive 1 (f011_find_drive_1)
current_cylinder: .space	2			; of each drive: where the head is, $ff: nobody knows
motor_is_on:	.space		2			; of each drive
control_current: .space		1
tries:		.space		1
moved:		.space		1			; a seek stepped: the head settles first
delay:		.space		2
spinup_pending:	.space		2			; of each drive: 1: the motor was just switched on, no sector read since
spinup_frame:	.space		2			; the frame of that

		.section	data_diskio
busy_polls:	.byte		0, 0, 0			; polls of the F011 since busy_start
timed_out:	.byte		0			; TIMEOUT: BUSY did not end; nothing waits any more in this sector
last_error:	.byte		0
#ifdef INPUT_TEST
		.public		f011_test_skip, f011_test_fail, f011_test_status, f011_test_busy, f011_test_kind
f011_test_skip:	.byte		0			; so many good tries first
f011_test_fail:	.byte		0			; then so many fail
f011_test_status: .byte		0			; with this status
f011_test_kind:	.byte		0			; of 0 reads, 1 writes
f011_test_busy:	.byte		0			; $80: BUSY seems to stay set
#endif

		.section	code_diskio

;;; map_in (private): the data window shows the sector buffer. In: -. Out: shadow Y, Z saved. Clobbers: A, X, Y, Z.
map_in:		lda		zp:map_regs+2		; the data half of the shadow, kept for map_out
		sta		zp:saved_y
		lda		zp:map_regs+3
		sta		zp:saved_z
		lda		#.byte1 WINDOW_OFFSET	; offset bits 15-8
		sta		zp:map_regs+2
		lda		#.byte2 WINDOW_OFFSET	; offset bits 19-16
		ora		#0x30			; blocks 4 and 5 mapped
		sta		zp:map_regs+3
		bra		apply_map

;;; map_out (private): the data window as before map_in.  Clobbers: A, X, Y, Z.
map_out:	lda		zp:saved_y
		sta		zp:map_regs+2
		lda		zp:saved_z
		sta		zp:map_regs+3
apply_map:	lda		zp:map_regs
		ldx		zp:map_regs+1
		ldy		zp:map_regs+2
		ldz		map_regs+3
		map
		eom
		rts

;;; void fdc_set_block(uint8_t odd);   the read position to the start of block 0 (A = 0) or 1 (A = 1) of the sector
;;; in the buffer: the MEGA65's CLR_BUFFER_PTRS with SWAP.  Uses: A.
		.public		fdc_set_block
fdc_set_block:	and		#1
		clc
		adc		#.byte1 WINDOW
		sta		zp:fdc_ptr+1
		lda		#.byte0 WINDOW
		sta		zp:fdc_ptr
		rts

;;; uint8_t fdc_data(void);   the next byte of the buffer (the MEGA65's FDC.data).  Uses: A, X, Y, Z.
;;; Cycles: about 110.
		.public		fdc_data
fdc_data:	jsr		map_in
		ldz		#0
		lda		(zp:fdc_ptr),z
		pha
		inw		zp:fdc_ptr
		jsr		map_out
		pla
		rts

;;; uint16_t fdc_take(uint8_t count);   A = count (1-255) bytes at the read position are the caller's: the position moves
;;; behind them. Returns the buffer offset of the first one in _Zp[0-1]: its chip address is `fdc_buffer` + offset.
;;; Uses: A, _Zp 0-1.
		.public		fdc_take
fdc_take:	tax
		lda		zp:fdc_ptr		; the offset to return
		sta		zp:_Zp
		lda		zp:fdc_ptr+1
		sec
		sbc		#.byte1 WINDOW
		sta		zp:_Zp+1
		txa
		clc
		adc		zp:fdc_ptr
		sta		zp:fdc_ptr
		bcc		1$
		inc		zp:fdc_ptr+1
1$:		rts

;;; uint16_t fdc_sector_sum(void);   the 16 bit sum of the 512 bytes in the buffer in _Zp[0-1] (make_disks.py
;;; side_checksums).  Uses: A, X, Y, Z, _Zp 0-1.  Cycles: about 13 per byte.
		.public		fdc_sector_sum
fdc_sector_sum:	jsr		map_in
		lda		#0
		tax					; X = high byte
		tay
		clc
1$:		adc		WINDOW,y
		bcc		2$
		inx
		clc
2$:		iny
		bne		1$
3$:		adc		WINDOW+0x100,y
		bcc		4$
		inx
		clc
4$:		iny
		bne		3$
		sta		zp:_Zp
		stx		zp:_Zp+1
		jmp		map_out

;;; void f011_motor_on(uint8_t drive);   A = drive (0, 1): it is the one in use, motor on, side 0. If the motor was off, the next
;;; f011_start_sector waits for what is left of the spin-up then. The other drive stays as it is.  Uses: A, X.
		.public		f011_motor_on
f011_motor_on:	tax
		stx		drive
		jsr		clear_timeout
		lda		#STEP_TIME
		sta		FDC_STEP
		lda		motor_is_on,x
		bne		1$
		inc		motor_is_on,x
		lda		FDC_CONTROL		; at the start the ROM's motor may still run
		and		#0x27
		eor		#0x20
		eor		drive
		beq		1$
		lda		raster_irq_counter	; a motor that was off needs its time to reach speed (seek_to)
		sta		spinup_frame,x
		lda		#1
		sta		spinup_pending,x
1$:		txa
		ora		#0x28			; motor on, side 0
		jsr		set_control
		jmp		clear_buffer_pointer

;;; void f011_motor_off(void);   motor and LED of both drives off; f011_motor_on comes next.  Uses: A.
		.public		f011_motor_off
f011_motor_off:	jsr		clear_timeout
		lda		motor_is_on+1
		beq		1$
		lda		#0x01
		jsr		set_control
1$:		lda		#0
		sta		motor_is_on
		sta		motor_is_on+1
		; falls through

;;; set_control (private): A to CONTROL, by way of absent drive 2 if it selects the other drive.  Keeps X, Y.
set_control:	cmp		control_current
		beq		2$
		pha
		eor		control_current
		and		#0x07
		beq		1$
		lda		#0x02
		sta		FDC_CONTROL
		jsr		wait_not_busy
1$:		pla
		sta		control_current
		sta		FDC_CONTROL
		jsr		wait_not_busy
2$:		rts

;;; void f011_home(void);   the head of each drive goes to cylinder 0 before its next sector.  Uses: A.
		.public		f011_home
f011_home:	lda		#0xff
		sta		current_cylinder
		sta		current_cylinder+1
		rts

;;; home_head (private): head to cylinder 0 (step out until TK0, at most 90 steps).  In: X = drive.  Clobbers: A, Y.
home_head:	inc		moved
		ldy		#90
1$:		lda		FDC_STATA
		lsr		a			; TK0
		bcs		2$
		lda		#0x10			; step out
		sta		FDC_COMMAND
		jsr		wait_not_busy
		dey
		bne		1$
2$:		lda		#0
		sta		current_cylinder,x
		rts

;;; void f011_find_drive_1(void);   sets f011_drive_1, once at the start; drive 0 is in use before and after it. An absent drive 1
;;; shows TK0 always, so TK0 has to fall when the head steps in. No sector is read: the search of an empty drive never
;;; ends.  Uses: A, X, Y.  Cycles: 10 ms (3 steps).
		.section	code_init
		.public		f011_find_drive_1
f011_find_drive_1:
		lda		#1
		jsr		f011_motor_on
		ldy		#3
1$:		lda		#0x18			; step in
		sta		FDC_COMMAND
		jsr		wait_not_busy
		dey
		bne		1$
		lda		FDC_STATA
		and		#0x01			; TK0
		eor		#0x01
		sta		f011_drive_1
		lda		#0x01			; its motor off until it is needed
		jsr		set_control
		lda		#0
		sta		motor_is_on+1
		jmp		f011_motor_on		; drive 0 again
		.section	code_diskio

;;; void f011_start_sector(uint16_t location);   location = cylinder * 256 + side * 10 + sector - 1 in _Zp[0-1]. Seeks
;;; and starts the read of the sector into the F011's own 512 byte buffer; f011_finish_sector takes it from there. Up
;;; to a sector's time (16 ms) may pass in between: the caller copies the sector before it out of the sector buffer
;;; then, so that this command is not late for a sector that follows at once. Motor on (f011_motor_on).
;;; Uses: A, X, Y.
		.public		f011_start_sector
f011_start_sector:
		jsr		take_location
start_read:	jsr		place_head
		lda		#0x40			; RDS, buffered
		sta		FDC_COMMAND
		rts

;;; take_location (private): the sector of a read or write from _Zp[0-1], and its tries.  Clobbers: A, X.
take_location:	jsr		clear_timeout
		lda		zp:_Zp+1
		sta		cylinder
		lda		zp:_Zp
		ldx		#0
		cmp		#10
		bcc		1$
		sbc		#10
		inx
1$:		stx		side
		inc		a
		sta		sector
		lda		#TRIES
		sta		tries
		rts

;;; place_head (private): the head on the track and side of the sector, the registers of the search.  Clobbers: A, X, Y.
place_head:	jsr		seek_to
		ldx		side
		lda		control_table,x
		ora		drive
		jsr		set_control
		lda		cylinder
		sta		FDC_TRACK
		lda		sector
		sta		FDC_SECTOR
		lda		side
		sta		FDC_SIDE
		rts

;;; uint8_t f011_read_sector(uint16_t location);   f011_start_sector and f011_finish_sector.
		.public		f011_read_sector
f011_read_sector:
		jsr		f011_start_sector
		; falls through

;;; uint8_t f011_finish_sector(void);   the 512 bytes of the started sector land in the sector buffer; the read
;;; position is not changed (fdc_set_block). Returns 0 (A) or the status of the last try (RNF $10, CRC $08, LOST $04,
;;; short read $80).
;;; Uses: A, X, Y, Z.  Cycles per byte taken: 30; per idle poll: about 45.
		.public		f011_finish_sector
f011_finish_sector:
		jsr		busy_start
		jsr		map_in
		ldx		#0			; byte of the half
		ldy		#2			; halves to do
poll:		lda		FDC_STATA
		and		#0x20			; EQ: nothing to take
		beq		take
		jsr		still_busy
		bmi		poll			; busy: wait
		lda		FDC_STATA		; not busy: the last byte may have come after the EQ poll above, look again
		and		#0x20
		beq		take
		bra		ended			; not busy and empty before 512 bytes
take:		lda		FDC_DATA		; the byte as it lies on the disk
		cpy		#2
		bne		high_half
		sta		WINDOW,x
		bra		stored
high_half:	sta		WINDOW+0x100,x
stored:		inx
		bne		pad
		dey
		beq		full
pad:		nop				; the pointer moves up to 4.75 us after the read
		nop
		nop
		nop
		nop
		bra		poll
full:		jsr		wait_not_busy
ended:		lda		FDC_STATA
		and		#0x1c			; RNF, CRC, LOST
		ora		timed_out
		bne		err
		tya
		beq		ok
		lda		#SHORT_READ		; without an error flag
err:		pha
		jsr		map_out
		pla
		bra		tried
ok:		jsr		map_out
		lda		#0
tried:
#ifdef INPUT_TEST
		ldx		#0
		jsr		test_status
#endif
		cmp		#0
		beq		2$
		jsr		next_try
		bcs		2$			; given up
		jsr		start_read
		lbra		f011_finish_sector
2$:		rts

;;; next_try (private): behind a failed try with the status A. C = 0: there is another one, the head is as it has to be;
;;; C = 1: no more, A = the status.  Clobbers: A, X.
next_try:	sta		last_error
		jsr		clear_buffer_pointer
		lda		FDC_STATB		; disk in the drive?
		and		#0x08
		beq		1$
		lda		last_error		; an F011 that hangs is not asked again
		and		#TIMEOUT
		bne		2$
		dec		tries
		beq		2$
		lda		tries
		cmp		#TRIES - 2
		bne		3$
		jsr		f011_home		; the head may be on another track than we think
3$:		clc
		rts
1$:		lda		#NO_DISK
		sta		last_error
2$:		lda		last_error
		sec
		rts

#ifdef INPUT_TEST
;;; test_status (private): the status A of a try, or the one the test wants. X: 0 a read, 1 a write.  Clobbers: A.
test_status:	pha
		lda		f011_test_fail
		beq		1$
		cpx		f011_test_kind
		bne		1$
		lda		f011_test_skip
		bne		2$
		dec		f011_test_fail
		pla
		lda		f011_test_status
		rts
2$:		dec		f011_test_skip
1$:		pla
		rts
#endif

;;; uint8_t f011_write_sector(uint16_t location);   the 512 bytes of the sector buffer go to the disk; location as
;;; f011_start_sector. The F011's buffer is filled first, so interrupts may come at any time. Returns 0 (A) or the status
;;; of the last try (RNF $10, CRC $08, LOST $04, write protected $02). What was written is not read back.
;;; Uses: A, X, Y, Z.  Cycles per byte: 20.
		.public		f011_write_sector
f011_write_sector:
		jsr		take_location
write_try:	jsr		place_head
		lda		#0x01			; both buffer pointers to 0,
		sta		FDC_COMMAND
		jsr		wait_not_busy
		lda		#0x00			; and free again: they stay at 0 as long as bit 0 is set
		sta		FDC_COMMAND
		jsr		wait_not_busy
		jsr		map_in
		ldx		#0
1$:		lda		WINDOW,x
		jsr		put_byte
		bne		1$
2$:		lda		WINDOW+0x100,x
		jsr		put_byte
		bne		2$
		jsr		map_out
#ifdef INPUT_TEST
		lda		#0			; a try that the test lets fail does not write
		ldx		#1
		jsr		test_status
		cmp		#0
		bne		write_tried
#endif
		lda		#0x80			; WTS, buffered, without precompensation as the ROM's DOS
		sta		FDC_COMMAND
		jsr		wait_not_busy
		lda		FDC_STATA
		and		#0x1e			; RNF, CRC, LOST, write protected
		ora		timed_out
write_tried:	cmp		#0
		beq		3$
		jsr		next_try
		bcc		write_try
		rts
3$:		jsr		clear_buffer_pointer	; DRQ, which the last byte left set
		lda		#0
		rts

;;; put_byte (private): A into the F011's buffer, X on; Z flag set behind byte 255. 15 cycles between two writes are
;;; needed, call and return give 20.
put_byte:	sta		FDC_DATA
		inx
		rts

control_table:	.byte		0x28, 0x20		; CONTROL: motor; bit 3 set = side 0

;;; wait_not_busy (private): until the F011 is not busy, or for BUSY_LIMIT: then the command is cancelled and timed_out
;;; set.  Keeps A, X, Y.
wait_not_busy:	jsr		busy_start
1$:		jsr		still_busy
		bmi		1$
		rts

;;; busy_start (private): the limit of still_busy counts from here.  Keeps A, X, Y.
busy_start:	pha
		lda		#0
		sta		busy_polls
		sta		busy_polls+1
		sta		busy_polls+2
		pla
		rts

clear_timeout:	lda		#0			; (private)
		sta		timed_out
		rts

;;; still_busy (private): N = 1: the F011 is busy; N = 0: it is not, or it has been for too long.  Keeps A, X, Y.
still_busy:	bit		timed_out		; V = 1: given up, N = 0
		bvs		1$
		bit		FDC_STATA
#ifdef INPUT_TEST
		bmi		2$
		bit		f011_test_busy
#endif
		bpl		1$
2$:		inc		busy_polls
		bne		3$
		inc		busy_polls+1
		bne		3$
		inc		busy_polls+2
		pha
		lda		drive			; drive 1 without a disk has no index pulses: a search would never end
		beq		5$
		lda		FDC_STATB
		and		#0x08
		beq		6$
5$:		lda		busy_polls+2
		cmp		#BUSY_LIMIT
		bne		4$
6$:		lda		#TIMEOUT
		sta		timed_out
		lda		#0x00			; CAN
		sta		FDC_COMMAND
		pla
		bit		timed_out		; $40: N = 0
1$:		rts
4$:		pla
3$:		bit		minus			; N = 1
		rts
minus:		.byte		0x80

;;; clear_buffer_pointer (private): one DATA read clears DRQ (else the next read reports LOST), then both buffer
;;; pointers to 0.  Clobbers: A.
clear_buffer_pointer:
		lda		FDC_DATA
		nop
		nop
		nop
		nop
		nop
		nop
		nop
		nop
		lda		#0x01
		sta		FDC_COMMAND
		bra		wait_not_busy

;;; seek_to (private): step until the head is on `cylinder`, settle after a move, wait for the motor.  Clobbers: A, X, Y.
seek_to:	ldx		drive
		lda		current_cylinder,x
		bpl		5$
		jsr		home_head
5$:		lda		cylinder
		cmp		current_cylinder,x
		beq		2$
		bcc		1$
		inc		current_cylinder,x
		lda		#0x18			; step in
		bra		3$
1$:		dec		current_cylinder,x
		lda		#0x10			; step out
3$:		sta		FDC_COMMAND
		inc		moved
		jsr		wait_not_busy
		bra		seek_to
2$:		lda		spinup_pending,x
		bne		spinup_wait
		lda		moved			; the head stepped: settle before the first sector
		bne		4$
		rts
4$:		lda		#.byte0 SETTLE_LINES
		sta		delay
		lda		#.byte1 SETTLE_LINES
		sta		delay+1
settle:		lda		#0
		sta		moved
		jmp		delay_lines

;;; The first sector after the motor was switched on: the wait is what the frames since then have left of the spin-up, at least
;;; the settle time. With the interrupts off no frame counts and the wait is the whole time. X = drive.
spinup_wait:	lda		#0
		sta		spinup_pending,x
		lda		#.byte0 SPINUP_LINES
		sta		delay
		lda		#.byte1 SPINUP_LINES
		sta		delay+1
		lda		raster_irq_counter
		sec
		sbc		spinup_frame,x
		tax					; X = frames since (a wrap after 5 s only waits too long)
		beq		settle
1$:		lda		delay			; SETTLE_LINES + a frame or less left: the settle time will do
		cmp		#.byte0 (SETTLE_LINES + FRAME_LINES)
		lda		delay+1
		sbc		#.byte1 (SETTLE_LINES + FRAME_LINES)
		bcc		2$
		lda		delay
		sbc		#.byte0 FRAME_LINES	; (C = 1)
		sta		delay
		lda		delay+1
		sbc		#.byte1 FRAME_LINES
		sta		delay+1
		dex
		bne		1$
2$:		bra		settle

;;; delay_lines (private): wait `delay` raster lines (changes of $d012).  Clobbers: A, X.
delay_lines:	lda		VIC_RASTER
1$:		cmp		VIC_RASTER
		beq		1$
		lda		VIC_RASTER
		ldx		delay
		bne		2$
		dec		delay+1
2$:		dec		delay
		ldx		delay
		bne		1$
		ldx		delay+1
		bne		1$
		rts
