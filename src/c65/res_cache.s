;;; REC places of the resource cache and the track buffer: the DMA address bits 16-23 of
;;; the heap level 1 and 2 blocks and bits 8-23 of the track buffer block of the memory map file (c65-sputm.scm), read
;;; by res_cache.c and track_buffer.c. DMA address = $400000 + CPU address - $80000
;;; (as gfx_rec.s). The heap blocks start on a bank boundary.

		.rtmodel	cpu, "*"

		.section	rec_heap_level1
		.section	rec_heap_level2
		.section	rec_track_buffer
heap1_dma:	.equ		.sectionStart rec_heap_level1 - 0x80000 + 0x400000
heap2_dma:	.equ		.sectionStart rec_heap_level2 - 0x80000 + 0x400000
tracks_dma:	.equ		.sectionStart rec_track_buffer - 0x80000 + 0x400000

		.section	cdata_diskio
		.public		res_heap_bank, res_cache_bank, track_buffer_page
res_heap_bank:	.byte		.byte2 heap1_dma		; the resource heap, level 1
res_cache_bank:	.byte		.byte2 heap2_dma		; the resource cache, level 2
track_buffer_page: .byte	.byte1 tracks_dma, .byte2 tracks_dma	; the track buffer (diskio)
