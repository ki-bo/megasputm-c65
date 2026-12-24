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
 *   lights, room colour, a camera step of more than one strip) makes every strip in the window that holds stamps again;
 *   else only the strips of the objects that came, went or moved. Those strips are decoded clean and the objects of the
 *   pass stamped over them in draw order.
 * - vm_draw_object (vm.c:1137, also at a new place): gfx_draw_object outside a pass queues the object. The next
 *   gfx_end_redraw stamps the queue on top of all, with the final camera; images left at other places stay as copies
 *   (FLAG_LOOSE) until their strip is made again: by a state op on an object whose last place covers it, when it leaves the
 *   window, or by a full redraw.
 * A new room starts with every strip marked FLAG_RESTORE: none is decoded yet. The pass makes those in the window as any other
 * strip to restore; gfx_decode_ahead makes the others, one a call, while the main loop waits.
 * The rules of the queue and the strip flags are checked in development builds (pass_check).
 * No plane set is written here: a strip that changed is marked for both sets (canvas_stale), the picture unit copies it
 * to the display (gfx_picture.c).
 */
#include "gfx.h"
#include "c65/gfx_c65.h"
#include "error.h"
#include "map.h"
#include "memory.h"
#include "vm.h"
#include <stdint.h>

#define BLOCKS_END    0xffffU        // the objects area ends with its bank (rec_objects, c65-sputm.scm)
#define OBJECT_CELLS  1638           // the most cells it can hold, 40 bytes each (a number: cc6502 takes 0xffffU / 40 as -1 / 40 = 0)
#define NONE          0xff           // no place
#define FLAG_STAMPED  1              // strip_flags: the strip holds stamps
#define FLAG_RESTORE  2              // make the strip again (stamps to remove), when it is in the window; only with STAMPED
#define FLAG_ADD      4              // an object came over the strip
#define FLAG_LOOSE    8              // it holds a stamp of the queue or an image left behind; only with STAMPED
#define FLAG_TOUCHED  16             // the queue stamped it in this pass
#define PLACED_ON     0x80           // placed_y: the object is in the picture
#define QUEUE_SIZE    16
#define WINDOW_STRIPS 40
#define CANVAS_ROWS   16

// display.s
extern volatile uint8_t display_flip_request;

void gfx_end_redraw(void);
void gfx_object_state_changed(uint8_t local_id);

#pragma clang section bss="zdata"
// in zdata: fwd_gfx_lights sets it with the script bank mapped, not ours
uint8_t objects_full_redraw;         // set by the room entry, lights op, room colour (REDRAW_*): the next pass is a full redraw

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"

static uint8_t pass_active;          // between gfx_draw_bg and gfx_end_redraw
static uint8_t pass_full;
static uint8_t last_camera;
static uint8_t last_lights;
#ifdef IRQ_LATE_CHECK
extern uint8_t object_keep0_last;    // irq.s (zdata, the host reads it): the last object of this room whose image has a keep run in column 0 (local id) ...
extern uint8_t object_keep0_count;   // ... and how many (development build)
#endif
static uint8_t object_count;         // objects registered in the room
static uint16_t block_next;          // next free byte of the objects area: its address in the bank gfx_bank_objects
static uint8_t object_width[MAX_OBJECTS];
static uint8_t object_height[MAX_OBJECTS];
static uint16_t object_card[MAX_OBJECTS];     // heap card offset of the image RLE
static uint16_t object_block[MAX_OBJECTS];    // address of its decoded image (w * h * 32 bytes), then its mask (w * h * 8)
static uint8_t object_decoded[MAX_OBJECTS];
static uint8_t placed_x[MAX_OBJECTS];         // the last place the object was drawn at (NONE: never) ...
static uint8_t placed_y[MAX_OBJECTS];         // ... its y, and bit 7: it is in the picture (the last pass or draw made it)
static uint8_t drawn_x[MAX_OBJECTS];          // where the running pass draws it
static uint8_t drawn_y[MAX_OBJECTS];
static uint8_t draw_order[MAX_OBJECTS];       // the objects of the pass in the order they were drawn
static uint8_t draw_count;
static uint8_t strip_flags[MAX_STRIPS];
static uint8_t loose_strips;                  // LOOSE_*, 0: no strip is LOOSE (saves the search in every pass)
#define LOOSE_ANY     1              // some strip is LOOSE
#define LOOSE_OUTSIDE 2              // perhaps one that is out of the window and not marked RESTORE yet
static uint8_t strips_marked;                 // 0: no strip in the window has RESTORE or ADD (saves the search)
static uint8_t queue[QUEUE_SIZE];             // the objects of drawObject since the last pass, each once, in their order ...
static uint8_t strips_waiting;                // 0: no strip out of the window is to be restored (saves gfx_decode_ahead's search)
static uint8_t queue_count;                   // ... at placed_x, placed_y
static uint8_t object_entry[16];              // table entry for the decoders (strip.s): the image and mask state
static uint8_t canvas_colour[16];             // the room palette in the pixels of the canvas and of the object blocks ...
static uint8_t canvas_coloured;               // ... 1: it changes a colour

//-----------------------------------------------------------------------------------------------

/** Nothing decoded is of use any more: every strip is to be made again, every object decoded at its next draw. */
static void canvas_forget(void)
{
  block_next = gfx_addr_objects;
  if (room_strips <= MASK_BEHIND_STRIPS) {
    block_next = 0;                                  // the mask plane is not in this bank: the objects have all of it
  }
  loose_strips = 0;
  for (uint8_t i = 0; i < MAX_OBJECTS; ++i) {
    object_decoded[i] = 0;
  }
  for (uint8_t s = 0; s < MAX_STRIPS; ++s) {
    strip_flags[s] = FLAG_STAMPED | FLAG_RESTORE;    // not decoded: made as a strip with stamps to remove
  }
}

/** A new room (room_strips is set): no objects registered, nothing stamped, the next pass is a full redraw. */
void objects_room_start(void)
{
#ifdef IRQ_LATE_CHECK
  object_keep0_last = NONE;
  object_keep0_count = 0;
#endif
  object_count = 0;
  draw_count = 0;
  queue_count = 0;
  pass_active = 0;
  objects_full_redraw = REDRAW_ALL | REDRAW_COLOURS;
  canvas_forget();
  for (uint8_t i = 0; i < MAX_OBJECTS; ++i) {
    placed_x[i] = NONE;
    placed_y[i] = 0;
    drawn_x[i] = NONE;
  }
}

/**
  * @brief Registers an object image (read_objects, vm.c:1701); decoded on its first draw.
  *
  * @param src The encoded image data in the room resource (a flat heap address, memory.h RESOURCE_BASE).
  * @param width Width of the object image in characters.
  * @param height Height of the object image in characters.
  *
  * Code section: code_gfx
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

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"

/** Decodes the image and the mask of an object into the objects area. In code_main: it was too large for the gfx bank (it
 *  runs only from the gfx unit, with the bank mapped). */
static void object_decode(uint8_t id)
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
  if (cells > OBJECT_CELLS || cells * 40 > BLOCKS_END - block_next) {
    fatal_error(ERR_GFXMEM_ALLOC_FAILED);
  }
  base = block_next;
  mask_base = base + cells * 32;
  object_block[id] = base;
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
  uint16_t src = object_block[id] + (uint16_t)column * 4 * rows;
  uint16_t offset = ((uint16_t)strip << 3) + (uint16_t)y * cache_row_stride;

  CANVAS_GUARD();
  if (y >= 16) {
    return;
  }
  if (y + cells > 16) {
    cells = 16 - y;                                  // the rest is below the picture
  }
  uint16_t count = 8 | ((uint16_t)cells << 8);
  uint16_t modulo = cache_row_stride - 7;
  uint16_t mask_offset;

  dma_series_list.command = DMA_COPY;
  dma_series_list.count = count;
  dma_series_list.src = src;
  dma_series_list.src_bank = gfx_bank_objects;
  dma_series_list.dst = offset;                      // cache_base[0] is 0; the planes 0-3 are in one bank
  dma_series_list.dst_bank = cache_bank[0];
  dma_series_list.command_hi = DMA_DST_MODULO;
  dma_series_list.modulo = modulo;
  dma_series_step_src = rows;
  dma_series_step_dst = cache_base[1];               // the size of a plane
  dma_series(4);
  mask_offset = (uint16_t)object_width[id] * object_height[id] * 32;
  dma_series_list.src = object_block[id] + mask_offset + (uint16_t)column * rows;
  dma_series_list.dst = cache_base[4] + offset;
  dma_series_list.dst_bank = cache_bank[4];
  dma_series(1);
}

/** Strip s of the canvas changed: both plane sets have to copy it (gfx_picture_begin), the rows of canvas_changed_rows. */
static void canvas_changed(uint8_t strip)
{
  canvas_stale[strip] = 3;
}

/** The changes of the canvas are in the cell rows top..bottom, for both plane sets with those before. */
static void canvas_changed_rows(uint8_t top, uint8_t bottom)
{
  for (uint8_t set = 0; set < 2; ++set) {
    if (top < stale_top[set]) {
      stale_top[set] = top;
    }
    if (bottom > stale_bottom[set]) {
      stale_bottom[set] = bottom;
    }
  }
}

/** The object of the pass is not in the picture at that place yet. */
static uint8_t object_is_new(uint8_t id)
{
  return placed_x[id] != drawn_x[id] || placed_y[id] != (drawn_y[id] | PLACED_ON);
}

/** Strip s is made again: decoded clean if restore, the objects of the pass stamped over it in draw order. Without
 *  restore the strip keeps what it has: the stamping starts at the first object that is new over it (the ones before it are
 *  as they were, the ones after it go over it again in the same order). */
static void strip_refresh(uint8_t strip, uint8_t restore)
{
  uint8_t flags = restore ? 0 : (strip_flags[strip] & (FLAG_STAMPED | FLAG_LOOSE));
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
      flags |= FLAG_STAMPED;
    }
  }
  if (flags) {
    gfx_strip_mask_update(strip);
  }
  strip_flags[strip] = flags;
  canvas_changed(strip);
  canvas_changed_rows(0, CANVAS_ROWS - 1);
}

/** The strips of object id at x that have the flags `need` get a flag. */
static void mark_strips(uint8_t id, uint8_t x, uint8_t need, uint8_t flag)
{
  uint8_t end = x + object_width[id];

  if (end > room_strips) {
    end = room_strips;
  }
  for (uint8_t s = x; s < end; ++s) {
    uint8_t flags = strip_flags[s];

    if ((flags & need) == need) {
      strip_flags[s] = flags | flag;
    }
  }
  if (flag & FLAG_LOOSE) {
    loose_strips = LOOSE_ANY | LOOSE_OUTSIDE;
  }
  else {
    strips_marked = 1;
  }
}

/** Takes entry k out of the queue. */
static void queue_remove(uint8_t k)
{
  --queue_count;
  for (; k < queue_count; ++k) {
    uint8_t next = k + 1;

    queue[k] = queue[next];
  }
}

/** Empties the queue: the next pass sees its objects come and stamps them in their turn, as visible objects. An image that
 *  was at the place before is a copy now: if the object is switched off as well, no pass sees it go. */
static void queue_drop(void)
{
  for (uint8_t k = 0; k < queue_count; ++k) {
    uint8_t id = queue[k];

    mark_strips(id, placed_x[id], FLAG_STAMPED, FLAG_LOOSE);
    placed_y[id] &= ~PLACED_ON;
  }
  queue_count = 0;
}

/** A drawObject: the object goes to the end of the queue, x, y is its place now. */
static void queue_object(uint8_t id, uint8_t x, uint8_t y)
{
  uint8_t old_x = placed_x[id];
  uint8_t old_y = placed_y[id] & ~PLACED_ON;

  for (uint8_t k = 0; k < queue_count; ++k) {
    if (queue[k] == id) {
      queue_remove(k);                               // stamped once, at its later turn
      break;
    }
  }
  if (queue_count == QUEUE_SIZE) {
    queue_drop();
    objects_full_redraw |= REDRAW_ALL;
  }
  if (old_x != NONE && (old_x != x || old_y != y)) {
    mark_strips(id, old_x, FLAG_STAMPED, FLAG_LOOSE);     // the image there is a copy now
  }
  placed_x[id] = x;
  placed_y[id] = y | PLACED_ON;
  queue[queue_count] = id;
  ++queue_count;
}

/** An object of the queue has the place and size of object id: it covers all its pixels and mask cells. */
static uint8_t queue_covers(uint8_t id)
{
  for (uint8_t k = 0; k < queue_count; ++k) {
    uint8_t other = queue[k];

    if (placed_x[other] == placed_x[id] && placed_y[other] == placed_y[id] &&
        object_width[other] == object_width[id] && object_height[other] == object_height[id]) {
      return 1;
    }
  }
  return 0;
}

/** Before the pass is compared: the objects of the queue without a column in the window leave it. Such an object is not in
 *  the pass either: it counts as gone, and comes when its place is in the window. */
static void queue_keep_window(uint8_t left)
{
  uint8_t k = 0;

  while (k < queue_count) {
    uint8_t id = queue[k];
    int16_t first = (int16_t)placed_x[id] - left;
    int16_t end = first + object_width[id];

    if (first >= WINDOW_STRIPS || end <= 0) {
      queue_remove(k);
    }
    else {
      ++k;
    }
  }
}

/** Stamps the queue over the canvas, all columns of its objects, and empties it. */
static void queue_flush(void)
{
  if (queue_count == 0) {
    return;
  }
  uint8_t left = (uint8_t)(camera_x - 20);
  uint8_t first = room_strips;                       // the strips first..end-1 hold all that is stamped
  uint8_t end = 0;

  loose_strips |= LOOSE_ANY;
  for (uint8_t k = 0; k < queue_count; ++k) {
    uint8_t id = queue[k];
    uint8_t strip = placed_x[id];
    uint8_t y = placed_y[id] & ~PLACED_ON;
    uint8_t bottom = y + object_height[id] - 1;

    if (bottom >= CANVAS_ROWS) {
      bottom = CANVAS_ROWS - 1;                      // stamp_column leaves out what is below the picture
    }
    canvas_changed_rows(y & (CANVAS_ROWS - 1), bottom);   // an object below the picture: never an empty range
    if (strip < first) {
      first = strip;
    }
    for (uint8_t column = 0; column < object_width[id]; ++column) {
      if (strip >= room_strips) {
        break;
      }
      stamp_column(id, column, strip, y);
      strip_flags[strip] |= FLAG_STAMPED | FLAG_LOOSE | FLAG_TOUCHED;
      uint8_t window_column = strip - left;

      if (window_column >= WINDOW_STRIPS) {
        loose_strips |= LOOSE_OUTSIDE;
      }
      ++strip;
    }
    if (strip > end) {
      end = strip;
    }
  }
  queue_count = 0;
  for (uint8_t s = first; s < end; ++s) {
    if (strip_flags[s] & FLAG_TOUCHED) {
      strip_flags[s] &= ~FLAG_TOUCHED;
      gfx_strip_mask_update(s);
      canvas_changed(s);
    }
  }
}

/** Brings the room palette (RoomColor) to the screen. The actors share the planes and the palette entries with the room, but
 *  the room palette is not theirs (gfx.c: palette 14 is the room's alone). So the colours go into the pixels: strips and object
 *  images are decoded again in them, the palette entries stay the engine's. That takes as long as a room entry: only with a
 *  room entry or a lights op, and in a room that has such colours. Else it is an effect (the flashes of scripts 64 and 66, a
 *  change every turn or two): it changes the palette entries, which come with the flip of this picture (palette.s), and the
 *  actors flash too. */
static void apply_room_palette(void)
{
  uint8_t in_pixels = (objects_full_redraw & REDRAW_COLOURS) | canvas_coloured;
  uint8_t changed = 0;

  while (display_flip_request) {                     // a flip still to come shows a picture of the old entries
  }
  canvas_coloured = 0;
  for (uint8_t i = 0; i < 16; ++i) {
    uint8_t colour = room_palette[i];
    uint8_t entry = colour;

    if (in_pixels) {
      entry = i;
      if (canvas_colour[i] != colour) {
        canvas_colour[i] = colour;
        changed = 1;
      }
      if (colour != i) {
        canvas_coloured = 1;
      }
    }
    if (display_palette[i] != entry) {
      display_palette[i] = entry;
      room_palette_changed = 1;
    }
  }
  if (changed) {
    strip_set_colours(canvas_colour);
    canvas_forget();
  }
}

/** Starts a pass (gfx_draw_bg): decides full redraw or changes only. */
void objects_begin_pass(uint8_t lights)
{
  uint8_t camera = (uint8_t)camera_x;
  uint8_t step = camera - last_camera + 1;           // 0-2: no camera move, one strip left or right

  num_objects_drawn = 0;
  pass_active = 0;
  if (objects_full_redraw) {
    apply_room_palette();
  }
  if (room_strips == 0) {
    return;
  }
  pass_full = objects_full_redraw || lights != last_lights || step > 2;
  objects_full_redraw = 0;
  last_lights = lights;
  last_camera = camera;
  if (pass_full || step != 1) {                      // other strips are in the window, or all are to be made
    strips_marked = 1;
    if (loose_strips) {
      loose_strips = LOOSE_ANY | LOOSE_OUTSIDE;
    }
  }
  draw_count = 0;
  pass_active = 1;
}

/**
  * @brief Draws an object (vm.c:1172, and redraw_screen's loop).
  *
  * In a pass (after gfx_draw_bg): the object is collected, the canvas is made by gfx_end_redraw. Else (a script's
  * drawObject) it is queued: the next pass stamps it on top of all, at x, y (cell rows).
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
  queue_object(local_id, x, y);
}

/**
  * @brief An object's state was set or cleared (state-of, script.c), whether or not it changed: the strips of its last
  * place that hold copies are made again by the next pass, with the objects that are on stamped over them. The original does
  * this for every state change: the intro clears the bed a second time to wipe the copies of Annie it drew over it. The
  * image of the object itself needs no mark: the pass sees it come or go. The queue is emptied, as in ScummVM.
  *
  * @param local_id The local object ID.
  *
  * Code section: code_gfx
  */
void gfx_object_state_changed(uint8_t local_id)
{
  if (room_strips == 0 || local_id >= object_count) {
    return;
  }
  queue_drop();
  if (placed_x[local_id] != NONE) {
    mark_strips(local_id, placed_x[local_id], FLAG_LOOSE, FLAG_RESTORE);
  }
}

#ifdef PICTURE_DEBUG
/** After a pass (FAULT_PASS): the queue is empty, nothing is pending in the window, and a waiting restore or
 *  a copy is only where stamps are. */
static void pass_check(uint8_t left)
{
  uint8_t broken = queue_count;

  for (uint8_t s = 0; s < room_strips; ++s) {
    uint8_t flags = strip_flags[s];

    if ((flags & ~FLAG_STAMPED) == 0) {
      continue;                                      // most of them
    }
    uint8_t column = s - left;

    if (flags & FLAG_TOUCHED) {
      broken = 1;
    }
    if ((flags & (FLAG_RESTORE | FLAG_ADD)) && column < WINDOW_STRIPS) {
      broken = 1;
    }
    if ((flags & (FLAG_RESTORE | FLAG_LOOSE)) && !(flags & FLAG_STAMPED)) {
      broken = 1;
    }
  }
  if (broken) {
    picture_stop(FAULT_PASS);
  }
}
#endif

/** The strips whose copies end with this pass: in a full one all, else those out of the window (a copy lives only while its
 *  strip is in view). */
static void restore_copies(uint8_t left)
{
  loose_strips = 0;
  for (uint8_t s = 0; s < room_strips; ++s) {
    uint8_t flags = strip_flags[s];
    uint8_t column = s - left;                       // the strip's place in the window, 40 or more: out of view

    if (flags & FLAG_LOOSE) {
      loose_strips = LOOSE_ANY;
      if (column >= WINDOW_STRIPS) {
        flags |= FLAG_RESTORE;
      }
    }
    if (pass_full && (flags & FLAG_STAMPED)) {
      flags |= FLAG_RESTORE;
    }
    strip_flags[s] = flags;
  }
}

/** The object's image and mask are decoded. */
static void object_provide(uint8_t id)
{
  if (!object_decoded[id]) {
    object_decode(id);
  }
}

/**
  * @brief The end of redraw_screen's objects (our line in vm.c): makes the canvas of the pass, the queue on top.
  *
  * Code section: code_gfx
  */
void gfx_end_redraw(void)
{
  if (!pass_active) {
    return;
  }
  pass_active = 0;
  uint8_t left = (uint8_t)(camera_x - 20);

  queue_keep_window(left);
  for (uint8_t k = 0; k < draw_count; ++k) {
    object_provide(draw_order[k]);                   // before a strip: the decoders share the work area
  }
  for (uint8_t k = 0; k < queue_count; ++k) {
    object_provide(queue[k]);
  }
  if (pass_full || (loose_strips & LOOSE_OUTSIDE)) {
    restore_copies(left);
  }
  if (pass_full) {
    for (uint8_t id = 0; id < object_count; ++id) {
      placed_y[id] &= ~PLACED_ON;                    // none is in the picture: they are drawn again
    }
  }
  for (uint8_t id = 0; id < object_count; ++id) {
    uint8_t now = drawn_x[id];
    uint8_t then = (placed_y[id] & PLACED_ON) ? placed_x[id] : NONE;

    if (now != then || (now != NONE && object_is_new(id))) {
      if (then != NONE && !queue_covers(id)) {
        mark_strips(id, then, FLAG_STAMPED, FLAG_RESTORE);     // went or moved: its strips as they were
      }
      if (now != NONE) {
        mark_strips(id, now, 0, FLAG_ADD);           // came or moved: the strips it covers
      }
    }
  }
  uint8_t strips = 0;

  if (strips_marked) {
    strips = room_strips;
    strips_marked = 0;
  }
  for (uint8_t s = 0; s < strips; ++s) {
    uint8_t flags = strip_flags[s];

    if (flags & (FLAG_RESTORE | FLAG_ADD)) {
      uint8_t column = s - left;

      if ((flags & FLAG_RESTORE) && column >= WINDOW_STRIPS) {
        continue;                                    // out of view: made when it comes back (no decode during a scroll)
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
  draw_count = 0;
  queue_flush();
  strips_waiting = 1;
#ifdef PICTURE_DEBUG
  pass_check(left);
#endif
}

/** Strip s waits for its restore and nothing in it is to go with the view: gfx_decode_ahead may make it. */
static uint8_t strip_waits(uint8_t strip)
{
  return (strip_flags[strip] & (FLAG_RESTORE | FLAG_LOOSE)) == FLAG_RESTORE;
}

/**
  * @brief Makes one strip out of the window that waits for its restore: the next one to the right, else to the left.
  *
  * The main loop calls it while it waits for its next turn. The strip becomes what a pass would have made of it: the room,
  * and the objects in the picture that reach over it, in the order of a pass. So a scroll finds it done.
  *
  * Code section: code_gfx
  */
void gfx_decode_ahead(void)
{
  if (!strips_waiting || queue_count || room_strips == 0) {
    return;
  }
  uint8_t left = (uint8_t)(camera_x - 20);
  uint8_t strip = left + WINDOW_STRIPS;

  while (strip < room_strips && !strip_waits(strip)) {
    ++strip;
  }
  if (strip >= room_strips) {
    strip = left;
    do {
      if (strip == 0) {
        strips_waiting = 0;
        return;
      }
      --strip;
    }
    while (!strip_waits(strip));
  }
  for (uint8_t id = object_count; id != 0; ) {
    --id;
    if (placed_y[id] & PLACED_ON) {
      drawn_x[id] = placed_x[id];
      drawn_y[id] = placed_y[id] & ~PLACED_ON;
      draw_order[draw_count] = id;
      ++draw_count;
    }
  }
  strip_refresh(strip, FLAG_RESTORE);
  while (draw_count != 0) {
    --draw_count;
    uint8_t id = draw_order[draw_count];

    drawn_x[id] = NONE;
  }
}

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="bss_gfx"

/** A lights op (script.c): the next pass is a full redraw, whether or not the value changed. */
void fwd_gfx_lights(void)
{
  objects_full_redraw = REDRAW_ALL | REDRAW_COLOURS;
  PICTURE_INVALIDATE();
}

void fwd_gfx_object_state_changed(uint8_t local_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_GFX
  gfx_object_state_changed(local_id);
}
