/* MEGASPUTM on the C65: the room background of the gfx unit.
 *
 * Replaces the background part of gfx.c behind gfx.h: gfx_decode_bg_image, gfx_decode_masking_buffer,
 * gfx_clear_bg_image, gfx_draw_bg, gfx_update_main_screen and the room palette. MEGASPUTM keeps the background as
 * char data and draws screens of chars; the C65 builds the picture as four bitplanes (display.s).
 *
 * The strips of the room (image planes and mask, strip.s) are decoded into the room cache in the REC. Room entry decodes none:
 * it takes the strip table out of the room resource and marks every strip as to be made. The first redraw makes those of the
 * window, the wait of the main loop the others (gfx_obj.c, gfx_decode_ahead), a redraw what is still missing. A strip is 8 pixel columns; plane p (0-3 image, 4 mask) holds 16 cell rows of W cells of 8 bytes, the strip s in cell
 * column s (C = W: Zak's widest room has 120 strips, 76,800 bytes). The planes 0-3 lie in the first
 * 64 KB bank of the cache block. The mask plane follows them up to 102 strips and leaves the second bank to the objects
 * (gfx_obj.c); in a wider room it starts the second bank (a DMA job never crosses a bank).
 * The cache is the canvas of the objects (gfx_obj.c); the picture unit (gfx_picture.c) copies its window to the display.
 * gfx_update_main_screen asks the line 252 handler for the flip, which brings the room colours too (palette.s).
 *
 * Strip table: 8 bytes per strip (strip.s), made by the conversion tool (make_disks.py strip_table) and copied here into the
 * bank's RAM: the CPU reads the RLE offsets to address the heap. Everything else the DMAgic reads or writes
 * is in the REC or in zdata (bank 0 chip RAM): the code window shows the bank at $2000, but the DMAgic does not.
 */
#include "gfx.h"
#include "c65/gfx_c65.h"
#include "dma.h"
#include "error.h"
#include "map.h"
#include "memory.h"
#include "vm.h"
#include <stdint.h>

#define MIN_STRIPS    40             // the window
#define SRCMAX        1040           // a strip has at most 1026 RLE bytes (strip.s)
#define ENTRY_SIZE    8
#define STRIP_TABLE_AT 8             // place of the strip table's offset in the room header (vm.c: unused2)
#define GFX_BANK_CHIP 0x2000         // the gfx bank's code window address + this = its address in chip bank 1 (c65-sputm.scm)

// display.s
extern volatile uint8_t display_flip_request;
// vm.c
extern uint8_t room_res_slot;
// dma.s
extern void dma_run_whole(void *dma_list);

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="zdata"

static uint8_t dma_list[12];                 // the DMA list: bank 0 chip RAM (zdata)

#pragma clang section bss="zdata"

// in zdata: the cel unit (bank code_actor) reads them
uint8_t room_strips;                         // W: strips of the room, 0 = no room (room 0, "the void")
uint8_t mask_rows_lo[MAX_STRIPS];            // per strip the cell rows with mask bits (actors)
uint8_t mask_rows_hi[MAX_STRIPS];

#pragma clang section bss="bss_gfx"
static uint16_t image_card;                  // heap card offset of the image RLE, of the mask RLE
static uint16_t mask_card;
uint8_t cache_bank[5];                // DMA bank and address of plane p of the room cache
uint16_t cache_base[5];
uint16_t cache_row_stride;            // 8 W: bytes of a cell row in a plane
static uint8_t strip_table[(MAX_STRIPS + 1) * ENTRY_SIZE];

//-----------------------------------------------------------------------------------------------

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"
/** @brief Resets the room palette to the text palette: the 16 colours of the engine. The next pass of the objects brings it
 *  to the screen, in the pixels or in the palette entries (gfx_obj.c, apply_room_palette), so every caller asks for a redraw. */
void gfx_reset_room_palette(void)
{
  for (uint8_t i = 0; i < 16; ++i) {
    room_palette[i] = i;
  }
}

/** @brief Copies colour src_idx of the text palette to colour dst_idx of a palette. Palette 14 is the room palette
 *  (RoomColor); the actor palettes are colour tables of the cel decoder (gfx_cmap.c). */
void gfx_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx)
{
  if (dst_palette == 14) {
    uint8_t index = dst_idx & 15;
    uint8_t colour = src_idx & 15;

    room_palette[index] = colour;
    objects_full_redraw |= REDRAW_ALL;                  // RoomColor: the original redraws everything
  }
  else {
    gfx_actor_copy_palette(dst_palette, src_idx, dst_idx);
  }
}

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="zdata"

void fwd_gfx_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_GFX
  gfx_copy_palette(dst_palette, src_idx, dst_idx);
}

/** One COPY job of a size the caller knows (code_main: the gfx units call it from their banks), whole, no cutter:
 *  a linear one as an INT job, so the raster handlers get in; a modulo one (at most 128 bytes) plain. */
void gfx_dma_copy(uint16_t count, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank,
                  uint8_t cmd_hi, uint16_t modulo)
{
  dma_list[0] = DMA_COPY;
  dma_list[1] = (uint8_t)count;
  dma_list[2] = (uint8_t)(count >> 8);
  dma_list[3] = (uint8_t)src;
  dma_list[4] = (uint8_t)(src >> 8);
  dma_list[5] = src_bank;
  dma_list[6] = (uint8_t)dst;
  dma_list[7] = (uint8_t)(dst >> 8);
  dma_list[8] = dst_bank;
  dma_list[9] = cmd_hi;
  dma_list[10] = (uint8_t)modulo;
  dma_list[11] = (uint8_t)(modulo >> 8);
  dma_run_whole(dma_list);
}

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"

//-----------------------------------------------------------------------------------------------

/** Sets up the cache for a room of W strips: plane bases. */
static void cache_init(uint8_t strips)
{
  uint16_t plane_size = (uint16_t)strips * 128;

  room_strips = strips;
  cache_row_stride = (uint16_t)strips * 8;
  for (uint8_t p = 0; p < 4; ++p) {
    cache_bank[p] = gfx_bank_cache;
    cache_base[p] = plane_size * p;
  }
  if (strips <= MASK_BEHIND_STRIPS) {
    cache_bank[4] = gfx_bank_cache;
    cache_base[4] = plane_size * 4;
  }
  else {
    cache_bank[4] = gfx_bank_cache + 1;
    cache_base[4] = 0;
  }
}

/** Bytes of a strip in its RLE stream: up to the offset of the next entry of the table, and one more, a data byte that both read
 *  (a mask fill goes on in the next strip). The last strip: the most it can have. at: place of the offset in the entry. */
static uint16_t strip_bytes(uint8_t strip, uint8_t at, uint16_t most)
{
  uint16_t *offset = (uint16_t *)&strip_table[(uint16_t)strip * ENTRY_SIZE + at];
  uint16_t *next_offset = offset + ENTRY_SIZE / 2;
  uint8_t next = strip + 1;

  if (next == room_strips) {
    return most;
  }
  return *next_offset - *offset + 1;
}

/** Decodes the image of strip s into LIN (the four planes, 128 bytes each), from the RLE in the heap. seeded: the work
 *  area holds the strip to the left (a keep run in column 0). */
static void decode_image_strip_to_lin(uint8_t strip, uint8_t seeded)
{
  uint8_t *entry = &strip_table[(uint16_t)strip * ENTRY_SIZE];
  uint16_t card = image_card + *(uint16_t *)entry;
  uint16_t bytes = strip_bytes(strip, 0, SRCMAX);
  uint8_t next_routine = entry[ENTRY_SIZE + 3];

  gfx_dma_copy(bytes, card, gfx_bank_heap, WORK_SRCBUF, gfx_bank_decode, 0, 0);
  strip_image_limit = 128;
  strip_decode_image(seeded, entry);
  entry[ENTRY_SIZE + 3] = next_routine;               // the decoder's holds only for the room colours of now (strip_set_colours)
  strip_gather();
}

/** `planes` planes of 128 bytes each from work_src on into cell column s of the cache, from plane `plane` on (0-3 image, 4 mask).
 *  The planes 0-3 are in one bank. */
static void cache_put(uint8_t plane, uint8_t planes, uint8_t strip, uint16_t work_src)
{
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = 8 | (16 << 8);
  dma_series_list.src = work_src;
  dma_series_list.src_bank = gfx_bank_decode;
  dma_series_list.dst = cache_base[plane] + ((uint16_t)strip << 3);
  dma_series_list.dst_bank = cache_bank[plane];
  dma_series_list.command_hi = DMA_DST_MODULO;
  dma_series_list.modulo = cache_row_stride - 7;
  dma_series_step_src = 128;
  dma_series_step_dst = cache_base[1];                 // the size of a plane
  dma_series(planes);
}

static void decode_mask_strip(uint8_t strip)
{
  uint8_t *entry = &strip_table[(uint16_t)strip * ENTRY_SIZE];
  uint16_t card = mask_card + *(uint16_t *)(entry + 4);
  uint16_t bytes = strip_bytes(strip, 4, MSRCMAX);

  gfx_dma_copy(bytes, card, gfx_bank_heap, WORK_MSRC, gfx_bank_decode, 0, 0);
  strip_mask_limit = 128;
  strip_decode_mask(entry);
  cache_put(4, 1, strip, WORK_MLIN);
  mask_rows_lo[strip] = (uint8_t)strip_mask_rows;
  mask_rows_hi[strip] = (uint8_t)(strip_mask_rows >> 8);
}

/** Strip s of the room cache as the room has it, no objects: image and mask decoded again from the table
 *  entry. A strip whose column 0 keeps the pixels of the strip to its left (entry flag) needs that one decoded first. */
void gfx_strip_restore(uint8_t strip)
{
  uint8_t first = strip;
  uint8_t seeded;

  CANVAS_GUARD();
  while (first != 0) {
    uint16_t flag_index = (uint16_t)first * ENTRY_SIZE + 7;

    if (strip_table[flag_index] == 0) {
      break;
    }
    --first;
  }
  while (first != strip) {
    seeded = (first != 0);
    decode_image_strip_to_lin(first, seeded);
    ++first;
  }
  seeded = (strip != 0);
  decode_image_strip_to_lin(strip, seeded);
  // the object images over the room's are stamped into the cache afterwards (gfx_obj.c)
  cache_put(0, 4, strip, WORK_LIN);
  decode_mask_strip(strip);
}

/** The mask column of strip s in the cache changed (object masks stamped): its cell rows with mask bits again. */
void gfx_strip_mask_update(uint8_t strip)
{
  uint16_t src = cache_base[4] + ((uint16_t)strip << 3);
  uint16_t modulo = cache_row_stride - 7;

  gfx_dma_copy(8 | (16 << 8), src, cache_bank[4], WORK_MLIN, gfx_bank_decode, DMA_SRC_MODULO, modulo);
  strip_mask_cells();
  mask_rows_lo[strip] = (uint8_t)strip_mask_rows;
  mask_rows_hi[strip] = (uint8_t)(strip_mask_rows >> 8);
}

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"
/**
  * @brief Prepares the room cache for a room background image: no strip is decoded yet.
  *
  * The strip table comes from the end of the room resource, which is mapped to DS. The strips are decoded by the first redraw,
  * and by gfx_decode_ahead. The image RLE lies in the resource heap in the REC.
  *
  * @param src The encoded bitmap data in the room resource (a flat heap address, memory.h RESOURCE_BASE).
  * @param width The width of the bitmap in pixels.
  *
  * Code section: code_main
  */
void gfx_decode_bg_image(uint8_t __huge *src, uint16_t width)
{
  uint8_t strips = (uint8_t)(width >> 3);

  if (width > MAX_STRIPS * 8 || strips < MIN_STRIPS) {
    fatal_error(ERR_CHRCOUNT_EXCEEDED);
  }
  image_card = (uint16_t)((uint32_t)src - RESOURCE_BASE);
  cache_init(strips);
  uint16_t table_card = ((uint16_t)room_res_slot << 8) + *NEAR_U16_PTR(RES_MAPPED + STRIP_TABLE_AT);
  uint16_t table_chip = (uint16_t)strip_table + GFX_BANK_CHIP;

  gfx_dma_copy(cache_row_stride, table_card, gfx_bank_heap, table_chip, 1, 0, 0);     // 8 bytes a strip, too
  PICTURE_INVALIDATE();
  objects_room_start();
}

/**
  * @brief Notes the mask data of the room; the strips are decoded with those of the image.
  *
  * Call after gfx_decode_bg_image, with the room's resource slot in room_res_slot.
  *
  * @param bg_masking_offset Room offset to background masking data.
  * @param width Width of the masking data in characters.
  *
  * Code section: code_main
  */
void gfx_decode_masking_buffer(uint16_t bg_masking_offset, uint16_t width)
{
  (void)width;
  mask_card = ((uint16_t)room_res_slot << 8) + bg_masking_offset;
}

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"
/**
  * @brief Clears the background image: room 0 ("the void") shows black.
  *
  * Code section: code_gfx
  */
void gfx_clear_bg_image(void)
{
  room_strips = 0;
  PICTURE_INVALIDATE();
  objects_room_start();
}

/**
  * @brief Starts drawing the room (redraw_screen): the objects follow, gfx_end_redraw makes the canvas of them.
  *
  * No plane set is written here: the actor pass, which follows every redraw, makes the picture (gfx_picture_begin). The
  * lights are the object unit's.
  *
  * @param lights If non-zero, the room is drawn with lights on.
  *
  * Code section: code_gfx
  */
void gfx_draw_bg(uint8_t lights)
{
  objects_begin_pass(lights);
}

/**
  * @brief Shows the back buffer: asks for the flip, which the line 252 handler does (irq.s).
  *
  * The flip waits for its frame of the cycle (display_start_cycle), so that steps are even; nobody waits for it, as it comes
  * before the next cycle begins. That needs a cycle of 4 frames: pictures of shorter cycles show at once. A picture that is
  * late moves the frame of the following ones, until a cycle makes no picture: the step behind it is not a short one.
  *
  * Code section: code_gfx
  */
void gfx_update_main_screen(void)
{
#ifdef PICTURE_DEBUG
  if (picture_open) {
    picture_stop(FAULT_FLIP);
  }
#endif
  uint8_t next_frame = display_flip_frame;

  if (VAR_DIRECT8(VAR_TIMER_NEXT) < FLIP_MIN_JIFFIES && !display_cycle_paced) {
    display_flip_hold = 0;
  }
  if (display_flip_hold == 0) {
    next_frame = FLIP_FRAME_LATE;
  }
  display_next_flip_frame = next_frame;
  display_flip_request = 1;
}
