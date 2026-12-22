/* MEGASPUTM on the C65: actors, the cel unit of the gfx module.
 *
 * Replaces the actor functions of gfx.c behind gfx.h in steps of our own (prepare, draw_actor_cel per
 * level, store to cache, draw from cache, masking, finalize; no RRB, scale or 16 levels). actor.c (`#ifdef C65`) keeps a
 * dirty flag per local actor: a dirty actor is composed and stored, a clean one drawn from the cache.
 * - Compose: the cels of the pose (cel cache: decoded on a miss, cel.s) are blitted into 5
 *   scratch planes (4 + the pose's mask) at the box's origin, by MIX jobs with an XY destination and the barrel shifter
 *   (per plane: the destination AND NOT the cel mask, then OR the plane). Store: the 5 planes become the actor's pose in
 *   the pose cache, S x H bytes each (S = (W + 7) / 8 + 1, the last byte column is free for the shift), by XY source COPYs.
 * - Draw from cache: the pose is blitted by the same MIX jobs into the back buffer at its place; clipped at the window,
 *   or hidden behind a mask of the room, it goes through the scratch planes first and
 *   their visible cells are merged, after the room's mask took its pixels. A pose does not depend on the place: only on
 *   the animation, costume and colour table (dirty flag, cmap_changed).
 * - The back buffer holds the redraw of two flips ago: gfx_restore_actors starts a pass by copying the cells the actors
 *   covered in this buffer back from the room cache. gfx_window_copy (every bg redraw) clears the record of its buffer.
 * The calls only record the draw: it is made when the actor is complete (the masking call, the next prepare, finalize).
 * DMA: jobs of fixed size, at most about 128 bytes a job, by dma_run_whole.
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

#define POSE_BASE      0xd000U       // the pose cache in the bank of rec_actor_scratch (cel cache: gfx_cel.c, below it)
#define POSE_SIZE      0x3000U
#define CEL_MAX_WIDTH  120           // S = 16 bytes at most
#define CEL_MAX_HEIGHT 96
#define POSE_MAX_HEIGHT 160          // scratch plane: 25 cell rows of 320 bytes in 8 KB
#define ROOM_ROW       24            // pixel row of the room in a plane (ROOM_OFFSET 960 / 320 * 8)
#define ROOM_OFFSET    960
#define STAGING        0             // the room mask of the box, in the decode area (no decode runs then)
#define SCRATCH_ROWS   25            // cell rows of a scratch plane (8 KB / 320)
#define LOCALS         MAX_LOCAL_ACTORS

#define DMA_COPY       0x00
#define DMA_MIX        0x01
#define DMA_FILL       0x03
#define XY_DST         0x0c          // CMD_HI: destination in XY mode (hold + modulo)
#define XY_SRC         0x03          // source in XY mode
#define MOD_BOTH       0x05          // source and destination modulo
#define MIN_AND_NOT    0x40          // minterm: destination AND NOT source
#define MIN_OR         0xe0          // destination OR source

extern const uint8_t actor_bank_work, actor_bank_cache, actor_bank_win_a, actor_bank_win_b;
extern const uint8_t actor_bank_scratch;
// map.s
void cel_get_far(uint8_t width, uint8_t height, uint16_t card, uint16_t offset, uint8_t mirror);   // map.s: the decoder bank
void cel_drop_far(void);
// display.s, dma.s
extern volatile uint8_t display_shown_buffer;
extern volatile uint8_t display_flip_request;
extern void dma_run_whole(void *dma_list);
extern uint8_t room_strips;

#pragma clang section text="code_actor" rodata="cdata_actor" data="data_actor" bss="zdata"

uint8_t actor_list[12];                      // the DMA list: bank 0 chip RAM (zdata, the decoder bank uses it too)
uint8_t canvas_costume, canvas_table;        // the pose being composed: the decoder bank reads them (colour table 0-14)
uint16_t cel_get_addr;                       // the result of cel_get
uint8_t actor_drawn[2];                      // per back buffer: actors were drawn into it since the last window copy (gfx_bg.c)

#pragma clang section bss="bss_actor"

// the pose cache, per local actor: 5 planes of S x H bytes
static uint8_t pose_valid[LOCALS];
static uint8_t pose_flags[LOCALS];           // colour table + 1 it was composed with (a first change drops poses composed with the default)
static uint8_t pose_w[LOCALS];               // the box, pixels
static uint8_t pose_h[LOCALS];
static uint16_t pose_addr[LOCALS];
static uint16_t pose_size[LOCALS];
static uint16_t pose_ring;                   // next free byte of the pose ring, an offset from POSE_BASE
// the pose being composed: set by prepare, the cels by draw_actor_cel
static uint8_t canvas_local;
static uint8_t canvas_w, canvas_h;
static uint8_t canvas_open;                  // prepare ran, store has not
// the draw recorded, made by actor_flush
static uint8_t pending;
static uint8_t pending_masking;
static uint8_t pending_local;
static int16_t pending_x;                    // pixel column in the window, pixel row in the room
static int16_t pending_y;
// per back buffer and local actor: the cells the actor was drawn into
static uint8_t drawn_valid[2][LOCALS];
static uint8_t drawn_col0[2][LOCALS], drawn_col1[2][LOCALS], drawn_row0[2][LOCALS], drawn_row1[2][LOCALS];
static uint8_t draw_buffer;
static uint8_t scratch_path;
static int8_t box_col0, box_row0;            // the cell of the pose's first byte, the origin of the scratch planes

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
 *  itself. A byte in the unused tail of scratch block 4. */
static void dma_unshift(void)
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

/** An image of 5 planes (4 + mask) of S x H bytes, linear, at `src` in the scratch bank, blitted by MIX jobs: per plane the
 *  destination AND NOT the mask, then OR the plane (plane 4 of the scratch: only OR). The destination is the 4 planes of
 *  the back buffer or, `scratch`, the 5 scratch planes; xy = pixel row << 7 | byte column of the first byte, shift =
 *  pixel offset in the byte. */
static void blit_image(uint16_t src, uint8_t row_bytes, uint8_t height, uint16_t xy, uint8_t shift, uint8_t scratch)
{
  uint16_t plane_size = (uint16_t)row_bytes * height;
  uint8_t per = rows_of_128[row_bytes];
  uint8_t planes = scratch ? 5 : 4;

  for (uint8_t plane = 0; plane < planes; ++plane) {
    uint8_t bank;
    uint8_t location;

    if (scratch) {
      bank = actor_bank_scratch;
      location = plane;
    }
    else {
      bank = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;
      location = (draw_buffer ? 4 : 2) + (plane >> 1);
    }
    for (uint8_t pass = (plane == 4) ? 1 : 0; pass < 2; ++pass) {
      // pass 0: the destination AND NOT the image's mask; pass 1: OR the plane (plane 4: the mask itself)
      uint8_t source_plane = pass ? plane : 4;
      uint16_t from = src + source_plane * plane_size;
      uint16_t where = xy;
      uint8_t command_hi = pass ? MIN_OR : MIN_AND_NOT;
      uint8_t block_shift = (location << 4) | shift;
      uint8_t modulo_lo = 129 - row_bytes;
      uint16_t modulo = ((uint16_t)block_shift << 8) | modulo_lo;

      command_hi |= XY_DST;
      for (uint8_t left = height, rows; left != 0; left -= rows) {
        uint16_t count;

        rows = (left < per) ? left : per;
        count = ((uint16_t)rows << 8) | row_bytes;
        dma_job(DMA_MIX, count, from, actor_bank_scratch, where, bank, command_hi, modulo);
        from += (uint16_t)rows * row_bytes;
        where += (uint16_t)rows << 7;
      }
    }
  }
}

/** The MIX of a region of cells, both sides in modulo mode with the stride of a plane, 320 bytes: chunks of 16 cells,
 *  rows to about 128 bytes a job. */
static void region_job(uint8_t cmd_hi, uint16_t src, uint8_t src_bank, uint16_t dst, uint8_t dst_bank, uint8_t cells,
                       uint8_t rows)
{
  for (uint8_t c = 0; c < cells; c += 16) {
    uint8_t n = cells - c;
    uint8_t columns;
    uint8_t per = 1;                                        // rows: 128 / (8 n)
    uint16_t modulo;
    uint8_t command_hi = cmd_hi | MOD_BOTH;

    if (n > 16) {
      n = 16;
    }
    columns = n * 8;
    if (n < 16) {
      per = 16 / n;
    }
    modulo = 321 - columns;
    for (uint8_t r = 0; r < rows; r += per) {
      uint8_t k = (rows - r < per) ? rows - r : per;
      uint16_t offset = (uint16_t)r * 320 + (uint16_t)c * 8;
      uint16_t count = ((uint16_t)k << 8) | columns;
      uint16_t src_at = src + offset;
      uint16_t dst_at = dst + offset;

      dma_job(DMA_MIX, count, src_at, src_bank, dst_at, dst_bank, command_hi, modulo);
    }
  }
}

/** Does the room's mask have bits in the visible cells of the box? */
static uint8_t mask_hit(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  uint16_t rows_from = 0xffffU << row0;
  uint16_t rows_to = 0xffffU >> (15 - row1);
  uint16_t rows = rows_from & rows_to;
  uint8_t strip = (uint8_t)(camera_x - 20) + col0;

  for (uint8_t c = col0; c <= col1 && strip < room_strips; ++c, ++strip) {
    uint16_t strip_rows = mask_rows_hi[strip];

    strip_rows = (strip_rows << 8) | mask_rows_lo[strip];
    if (strip_rows & rows) {
      return 1;
    }
  }
  return 0;
}

/** The scratch planes 0-4 cleared over `cells` columns and `rows` cell rows from the origin. */
static void scratch_clear(uint8_t cells, uint8_t rows)
{
  dma_unshift();
  for (uint8_t plane = 0; plane < 5; ++plane) {
    for (uint8_t c = 0; c < cells; c += 16) {
      uint8_t n = cells - c;
      uint8_t columns;
      uint8_t per;
      uint16_t modulo;

      if (n > 16) {
        n = 16;
      }
      columns = n * 8;
      per = 512 / columns;
      modulo = 321 - columns;
      for (uint8_t r = 0; r < rows; r += per) {
        uint8_t k = (rows - r < per) ? rows - r : per;
        uint16_t count = ((uint16_t)k << 8) | columns;
        uint16_t dst = plane * 0x2000U + (uint16_t)r * 320 + (uint16_t)c * 8;

        dma_job(DMA_FILL, count, 0, 0, dst, actor_bank_scratch, 4, modulo);
      }
    }
  }
}

/** The visible cells (col0..col1, row0..row1) of the scratch planes into the back buffer; with `hit` the room mask first
 *  takes its pixels away from the actor's mask and planes. */
static void scratch_merge(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1, uint8_t hit)
{
  uint8_t cells = col1 - col0 + 1;
  uint8_t rows = row1 - row0 + 1;
  uint16_t relative = (uint16_t)(uint8_t)(row0 - box_row0) * 320 + (uint16_t)(uint8_t)(col0 - box_col0) * 8;
  uint16_t buffer = ROOM_OFFSET + (uint16_t)row0 * 320 + (uint16_t)col0 * 8;

  if (hit) {
    uint8_t strip = (uint8_t)(camera_x - 20) + col0;

    uint16_t count = (uint16_t)cells * 8;
    uint16_t strip_offset = (uint16_t)strip << 3;
    uint16_t row_stride = (uint16_t)room_strips << 3;
    uint16_t staging = STAGING + relative;
    uint8_t mask_bank = actor_bank_cache + 1;

    for (uint8_t r = 0; r < rows; ++r) {     // the room mask of the cells, to the places they have in the scratch planes
      uint16_t src = strip_offset + (uint16_t)(row0 + r) * row_stride;
      uint16_t dst = staging + (uint16_t)r * 320;

      dma_job(DMA_COPY, count, src, mask_bank, dst, actor_bank_work, 0, 0);
    }
    region_job(MIN_AND_NOT, staging, actor_bank_work, 4 * 0x2000U + relative, actor_bank_scratch, cells, rows);
    for (uint8_t plane = 0; plane < 4; ++plane) {
      uint16_t plane_dst = plane * 0x2000U + relative;

      region_job(MIN_AND_NOT, staging, actor_bank_work, plane_dst, actor_bank_scratch, cells, rows);
    }
  }
  for (uint8_t plane = 0; plane < 4; ++plane) {
    uint16_t slot = (draw_buffer ? 0x8000U : 0x4000U) + (plane >> 1) * 0x2000U + buffer;
    uint8_t bank = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;
    uint16_t mask_src = 4 * 0x2000U + relative;
    uint16_t plane_src = plane * 0x2000U + relative;

    region_job(MIN_AND_NOT, mask_src, actor_bank_scratch, slot, bank, cells, rows);
    region_job(MIN_OR, plane_src, actor_bank_scratch, slot, bank, cells, rows);
  }
}

/** Makes the draw recorded by gfx_draw_actor_from_cache: the pose of `pending_local` at (pending_x, pending_y), straight into
 *  the back buffer, or through the scratch planes when it reaches over the window or the room's mask hides pixels. */
static void actor_flush(void)
{
  uint8_t l = pending_local;
  uint8_t row_bytes = ((pose_w[l] + 7) >> 3) + 1;
  uint8_t height = pose_h[l];
  int16_t col, row, col1, row1;
  uint8_t shift, prow, col0, colv, row0, rowv;
  uint8_t hit = 0;
  uint16_t pose_src;
  uint16_t xy;

  if (!pending) {
    return;
  }
  pending = 0;
  col = pending_x >> 3;
  shift = (uint8_t)pending_x & 7;
  row = pending_y >> 3;
  prow = (uint8_t)pending_y & 7;
  col1 = col + row_bytes - 1;
  row1 = (pending_y + height - 1) >> 3;
  if (col1 < 0 || col > 39 || row1 < 0 || row > 15 || row1 - row >= SCRATCH_ROWS) {
    return;                                  // nothing of the actor in the room
  }
  scratch_path = 0;
  if (col < 0 || col1 > 39 || row < 0 || row1 > 15) {
    scratch_path = 1;
  }
  col0 = (uint8_t)col;                       // the visible cells
  if (col < 0) {
    col0 = 0;
  }
  colv = (uint8_t)col1;
  if (col1 > 39) {
    colv = 39;
  }
  row0 = (uint8_t)row;
  if (row < 0) {
    row0 = 0;
  }
  rowv = (uint8_t)row1;
  if (row1 > 15) {
    rowv = 15;
  }
  if (pending_masking && room_strips != 0) {
    hit = mask_hit(col0, colv, row0, rowv);
    if (hit) {
      scratch_path = 1;
    }
  }
  box_col0 = (int8_t)col;
  box_row0 = (int8_t)row;
  pose_src = POSE_BASE + pose_addr[l];
  if (scratch_path) {
    uint8_t box_rows = (uint8_t)(row1 - row + 1);

    xy = (uint16_t)prow << 7;
    scratch_clear(row_bytes, box_rows);
    blit_image(pose_src, row_bytes, height, xy, shift, 1);
    scratch_merge(col0, colv, row0, rowv, hit);
  }
  else {
    uint8_t pixel_row = (uint8_t)(row * 8 + prow) + ROOM_ROW;

    xy = (uint16_t)pixel_row << 7;
    xy |= (uint8_t)col;
    blit_image(pose_src, row_bytes, height, xy, shift, 0);
  }
  actor_drawn[draw_buffer] = 1;
  drawn_valid[draw_buffer][l] = 1;
  drawn_col0[draw_buffer][l] = col0;
  drawn_col1[draw_buffer][l] = colv;
  drawn_row0[draw_buffer][l] = row0;
  drawn_row1[draw_buffer][l] = rowv;
}

//-----------------------------------------------------------------------------------------------

/**
  * @brief Starts a drawing pass (C65): the cells the actors covered in the back buffer come back from the room cache.
  *
  * The back buffer is the plane set that is not shown (a pending flip is waited for, as gfx_draw_bg). It holds the picture
  * of the redraw two flips ago with the actors of then: the records of that buffer say where. A bg redraw
  * (gfx_window_copy) made the buffer clean: actor_drawn is 0.
  */
void gfx_restore_actors(void)
{
  while (display_flip_request) {
  }
  draw_buffer = display_shown_buffer ^ 1;
  pending = 0;
  canvas_open = 0;
  uint8_t buffer = draw_buffer;
  uint8_t room_drawn = actor_drawn[buffer];
  uint16_t buffer_base = buffer ? 0x8000U : 0x4000U;
  uint16_t row_stride = (uint16_t)room_strips << 3;

  for (uint8_t l = 0; l < LOCALS; ++l) {
    if (!drawn_valid[buffer][l]) {
      continue;
    }
    drawn_valid[buffer][l] = 0;
    if (room_drawn && room_strips != 0) {
      uint8_t col0 = drawn_col0[buffer][l];
      uint8_t cells = drawn_col1[buffer][l] - col0 + 1;
      uint8_t strip = (uint8_t)(camera_x - 20) + col0;
      uint8_t row0 = drawn_row0[buffer][l];
      uint8_t row1 = drawn_row1[buffer][l];
      uint16_t count = (uint16_t)cells * 8;
      uint16_t strip_offset = (uint16_t)strip << 3;

      for (uint8_t plane = 0; plane < 4; ++plane) {
        uint16_t slot = buffer_base + (plane >> 1) * 0x2000U + ROOM_OFFSET + (uint16_t)col0 * 8;
        uint8_t bank = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;
        uint16_t plane_offset = (uint16_t)room_strips * 128 * plane;

        for (uint8_t row = row0; row <= row1; ++row) {
          uint16_t src = plane_offset + (uint16_t)row * row_stride + strip_offset;
          uint16_t dst = slot + (uint16_t)row * 320;

          dma_job(DMA_COPY, count, src, actor_bank_cache, dst, bank, 0, 0);
        }
      }
    }
  }
  actor_drawn[draw_buffer] = 0;
}

/**
  * @brief Starts composing the pose of an actor.
  *
  * The actor before it is drawn first. Returns 0 if the box is outside the window: the actor stays dirty.
  *
  * @param rrb_idx The actor's local id.
  * @param pos_x Left edge of the box in the room, in pixels.
  * @param pos_y Top edge of the box in pixels.
  * @param width Width and height of the box in pixels.
  * @param palette The actor's palette: actor + 1, 15 in a dark room (its colour table).
  */
uint8_t gfx_prepare_actor_drawing(uint8_t rrb_idx, int16_t pos_x, int16_t pos_y, uint8_t width, uint8_t height, uint8_t palette)
{
  int16_t window_x = pos_x - (int16_t)((camera_x - 20) << 3);
  uint8_t box_cells;
  uint8_t box_rows;
  uint8_t global_id;

  actor_flush();
  if (window_x >= 320 || window_x + width < 0 || pos_y + height < 0) {
    return 0;
  }
  if (width == 0 || width > 248 || height == 0 || height > POSE_MAX_HEIGHT) {
    fatal_error(ERR_GFXMEM_ALLOC_FAILED);
  }
  if (cmap_changed != 0) {
    cache_drop_tables();
  }
  canvas_local = rrb_idx;
  canvas_w = width;
  canvas_h = height;
  global_id = local_actors.global_id[rrb_idx];
  canvas_costume = actors.costume[global_id];
  canvas_table = 0;
  if (palette != 0 && palette <= CMAP_TABLES) {
    canvas_table = palette - 1;
  }
  canvas_open = 1;
  box_cells = ((width + 7) >> 3) + 1;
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
  blit_image(cel_get_addr, row_bytes, height, xy, xpos & 7, 1);
}

/** The composed pose in the scratch planes becomes the actor's pose in the cache: per plane
 *  and chunk of rows one XY source COPY of the cells into S x H linear bytes. */
void gfx_store_actor_to_cache(void)
{
  uint8_t row_bytes = ((canvas_w + 7) >> 3) + 1;
  uint16_t plane_size = (uint16_t)row_bytes * canvas_h;
  uint16_t size = plane_size * 5;
  uint8_t per = rows_of_128[row_bytes];

  if (!canvas_open) {
    return;
  }
  canvas_open = 0;
  if (size > POSE_SIZE) {
    fatal_error(ERR_GFXMEM_ALLOC_FAILED);
  }
  if (pose_ring + size > POSE_SIZE) {
    pose_ring = 0;
  }
  uint16_t new_end = pose_ring + size;

  for (uint8_t l = 0; l < LOCALS; ++l) {
    if (!pose_valid[l]) {
      continue;
    }
    uint16_t old_start = pose_addr[l];
    uint16_t old_end = old_start + pose_size[l];

    if (old_start < new_end && old_end > pose_ring) {
      pose_valid[l] = 0;
    }
  }
  pose_valid[canvas_local] = 1;
  pose_flags[canvas_local] = canvas_table + 1;
  pose_w[canvas_local] = canvas_w;
  pose_h[canvas_local] = canvas_h;
  pose_addr[canvas_local] = pose_ring;
  pose_size[canvas_local] = size;
  for (uint8_t plane = 0; plane < 5; ++plane) {
    uint16_t dst = POSE_BASE + pose_ring + plane * plane_size;
    uint16_t xy = 0;
    uint8_t block = plane << 4;
    uint8_t modulo_lo = 129 - row_bytes;
    uint16_t modulo = ((uint16_t)block << 8) | modulo_lo;

    for (uint8_t left = canvas_h, rows; left != 0; left -= rows) {
      uint16_t count;

      rows = (left < per) ? left : per;
      count = ((uint16_t)rows << 8) | row_bytes;
      dma_job(DMA_COPY, count, xy, actor_bank_scratch, dst, actor_bank_scratch, XY_SRC, modulo);
      dst += (uint16_t)rows * row_bytes;
      xy += (uint16_t)rows << 7;
    }
  }
  pose_ring += size;
}

/**
  * @brief Draws the actor's cached pose at a place.
  *
  * The actor before it is drawn first; the draw itself comes with the masking call, the next actor or finalize.
  *
  * @param local_id The actor's local id.
  * @param pos_x Left edge of the pose's box in the room, in pixels.
  * @param pos_y Top edge of the box.
  * @param masking The walk box has a mask.
  * @return 0 the box is outside the window, 1 drawn, 2 the pose is not in the cache.
  */
uint8_t gfx_draw_actor_from_cache(uint8_t local_id, int16_t pos_x, int16_t pos_y, uint8_t masking)
{
  int16_t window_x = pos_x - (int16_t)((camera_x - 20) << 3);

  actor_flush();
  if (cmap_changed != 0) {
    cache_drop_tables();
  }
  if (!pose_valid[local_id]) {
    return 2;
  }
  int16_t pose_right = window_x + pose_w[local_id];
  int16_t pose_bottom = pos_y + pose_h[local_id];

  if (window_x >= 320 || pose_right < 0 || pose_bottom < 0) {
    return 0;
  }
  pending = 1;
  pending_local = local_id;
  pending_masking = masking;
  pending_x = window_x;
  pending_y = pos_y;
  return 1;
}

/** The actor's pose is placed (gfx.c:1478): the draw is made, the room's mask is applied by it (pending_masking). */
void gfx_apply_actor_masking(int16_t xpos, int8_t ypos, uint8_t masking)
{
  actor_flush();
}

/** All actors are drawn (gfx.c:1524): the last one is. */
void gfx_finalize_actor_drawing(void)
{
  actor_flush();
}
