/* MEGASPUTM on the C65: actors, the cel unit of the gfx module.
 *
 * Replaces the actor functions of gfx.c behind gfx.h in steps of our own (prepare, draw_actor_cel per
 * level, store to cache, draw from cache, masking, finalize; no RRB, scale or 16 levels). actor.c (`#ifdef C65`) keeps a
 * dirty flag per local actor: a dirty actor is composed and stored, a clean one drawn from the cache.
 * - Compose: the cels of the pose (cel cache: decoded on a miss, cel.s) are blitted into 5
 *   scratch planes (4 + the pose's mask) at the box's origin, by MIX jobs with an XY destination and the barrel shifter
 *   (per plane: the destination AND NOT the cel mask, then OR the plane). Store: the 5 planes become a pose in the pose
 *   cache, S x H bytes each (S = (W + 7) / 8), by XY source COPYs.
 * - The pose cache keeps poses by what they show (pose_get, gfx_cel.c): a dirty actor whose pose is there takes it and is
 *   not composed. Several actors can show one pose; it is known by its number (its entry).
 * - A pose begins at a cell: actor.c moves the box's left edge there, and actors stand at cells. So only cels are shifted
 *   and have a spare byte column for it. S is 2 to 16: a MIX job of one column does not work.
 * - Draw from cache: the pose is blitted by the same MIX jobs into the back buffer at its place. Where the room has mask
 *   bits the rectangle of those cells is saved before and put back under the mask
 *   (hidden_save, hidden_put_back). Of a pose that reaches over the window the visible part is gathered first
 *   (pose_gather); one with a single visible column goes through the scratch planes (scratch_merge). A pose does not
 *   depend on the place: only on the animation, costume and colour table (dirty flag, cmap_changed).
 * - The back buffer holds the canvas without actors when the pass starts (gfx_picture_begin, gfx_picture.c).
 * The calls only list the draw (picture_add_actor): gfx_picture_end makes those that are needed, when every pose is composed.
 * DMA: jobs of fixed size, at most about 128 bytes a job, in series that the runner of dma.s makes;
 * the caller writes the list once and per series what differs. The blit has its own loop (actor_blit.s).
 *
 * Code section: code_actor (a bank of its own, cel.s has the decoder); actor.c maps it (MAP_CS_ACTOR).
 */
#include "actor.h"
#include "c65/gfx_c65.h"
#include "error.h"
#include "gfx.h"
#include "map.h"
#include "memory.h"
#include "vm.h"
#include <stdint.h>

#define CEL_MAX_WIDTH  120           // 16 bytes a row at most, with the spare one
#define POSE_MIN_WIDTH 9             // 2 and 16 byte columns
#define POSE_MAX_WIDTH 128
#define CEL_MAX_HEIGHT 96
#define POSE_MAX_HEIGHT 160          // scratch plane: 25 cell rows of 320 bytes in 8 KB
#define ROOM_ROW       16            // pixel row of the room in a plane (ROOM_OFFSET 640 / 320 * 8)
#define ROOM_OFFSET    640
#define ROOM_LINES     128
#define SAVED_MASK     0x2800U       // the room mask of a masked draw, in the decode area (hidden_planes, actor_blit.s)
#define GATHERED       0             // the visible part of a clipped pose, in the scratch planes (no compose runs then)
#define SCRATCH_ROWS   25            // cell rows of a scratch plane (8 KB / 320)
#define LOCALS         MAX_LOCAL_ACTORS

#define DMA_MIX        0x01
#define DMA_FILL       0x03
#define XY_SRC         0x03          // CMD_HI: source in XY mode (hold + modulo)
#define MOD_BOTH       0x05          // source and destination modulo
#define MIN_AND_NOT    0x40          // minterm: destination AND NOT source
#define MIN_OR         0xe0          // destination OR source

extern const uint8_t actor_bank_work, actor_bank_cache, actor_bank_win_a, actor_bank_win_b;
extern const uint8_t actor_bank_scratch;
// map.s
void cel_get_far(uint8_t width, uint8_t height, uint16_t card, uint16_t offset, uint8_t mirror);   // map.s: the decoder bank
void cel_drop_far(void);
// dma.s
extern void dma_run_whole(void *dma_list);
// actor_blit.s: a cel or pose into a plane set (0, 1) or the scratch planes
#define BLIT_SCRATCH   2
extern uint8_t image_bank;                    // the bank of src
void blit_planes(uint16_t src, uint8_t row_bytes, uint8_t height, uint16_t xy, uint8_t shift, uint8_t target);
void hidden_planes(uint8_t put_back, uint8_t rows, uint16_t slot);

#pragma clang section text="code_actor" rodata="cdata_actor" data="data_actor" bss="zdata"

uint8_t actor_list[12];                      // the DMA list: bank 0 chip RAM (zdata, the decoder bank uses it too)
uint8_t canvas_costume, canvas_table;        // the pose being composed: the decoder bank reads them (colour table 0-14)
uint16_t cel_get_addr;                       // the result of cel_get, the place of pose_get

#pragma clang section bss="bss_actor"

// the pose an actor shows, 5 planes of S x H bytes in the pose cache (its directory is in the decoder's bank, pose_get)
static uint8_t pose_valid[LOCALS];           // 0: none, or it is gone
static uint8_t pose_flags[LOCALS];           // colour table + 1 it was composed with (a first change drops poses composed with the default)
static uint8_t pose_w[LOCALS];               // the box, pixels
static uint8_t pose_h[LOCALS];
static uint16_t pose_addr[LOCALS];
static uint16_t pose_end[LOCALS];
// the pose being composed: set by prepare, the cels by draw_actor_cel
static uint16_t pose_place_end;              // the end of the place that pose_get gave
static uint8_t canvas_local;
static uint8_t canvas_w, canvas_h;
static uint8_t canvas_open;                  // prepare ran, store has not
#ifdef PICTURE_CHECK
static uint8_t canvas_checks;                // the pose is in the cache: composed only to compare
#endif
uint8_t pose_number[LOCALS];                 // its entry in the cache: gfx_picture.c knows by it what a set holds
// a pose at a place in the window (actor_cells)
uint8_t actor_col0, actor_col1;              // the visible cells
uint8_t actor_row0, actor_row1;
static uint8_t actor_clipped;                // the box reaches over the window
static uint8_t actor_rows;                   // cell rows of the box
static int8_t box_col0, box_row0;            // the cell of the pose's first byte, the origin of the scratch planes
static uint8_t region_rows;                  // cell rows of the regions of a merge (region_start)
static uint8_t hidden_col0, hidden_col1;     // the rectangle of the visible cells with room mask bits (mask_hit)
static uint8_t hidden_row0, hidden_row1;
static uint8_t hidden_cells, hidden_rows;    // its size
static uint16_t hidden_slot;                 // its first byte in plane 0 of the back set

/** 128 / S: rows of a job of at most 128 bytes. */
static const uint8_t rows_of_128[17] = { 0, 128, 64, 42, 32, 25, 21, 18, 16, 14, 12, 11, 10, 9, 9, 8, 8 };

//-----------------------------------------------------------------------------------------------

/** One DMA job from the list built here, whole. count: bytes, or with modulo/XY rows << 8 | columns. */
static void dma_job(uint8_t command, uint16_t count, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank,
                    uint8_t cmd_hi, uint16_t modulo)
{
  actor_list[0] = command;
  actor_list[1] = (uint8_t)count;
  actor_list[2] = (uint8_t)(count >> 8);
  actor_list[3] = (uint8_t)src;
  actor_list[4] = (uint8_t)(src >> 8);
  actor_list[5] = src_bank;
  actor_list[6] = (uint8_t)dst;
  actor_list[7] = (uint8_t)(dst >> 8);
  actor_list[8] = dst_bank;
  actor_list[9] = cmd_hi;
  actor_list[10] = (uint8_t)modulo;
  actor_list[11] = (uint8_t)(modulo >> 8);
  dma_run_whole(actor_list);
}

/** A plain one-byte COPY before the first FILL of a sequence: a FILL behind a job with a shifted XY side is shifted
 *  itself; the same at the end of a picture (gfx_picture_end). A byte in the unused tail of scratch block 4. */
void dma_unshift(void)
{
  dma_job(DMA_COPY, 1, 0x9ff0, actor_bank_scratch, 0x9ff0, actor_bank_scratch, 0, 0);
}

/** Drops the poses of the colour tables that changed, then the cel entries (only that actor's). */
static void cache_drop_tables(void)
{
  for (uint8_t table = 0; table < CMAP_TABLES; ++table) {
    uint16_t table_bit = (uint16_t)1 << table;
    uint8_t table_flag = table + 1;

    if (cmap_changed & table_bit) {
      for (uint8_t l = 0; l < LOCALS; ++l) {
        if (pose_flags[l] == table_flag) {
          pose_valid[l] = 0;               // composed with the old table
        }
      }
    }
  }
  cel_drop_far();                          // the cel entries; clears cmap_changed
}

//-----------------------------------------------------------------------------------------------
// Blit

/** What all jobs of a merge or of hidden_planes share: regions of `cells` (1-16) x `rows` cells, both sides in modulo mode
 *  with the stride of a plane, 320 bytes, at most 128 bytes a job. MIX; hidden_save makes it COPY. */
static void region_start(uint8_t cells, uint8_t rows)
{
  uint8_t columns = cells << 3;
  uint8_t rows_of_job = rows_of_128[cells] >> 3;            // 128 / (8 cells)
  uint16_t step = (uint16_t)rows_of_job * 320;

  region_rows = rows;
  dma_series_list.command = DMA_MIX;
  dma_series_list.count = columns;
  dma_series_list.modulo = 321 - columns;
  dma_series_rows = rows_of_job;
  dma_series_step_src = step;
  dma_series_step_dst = step;
}

/** The jobs of one region, after region_start. cmd_hi: MOD_BOTH and the minterm. */
static void region_mix(uint8_t cmd_hi, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank)
{
  dma_series_list.src = src;
  dma_series_list.src_bank = src_bank;
  dma_series_list.dst = dst;
  dma_series_list.dst_bank = dst_bank;
  dma_series_list.command_hi = cmd_hi;
  dma_series_chunked(region_rows);
}

/** Does the room's mask have bits in the visible cells of the box? Their rectangle: hidden_col0 .. hidden_row1. */
static uint8_t mask_hit(void)
{
  uint16_t rows_from = 0xffffU << actor_row0;
  uint16_t rows_to = 0xffffU >> (15 - actor_row1);
  uint16_t rows = rows_from & rows_to;
  uint16_t all_rows = 0;
  uint8_t strip = (uint8_t)(camera_x - 20) + actor_col0;

  for (uint8_t c = actor_col0; c <= actor_col1 && strip < room_strips; ++c, ++strip) {
    uint16_t strip_rows = mask_rows_hi[strip];

    strip_rows = (strip_rows << 8) | mask_rows_lo[strip];
    strip_rows &= rows;
    if (strip_rows) {
      if (all_rows == 0) {
        hidden_col0 = c;
      }
      hidden_col1 = c;
      all_rows |= strip_rows;
    }
  }
  if (all_rows == 0) {
    return 0;
  }
  uint8_t row = 0;

  while (!(all_rows & 1)) {
    all_rows >>= 1;
    ++row;
  }
  hidden_row0 = row;
  while (all_rows >>= 1) {
    ++row;
  }
  hidden_row1 = row;
  return 1;
}

/** Before a masked blit: the cells of mask_hit from the back buffer, with the actors behind this one, and their room mask,
 *  into the decode area. */
static void hidden_save(void)
{
  uint8_t strip = (uint8_t)(camera_x - 20) + hidden_col0;
  uint16_t strip_offset = (uint16_t)strip << 3;
  uint16_t row_stride = (uint16_t)room_strips << 3;
  uint16_t slot = ROOM_OFFSET + (uint16_t)hidden_row0 * 320 + (uint16_t)hidden_col0 * 8;
  uint16_t mask_plane = 0;
  uint8_t mask_bank = actor_bank_cache + 1;

  slot += picture_set ? 0x8000U : 0x4000U;
  hidden_slot = slot;
  hidden_cells = hidden_col1 - hidden_col0 + 1;
  hidden_rows = hidden_row1 - hidden_row0 + 1;
  if (room_strips <= MASK_BEHIND_STRIPS) {           // as cache_init (gfx_bg.c)
    mask_plane = (uint16_t)room_strips << 9;
    mask_bank = actor_bank_cache;
  }
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = (uint16_t)hidden_cells << 3;
  dma_series_list.src = mask_plane + strip_offset + (uint16_t)hidden_row0 * row_stride;
  dma_series_list.src_bank = mask_bank;
  dma_series_list.dst = SAVED_MASK;
  dma_series_list.dst_bank = actor_bank_work;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo = 0;
  dma_series_step_src = row_stride;
  dma_series_step_dst = 320;
  dma_series(hidden_rows);
  region_start(hidden_cells, hidden_rows);
  dma_series_list.command = DMA_COPY;
  hidden_planes(0, hidden_rows, slot);
}

/** After a masked blit: the pixels of the saved cells under the room mask are as before it. */
static void hidden_put_back(void)
{
  region_start(hidden_cells, hidden_rows);
  hidden_planes(1, hidden_rows, hidden_slot);
}

/** The scratch planes 0-4 cleared over `cells` (1-16) x `rows` cells from the origin: FILLs of at most 512 bytes. */
static void scratch_clear(uint8_t cells, uint8_t rows)
{
  uint8_t columns = cells << 3;
  uint8_t rows_of_job = rows_of_128[cells] >> 1;            // 512 / (8 cells)
  uint16_t dst = 0;

  dma_unshift();
  dma_series_list.command = DMA_FILL;
  dma_series_list.count = columns;
  dma_series_list.src = 0;                   // the fill byte, it stays
  dma_series_list.src_bank = 0;
  dma_series_list.dst_bank = actor_bank_scratch;
  dma_series_list.command_hi = DMA_DST_MODULO;
  dma_series_list.modulo = 321 - columns;
  dma_series_rows = rows_of_job;
  dma_series_step_src = 0;
  dma_series_step_dst = (uint16_t)rows_of_job * 320;
  for (uint8_t plane = 0; plane < 5; ++plane) {
    dma_series_list.dst = dst;
    dma_series_chunked(rows);
    dst += 0x2000U;
  }
}

/** The visible cells of the scratch planes (actor_col0 .. actor_row1) into the back buffer. */
static void scratch_merge(void)
{
  uint8_t cells = actor_col1 - actor_col0 + 1;
  uint8_t rows = actor_row1 - actor_row0 + 1;
  uint16_t relative = (uint16_t)(uint8_t)(actor_row0 - box_row0) * 320 + (uint16_t)(uint8_t)(actor_col0 - box_col0) * 8;
  uint16_t slot = ROOM_OFFSET + (uint16_t)actor_row0 * 320 + (uint16_t)actor_col0 * 8;
  uint16_t mask_src = 4 * 0x2000U + relative;
  uint16_t plane_src = relative;

  region_start(cells, rows);
  slot += picture_set ? 0x8000U : 0x4000U;
  for (uint8_t plane = 0; plane < 4; ++plane) {
    uint8_t bank = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;

    region_mix(MIN_AND_NOT | MOD_BOTH, mask_src, actor_bank_scratch, slot, bank);
    region_mix(MIN_OR | MOD_BOTH, plane_src, actor_bank_scratch, slot, bank);
    plane_src += 0x2000U;
    if (plane & 1) {
      slot += 0x2000U;                               // planes 2 and 3: the second slot of the set
    }
  }
}

/** The visible part of a clipped pose, `cells` x `lines` bytes from pose_src on (its plane 0), as a pose of its own at
 *  GATHERED: per plane a series of COPYs with a source modulo. */
static void pose_gather(uint16_t pose_src, uint16_t plane_size, uint8_t row_bytes, uint8_t cells, uint8_t lines)
{
  uint8_t rows_of_job = rows_of_128[cells];
  uint16_t gathered_size = (uint16_t)cells * lines;
  uint16_t dst = GATHERED;

  dma_series_list.command = DMA_COPY;
  dma_series_list.count = cells;
  dma_series_list.src_bank = actor_bank_work;
  dma_series_list.dst_bank = actor_bank_scratch;
  dma_series_list.command_hi = DMA_SRC_MODULO;
  dma_series_list.modulo = (uint8_t)(row_bytes - cells) + 1;
  dma_series_rows = rows_of_job;
  dma_series_step_src = (uint16_t)rows_of_job * row_bytes;
  dma_series_step_dst = (uint16_t)rows_of_job * cells;
  for (uint8_t plane = 0; plane < 5; ++plane) {
    dma_series_list.src = pose_src;
    dma_series_list.dst = dst;
    dma_series_chunked(lines);
    pose_src += plane_size;
    dst += gathered_size;
  }
}

/** The window cells of an actor's pose at a place: actor_col0 .. actor_row1 and what actor_blit needs.
 *  Returns 0 if none is in the room. */
uint8_t actor_cells(uint8_t local_id, int16_t window_x, int16_t window_y)
{
  uint8_t row_bytes = (uint8_t)(pose_w[local_id] + 7) >> 3;
  int16_t bottom = window_y + pose_h[local_id] - 1;
  int16_t col = window_x >> 3;
  int16_t row = window_y >> 3;
  int16_t col1 = col + row_bytes - 1;
  int16_t row1 = bottom >> 3;

  if (col1 < 0 || col > 39 || row1 < 0 || row > 15 || row1 - row >= SCRATCH_ROWS) {
    return 0;
  }
  actor_clipped = 0;
  actor_col0 = (uint8_t)col;
  if (col < 0) {
    actor_col0 = 0;
    actor_clipped = 1;
  }
  actor_col1 = (uint8_t)col1;
  if (col1 > 39) {
    actor_col1 = 39;
    actor_clipped = 1;
  }
  actor_row0 = (uint8_t)row;
  if (row < 0) {
    actor_row0 = 0;
    actor_clipped = 1;
  }
  actor_row1 = (uint8_t)row1;
  if (row1 > 15) {
    actor_row1 = 15;
    actor_clipped = 1;
  }
  box_col0 = (int8_t)col;
  box_row0 = (int8_t)row;
  actor_rows = (uint8_t)(row1 - row + 1);
  return 1;
}

/** Draws an actor's pose into the back set, at the place actor_cells was just called for: straight. Where the room's mask
 *  hides pixels, the cells with mask bits are saved before and put back after. */
void actor_blit(uint8_t local_id, int16_t window_x, int16_t window_y, uint8_t masking)
{
  uint8_t row_bytes = (uint8_t)(pose_w[local_id] + 7) >> 3;
  uint8_t height = pose_h[local_id];
  uint16_t pose_src = pose_addr[local_id];
  uint8_t cells = actor_col1 - actor_col0 + 1;
  uint8_t hidden = 0;
  uint16_t xy;

  PICTURE_GUARD();
  image_bank = actor_bank_work;                       // of the pose
  if (masking && room_strips != 0) {
    hidden = mask_hit();
  }
  if (hidden) {
    hidden_save();
  }
  if (actor_clipped && cells == 1) {                 // a MIX job of one column does not work
    uint8_t pixel_row = (uint8_t)window_y & 7;

    xy = (uint16_t)pixel_row << 7;
    scratch_clear(row_bytes, actor_rows);
    blit_planes(pose_src, row_bytes, height, xy, 0, BLIT_SCRATCH);
    scratch_merge();
  }
  else {
    uint8_t line = (uint8_t)window_y;                // the first line in the room

    if (actor_clipped) {
      uint16_t plane_size = (uint16_t)row_bytes * height;

      if (window_y < 0) {
        uint8_t above = (uint8_t)(-window_y);

        pose_src += (uint16_t)above * row_bytes;
        height -= above;
        line = 0;
      }
      uint8_t lines_left = ROOM_LINES - line;        // a local: cc6502 takes a cast in the comparison as signed

      if (height > lines_left) {
        height = lines_left;
      }
      pose_src += (uint8_t)(actor_col0 - box_col0);
      pose_gather(pose_src, plane_size, row_bytes, cells, height);
      image_bank = actor_bank_scratch;
      pose_src = GATHERED;
      row_bytes = cells;
    }
    line += ROOM_ROW;
    xy = (uint16_t)line << 7;
    xy |= actor_col0;
    blit_planes(pose_src, row_bytes, height, xy, 0, picture_set);
  }
  if (hidden) {
    hidden_put_back();
  }
}

#ifdef PICTURE_CHECK
/** Is the pose drawn in this picture still in the cache? (The ring may have wrapped since.) */
uint8_t actor_pose_kept(uint8_t local_id)
{
  return pose_valid[local_id];
}
#endif

/** A new pose gets the number `number` and the bytes from cel_get_addr to pose_place_end: the actors that show a pose of this
 *  number or with bytes there lose it. If the picture still needs one of them, its actors are drawn first (this uses the scratch
 *  planes, so it comes before the compose). Then no set holds the number any more. */
static void pose_replace(uint8_t number)
{
  uint8_t needed = 0;

  for (uint8_t l = 0; l < LOCALS; ++l) {
    if (!pose_valid[l]) {
      continue;
    }
    if (pose_number[l] == number || (pose_addr[l] < pose_place_end && pose_end[l] > cel_get_addr)) {
      pose_valid[l] = 0;
      needed |= picture_lists_actor(l);
    }
  }
  if (needed) {
    picture_draw_all();
  }
  picture_pose_replaced(number);
}

//-----------------------------------------------------------------------------------------------

/**
  * @brief Starts composing the pose of an actor.
  *
  * Returns 0 if the box is outside the window: the actor stays dirty; 1: compose and store; 2: the pose is in the cache.
  *
  * @param rrb_idx The actor's local id.
  * @param pos_x Left edge of the box in the room, in pixels, at a cell (a multiple of 8).
  * @param pos_y Top edge of the box in pixels.
  * @param width Width (1-128) and height of the box in pixels.
  * @param palette The actor's palette: actor + 1, 15 in a dark room (its colour table).
  */
uint8_t gfx_prepare_actor_drawing(uint8_t rrb_idx, int16_t pos_x, int16_t pos_y, uint8_t width, uint8_t height, uint8_t palette)
{
  int16_t window_x = pos_x - (int16_t)((camera_x - 20) << 3);
  uint8_t box_cells;
  uint8_t box_rows;
  uint8_t global_id;
  uint8_t pose;
  uint8_t number;
  uint16_t plane_size;

  if (window_x >= 320 || window_x + width < 0 || pos_y + height < 0) {
    return 0;
  }
  if (width == 0 || width > POSE_MAX_WIDTH || height == 0 || height > POSE_MAX_HEIGHT) {
    fatal_error(ERR_GFXMEM_ALLOC_FAILED);
  }
  if (width < POSE_MIN_WIDTH) {
    width = POSE_MIN_WIDTH;
  }
  if (cmap_changed != 0) {
    cache_drop_tables();
  }
  global_id = local_actors.global_id[rrb_idx];
  canvas_costume = actors.costume[global_id];
  canvas_table = 0;
  if (palette != 0 && palette <= CMAP_TABLES) {
    canvas_table = palette - 1;
  }
  box_cells = (uint8_t)(width + 7) >> 3;
  plane_size = (uint16_t)box_cells * height;
  pose = pose_get_far(rrb_idx, width, height);
  number = pose & (uint8_t)~POSE_NEW;
  pose_place_end = cel_get_addr + plane_size * 5;
  if (pose & POSE_NEW) {
    pose_replace(number);
  }
  pose_valid[rrb_idx] = 1;
  pose_number[rrb_idx] = number;
  pose_flags[rrb_idx] = canvas_table + 1;
  pose_w[rrb_idx] = width;
  pose_h[rrb_idx] = height;
  pose_addr[rrb_idx] = cel_get_addr;
  pose_end[rrb_idx] = pose_place_end;
#ifdef PICTURE_CHECK
  canvas_checks = !(pose & POSE_NEW);        // then it is composed too, and store compares
#else
  if (!(pose & POSE_NEW)) {
    return 2;
  }
#endif
  canvas_local = rrb_idx;
  canvas_w = width;
  canvas_h = height;
  canvas_open = 1;
  box_rows = ((height - 1) >> 3) + 1;
  scratch_clear(box_cells, box_rows);
  return 1;
}

/**
  * @brief Draws one cel of the pose into the scratch planes (gfx.c:1417).
  *
  * @param xpos Place of the cel in the box (the left edge, also when mirrored), in pixels.
  * @param ypos Place of the cel in the box.
  * @param cel_data The cel in the costume, in the DS window (map_ds_resource).
  * @param mirror Mirrored: decoded as its own cache entry.
  */
void gfx_draw_actor_cel(uint8_t xpos, uint8_t ypos, struct costume_cel *cel_data, uint8_t mirror)
{
  // the cel in the heap: the DS window shows the resource at RES_MAPPED; its MAP offset (bits 15-8 in map_regs.y, bits
  // 19-16 in map_regs.z) added to the address is the flat address: the heap is the first 64 KB of the REC, 16 bits do
  uint16_t card = (uint16_t)cel_data + ((uint16_t)map_regs.y << 8);
  uint8_t width = (uint8_t)cel_data->width;
  uint8_t height = (uint8_t)cel_data->height;
  uint16_t cel_offset;
  uint8_t cel_mirror;
  uint8_t row_bytes;
  uint16_t xy;

  if (!canvas_open) {
    return;
  }
  if (width == 0 || width > CEL_MAX_WIDTH || height == 0 || height > CEL_MAX_HEIGHT) {
    fatal_error(ERR_GFXMEM_ALLOC_FAILED);
  }
  cel_offset = (uint16_t)cel_data - RES_MAPPED;
  cel_mirror = mirror ? 0x80 : 0;
  cel_get_far(width, height, card, cel_offset, cel_mirror);
  row_bytes = ((width + 7) >> 3) + 1;
  xy = (uint16_t)ypos << 7;
  xy |= xpos >> 3;
  image_bank = actor_bank_scratch;
  blit_planes(cel_get_addr, row_bytes, height, xy, xpos & 7, BLIT_SCRATCH);
}

#ifdef PICTURE_CHECK
/** Compares the composed pose with the one that pose_get found, by the jobs of the store as a MIX that only tests. */
static void pose_check(uint8_t row_bytes)
{
  uint8_t per = rows_of_128[row_bytes];
  uint16_t dst = pose_addr[canvas_local];

  dma_series_list.command = DMA_MIX_TEST;
  dma_series_list.src_bank = actor_bank_scratch;
  dma_series_list.dst_bank = actor_bank_work;
  dma_series_list.command_hi = MIN_XOR | XY_SRC;
  for (uint8_t plane = 0; plane < 5; ++plane) {
    uint8_t block = plane << 4;
    uint8_t line = 0;

    dma_series_list.modulo = ((uint16_t)block << 8) | (uint8_t)(129 - row_bytes);
    while (line < canvas_h) {
      uint8_t rows = canvas_h - line;

      if (rows > per) {
        rows = per;
      }
      dma_series_list.count = ((uint16_t)rows << 8) | row_bytes;
      dma_series_list.src = (uint16_t)line << 7;
      dma_series_list.dst = dst;
      dma_series(1);
      uint8_t status = DMA_STATUS;

      if (status != TEST_EQUAL) {
        picture_stop(FAULT_POSE);
      }
      dst += (uint16_t)rows * row_bytes;
      line += rows;
    }
  }
}
#endif

/** The composed pose in the scratch planes becomes the actor's pose in the cache: per plane
 *  and chunk of rows one XY source COPY of the cells into S x H linear bytes. pose_get has chosen the place. */
void gfx_store_actor_to_cache(void)
{
  uint8_t row_bytes = (uint8_t)(canvas_w + 7) >> 3;
  uint16_t plane_size = (uint16_t)row_bytes * canvas_h;
  uint8_t per = rows_of_128[row_bytes];

  if (!canvas_open) {
    return;
  }
  canvas_open = 0;
#ifdef PICTURE_CHECK
  if (canvas_checks) {
    pose_check(row_bytes);
    return;
  }
#endif
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = row_bytes;
  dma_series_list.src_bank = actor_bank_scratch;
  dma_series_list.dst_bank = actor_bank_work;
  dma_series_list.command_hi = XY_SRC;
  dma_series_rows = per;
  dma_series_step_src = (uint16_t)per << 7;
  dma_series_step_dst = (uint16_t)per * row_bytes;
  uint16_t dst = pose_addr[canvas_local];
  uint8_t modulo_lo = 129 - row_bytes;

  for (uint8_t plane = 0; plane < 5; ++plane) {
    uint8_t block = plane << 4;

    dma_series_list.src = 0;                 // XY: row 0, column 0 of the block
    dma_series_list.dst = dst;
    dma_series_list.modulo = ((uint16_t)block << 8) | modulo_lo;
    dma_series_chunked(canvas_h);
    dst += plane_size;
  }
}

/**
  * @brief Draws the actor's cached pose at a place.
  *
  * The draw is only listed: gfx_picture_end makes it, if the back set does not hold the actor just so.
  *
  * @param local_id The actor's local id.
  * @param pos_x Left edge of the pose's box in the room, in pixels.
  * @param pos_y Top edge of the box.
  * @param masking The walk box has a mask.
  * @return 0 the box is outside the window, 1 listed, 2 the pose is not in the cache.
  */
uint8_t gfx_draw_actor_from_cache(uint8_t local_id, int16_t pos_x, int16_t pos_y, uint8_t masking)
{
  int16_t window_x = pos_x - (int16_t)((camera_x - 20) << 3);

  if (cmap_changed != 0) {
    cache_drop_tables();
  }
  if (!pose_valid[local_id]) {
    return 2;
  }
  // the lights went on or off since: the pose has the other colours (the palettes of actor_draw)
  uint8_t palette = 15;

  if (VAR_DIRECT8(VAR_CURRENT_LIGHTS) >= 11) {
    uint8_t global_id = local_actors.global_id[local_id];

    palette = ACTOR_PALETTE(global_id);
  }
  if (pose_flags[local_id] != palette) {
    return 2;
  }
  int16_t pose_right = window_x + pose_w[local_id];
  int16_t pose_bottom = pos_y + pose_h[local_id];

  if (window_x >= 320 || pose_right < 0 || pose_bottom < 0) {
    return 0;
  }
  picture_add_actor(local_id, window_x, pos_y, masking);
  return 1;
}

/** The room's mask (gfx.c:1478): actor_blit applies it, the list has the masking of the actor. */
void gfx_apply_actor_masking(int16_t xpos, int8_t ypos, uint8_t masking)
{
}

/** All actors are listed (gfx.c:1524): the picture is made. */
void gfx_finalize_actor_drawing(void)
{
  canvas_open = 0;
  gfx_picture_end();
}
