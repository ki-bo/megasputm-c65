/* MEGASPUTM on the C65: the picture unit of the gfx module.
 *
 * The room picture lies in two plane sets: one is shown, the other is the back set. The picture unit is the only code
 * that copies the canvas (the room cache with the objects stamped in, gfx_bg.c, gfx_obj.c) into a plane set. Every
 * picture goes: gfx_picture_begin, the actors drawn into the back set (gfx_actor.c), gfx_picture_end, then the flip
 * request (gfx_update_main_screen). The canvas does not change in between.
 * The actor pass only lists its actors (picture_add_actor); gfx_picture_end draws them, when every pose is composed.
 *
 * Each set has a record of what it holds: the camera of its picture, a stale bit per room strip (the canvas strip changed
 * since the set copied it) and per actor in it the box of cells, the pose and the place. A picture repairs only what its
 * set lacks: the stale strips, then the boxes of the actors that changed or left, from the canvas; then it draws the changed
 * actors and those that meet a repaired or drawn area (PICTURE_ACTORS_ALL builds: all). After a camera move or with a set of unknown content the whole window is
 * copied (PICTURE_WHOLE builds: always). Of the stale strips only the cell rows stale_top..stale_bottom of the set have changed. Outside a picture this holds: a set that is not picture_whole equals the canvas
 * window at its set_camera, except its stale strips, with actors inside their boxes only.
 * In a dark room (the lights variable is not 11) the same holds with black and the flashlight (gfx_light.c) for the canvas.
 * PICTURE_CHECK builds make each picture a second time, whole, and compare (picture_check).
 *
 * Code section: code_actor (the bank of gfx_actor.c); actor.c maps it (MAP_CS_ACTOR).
 */
#include "actor.h"
#include "gfx.h"
#include "c65/gfx_c65.h"
#include "dma.h"
#include "vm.h"
#include <stdint.h>

#define PICTURE_COLUMNS 40           // the window, in cells
#define PICTURE_ROWS    16
#define PICTURE_PLANES  4
#define ROW_STRIDE      320          // bytes of a cell row in a plane of a set
#define ROOM_OFFSET     640          // the room is bytes 640-5759 of a plane slot
#define ROOM_SIZE       5120
#define PLANE_SETS      2
#define LOCALS          MAX_LOCAL_ACTORS
#define RECORDS         (PLANE_SETS * LOCALS)
#define STRIP_SIZE      128          // bytes of a strip in a plane
#define RUN_COLUMNS     4            // so many stale strips side by side are copied by cell rows, fewer by columns ...
#define RUN_ROWS        6            // ... unless so few cell rows or less have changed

#define DMA_FILL        0x03

extern const uint8_t actor_bank_work, actor_bank_cache, actor_bank_win_a, actor_bank_win_b;
extern const uint8_t actor_bank_scratch;
// display.s
extern volatile uint8_t display_shown_buffer;
extern volatile uint8_t display_flip_request;
// gfx_actor.c
extern uint8_t actor_list[12];
extern uint8_t pose_number[LOCALS];
extern uint8_t actor_col0, actor_col1, actor_row0, actor_row1;
uint8_t actor_cells(uint8_t local_id, int16_t window_x, int16_t window_y);
void actor_blit(uint8_t local_id, int16_t window_x, int16_t window_y, uint8_t masking);
uint8_t actor_pose_kept(uint8_t local_id);
void dma_unshift(void);

#pragma clang section text="code_actor" rodata="cdata_actor" data="data_actor" bss="zdata"

uint8_t picture_set;                 // the back set being drawn, 0 or 1
uint8_t picture_open;                // 1 between begin and end
uint8_t picture_whole[PLANE_SETS];   // 1: nothing in the set is known, its next picture is whole
uint8_t canvas_stale[MAX_STRIPS];    // per room strip: bit s set = the canvas strip changed since set s copied it
uint8_t stale_top[PLANE_SETS];       // per set: the cell rows that changed in its stale strips, one range for all of them ...
uint8_t stale_bottom[PLANE_SETS];    // ... top > bottom: none is stale
#ifdef PICTURE_DEBUG
uint8_t picture_flip_waits;          // turns gfx_picture_begin waited for a flip (stops at 255): 0 in the main loop, which waits itself
#endif
#ifdef PICTURE_CHECK
// the picture as it was made: planes 0 and 1 in the decode bank behind the poses, 2 and 3 in the scratch bank behind the cels
#define CHECK_AREA_LOW  0xd800U      // POSE_BASE + POSE_SIZE
#define CHECK_AREA_HIGH 0xd000U
#define CHECK_CHUNK     128
uint16_t picture_checks;             // pictures compared, and those not (a pose was overwritten): the host reads them
uint8_t picture_check_skipped;
uint8_t picture_check_plane;         // the first difference: plane, chunk of 128 bytes
uint8_t picture_check_chunk;
#endif

#pragma clang section bss="bss_actor"

static uint8_t set_camera[PLANE_SETS];                 // camera_x of the set's picture
static uint8_t set_dark[PLANE_SETS];                   // the set was made in a dark room: black where no flashlight shines
static uint8_t picture_dark;                           // the same of this picture
// what the sets hold of the actors: record local id of set 0, then those of set 1 (record_of)
static uint8_t box_valid[RECORDS];                     // the set holds the actor, inside these window cells
static uint8_t box_col0[RECORDS];
static uint8_t box_col1[RECORDS];
static uint8_t box_row0[RECORDS];
static uint8_t box_row1[RECORDS];
static uint8_t box_pose[RECORDS];                      // the pose drawn (pose_number; POSE_NONE: replaced), its place and the masking
static int16_t box_x[RECORDS];
static int16_t box_y[RECORDS];
static uint8_t box_masking[RECORDS];
static uint8_t box_rank[RECORDS];                      // its turn in the draw order of the set's picture
// the actors of the picture, in draw order
static uint8_t list_count;
static uint8_t list_forced;                            // picture_draw_all ran: an actor is drawn when it is listed
static uint8_t list_local[LOCALS];
static int16_t list_x[LOCALS];                         // pixel column in the window, pixel row in the room
static int16_t list_y[LOCALS];
static uint8_t list_masking[LOCALS];
static uint8_t actor_kept[LOCALS];                     // per local actor: the set holds it as the list asks
// per window strip the cell rows changed in this picture (top > bottom: none); only used if the set was not whole
static uint8_t touched_top[PICTURE_COLUMNS];
static uint8_t touched_bottom[PICTURE_COLUMNS];

//-----------------------------------------------------------------------------------------------

/** Address of the room's first cell of a plane in the back set. */
static uint16_t picture_plane_address(uint8_t plane)
{
  uint16_t slot = picture_set ? 0x8000U : 0x4000U;

  if (plane & 2) {
    slot += 0x2000U;
  }
  return slot + ROOM_OFFSET;
}

/** The window cells col0..col1, row0..row1 from the canvas into the back set: per plane a series of one linear COPY a cell
 *  row, INT jobs from 192 bytes (dma_series). */
static void picture_restore_box(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  uint8_t cells = col1 - col0 + 1;
  uint8_t rows = row1 - row0 + 1;
  uint16_t strip = camera_x - 20 + col0;
  uint16_t row_stride = (uint16_t)room_strips << 3;
  uint16_t plane_size = (uint16_t)room_strips << 7;
  uint16_t plane_src = (strip << 3) + row0 * row_stride;
  uint16_t cell_offset = (uint16_t)row0 * ROW_STRIDE + ((uint16_t)col0 << 3);

  PICTURE_GUARD();
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = (uint16_t)cells << 3;
  dma_series_list.src_bank = actor_bank_cache;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo = 0;
  dma_series_step_src = row_stride;
  dma_series_step_dst = ROW_STRIDE;
  for (uint8_t plane = 0; plane < PICTURE_PLANES; ++plane) {
    uint16_t dst = picture_plane_address(plane);

    dma_series_list.src = plane_src;
    dma_series_list.dst = dst + cell_offset;
    dma_series_list.dst_bank = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;
    dma_series(rows);
    plane_src += plane_size;
  }
}

/** The window strips column .. column + count - 1, all cell rows. */
static void picture_copy_columns(uint8_t column, uint8_t count)
{
  uint8_t last = column + count - 1;

  picture_restore_box(column, last, 0, PICTURE_ROWS - 1);
}

/** One window strip. The canvas and the set have different row strides, a job has one modulo: the four planes are gathered
 *  in the decode area (128 bytes each), then scattered into the set, two planes of a window bank a series. */
static void picture_copy_strip(uint8_t column)
{
  uint16_t strip = camera_x - 20 + column;
  uint16_t row_stride = (uint16_t)room_strips << 3;
  uint16_t dst = picture_plane_address(0) + ((uint16_t)column << 3);

  PICTURE_GUARD();
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = 8 | (PICTURE_ROWS << 8);
  dma_series_list.src = strip << 3;
  dma_series_list.src_bank = actor_bank_cache;
  dma_series_list.dst = WORK_LIN;
  dma_series_list.dst_bank = actor_bank_work;
  dma_series_list.command_hi = DMA_SRC_MODULO;
  dma_series_list.modulo = row_stride - 7;
  dma_series_step_src = (uint16_t)room_strips << 7;
  dma_series_step_dst = STRIP_SIZE;
  dma_series(PICTURE_PLANES);
  dma_series_list.src_bank = actor_bank_work;
  dma_series_list.command_hi = DMA_DST_MODULO;
  dma_series_list.modulo = ROW_STRIDE - 7;
  dma_series_step_src = 2 * STRIP_SIZE;
  dma_series_step_dst = 0x2000U;                       // planes 0 and 2, 1 and 3: the slots of the set
  dma_series_list.src = WORK_LIN;
  dma_series_list.dst = dst;
  dma_series_list.dst_bank = actor_bank_win_a;
  dma_series(2);
  dma_series_list.src = WORK_LIN + STRIP_SIZE;
  dma_series_list.dst = dst;
  dma_series_list.dst_bank = actor_bank_win_b;
  dma_series(2);
}

/** Room 0 ("the void"): the room area of the back set black. The cutter of dma_trigger makes parts of the FILLs. */
static void picture_fill(void)
{
  PICTURE_GUARD();
  for (uint8_t plane = 0; plane < PICTURE_PLANES; ++plane) {
    uint16_t dst = picture_plane_address(plane);

    actor_list[0] = DMA_FILL;
    actor_list[1] = (uint8_t)ROOM_SIZE;
    actor_list[2] = (uint8_t)(ROOM_SIZE >> 8);
    actor_list[3] = 0;
    actor_list[4] = 0;
    actor_list[5] = 0;
    actor_list[6] = (uint8_t)dst;
    actor_list[7] = (uint8_t)(dst >> 8);
    actor_list[8] = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;
    actor_list[9] = 0;
    actor_list[10] = 0;
    actor_list[11] = 0;
    dma_trigger((void *)actor_list);
  }
}

/** No strip of the window is stale in the set any more. A strip out of it may be: it comes into view with a camera move, and
 *  that picture is whole. */
static void stale_rows_forget(uint8_t set)
{
  stale_top[set] = PICTURE_ROWS;
  stale_bottom[set] = 0;
}

/** The strips of the window whose canvas changed since this set copied them: their changed cell rows, and their marks off. */
static void picture_copy_stale(uint8_t set_bit)
{
  uint8_t top = stale_top[picture_set];
  uint8_t bottom = stale_bottom[picture_set];
  uint8_t rows = bottom - top + 1;
  uint8_t strip = (uint8_t)(camera_x - 20);
  uint8_t column = 0;

  while (column < PICTURE_COLUMNS && strip < room_strips) {
    uint8_t first = column;
    uint8_t count;

    while (column < PICTURE_COLUMNS && strip < room_strips) {
      if (!(canvas_stale[strip] & set_bit)) {
        break;
      }
      canvas_stale[strip] &= ~set_bit;
      touched_top[column] = top;
      touched_bottom[column] = bottom;
      ++strip;
      ++column;
    }
    count = column - first;
    if (count >= RUN_COLUMNS || (count != 0 && rows <= RUN_ROWS)) {
      uint8_t last = column - 1;

      picture_restore_box(first, last, top, bottom);
    }
    else {
      for (uint8_t c = first; c < column; ++c) {
        picture_copy_strip(c);
      }
    }
    ++strip;                                           // this one is not stale (or the window ends)
    ++column;
  }
  stale_rows_forget(picture_set);
}

/** Is a strip of the window stale in this set? */
static uint8_t picture_any_stale(uint8_t set_bit)
{
  uint8_t strip = (uint8_t)(camera_x - 20);

  for (uint8_t column = 0; column < PICTURE_COLUMNS && strip < room_strips; ++column) {
    if (canvas_stale[strip] & set_bit) {
      return 1;
    }
    ++strip;
  }
  return 0;
}

/** The whole window without actors: the canvas; in a dark room black and the flashlight. */
static void picture_make_whole(void)
{
  if (picture_dark) {
    picture_fill();
    light_draw_far(1);
  }
  else {
    picture_copy_columns(0, PICTURE_COLUMNS);
  }
}

/** The record of a local actor in a set. */
static uint8_t record_of(uint8_t set, uint8_t local_id)
{
  if (set) {
    return LOCALS + local_id;
  }
  return local_id;
}

/** The set holds no actor any more. Returns 1 if it held one. */
static uint8_t boxes_forget(uint8_t set)
{
  uint8_t record = record_of(set, 0);
  uint8_t held = 0;

  for (uint8_t l = 0; l < LOCALS; ++l) {
    held |= box_valid[record];
    box_valid[record] = 0;
    ++record;
  }
  return held;
}

/** These window cells of the picture have changed. */
static void touched_add(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  for (uint8_t column = col0; column <= col1; ++column) {
    if (row0 < touched_top[column]) {
      touched_top[column] = row0;
    }
    if (row1 > touched_bottom[column]) {
      touched_bottom[column] = row1;
    }
  }
}

/** The same for a light, without the columns that light_draw left alone. */
static void touched_add_light(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  for (uint8_t column = col0; column <= col1; ++column) {
    if (column < light_change.keep_col0 || column > light_change.keep_col1) {
      touched_add(column, column, row0, row1);
    }
  }
}

/**
  * @brief Starts a picture in the back set: it gets the canvas as it is now.
  *
  * The back set is the plane set that is not shown. A pending flip is waited for: until line 252 the set shown last is
  * still on the screen. The main loop has already waited for it (irq_wait_vsync behind the request).
  * The actors that the set holds stay: gfx_picture_end knows which of them have changed.
  *
  * Code section: code_actor
  */
void gfx_picture_begin(void)
{
  uint8_t set;
  uint8_t set_bit;
  uint8_t camera;

  while (display_flip_request) {
#ifdef PICTURE_DEBUG
    if (picture_flip_waits != 0xff) {
      ++picture_flip_waits;
    }
#endif
  }
  set = display_shown_buffer ^ 1;
  set_bit = set + 1;                                   // 1 << set
  camera = (uint8_t)camera_x;
  picture_set = set;
  picture_open = 1;
  list_count = 0;
  list_forced = 0;
#ifdef PICTURE_WHOLE
  picture_whole[set] = 1;
#endif
  if (room_strips == 0) {
    uint8_t held = boxes_forget(set);

    if (picture_whole[set] || held) {
      picture_fill();
    }
    picture_whole[set] = 0;
    set_camera[set] = camera;
    return;
  }
  picture_dark = (VAR_DIRECT8(VAR_CURRENT_LIGHTS) != 11);
  if (picture_dark != set_dark[set]) {
    picture_whole[set] = 1;
  }
  else if (picture_dark && picture_any_stale(set_bit)) {
    picture_whole[set] = 1;                            // rare; the mask under an actor may have changed where nothing is lit
  }
  if (picture_whole[set] || set_camera[set] != camera) {
    uint8_t keep = ~set_bit;

    picture_make_whole();
    set_dark[set] = picture_dark;
    // the window's strips are enough: the others come into it only with a camera move, and that picture is whole
    uint8_t strip = camera - 20;

    for (uint8_t column = 0; column < PICTURE_COLUMNS; ++column) {
      if (strip >= room_strips) {
        break;
      }
      canvas_stale[strip] &= keep;
      ++strip;
    }
    stale_rows_forget(set);
    boxes_forget(set);
    picture_whole[set] = 0;
    set_camera[set] = camera;
    return;
  }
  for (uint8_t column = 0; column < PICTURE_COLUMNS; ++column) {
    touched_top[column] = PICTURE_ROWS;
    touched_bottom[column] = 0;
  }
  if (picture_dark) {
    light_draw_far(0);
    if (light_change.changed) {
      touched_add_light(light_change.old_col0, light_change.old_col1, light_change.old_row0, light_change.old_row1);
      touched_add_light(light_change.new_col0, light_change.new_col1, light_change.new_row0, light_change.new_row1);
    }
    return;
  }
  picture_copy_stale(set_bit);
}

//-----------------------------------------------------------------------------------------------
// The actors of the picture

/** Has anything changed inside the box of a record? */
static uint8_t touched_meets(uint8_t record)
{
  uint8_t col1 = box_col1[record];
  uint8_t row0 = box_row0[record];
  uint8_t row1 = box_row1[record];

  for (uint8_t column = box_col0[record]; column <= col1; ++column) {
    if (touched_top[column] <= row1 && touched_bottom[column] >= row0) {
      return 1;
    }
  }
  return 0;
}

/** Draws an entry of the list into the back set and writes its record. */
static void picture_draw_entry(uint8_t entry)
{
  uint8_t l = list_local[entry];
  uint8_t record = record_of(picture_set, l);
  int16_t x = list_x[entry];
  int16_t y = list_y[entry];
  uint8_t masking = list_masking[entry];

  actor_cells(l, x, y);
#ifdef PICTURE_DEBUG
  if (actor_col0 > actor_col1 || actor_col1 >= PICTURE_COLUMNS || actor_row0 > actor_row1 || actor_row1 >= PICTURE_ROWS) {
    picture_stop(FAULT_BOX);
  }
#endif
  actor_blit(l, x, y, masking);
  touched_add(actor_col0, actor_col1, actor_row0, actor_row1);
  box_col0[record] = actor_col0;
  box_col1[record] = actor_col1;
  box_row0[record] = actor_row0;
  box_row1[record] = actor_row1;
  box_pose[record] = pose_number[l];
  box_x[record] = x;
  box_y[record] = y;
  box_masking[record] = masking;
  box_rank[record] = entry;
  box_valid[record] = 1;
}

/** Finds the actors that the back set holds as the list asks: the same pose at the same place, and in the same order. The
 *  order of two standing actors can change: by an elevation, or with equal y by a third actor (actor_sort_and_draw_all). */
static void picture_find_kept(void)
{
  uint8_t last_rank = 0;

  for (uint8_t entry = 0; entry < list_count; ++entry) {
    uint8_t l = list_local[entry];
    uint8_t record = record_of(picture_set, l);

    if (!box_valid[record] || box_pose[record] != pose_number[l] || box_masking[record] != list_masking[entry]) {
      continue;
    }
    if (box_x[record] != list_x[entry] || box_y[record] != list_y[entry]) {
      continue;
    }
    if (box_rank[record] < last_rank) {
      continue;
    }
    last_rank = box_rank[record];
    actor_kept[l] = 1;
  }
}

/** Draws the listed actors. All boxes are restored before the first blit, so none wipes an actor of this picture. An actor
 *  that the set holds as it should be is left alone if nothing under or over it changed; drawn again, it may cover one in
 *  front, which comes later in the list and meets its box. all: every actor is drawn. */
static void picture_draw_actors(uint8_t all)
{
  uint8_t record = record_of(picture_set, 0);

  for (uint8_t l = 0; l < LOCALS; ++l) {
    actor_kept[l] = 0;
  }
  if (!all) {
    picture_find_kept();
  }
  for (uint8_t l = 0; l < LOCALS; ++l) {
    if (box_valid[record] && !actor_kept[l]) {
      uint8_t col0 = box_col0[record];
      uint8_t col1 = box_col1[record];
      uint8_t row0 = box_row0[record];
      uint8_t row1 = box_row1[record];

      if (picture_dark) {
        light_restore_far(col0, col1, row0, row1);
      }
      else {
        picture_restore_box(col0, col1, row0, row1);
      }
      touched_add(col0, col1, row0, row1);
      box_valid[record] = 0;
    }
    ++record;
  }
  for (uint8_t entry = 0; entry < list_count; ++entry) {
    uint8_t l = list_local[entry];

    if (actor_kept[l]) {
      record = record_of(picture_set, l);
      if (!touched_meets(record)) {
        box_rank[record] = entry;
        continue;
      }
    }
    picture_draw_entry(entry);
  }
}

/** Lists an actor for the picture, in draw order (gfx_draw_actor_from_cache). One without a cell in the window is left out,
 *  so its old box is restored. */
void picture_add_actor(uint8_t local_id, int16_t window_x, int16_t window_y, uint8_t masking)
{
  uint8_t entry = list_count;

  if (entry >= LOCALS || !actor_cells(local_id, window_x, window_y)) {
    return;
  }
  list_local[entry] = local_id;
  list_x[entry] = window_x;
  list_y[entry] = window_y;
  list_masking[entry] = masking;
  ++list_count;
  if (list_forced) {
    picture_draw_entry(entry);
  }
}

/** Is the actor in the list of this picture? */
uint8_t picture_lists_actor(uint8_t local_id)
{
  for (uint8_t entry = 0; entry < list_count; ++entry) {
    if (list_local[entry] == local_id) {
      return 1;
    }
  }
  return 0;
}

/** The poses of this picture do not fit into the pose cache together: the listed actors are drawn now, before one of their
 *  poses is overwritten, and the others as they come. Uses the scratch planes. */
void picture_draw_all(void)
{
  if (list_forced) {
    return;
  }
  picture_draw_actors(1);
  list_forced = 1;
}

/** A new pose gets the number `pose`: what a set holds by that number is another one, and is drawn again. */
void picture_pose_replaced(uint8_t pose)
{
  for (uint8_t record = 0; record < RECORDS; ++record) {
    if (box_pose[record] == pose) {
      box_pose[record] = POSE_NONE;
    }
  }
}

#ifdef PICTURE_CHECK
/** Compares the picture with one made whole: a copy of the back set aside, the window copied and every listed actor drawn
 *  (none is skipped), then chunk by chunk a MIX that only tests. A difference stops the engine (picture_stop). The records of the
 *  set stay as they are, and the set holds the whole picture afterwards. */
static void picture_check(void)
{
  uint16_t copy = CHECK_AREA_LOW;

  for (uint8_t entry = 0; entry < list_count; ++entry) {
    if (!actor_pose_kept(list_local[entry])) {
      ++picture_check_skipped;
      return;
    }
  }
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = ROOM_SIZE;
  dma_series_list.dst_bank = actor_bank_work;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo = 0;
  for (uint8_t plane = 0; plane < PICTURE_PLANES; ++plane) {
    if (plane == 2) {
      copy = CHECK_AREA_HIGH;
      dma_series_list.dst_bank = actor_bank_scratch;
    }
    dma_series_list.src = picture_plane_address(plane);
    dma_series_list.src_bank = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;
    dma_series_list.dst = copy;
    dma_series(1);
    copy += ROOM_SIZE;
  }
  if (room_strips == 0) {
    picture_fill();
  }
  else {
    picture_make_whole();
  }
  for (uint8_t entry = 0; entry < list_count; ++entry) {
    uint8_t l = list_local[entry];
    int16_t x = list_x[entry];
    int16_t y = list_y[entry];

    actor_cells(l, x, y);
    actor_blit(l, x, y, list_masking[entry]);
  }
  dma_unshift();
  dma_series_list.command = DMA_MIX_TEST;
  dma_series_list.count = CHECK_CHUNK;
  dma_series_list.src_bank = actor_bank_work;
  dma_series_list.command_hi = MIN_XOR;
  dma_series_list.modulo = 0;
  copy = CHECK_AREA_LOW;
  for (uint8_t plane = 0; plane < PICTURE_PLANES; ++plane) {
    if (plane == 2) {
      copy = CHECK_AREA_HIGH;
      dma_series_list.src_bank = actor_bank_scratch;
    }
    uint16_t made = picture_plane_address(plane);

    dma_series_list.dst_bank = (plane & 1) ? actor_bank_win_b : actor_bank_win_a;
    for (uint8_t chunk = 0; chunk < ROOM_SIZE / CHECK_CHUNK; ++chunk) {
      uint8_t status;

      dma_series_list.src = copy;
      dma_series_list.dst = made;
      dma_series(1);
      status = DMA_STATUS;
      if (status != TEST_EQUAL) {
        picture_check_plane = plane;
        picture_check_chunk = chunk;
        picture_stop(FAULT_RECORD);
      }
      copy += CHECK_CHUNK;
      made += CHECK_CHUNK;
    }
  }
  ++picture_checks;
}
#endif

/**
  * @brief Ends the picture: draws the listed actors, then the flip may be requested.
  *
  * The last blit leaves its barrel shift in the DMAgic, which would shift the next FILL of any unit.
  *
  * Code section: code_actor
  */
void gfx_picture_end(void)
{
  if (!list_forced) {
#ifdef PICTURE_ACTORS_ALL
    picture_draw_actors(1);
#else
    picture_draw_actors(0);
#endif
  }
  dma_unshift();
#ifdef PICTURE_CHECK
  picture_check();
#endif
  picture_open = 0;
}
