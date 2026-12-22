/* MEGASPUTM on the C65: object images and object masks of the gfx unit.
 *
 * Replaces gfx_set_object_image and gfx_draw_object of gfx.c (which draw char screens and RRB sprites) behind gfx.h.
 * An object image is decoded once per room, when it is first drawn: its RLE (runs cut at the column ends and the column
 * padded to the 128 rows of the strip decoder, strip.s) goes through the strip decoder, a strip at a time, and the four
 * planes of every strip are kept in a REC block; the object mask (gfx.c:1983 decode_object_mask_column: same RLE, behind
 * the image, runs across columns of h * 8 rows) in the same block, plain bytes, column after column.
 *
 * The room cache (gfx_bg.c) is the canvas: the room and the stamped objects, no actors. A stamp copies the object's
 * columns over the cells of the strips it covers (per plane one modulo COPY) and overwrites the mask (no OR).
 * - redraw_screen (vm.c:1754): gfx_draw_bg starts a pass, gfx_draw_object collects the visible objects in the order
 *   the C draws them, gfx_end_redraw (our one line in redraw_screen) makes the canvas: a full redraw (room entry,
 *   lights, room colour, a camera step of more than one strip) decodes again every strip that holds stamps and
 *   those under the objects; else only the strips of the objects that came, went or moved. Those strips are decoded
 *   clean, the objects of the pass stamped over them in draw order, and the strips copied into the back buffer.
 * - vm_draw_object (vm.c:1172, also at a new place): gfx_draw_object outside a pass stamps over the canvas as it is:
 *   copies at other places stay.
 */
#include "gfx.h"
#include "c65/gfx_c65.h"
#include "error.h"
#include "map.h"
#include "memory.h"
#include "vm.h"
#include <stdint.h>

#define OBJECTS_SIZE  0xc000U        // the REC block rec_objects (c65-sputm.scm)
#define NONE          0xff           // no place
#define FLAG_STAMPED  1              // strip_flags: the strip holds stamps
#define FLAG_RESTORE  2              // decode the strip again (stamps to remove), when it is in the window
#define FLAG_ADD      4              // an object came over the strip
#define PLACED_ON     0x80           // placed_y: the object is in the picture

void gfx_end_redraw(void);
void gfx_object_state_changed(uint8_t local_id);

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"

uint8_t objects_full_redraw;         // set by the room entry and the room colour: the next pass is a full redraw
uint8_t canvas_generation;           // incremented whenever the canvas (room cache) changed
static uint8_t pass_active;          // between gfx_draw_bg and gfx_end_redraw
static uint8_t pass_full;
static uint8_t last_camera;
static uint8_t last_lights;
#ifdef IRQ_LATE_CHECK
extern uint8_t object_keep0_last;    // irq.s (zdata, the host reads it): the last object of this room whose image has a keep run in column 0 (local id) ...
extern uint8_t object_keep0_count;   // ... and how many (development build)
#endif
static uint8_t object_count;         // objects registered in the room
static uint16_t block_next;          // next free byte in the objects area
static uint8_t object_width[MAX_OBJECTS];
static uint8_t object_height[MAX_OBJECTS];
static uint16_t object_card[MAX_OBJECTS];     // heap card offset of the image RLE
static uint16_t object_block[MAX_OBJECTS];    // offset of its decoded image (w * h * 32 bytes), then its mask (w * h * 8)
static uint8_t object_decoded[MAX_OBJECTS];
static uint8_t placed_x[MAX_OBJECTS];         // the last place the object was drawn at (NONE: never) ...
static uint8_t placed_y[MAX_OBJECTS];         // ... its y, and bit 7: it is in the picture (the last pass or draw made it)
static uint8_t drawn_x[MAX_OBJECTS];          // where the running pass draws it
static uint8_t drawn_y[MAX_OBJECTS];
static uint8_t draw_order[MAX_OBJECTS];       // the objects of the pass in the order they were drawn
static uint8_t draw_count;
static uint8_t strip_flags[MAX_STRIPS];
static uint8_t object_entry[16];              // table entry for the decoders (strip.s): the image and mask state

//-----------------------------------------------------------------------------------------------

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"

/** A new room: no objects registered, nothing stamped, the next pass is a full redraw. */
void objects_room_start(void)
{
#ifdef IRQ_LATE_CHECK
  object_keep0_last = NONE;
  object_keep0_count = 0;
#endif
  object_count = 0;
  block_next = 0;
  draw_count = 0;
  pass_active = 0;
  objects_full_redraw = 1;
  for (uint8_t i = 0; i < MAX_OBJECTS; ++i) {
    object_decoded[i] = 0;
    placed_x[i] = NONE;
    placed_y[i] = 0;
    drawn_x[i] = NONE;
  }
  for (uint8_t s = 0; s < MAX_STRIPS; ++s) {
    strip_flags[s] = 0;
  }
}

/**
  * @brief Registers an object image (read_objects, vm.c:1701); decoded on its first draw.
  *
  * @param src The encoded image data in the room resource (a flat heap address, memory.h RESOURCE_BASE).
  * @param width Width of the object image in characters.
  * @param height Height of the object image in characters.
  *
  * Code section: code_main
  */
void gfx_set_object_image(uint8_t __huge *src, uint8_t width, uint8_t height)
{
  if (object_count < MAX_OBJECTS) {
    object_width[object_count] = width;
    object_height[object_count] = height;
    object_card[object_count] = (uint16_t)((uint32_t)src - RESOURCE_BASE);
    ++object_count;
  }
}

/** Decodes the image and the mask of an object into the objects area. In code_main: the gfx bank is full (it runs only
 *  from the gfx unit, with the bank mapped). */
static void object_decode(uint8_t id, uint8_t x, uint8_t y)
{
  uint8_t width = object_width[id];
  uint8_t height = object_height[id];
  uint8_t rows = height << 3;
  uint16_t cells = (uint16_t)width * height;
  uint16_t base;
  uint16_t mask_base;
  uint16_t mask_card;

  if (height > 16) {
    fatal_error(ERR_OBJECT_TOO_LARGE);
  }
  if (cells > OBJECTS_SIZE / 40 || cells * 40 > OBJECTS_SIZE - block_next) {
    fatal_error(ERR_GFXMEM_ALLOC_FAILED);
  }
  base = gfx_addr_objects + block_next;
  mask_base = base + cells * 32;
  object_block[id] = block_next;
  block_next += cells * 40;
  object_decoded[id] = 1;

  gfx_dma_copy(WORK_RAW_SIZE, object_card[id], gfx_bank_heap, WORK_RAW, gfx_bank_decode, 0, 0);
  strip_clear_rows(rows);                            // a keep run in column 0 takes colour 0 (ScummVM; the original: the room pixel left)
  strip_pad_start(rows);
  strip_image_limit = rows;                          // the rows below stay the keep pad: not decoded, not gathered
  for (uint8_t i = 0; i < 16; ++i) {
    object_entry[i] = 0;
  }
  for (uint8_t strip = 0; strip < width; ++strip) {
    strip_pad_strip();
    if (strip_pad_status) {
      fatal_error(ERR_OBJECT_TOO_LARGE);
    }
    strip_decode_image(strip != 0, object_entry);
#ifdef IRQ_LATE_CHECK
    if (strip == 0 && object_entry[7]) {             // development build: column 0 has a keep run (strip.s k0)
      object_keep0_last = id;
      ++object_keep0_count;
    }
#endif
    strip_gather();
    for (uint8_t p = 0; p < 4; ++p) {
      uint16_t work = WORK_LIN + 128 * p;
      uint16_t dst = base + ((uint16_t)strip * 4 + p) * rows;

      gfx_dma_copy(rows, work, gfx_bank_decode, dst, gfx_bank_objects, 0, 0);
    }
  }
  strip_image_limit = 128;
  mask_card = object_card[id] + strip_pad_used;      // the mask RLE follows the image RLE
  strip_mask_limit = rows;
  for (uint8_t column = 0; column < width; ++column) {
    uint16_t entry_offset = object_entry[5];
    uint16_t src;
    uint16_t dst;

    entry_offset = (entry_offset << 8) | object_entry[4];
    src = mask_card + entry_offset;
    gfx_dma_copy(MSRCMAX, src, gfx_bank_heap, WORK_MSRC, gfx_bank_decode, 0, 0);
    strip_decode_mask(object_entry);
    dst = mask_base + (uint16_t)column * rows;
    gfx_dma_copy(rows, WORK_MLIN, gfx_bank_decode, dst, gfx_bank_objects, 0, 0);
    object_entry[4] = object_entry[12];
    object_entry[5] = object_entry[13];
    object_entry[6] = object_entry[14];
  }
}

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"

/** Column c of object id over the cells of strip s of the cache, its top at cell row y: image planes and mask. */
static void stamp_column(uint8_t id, uint8_t column, uint8_t strip, uint8_t y)
{
  uint8_t cells = object_height[id];
  uint8_t rows = cells << 3;
  uint16_t src = gfx_addr_objects + object_block[id] + (uint16_t)column * 4 * rows;
  uint16_t offset = ((uint16_t)strip << 3) + (uint16_t)y * cache_row_stride;

  if (y >= 16) {
    return;
  }
  if (y + cells > 16) {
    cells = 16 - y;                                  // the rest is below the picture
  }
  uint16_t count = 8 | ((uint16_t)cells << 8);
  uint16_t modulo = cache_row_stride - 7;
  uint16_t dst;
  uint16_t mask_offset;

  for (uint8_t p = 0; p < 4; ++p) {
    uint16_t plane_src = src + p * rows;

    dst = cache_base[p] + offset;
    gfx_dma_copy(count, plane_src, gfx_bank_objects, dst, cache_bank[p], DMA_DST_MODULO, modulo);
  }
  mask_offset = (uint16_t)object_width[id] * object_height[id] * 32;
  src = gfx_addr_objects + object_block[id] + mask_offset + (uint16_t)column * rows;
  dst = cache_base[4] + offset;
  gfx_dma_copy(count, src, gfx_bank_objects, dst, cache_bank[4], DMA_DST_MODULO, modulo);
}

/** The object of the pass is not in the picture at that place yet. */
static uint8_t object_is_new(uint8_t id)
{
  return placed_x[id] != drawn_x[id] || placed_y[id] != (drawn_y[id] | PLACED_ON);
}

/** Strip s is made again: decoded clean if restore, the objects of the pass stamped over it in draw order, shown. Without
 *  restore the strip keeps what it has: the stamping starts at the first object that is new over it (the ones before it are
 *  as they were, the ones after it go over it again in the same order). */
static void strip_refresh(uint8_t strip, uint8_t restore)
{
  uint8_t stamped = restore ? 0 : (strip_flags[strip] & FLAG_STAMPED);
  uint8_t k = 0;

  if (restore) {
    gfx_strip_restore(strip);
  }
  for (; k < draw_count; ++k) {
    uint8_t id = draw_order[k];
    uint8_t column = strip - drawn_x[id];            // (a cast inside a comparison is lost by cc6502: a variable)

    if (column < object_width[id] && (restore || object_is_new(id))) {
      break;                                         // the first one over the strip (new ones, if it is not decoded again)
    }
  }
  for (; k < draw_count; ++k) {
    uint8_t id = draw_order[k];
    uint8_t column = (uint8_t)(strip - drawn_x[id]);

    if (column < object_width[id]) {
      stamp_column(id, column, strip, drawn_y[id]);
      stamped = FLAG_STAMPED;
    }
  }
  if (stamped) {
    gfx_strip_mask_update(strip);
  }
  strip_flags[strip] = stamped;
  if (!pass_full) {
    gfx_strip_show(strip);                           // a full redraw copies the window once (gfx_end_redraw)
  }
}

/** The strips of object id at x get a flag. */
static void mark_strips(uint8_t id, uint8_t x, uint8_t flag)
{
  uint8_t end = x + object_width[id];

  if (end > room_strips) {
    end = room_strips;
  }
  for (uint8_t s = x; s < end; ++s) {
    strip_flags[s] |= flag;
  }
}

/** The pass is a full redraw: gfx_end_redraw copies the window. */
uint8_t objects_pass_is_full(void)
{
  return pass_active && pass_full;
}

/** Starts a pass (gfx_draw_bg): decides full redraw or changes only. */
void objects_begin_pass(uint8_t lights)
{
  uint8_t camera = (uint8_t)camera_x;
  uint8_t step = camera - last_camera + 1;           // 0-2: no camera move, one strip left or right

  num_objects_drawn = 0;
  pass_active = 0;
  if (room_strips == 0) {
    return;
  }
  pass_full = objects_full_redraw || lights != last_lights || step > 2;
  objects_full_redraw = 0;
  last_lights = lights;
  last_camera = camera;
  draw_count = 0;
  pass_active = 1;
}

/**
  * @brief Draws an object (vm.c:1172, and redraw_screen's loop).
  *
  * In a pass (after gfx_draw_bg): the object is collected, the canvas is made by gfx_end_redraw. Else it is stamped
  * over the canvas as it is, at x, y (cell rows); copies at its other places stay.
  *
  * @param local_id The local object ID (0-based position in the room's objects list)
  * @param x The x position of the object in characters.
  * @param y The y position of the object in characters.
  * @param screen_x The screen x position of the object in characters (not needed: the cache is the room wide).
  *
  * Code section: code_gfx
  */
void gfx_draw_object(uint8_t local_id, uint8_t x, uint8_t y, int8_t screen_x)
{
  (void)screen_x;
  if (object_width[local_id] == 0 || object_height[local_id] == 0) {
    fatal_error(ERR_DRAW_EMPTY_OBJ);
  }
  ++num_objects_drawn;
  if (room_strips == 0) {
    return;
  }
  if (pass_active) {
    drawn_x[local_id] = x;
    drawn_y[local_id] = y;
    draw_order[draw_count] = local_id;
    ++draw_count;
    return;
  }
  if (!object_decoded[local_id]) {
    object_decode(local_id, x, y);
  }
  for (uint8_t column = 0; column < object_width[local_id]; ++column) {
    uint8_t strip = x + column;

    if (strip >= room_strips) {
      break;
    }
    stamp_column(local_id, column, strip, y);
    strip_flags[strip] |= FLAG_STAMPED;
    gfx_strip_mask_update(strip);
    gfx_strip_show(strip);
  }
  if (!(placed_y[local_id] & PLACED_ON)) {
    placed_x[local_id] = x;                          // its last place, for the state change; the passes do not know the copy
    placed_y[local_id] = y;
  }
  ++canvas_generation;
}

/**
  * @brief An object's state was set or cleared (state-of, script.c), whether or not it changed: the strips of its last
  * place are decoded again by the next pass, with the objects that are on stamped over them. The original does this for
  * every state change: the intro clears the bed a second time to wipe the copies of Annie it drew over it.
  *
  * @param local_id The local object ID.
  *
  * Code section: code_gfx
  */
void gfx_object_state_changed(uint8_t local_id)
{
  if (room_strips != 0 && local_id < object_count && placed_x[local_id] != NONE) {
    mark_strips(local_id, placed_x[local_id], FLAG_RESTORE);
  }
}

/**
  * @brief The end of redraw_screen's objects (our line in vm.c): makes the canvas of the pass.
  *
  * Code section: code_gfx
  */
void gfx_end_redraw(void)
{
  if (!pass_active) {
    return;
  }
  pass_active = 0;
  for (uint8_t k = 0; k < draw_count; ++k) {
    uint8_t id = draw_order[k];

    if (!object_decoded[id]) {
      object_decode(id, drawn_x[id], drawn_y[id]);   // before a strip: the decoders share the work area
    }
  }
  if (pass_full) {
    for (uint8_t s = 0; s < room_strips; ++s) {
      if (strip_flags[s] & FLAG_STAMPED) {
        strip_flags[s] |= FLAG_RESTORE;              // copies vanish
      }
    }
    for (uint8_t id = 0; id < object_count; ++id) {
      placed_y[id] &= ~PLACED_ON;                    // none is in the picture: they are drawn again
    }
  }
  for (uint8_t id = 0; id < object_count; ++id) {
    uint8_t now = drawn_x[id];
    uint8_t then = (placed_y[id] & PLACED_ON) ? placed_x[id] : NONE;

    if (now != then || (now != NONE && object_is_new(id))) {
      if (then != NONE) {
        mark_strips(id, then, FLAG_RESTORE);         // went or moved: its strips as they were
      }
      if (now != NONE) {
        mark_strips(id, now, FLAG_ADD);              // came or moved: the strips it covers
      }
    }
  }
  uint8_t left = (uint8_t)(camera_x - 20);
  for (uint8_t s = 0; s < room_strips; ++s) {
    uint8_t flags = strip_flags[s];

    if (flags & (FLAG_RESTORE | FLAG_ADD)) {
      uint8_t column = s - left;                     // the strip's place in the window, 40 or more: out of view

      if ((flags & FLAG_RESTORE) && !pass_full && column >= 40) {
        continue;                                    // out of view: decoded when it comes back (no decode during a scroll)
      }
      strip_refresh(s, flags & FLAG_RESTORE);
    }
  }
  for (uint8_t id = 0; id < object_count; ++id) {
    if (drawn_x[id] != NONE) {
      placed_x[id] = drawn_x[id];
      placed_y[id] = drawn_y[id] | PLACED_ON;
    }
    else {
      placed_y[id] &= ~PLACED_ON;                    // out of the picture, its last place stays known
    }
    drawn_x[id] = NONE;
  }
  if (pass_full) {
    gfx_window_copy();                               // the canvas is built: shown at once, never half
  }
  draw_count = 0;
  ++canvas_generation;
}

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"

/** A lights op (script.c): the next pass is a full redraw, whether or not the value changed. */
void fwd_gfx_lights(void)
{
  objects_full_redraw = 1;
}

void fwd_gfx_object_state_changed(uint8_t local_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_GFX
  gfx_object_state_changed(local_id);
}
