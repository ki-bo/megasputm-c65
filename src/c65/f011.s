;;; F011 layer of the C65: replaces the MEGA65 sector access below diskio.c. A physical sector
;;; (512 bytes) is read into `fdc_buffer` (chip $10000, memory map file) by the CPU: it takes each byte from DATA while
;;; the sector comes in (EQ poll, 20 FAST cycles between a DATA read and the next EQ poll), no DMA drain, no F011
;;; interrupt, no DOS. diskio.c reads the buffer through `fdc_data` (the MEGA65's FDC.data) and `fdc_take`.
;;; The buffer is reached through the data window ($8000-$9fff) of the MAP, which is shown over it only while a routine
;;; here runs (map_regs shadow written first, restored on exit).
;;;
;;; A sector is given as cylinder * 256 + side * 10 + sector - 1. TRACK = cylinder, SECTOR 1-10, SIDE,
;;; CONTROL bit 3 = 1 - side. STEP 47 (3 ms), settle 24 ms after a seek, spin-up 500 ms if the motor was off (it runs
;;; while the caller works and the head steps: only the rest is waited for, in front of the first sector), 4 tries
;;; (RNF, CRC, LOST, short read: CLB `$01`, repeat). Everything here is in the diskio bank (code window).

		.rtmodel	cpu, "*"

		.extern		map_regs, _Zp, raster_irq_counter

		.section	fdc_buffer			; the sector buffer block: its chip address is the map offset below
FDC_CONTROL:	.equ		0xd080
FDC_COMMAND:	.equ		0xd081
FDC_STATA:	.equ		0xd082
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
current_cylinder: .space	1			; where the head is
control_current: .space		1
tries:		.space		1
moved:		.space		1			; a seek stepped: the head settles first
delay:		.space		2
spinup_pending:	.space		1			; 1: the motor was just switched on, no sector read since
spinup_frame:	.space		1			; the frame of that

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

;;; void f011_motor_on(void);   motor on (side 0). If it was off, the next f011_start_sector waits for what is left of the
;;; spin-up then. Head position as it is (f011_home first). Uses: A, X, Y.
		.public		f011_motor_on
f011_motor_on:	lda		#STEP_TIME
		sta		FDC_STEP
		lda		FDC_CONTROL
		and		#0x20			; motor running already?
		pha
		lda		#0x28			; motor on, side 0
		sta		control_current
		sta		FDC_CONTROL
		jsr		wait_not_busy
		pla
		bne		1$
		lda		raster_irq_counter	; a motor that was off needs its time to reach speed (seek_to)
		sta		spinup_frame
		lda		#1
		sta		spinup_pending
1$:		jmp		clear_buffer_pointer

;;; void f011_motor_off(void);   motor and LED off.  Uses: A, X.
		.public		f011_motor_off
f011_motor_off:	lda		#0
		sta		control_current
		sta		FDC_CONTROL
		jmp		wait_not_busy

;;; void f011_home(void);   head to cylinder 0 (step out until TK0, at most 90 steps).  Uses: A, X.
		.public		f011_home
f011_home:	ldx		#90
1$:		lda		FDC_STATA
		lsr		a			; TK0
		bcs		2$
		lda		#0x10			; step out
		sta		FDC_COMMAND
		jsr		wait_not_busy
		dex
		bne		1$
2$:		lda		#0
		sta		current_cylinder
		rts

;;; void f011_start_sector(uint16_t location);   location = cylinder * 256 + side * 10 + sector - 1 in _Zp[0-1]. Seeks
;;; and starts the read of the sector into the F011's own 512 byte buffer; f011_finish_sector takes it from there. Up
;;; to a sector's time (16 ms) may pass in between: the caller copies the sector before it out of the sector buffer
;;; then, so that this command is not late for a sector that follows at once. Motor on (f011_motor_on).
;;; Uses: A, X.
		.public		f011_start_sector
f011_start_sector:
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
		lda		#4
		sta		tries
start_read:	jsr		seek_to
		ldx		side
		lda		control_table,x
		cmp		control_current
		beq		same
		sta		control_current
		sta		FDC_CONTROL
		jsr		wait_not_busy
same:		lda		cylinder
		sta		FDC_TRACK
		lda		sector
		sta		FDC_SECTOR
		lda		side
		sta		FDC_SIDE
		lda		#0x40			; RDS, buffered
		sta		FDC_COMMAND
		rts

;;; uint8_t f011_read_sector(uint16_t location);   f011_start_sector and f011_finish_sector.
		.public		f011_read_sector
f011_read_sector:
		jsr		f011_start_sector
		; falls through

;;; uint8_t f011_finish_sector(void);   the 512 bytes of the started sector land in the sector buffer; the read
;;; position is not changed (fdc_set_block). Returns 0 (A) or the status of the last try (RNF $10, CRC $08, LOST $04,
;;; short read $80).
;;; Uses: A, X, Y, Z.  Cycles per byte taken: 30; per idle poll: 9.
		.public		f011_finish_sector
f011_finish_sector:
		jsr		map_in
		ldx		#0			; byte of the half
		ldy		#2			; halves to do
poll:		lda		FDC_STATA
		and		#0x20			; EQ: nothing to take
		beq		take
		bit		FDC_STATA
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
		bne		err
		tya
		beq		ok
		lda		#0x80			; short read without an error flag
err:		sta		last_error
		jsr		map_out
		jsr		clear_buffer_pointer
		dec		tries
		beq		1$			; given up
		jsr		start_read
		bra		f011_finish_sector
1$:		lda		last_error
		rts
ok:		jsr		map_out
		lda		#0
		rts
last_error:	.byte		0

control_table:	.byte		0x28, 0x20		; CONTROL: motor, drive 0; bit 3 set = side 0

;;; wait_not_busy (private): until the F011 is not busy.  Keeps A, X, Y.
wait_not_busy:	bit		FDC_STATA
		bmi		wait_not_busy
		rts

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

;;; seek_to (private): step until the head is on `cylinder`, settle after a move, wait for the motor.  Clobbers: A, X.
seek_to:	lda		cylinder
		cmp		current_cylinder
		beq		2$
		bcc		1$
		inc		current_cylinder
		lda		#0x18			; step in
		bra		3$
1$:		dec		current_cylinder
		lda		#0x10			; step out
3$:		sta		FDC_COMMAND
		inc		moved
		jsr		wait_not_busy
		bra		seek_to
2$:		lda		spinup_pending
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
;;; the settle time. With the interrupts off no frame counts and the wait is the whole time.
spinup_wait:	lda		#0
		sta		spinup_pending
		lda		#.byte0 SPINUP_LINES
		sta		delay
		lda		#.byte1 SPINUP_LINES
		sta		delay+1
		lda		raster_irq_counter
		sec
		sbc		spinup_frame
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
