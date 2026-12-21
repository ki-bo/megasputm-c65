/* MEGASPUTM on the C65: the room background of the gfx unit.
 *
 * Replaces the background part of gfx.c behind gfx.h: gfx_decode_bg_image, gfx_decode_masking_buffer,
 * gfx_clear_bg_image, gfx_draw_bg, gfx_update_main_screen and the room palette. MEGASPUTM keeps the background as
 * char data and draws screens of chars; the C65 builds the picture as four bitplanes (display.s).
 *
 * Room entry decodes all strips of the room (image planes and mask, strip.s) into the room cache in the REC: a strip
 * is 8 pixel columns; plane p (0-3 image, 4 mask) holds 16 cell rows of W cells of 8 bytes, the strip s in cell
 * column s (C = W: Zak's widest room has 120 strips, 76,800 bytes). The planes 0-3 lie in the first
 * 64 KB bank of the cache block, the mask plane starts the second (a DMA job never crosses a bank).
 * gfx_draw_bg copies the 40 strips of the window camera_x - 20 .. camera_x + 19 into the back buffer of the display
 * (per plane and cell row one 320-byte COPY); gfx_update_main_screen asks the line 252 handler for the flip.
 *
 * Strip table: 8 bytes per strip (strip.s), here in the bank's RAM: the CPU reads the RLE offsets to address the heap
 * (a copy in the VIC window could not be read by the CPU). Everything the DMAgic reads or writes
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
#define ROOM_OFFSET   960            // the room is bytes 960-6079 of a plane slot
#define ENTRY_SIZE    8
#define WORK_CLEAR_SIZE 0x4300       // the pixel rows of the decode work area (strip.s)
#define WORK_CLEAR_PART 0x0200       // a FILL part of gfx_work_clear: 524 cycles

#define DMA_FILL      0x03

// display.s
extern volatile uint8_t display_flip_request;
extern volatile uint8_t display_shown_buffer;
// vm.c
extern uint8_t room_res_slot;
// dma.s
extern void dma_direct(const void *dma_list);
extern void dma_run_whole(void *dma_list);

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="zdata"

static uint8_t dma_list[12];                 // the DMA list: bank 0 chip RAM (zdata)

#pragma clang section bss="bss_gfx"

uint8_t room_strips;                         // W: strips of the room, 0 = no room (room 0, "the void")
static uint16_t image_card;                  // heap card offset of the image RLE, of the mask RLE
static uint16_t mask_card;
static uint8_t draw_buffer;                  // the plane set gfx_draw_bg writes
uint8_t cache_bank[5];                // DMA bank and address of plane p of the room cache
uint16_t cache_base[5];
uint16_t cache_row_stride;            // 8 W: bytes of a cell row in a plane
static uint8_t strip_table[(MAX_STRIPS + 1) * ENTRY_SIZE];
static uint8_t mask_rows_lo[MAX_STRIPS];     // per strip the cell rows with mask bits (actors)
static uint8_t mask_rows_hi[MAX_STRIPS];

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"
/** The 16 colours of the engine (gfx.c palette_red/green/blue, 4 bit): the text palette 0, the source of the room
 *  palette. display.s holds the same numbers for the start-up (its section is gone when the game runs). */
static const uint8_t ega_red[16]   = { 0, 0, 0, 0, 11, 11, 11, 11, 7, 7, 0, 0, 15, 15, 15, 15 };
static const uint8_t ega_green[16] = { 0, 0, 11, 11, 0, 0, 7, 11, 7, 7, 15, 15, 8, 0, 15, 15 };
static const uint8_t ega_blue[16]  = { 0, 11, 0, 11, 0, 11, 0, 11, 7, 15, 0, 15, 8, 15, 0, 15 };

#define PALETTE_RED   ((volatile uint8_t *)0xd110)   // room palette: entries 16-31
#define PALETTE_GREEN ((volatile uint8_t *)0xd210)
#define PALETTE_BLUE  ((volatile uint8_t *)0xd310)

//-----------------------------------------------------------------------------------------------

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"
static void dma_fill(uint16_t count, uint8_t value, uint16_t dst, uint8_t dst_bank)
{
  dma_list[0] = DMA_FILL;
  dma_list[1] = (uint8_t)count;
  dma_list[2] = (uint8_t)(count >> 8);
  dma_list[3] = value;
  dma_list[4] = 0;
  dma_list[5] = 0;
  dma_list[6] = (uint8_t)dst;
  dma_list[7] = (uint8_t)(dst >> 8);
  dma_list[8] = dst_bank;
  dma_list[9] = 0;
  dma_list[10] = 0;
  dma_list[11] = 0;
  dma_trigger(dma_list);
}

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"
/** @brief Resets the room palette (entries 16-31) to the text palette: the 16 colours of the engine. */
void gfx_reset_room_palette(void)
{
  for (uint8_t i = 0; i < 16; ++i) {
    PALETTE_RED[i]   = ega_red[i];
    PALETTE_GREEN[i] = ega_green[i];
    PALETTE_BLUE[i]  = ega_blue[i];
  }
}

/** @brief Copies colour src_idx of the text palette to colour dst_idx of a palette. Palette 14 is the room palette
 *  (RoomColor); the actor palettes belong to the cel decoder. */
void gfx_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx)
{
  if (dst_palette == 14) {
    objects_full_redraw = 1;                            // RoomColor: the original redraws everything
    PALETTE_RED[dst_idx & 15]   = ega_red[src_idx & 15];
    PALETTE_GREEN[dst_idx & 15] = ega_green[src_idx & 15];
    PALETTE_BLUE[dst_idx & 15]  = ega_blue[src_idx & 15];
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

/** Sets up the cache for a room of W strips: plane bases, empty strip table. */
static void cache_init(uint8_t strips)
{
  uint16_t plane_size = (uint16_t)strips * 128;

  room_strips = strips;
  cache_row_stride = (uint16_t)strips * 8;
  for (uint8_t p = 0; p < 4; ++p) {
    cache_bank[p] = gfx_bank_cache;
    cache_base[p] = plane_size * p;
  }
  cache_bank[4] = gfx_bank_cache + 1;
  cache_base[4] = 0;
  for (uint16_t i = 0; i < (MAX_STRIPS + 1) * ENTRY_SIZE; ++i) {
    strip_table[i] = 0;
  }
}

/** Cell column s of plane p (0-3 image, 4 mask) of the cache gets the 128 bytes of LIN + 128 p / MLIN. */
static void cache_put(uint8_t plane, uint8_t strip, uint16_t work_src)
{
  gfx_dma_copy(8 | (16 << 8), work_src, gfx_bank_decode, cache_base[plane] + ((uint16_t)strip << 3), cache_bank[plane],
           DMA_DST_MODULO, cache_row_stride - 7);
}

/** Decodes the image of strip s into LIN (the four planes, 128 bytes each), from the RLE in the heap. seeded: the work
 *  area holds the strip to the left (a keep run in column 0). The entry of strip s is complete, that of the next strip
 *  gets its offset and run state. */
static void decode_image_strip_to_lin(uint8_t strip, uint8_t seeded)
{
  uint8_t *entry = &strip_table[(uint16_t)strip * ENTRY_SIZE];
  uint16_t offset = (uint16_t)entry[0] | ((uint16_t)entry[1] << 8);

  gfx_dma_copy(SRCMAX, image_card + offset, gfx_bank_heap, WORK_SRCBUF, gfx_bank_decode, 0, 0);
  strip_image_limit = 128;
  strip_decode_image(seeded, entry);
  strip_gather();
}

/** Decodes the image of strip s into its cache cells. build: the table entry of the next strip is not yet known: copy
 *  the most a strip can need. */
static void decode_image_strip(uint8_t strip, uint8_t seeded)
{
  decode_image_strip_to_lin(strip, seeded);
  // the object images over the room's are stamped into the cache afterwards (gfx_obj.c)
  for (uint8_t p = 0; p < 4; ++p) {
    cache_put(p, strip, WORK_LIN + 128 * p);
  }
}

static void decode_mask_strip(uint8_t strip)
{
  uint8_t *entry = &strip_table[(uint16_t)strip * ENTRY_SIZE];
  uint16_t offset = (uint16_t)entry[4] | ((uint16_t)entry[5] << 8);

  gfx_dma_copy(MSRCMAX, mask_card + offset, gfx_bank_heap, WORK_MSRC, gfx_bank_decode, 0, 0);
  strip_mask_limit = 128;
  strip_decode_mask(entry);
  cache_put(4, strip, WORK_MLIN);
  mask_rows_lo[strip] = (uint8_t)strip_mask_rows;
  mask_rows_hi[strip] = (uint8_t)(strip_mask_rows >> 8);
}

/** Strip s of the room cache as the room has it, no objects: image and mask decoded again from the table
 *  entry. A strip whose column 0 keeps the pixels of the strip to its left (entry flag) needs that one decoded first. */
void gfx_strip_restore(uint8_t strip)
{
  uint8_t first = strip;

  while (first != 0 && strip_table[(uint16_t)first * ENTRY_SIZE + 7] != 0) {
    --first;
  }
  while (first != strip) {
    decode_image_strip_to_lin(first, first != 0);
    ++first;
  }
  decode_image_strip(strip, strip != 0);
  decode_mask_strip(strip);
}

/** The pixel rows of the decode work area get the room strip s (clean, decoded as gfx_strip_restore does), moved up by y
 *  cell rows: rows 0.. are the pixel rows y * 8.. of the room, so a keep run in column 0 of an object image at y takes
 *  its left neighbour (bit 0 of the rows, strip.s k0). */
void gfx_work_seed_left(uint8_t strip, uint8_t y)
{
  uint8_t first = strip;

  while (first != 0 && strip_table[(uint16_t)first * ENTRY_SIZE + 7] != 0) {
    --first;
  }
  for (; first != strip; ++first) {
    decode_image_strip_to_lin(first, first != 0);
  }
  decode_image_strip_to_lin(strip, strip != 0);
  if (y != 0) {                                      // a page holds two rows: 4 pages a cell row
    gfx_dma_copy((uint16_t)(16 - y) << 10, (uint16_t)y << 10, gfx_bank_decode, 0, gfx_bank_decode, 0, 0);
  }
}

/** The pixel rows of the decode work area to 0 (colour 0 for a keep run in column 0 of an object image, strip.s). A FILL
 *  is not exact when suspended (no INT): parts of 512 bytes (3.7 lines with the planes on), one plain job
 *  each, so a raster handler waits at most one part. */
void gfx_work_clear(void)
{
  dma_list[0] = DMA_FILL;
  dma_list[1] = 0;
  dma_list[2] = WORK_CLEAR_PART >> 8;
  dma_list[3] = 0;
  dma_list[4] = 0;
  dma_list[5] = 0;
  dma_list[6] = 0;
  dma_list[8] = gfx_bank_decode;
  dma_list[9] = 0;
  dma_list[10] = 0;
  dma_list[11] = 0;
  for (uint8_t page = 0; page < WORK_CLEAR_SIZE >> 8; page += WORK_CLEAR_PART >> 8) {
    if (page == (WORK_CLEAR_SIZE >> 8) - 1) {
      dma_list[2] = 1;                 // the last part: page $42 alone
    }
    dma_list[7] = page;
    dma_direct(dma_list);
  }
}

/** The mask column of strip s in the cache changed (object masks stamped): its cell rows with mask bits again. */
void gfx_strip_mask_update(uint8_t strip)
{
  gfx_dma_copy(8 | (16 << 8), cache_base[4] + ((uint16_t)strip << 3), cache_bank[4], WORK_MLIN, gfx_bank_decode,
               DMA_SRC_MODULO, cache_row_stride - 7);
  strip_mask_cells();
  mask_rows_lo[strip] = (uint8_t)strip_mask_rows;
  mask_rows_hi[strip] = (uint8_t)(strip_mask_rows >> 8);
}

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"
/**
  * @brief Decodes a room background image and stores it in the room cache.
  *
  * All strips in table order: each decode leaves the table entry of the next one (RLE offset, the run that crosses
  * into it). The image RLE lies in the resource heap in the REC.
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
  objects_room_start();
  for (uint8_t s = 0; s < strips; ++s) {
    decode_image_strip(s, s != 0);
  }
}

/**
  * @brief Decodes the mask data after the background image into the mask plane of the room cache.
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
  mask_card = ((uint16_t)room_res_slot << 8) + bg_masking_offset;
  for (uint8_t s = 0; s < (uint8_t)(width >> 3); ++s) {
    decode_mask_strip(s);
  }
}

/**
  * @brief Clears the background image: room 0 ("the void") shows black.
  *
  * Code section: code_main
  */
void gfx_clear_bg_image(void)
{
  room_strips = 0;
  objects_room_start();
}

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"
/** Address of plane p's slot in the VIC window for the buffer drawn: $4000/$6000, $8000/$a000. */
static uint16_t plane_slot(uint8_t plane)
{
  return (draw_buffer ? 0x8000U : 0x4000U) + (plane >> 1) * 0x2000U;
}

/**
  * @brief Draws the current room's background image to the back buffer.
  *
  * The strips of the window camera_x - 20 .. camera_x + 19 from the room cache, per plane and cell row one COPY of
  * 320 bytes, a job of fixed size: one INT job each (dma_run_whole), not the cutter. The back
  * buffer is the plane set that is not shown: if a flip is still pending (line 252), wait for it.
  * The lights are the object unit's.
  *
  * @param lights If non-zero, the room is drawn with lights on.
  *
  * Code section: code_gfx
  */
void gfx_draw_bg(uint8_t lights)
{
  objects_begin_pass(lights);
  while (display_flip_request) {
  }
  draw_buffer = display_shown_buffer ^ 1;
  if (room_strips == 0) {
    for (uint8_t p = 0; p < 4; ++p) {
      dma_fill(5120, 0, plane_slot(p) + ROOM_OFFSET, (p & 1) ? gfx_bank_win_b : gfx_bank_win_a);
    }
    return;
  }
  uint16_t left = (uint16_t)(camera_x - 20) << 3;       // byte offset of the window's first cell in a cell row
  dma_list[0] = DMA_COPY;                                // dma_run_whole leaves a plain COPY
  dma_list[9] = 0;
  dma_list[10] = 0;
  dma_list[11] = 0;
  for (uint8_t p = 0; p < 4; ++p) {
    uint8_t bank = cache_bank[p];
    uint16_t src = cache_base[p] + left;
    uint16_t dst = plane_slot(p) + ROOM_OFFSET;
    dma_list[8] = (p & 1) ? gfx_bank_win_b : gfx_bank_win_a;
    dma_list[5] = bank;
    for (uint8_t cell_row = 0; cell_row < 16; ++cell_row) {
      dma_list[1] = (uint8_t)320;                        // count and addresses: a repair changes them (dma.s)
      dma_list[2] = (uint8_t)(320 >> 8);
      dma_list[3] = (uint8_t)src;
      dma_list[4] = (uint8_t)(src >> 8);
      dma_list[6] = (uint8_t)dst;
      dma_list[7] = (uint8_t)(dst >> 8);
      dma_run_whole(dma_list);
      src += cache_row_stride;
      dst += 320;
    }
  }
}

/** Strip s of the room cache into the back buffer, if it is in the window: the strip changed after gfx_draw_bg copied the
 *  window (objects stamped). A COPY gathers its 16 cells from the cache into LIN, another scatters them. */
void gfx_strip_show(uint8_t strip)
{
  uint8_t column = (uint8_t)(strip - (uint8_t)(camera_x - 20));

  if (room_strips == 0 || column >= 40) {
    return;
  }
  while (display_flip_request) {
  }
  draw_buffer = display_shown_buffer ^ 1;
  for (uint8_t p = 0; p < 4; ++p) {
    gfx_dma_copy(8 | (16 << 8), cache_base[p] + ((uint16_t)strip << 3), cache_bank[p], WORK_LIN + 128 * p,
                 gfx_bank_decode, DMA_SRC_MODULO, cache_row_stride - 7);
    gfx_dma_copy(8 | (16 << 8), WORK_LIN + 128 * p, gfx_bank_decode,
                 plane_slot(p) + ROOM_OFFSET + ((uint16_t)column << 3), (p & 1) ? gfx_bank_win_b : gfx_bank_win_a,
                 DMA_DST_MODULO, 320 - 7);
  }
}

/**
  * @brief Shows the back buffer: asks for the flip, which the line 252 handler does (irq.s).
  *
  * Code section: code_gfx
  */
void gfx_update_main_screen(void)
{
  display_flip_request = 1;
}
