;;; REC places of the resource cache and the track buffer: the DMA address bits 16-23 of
;;; the heap level 1 and 2 blocks and bits 8-23 of the track buffer block of the memory map file (c65-sputm.scm), read
;;; by res_cache.c and track_buffer.c; the DMA addresses of the dialog's text matrix and of the checksums of the index (chip RAM), for diskio.c. DMA address = $400000 + CPU address - $80000
;;; (as gfx_rec.s). The heap blocks start on a bank boundary.

		.rtmodel	cpu, "*"

		.section	rec_heap_level1
		.section	rec_heap_level2
		.section	rec_track_buffer
		.section	rec_vic_a
		.section	side_checksum_table
heap1_dma:	.equ		.sectionStart rec_heap_level1 - 0x80000 + 0x400000
heap2_dma:	.equ		.sectionStart rec_heap_level2 - 0x80000 + 0x400000
tracks_dma:	.equ		.sectionStart rec_track_buffer - 0x80000 + 0x400000
dialog_dma:	.equ		.sectionStart rec_vic_a - 0x80000 + 0x400000 + 0x0800	; display.s, MATRIX_TOP

		.section	cdata_diskio
		.public		res_heap_bank, res_cache_bank, track_buffer_page, dialog_matrix, side_checksums
res_heap_bank:	.byte		.byte2 heap1_dma		; the resource heap, level 1
res_cache_bank:	.byte		.byte2 heap2_dma		; the resource cache, level 2
track_buffer_page: .byte	.byte1 tracks_dma, .byte2 tracks_dma	; the track buffer (diskio)
dialog_matrix:	.byte		.byte0 dialog_dma, .byte1 dialog_dma, .byte2 dialog_dma, 0	; uint32_t
side_checksums:	.long		.sectionStart side_checksum_table
