;;; REC blocks the gfx unit reaches by DMA: the DMA bank byte of each block, read by gfx_bg.c. The
;;; addresses are the memory map file's (c65-sputm.scm): DMA address = $400000 + CPU address - $80000. Blocks of 64 KB
;;; or more start on a bank boundary (the memory map file places them so); the byte is bits 16-23 of the DMA address.

		.rtmodel	cpu, "*"

		.section	rec_heap_level1
		.section	rec_decode
		.section	rec_room_cache
		.section	rec_objects
		.section	rec_vic_a
		.section	rec_vic_b
		.section	bank_rec_help
		.section	rec_help_colours
heap_dma:	.equ		.sectionStart rec_heap_level1 - 0x80000 + 0x400000
decode_dma:	.equ		.sectionStart rec_decode - 0x80000 + 0x400000
cache_dma:	.equ		.sectionStart rec_room_cache - 0x80000 + 0x400000
objects_dma:	.equ		.sectionStart rec_objects - 0x80000 + 0x400000
win_a_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000
win_b_dma:	.equ		.sectionStart rec_vic_b - 0x80000 + 0x400000
help_dma:	.equ		.sectionStart bank_rec_help - 0x80000 + 0x400000
colours_dma:	.equ		.sectionStart rec_help_colours - 0x80000 + 0x400000

		.section	cdata_gfx
		.public		gfx_bank_heap, gfx_bank_decode, gfx_bank_cache, gfx_bank_win_a, gfx_bank_win_b
		.public		gfx_bank_objects, gfx_addr_objects
gfx_bank_heap:	.byte		.byte2 heap_dma			; the resource heap, level 1
gfx_bank_decode: .byte		.byte2 decode_dma		; decode work area (strip.s)
gfx_bank_cache:	.byte		.byte2 cache_dma		; room cache: planes 0-3, the mask plane behind them or in the next bank
gfx_bank_win_a:	.byte		.byte2 win_a_dma		; VIC window, even planes
gfx_bank_win_b:	.byte		.byte2 win_b_dma		; odd planes
gfx_bank_objects: .byte		.byte2 objects_dma		; object images and masks, in one bank
gfx_addr_objects: .byte		.byte0 objects_dma, .byte1 objects_dma	; its start in that bank, behind the mask plane of a wide room

;;; the same for the help screen (gfx_help.c), in its own bank
HELP_COLOURS_SIZE: .equ		0x0800			; half of the block: one copy of the colour data
		.section	cdata_gfx_helpscreen
		.public		help_bank_win_a, help_bank_win_b, help_bank, help_code, help_colours, help_saved_colours
help_bank_win_a: .byte		.byte2 win_a_dma		; matrix of the page
help_bank_win_b: .byte		.byte2 win_b_dma		; the VIC's colour data
help_bank:	.byte		.byte2 help_dma			; its code and rec_help_colours lie in one bank
help_code:	.byte		.byte0 help_dma, .byte1 help_dma
help_colours:	.byte		.byte0 colours_dma, .byte1 colours_dma
help_saved_colours: .byte	.byte0 (colours_dma + HELP_COLOURS_SIZE), .byte1 (colours_dma + HELP_COLOURS_SIZE)
