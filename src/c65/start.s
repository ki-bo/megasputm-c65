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
;;; BASIC's screen stays whole up to the end of the frame, then the screen is black (border, background, display off):
;;; the runtime copy overwrites BASIC's screen matrix, the REC window takes it away.

		.rtmodel	cpu, "*"

		.extern		__program_start, map_regs, dma_splits_on, wait_blanking
		.require	__call_heap_initialize	; malloc's `#pragma require` is lost in the library built from assembly source

		.section	c65_basic, root
		.word		next			; 10 BANK 0:SYS 8210  ($2012 = $2001 + 17)
		.word		10
		.byte		0xfe, 0x02, 0x30, 0x3a	; BANK 0:
		.byte		0x9e, 0x38, 0x32, 0x31, 0x30, 0	; SYS 8210
next:		.word		0
		.space		1

REC_WINDOW:	.equ		0x04			; $d0a0: EXVIC (VIC fetches from the card at $40000), CPUBANK 0

		.section	c65_start, root
		.public		c65_start
c65_start:	sei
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
