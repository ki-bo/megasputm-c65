;;; REC places of the resource cache: the DMA address bits 16-23 of the heap level 1 and 2
;;; blocks of the memory map file (c65-sputm.scm), read by res_cache.c. DMA address = $400000 + CPU address - $80000
;;; (as gfx_rec.s). Both blocks start on a bank boundary.

		.rtmodel	cpu, "*"

		.section	rec_heap_level1
		.section	rec_heap_level2
heap1_dma:	.equ		.sectionStart rec_heap_level1 - 0x80000 + 0x400000
heap2_dma:	.equ		.sectionStart rec_heap_level2 - 0x80000 + 0x400000

		.section	cdata_diskio
		.public		res_heap_bank, res_cache_bank
res_heap_bank:	.byte		.byte2 heap1_dma		; the resource heap, level 1
res_cache_bank:	.byte		.byte2 heap2_dma		; the resource cache, level 2
