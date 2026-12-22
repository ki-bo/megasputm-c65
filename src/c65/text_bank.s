;;; Entry to the text bank: the text functions of gfx.c (text.c) run in the code window from
;;; chip $1c000 (c65-sputm.scm, bank1_c000), the callers have another bank or none mapped. gfx.h renames the callers'
;;; `gfx_print_dialog` ... to `fwd_gfx_print_dialog` ...: each forwarder (runtime, always mapped) saves the code window
;;; map as MEGASPUTM's SAVE_CS_AUTO_RESTORE does (map.h), maps the text bank and jumps to the function, which returns
;;; through map_auto_restore_cs (map.s). Arguments (A, _Zp) and the data window are not touched.
;;;
;;; Also the DMA banks of the VIC window blocks, read by text.c (the bank's own data: it is what is mapped).

		.rtmodel	cpu, "*"

		.extern		map_regs, map_auto_restore_cs

		.section	rec_vic_a
		.section	rec_vic_b
win_a_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000	; DMA addresses of the blocks ($440000, $450000)
win_b_dma:	.equ		.sectionStart rec_vic_b - 0x80000 + 0x400000

		.section	cdata_text
		.public		text_bank_win_a, text_bank_win_b
text_bank_win_a: .byte		.byte2 win_a_dma		; matrix, fonts: window A
text_bank_win_b: .byte		.byte2 win_b_dma		; colour data: window B

		.section	code

;;; void map_cs_text(void);   code window = the text bank (chip $1c000 at $2000). Uses: X, Y, Z; A kept; map_regs.
;;; As map.s (map_cs_actor): offset $1a000 = A $a0 and X $21 (block 1 mapped, offset bits 16-19 = 1).
map_cs_text:	pha
		lda		#0xa0
		ldx		#0x21
		sta		zp:map_regs
		stx		zp:map_regs+1
		ldy		zp:map_regs+2
		ldz		map_regs+3
		map
		eom
		pla
		rts

;;; The forwarders: void fwd_NAME(...) with the arguments of the C function NAME. Uses: X, Y, Z, the stack (4 bytes
;;; until the function returns).
FORWARD:	.macro		name
		.public		fwd_\name
		.extern		\name
fwd_\name:	phw		map_regs			; the code window, restored by map_auto_restore_cs when the function returns
		phw		#.swap(map_auto_restore_cs - 1)
		jsr		map_cs_text
		jmp		\name
		.endm

		FORWARD		gfx_print_dialog
		FORWARD		gfx_print_interface_text
		FORWARD		gfx_change_interface_text_style
		FORWARD		gfx_clear_dialog
		FORWARD		gfx_clear_sentence
		FORWARD		gfx_clear_verbs
		FORWARD		gfx_clear_inventory
