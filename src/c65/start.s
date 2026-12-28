;;; Boot of the C65: replaces the MEGA65 start-up of init.c (`__low_level_init`) and
;;; init.s. The autoboot image (c65-sputm.scm) is a PRG at $2001: a BASIC stub, `c65_start`, the runtime copy and the
;;; init code. `c65_start` brings the CPU and the chips into the state the engine assumes, copies the runtime to its
;;; place and enters Calypsi's start-up chain (`__program_start`: stack, `_Vsp`, `__low_level_init` (empty),
;;; `__initialize_sections` (ours, DMA), heap, `main`).
;;;
;;; State at `main`: B = 0, E = 1 (stack page 1), D = 0, Z = 0, I set, FAST, `$01` = $35 (RAM and I/O),
;;; `$d030` = 0 (no ROM banks), VIC-III NEW mode, display off, REC window on (`$d0a0` = $04, written once here),
;;; MAP loaded from `map_regs` (all zero: nothing mapped). Interrupts stay off until the engine's irq_setup_handlers
;;; and the VM start (irq.s).
;;; On a MEGA65, with a DMA chip other than the F018B, or without a RAM Expansion Card (REC) of 1 MB or more, `c65_start`
;;; returns to BASIC at once and the stub prints the error.
;;; BASIC's screen stays whole up to the end of the frame, then the screen is black (border, background, display off):
;;; the runtime copy overwrites BASIC's screen matrix, the REC window takes it away.

		.rtmodel	cpu, "*"

		.extern		__program_start, map_regs, dma_splits_on, wait_blanking
		.require	__call_heap_initialize	; malloc's `#pragma require` is lost in the library built from assembly source

		.section	c65_basic, root
		.word		line_20			; 10 BANK 128:D=PEEK(55043):BANK 0:SYS 24065,D  ($d703, c65_start)
		.word		10
		.byte		0xfe, 0x02, 0x31, 0x32, 0x38, 0x3a, 0x44, 0xb2, 0xc2, 0x28, 0x35, 0x35, 0x30, 0x34, 0x33, 0x29
		.byte		0x3a, 0xfe, 0x02, 0x30, 0x3a, 0x9e, 0x32, 0x34, 0x30, 0x36, 0x35, 0x2c, 0x44, 0x00
;;; Only an error comes back from the SYS (c65_start). The texts in PETSCII, 14 = lower case set.
line_20:	.word		line_30			; 20 ON PEEK(24064) GOTO 60,70  (boot_error)
		.word		20
		.byte		0x91, 0xc2, 0x28, 0x32, 0x34, 0x30, 0x36, 0x34, 0x29, 0x89, 0x36, 0x30, 0x2c, 0x37, 0x30, 0x00
line_30:	.word		line_35			; 30 PRINT "This is the C65 version and needs to run on the C65 core for the MEGA65"
		.word		30
		.byte		0x99, 0x22, 0x0e, 0xd4, 0x48, 0x49, 0x53, 0x20, 0x49, 0x53, 0x20, 0x54, 0x48, 0x45, 0x20, 0xc3
		.byte		0x36, 0x35, 0x20, 0x56, 0x45, 0x52, 0x53, 0x49, 0x4f, 0x4e, 0x20, 0x41, 0x4e, 0x44, 0x20, 0x4e
		.byte		0x45, 0x45, 0x44, 0x53, 0x20, 0x54, 0x4f, 0x20, 0x52, 0x55, 0x4e, 0x20, 0x4f, 0x4e, 0x20, 0x54
		.byte		0x48, 0x45, 0x20, 0xc3, 0x36, 0x35, 0x20, 0x43, 0x4f, 0x52, 0x45, 0x20, 0x46, 0x4f, 0x52, 0x20
		.byte		0x54, 0x48, 0x45, 0x20, 0xcd, 0xc5, 0xc7, 0xc1, 0x36, 0x35, 0x22, 0x00
line_35:	.word		line_40			; 35 PRINT "or on a real C65 prototype."
		.word		35
		.byte		0x99, 0x22, 0x4f, 0x52, 0x20, 0x4f, 0x4e, 0x20, 0x41, 0x20, 0x52, 0x45, 0x41, 0x4c, 0x20, 0xc3
		.byte		0x36, 0x35, 0x20, 0x50, 0x52, 0x4f, 0x54, 0x4f, 0x54, 0x59, 0x50, 0x45, 0x2e, 0x22, 0x00
line_40:	.word		line_45			; 40 PRINT "Get the MEGA65 version on Filehost:"
		.word		40
		.byte		0x99, 0x22, 0xc7, 0x45, 0x54, 0x20, 0x54, 0x48, 0x45, 0x20, 0xcd, 0xc5, 0xc7, 0xc1, 0x36, 0x35
		.byte		0x20, 0x56, 0x45, 0x52, 0x53, 0x49, 0x4f, 0x4e, 0x20, 0x4f, 0x4e, 0x20, 0xc6, 0x49, 0x4c, 0x45
		.byte		0x48, 0x4f, 0x53, 0x54, 0x3a, 0x22, 0x00
line_45:	.word		line_50			; 45 PRINT "MEGASPUTM for Maniac Mansion"
		.word		45
		.byte		0x99, 0x22, 0xcd, 0xc5, 0xc7, 0xc1, 0xd3, 0xd0, 0xd5, 0xd4, 0xcd, 0x20, 0x46, 0x4f, 0x52, 0x20
		.byte		0xcd, 0x41, 0x4e, 0x49, 0x41, 0x43, 0x20, 0xcd, 0x41, 0x4e, 0x53, 0x49, 0x4f, 0x4e, 0x22, 0x00
line_50:	.word		line_60			; 50 PRINT "files.mega65.org?id=744279a9-7ee4-40c7-b34d-26d4c06d4685":END
		.word		50
		.byte		0x99, 0x22, 0x46, 0x49, 0x4c, 0x45, 0x53, 0x2e, 0x4d, 0x45, 0x47, 0x41, 0x36, 0x35, 0x2e, 0x4f
		.byte		0x52, 0x47, 0x3f, 0x49, 0x44, 0x3d, 0x37, 0x34, 0x34, 0x32, 0x37, 0x39, 0x41, 0x39, 0x2d, 0x37
		.byte		0x45, 0x45, 0x34, 0x2d, 0x34, 0x30, 0x43, 0x37, 0x2d, 0x42, 0x33, 0x34, 0x44, 0x2d, 0x32, 0x36
		.byte		0x44, 0x34, 0x43, 0x30, 0x36, 0x44, 0x34, 0x36, 0x38, 0x35, 0x22, 0x3a, 0x80, 0x00
line_60:	.word		line_70			; 60 PRINT "F018B DMA chip required":END
		.word		60
		.byte		0x99, 0x22, 0x0e, 0xc6, 0x30, 0x31, 0x38, 0xc2, 0x20, 0xc4, 0xcd, 0xc1, 0x20, 0x43, 0x48, 0x49
		.byte		0x50, 0x20, 0x52, 0x45, 0x51, 0x55, 0x49, 0x52, 0x45, 0x44, 0x22, 0x3a, 0x80, 0x00
line_70:	.word		line_75			; 70 PRINT "RAM Expansion Card with 1 MB or more required"
		.word		70
		.byte		0x99, 0x22, 0x0e, 0xd2, 0xc1, 0xcd, 0x20, 0xc5, 0x58, 0x50, 0x41, 0x4e, 0x53, 0x49, 0x4f, 0x4e
		.byte		0x20, 0xc3, 0x41, 0x52, 0x44, 0x20, 0x57, 0x49, 0x54, 0x48, 0x20, 0x31, 0x20, 0xcd, 0xc2, 0x20
		.byte		0x4f, 0x52, 0x20, 0x4d, 0x4f, 0x52, 0x45, 0x20, 0x52, 0x45, 0x51, 0x55, 0x49, 0x52, 0x45, 0x44
		.byte		0x22, 0x00
line_75:	.word		basic_end			; 75 PRINT "C65 core for the MEGA65: set RAM Expansion to 1 MB REC in the Settings menu"
		.word		75
		.byte		0x99, 0x22, 0xc3, 0x36, 0x35, 0x20, 0x43, 0x4f, 0x52, 0x45, 0x20, 0x46, 0x4f, 0x52, 0x20, 0x54
		.byte		0x48, 0x45, 0x20, 0xcd, 0xc5, 0xc7, 0xc1, 0x36, 0x35, 0x3a, 0x20, 0x53, 0x45, 0x54, 0x20, 0xd2
		.byte		0xc1, 0xcd, 0x20, 0xc5, 0x58, 0x50, 0x41, 0x4e, 0x53, 0x49, 0x4f, 0x4e, 0x20, 0x54, 0x4f, 0x20
		.byte		0x31, 0x20, 0xcd, 0xc2, 0x20, 0xd2, 0xc5, 0xc3, 0x20, 0x49, 0x4e, 0x20, 0x54, 0x48, 0x45, 0x20
		.byte		0xd3, 0x45, 0x54, 0x54, 0x49, 0x4e, 0x47, 0x53, 0x20, 0x4d, 0x45, 0x4e, 0x55, 0x22, 0x00
basic_end:	.word		0

REC_WINDOW:	.equ		0x04			; $d0a0: EXVIC (VIC fetches from the card at $40000), CPUBANK 0

		.section	c65_start, root
		.public		c65_start
boot_error:	.byte		0			; 1: wrong DMA chip, 2: no card of 1 MB (line 20 of the stub)
c65_start:	tay					; $d703 as BASIC read it
		ldx		#0
		.byte		0x42, 0x42, 0xad	; the 45GS02 of the MEGA65: ldq cpu_probe, X = 1
		.word		cpu_probe		; the 4510: neg, neg, lda cpu_probe, X stays 0
		cpx		#0
		bne		no_start		; MEGA65
		tya					; the idle F018B: bit 1 set, bit 0 clear; the F018 $00, the F018A bit 0 set
		and		#3
		cmp		#2
		beq		check_card
		lda		#1
		bra		set_error
check_card:	lda		#0			; the I/O to $d000, where SYS maps RAM. No EOM: no interrupt until the map of
		tax					; SYS is back
		tay
		taz
		map
		ldy		0xd0a0			; the probe of the ROM, but only for the first two 512 KB
		sta		0xd0a0			; CART off, or the card does not answer
		sta		0xd702
		ldx		#.byte1 card_jobs
		stx		0xd701
		lda		#.byte0 card_jobs
		sta		0xd700
		sty		0xd0a0
		lda		#0			; the map of SYS with BANK 0 (jmp_far of the ROM): bank 0 from $2000 up
		ldx		#0xe0
		tay
		ldz		#0xf0
		map
		eom
		lda		card_read		; no card: both markers went to one byte of the chip RAM
		cmp		#CARD_MARK_1
		bne		no_card
		lda		card_read+1
		cmp		#CARD_MARK_2
		beq		is_c65
no_card:	lda		#2
set_error:	sta		boot_error
no_start:	lda		#0			; back to BASIC for the text: nothing is changed yet
		taz
		rts
cpu_probe:	.byte		0, 1, 0, 0		; A, X, Y, Z

CARD_MARK_1:	.equ		0x5a
CARD_MARK_2:	.equ		0xc3
CARD_BANK_1:	.equ		0x40			; DMA $400000, the first 512 KB of the card
CARD_BANK_2:	.equ		0x48			; DMA $480000, the second
card_marks:	.byte		CARD_MARK_1, CARD_MARK_2
card_read:	.byte		0, 0
card_saved:	.byte		0, 0
card_cell:	.byte		0			; its offset is the one used on the card: without a card the jobs hit this byte

;;; One chained F018B list for the probe: keep a byte of each half, write the markers, read them, put the bytes back.
copy_byte:	.macro		command, source, source_bank, target, target_bank
		.byte		\command
		.word		1
		.word		\source
		.byte		\source_bank
		.word		\target
		.byte		\target_bank
		.byte		0			; command high, modulo: a plain job
		.word		0
		.endm
COPY:		.equ		0x00
COPY_CHAIN:	.equ		0x40
card_jobs:	copy_byte	COPY_CHAIN, card_cell, CARD_BANK_1, card_saved, 0
		copy_byte	COPY_CHAIN, card_cell, CARD_BANK_2, card_saved+1, 0
		copy_byte	COPY_CHAIN, card_marks, 0, card_cell, CARD_BANK_1
		copy_byte	COPY_CHAIN, card_marks+1, 0, card_cell, CARD_BANK_2
		copy_byte	COPY_CHAIN, card_cell, CARD_BANK_1, card_read, 0
		copy_byte	COPY_CHAIN, card_cell, CARD_BANK_2, card_read+1, 0
		copy_byte	COPY_CHAIN, card_saved+1, 0, card_cell, CARD_BANK_2
		copy_byte	COPY, card_saved, 0, card_cell, CARD_BANK_1

is_c65:		sei
		cld
		see					; E = 1: 8-bit stack
		lda		#0
		tax
		tay
		taz					; Z = 0
		tab					; B = 0
		ldx		#0xff
		txs
		ldy		#1
		tys					; stack page 1
		lda		#0x2f
		sta		0x00			; CPU port: data direction
		lda		#0x35			; RAM everywhere, I/O at $d000
		sta		0x01
		lda		#0			; map_regs = 0, then the MAP from the shadow. Before any I/O: SYS
		sta		zp:map_regs		; maps bank 0 RAM over $d000, a write there is lost
		sta		zp:map_regs+1
		sta		zp:map_regs+2
		sta		zp:map_regs+3
		lda		zp:map_regs
		ldx		zp:map_regs+1
		ldy		zp:map_regs+2
		ldz		map_regs+3
		map
		eom
		jsr		wait_blanking		; BASIC's picture is out, the next frame has none
		lda		#0x0b
		sta		0xd011			; display off until the display unit sets it up
		lda		#0
		sta		0xd020			; border and background black
		sta		0xd021
		lda		#0xa5			; VIC-III NEW mode
		sta		0xd02f
		lda		#0x96
		sta		0xd02f
		lda		#0
		sta		0xd030			; no ROM banks
		lda		#0x40
		sta		0xd031			; FAST
		lda		#0
		sta		0xd015			; no sprites
		sta		0xd01a			; VIC interrupts off
		lda		#0x7f			; CIA interrupts off, pending ones acknowledged
		sta		0xdc0d
		sta		0xdd0d
		lda		0xdc0d
		lda		0xdd0d
		rmb7		zp:dma_splits_on	; the dispatcher (dma.s) runs jobs as given until the splits run
		lda		#.byte0 relocate_job	; copy the runtime image to its place (F018B list in bank 0)
		ldx		#.byte1 relocate_job
		ldy		#0
		sty		0xd702
		stx		0xd701
		sta		0xd700			; the job runs, the CPU continues behind it
		lda		#.byte0 diskio_job	; the diskio bank to chip $12000 (the one code bank the boot image carries: it
		ldx		#.byte1 diskio_job	; loads all the others)
		ldy		#0
		sty		0xd702
		stx		0xd701
		sta		0xd700
		lda		#REC_WINDOW		; the VIC window of the REC, once
		sta		0xd0a0
		jmp		__program_start

;;; DMA list: COPY .sectionSize runtime_copy bytes from runtime_copy to the start of the runtime (`code`), bank 0.
relocate_job:	.byte		0			; COPY
		.word		.sectionSize runtime_copy
		.word		.sectionStart runtime_copy
		.byte		0			; source bank
		.word		.sectionStart code
		.byte		0			; destination bank
		.byte		0			; command high, modulo: a plain job
		.word		0

;;; DMA list: COPY the diskio bank image (diskio_copy, behind the init code) to its window address in bank 1 ($12000).
diskio_job:	.byte		0			; COPY
		.word		.sectionSize diskio_copy
		.word		.sectionStart diskio_copy
		.byte		0			; source bank
		.word		.sectionStart code_diskio	; the window address $2000
		.byte		1			; destination bank 1
		.byte		0			; command high, modulo: a plain job
		.word		0

		.section	runtime_copy
		.section	diskio_copy
		.section	code_diskio
		.section	code
