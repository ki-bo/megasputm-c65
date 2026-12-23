;;; REC places for the save disk, read by save_disk.c: the resource heap and the part of the
;;; track buffer that holds the file. As res_cache.s, whose constants lie in the diskio bank.

		.rtmodel	cpu, "*"

LENT_SLOTS:	.equ		3			; track_buffer.c: the last slots of 5 KB
SLOTS:		.equ		8

		.section	rec_heap_level1
		.section	rec_track_buffer
heap_dma:	.equ		.sectionStart rec_heap_level1 - 0x80000 + 0x400000
file_dma:	.equ		.sectionStart rec_track_buffer - 0x80000 + 0x400000 + (SLOTS - LENT_SLOTS) * 5120

		.section	cdata_save
		.public		save_heap_bank, save_file_page
save_heap_bank:	.byte		.byte2 heap_dma			; DMA address bits 16-23
save_file_page:	.byte		.byte1 file_dma, .byte2 file_dma	; bits 8-23
