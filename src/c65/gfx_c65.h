/* MEGASPUTM on the C65: what the units of the gfx module share (gfx_bg.c: room cache; gfx_obj.c: objects).
 * Not part of MEGASPUTM's headers.
 */
#pragma once

#include <stdint.h>

#define MAX_STRIPS     120           // the widest Zak room
#define WORK_SRCBUF    0x4400        // offsets in the decode work area (strip.s)
#define WORK_MSRC      0x4900
#define WORK_LIN       0x4b00
#define WORK_MLIN      0x4d00
#define WORK_RAW       0x5000        // raw RLE of an object image (4 KB, strip.s PADRAW)
#define WORK_RAW_SIZE  0x1000
#define MSRCMAX        264           // a mask column has at most 256 RLE bytes (strip.s)

#define DMA_COPY       0x00
#define DMA_SRC_MODULO 0x01
#define DMA_DST_MODULO 0x04

// strip.s
void strip_decode_image(uint8_t seeded, uint8_t *entry);
void strip_decode_mask(uint8_t *entry);
void strip_gather(void);
void strip_mask_cells(void);
void strip_pad_start(uint8_t rows);
void strip_pad_strip(void);
extern uint16_t strip_mask_rows;
extern uint8_t strip_image_limit;
extern uint8_t strip_mask_limit;
extern uint16_t strip_pad_used;
extern uint8_t strip_pad_status;
// gfx_rec.s
extern const uint8_t gfx_bank_heap, gfx_bank_decode, gfx_bank_cache, gfx_bank_win_a, gfx_bank_win_b, gfx_bank_objects;
extern const uint16_t gfx_addr_objects;

// gfx_bg.c: the room cache (bss_gfx)
extern uint8_t room_strips;
extern uint8_t cache_bank[5];
extern uint16_t cache_base[5];
extern uint16_t cache_row_stride;
void gfx_dma_copy(uint16_t count, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank, uint8_t cmd_hi,
                  uint16_t modulo);
void gfx_strip_restore(uint8_t strip);
void gfx_strip_mask_update(uint8_t strip);
void gfx_strip_show(uint8_t strip);
void gfx_work_clear(void);
void gfx_work_seed_left(uint8_t strip, uint8_t y);

// gfx_obj.c: the objects
void objects_room_start(void);
void objects_begin_pass(uint8_t lights);
extern uint8_t objects_full_redraw;
