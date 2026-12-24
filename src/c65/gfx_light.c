/* MEGASPUTM on the C65: the flashlight of the gfx module.
 *
 * In a dark room the planes of a set are black under the actors, except where the flashlight shines: there they hold the
 * canvas (gfx_bg.c, gfx_obj.c), with the lines above and below the light black and its corners rounded. The light starts at
 * a cell column and at any pixel line, as in MEGASPUTM (gfx2_update_flashlight, gfx.c). Each plane set has a record of the
 * light it holds. A picture paints only what differs: black where the light left, the canvas where it came, and the cells of
 * its edge. The cells well inside both lights stay as they are, so an actor standing there is not drawn again.
 *
 * Replaces gfx2_update_flashlight of gfx.c behind gfx.h. gfx_picture.c calls light_draw and light_restore through map.s.
 * Code section: code_actor2 (the bank at $1a000 of gfx_cel.c).
 */
#include "gfx.h"
#include "input.h"
#include "vm.h"
#include "c65/gfx_c65.h"
#include <stdint.h>

#define ROW_STRIDE     320           // bytes of a cell row in a plane of a set
#define ROOM_OFFSET    640           // the room in a plane slot
#define SLOT_STEP      0x2000U       // planes 0 and 2, 1 and 3 of a set: the same place in the next slot
#define WINDOW_COLUMNS 40
#define WINDOW_ROWS    16
#define BANK_OFFSET    0x8000U       // this bank is at $2000 for the CPU and at $1a000 for the DMAgic

#define DMA_MIX        0x01
#define DMA_FILL       0x03
#define DMA_SRC_HOLD   0x02
#define MIN_AND_NOT    0x40          // minterm: destination AND NOT source

struct cells {                       // window cells; col0 > col1: none
  uint8_t col0, col1, row0, row1;
};

extern const uint8_t cel_bank_work, cel_bank_scratch, cel_bank_cache, cel_bank_win_a, cel_bank_win_b;   // cel.s

#pragma clang section text="code_actor2" rodata="cdata_actor2" data="data_actor2" bss="zdata"

struct light_change light_change;    // what light_draw changed, for gfx_picture.c

#pragma clang section bss="bss_actor2"

// the light as the cursor asks for it
static uint8_t light_col0, light_col1;
static uint8_t light_line;           // its first pixel line in the room
static uint8_t light_lines;          // 0: no light
// the light each plane set holds
static uint8_t set_col0[2];
static uint8_t set_col1[2];
static uint8_t set_line[2];
static uint8_t set_lines[2];

// The round corners (gfx.c flashlight_corner_tl_init, _tr_init; the lower ones upside down), a set bit is black. With 8 empty
// lines on both sides: a corner that starts at line n of a cell is read from 8 - n on, for this cell and the one below.
#define CORNER_SIZE    24
static const uint8_t corners[4 * CORNER_SIZE] = {
  0, 0, 0, 0, 0, 0, 0, 0,  0xff, 0xf8, 0xf0, 0xe0, 0xc0, 0x80, 0x80, 0x00,  0, 0, 0, 0, 0, 0, 0, 0,    // upper left
  0, 0, 0, 0, 0, 0, 0, 0,  0xff, 0x3f, 0x0f, 0x0f, 0x03, 0x03, 0x03, 0x00,  0, 0, 0, 0, 0, 0, 0, 0,    // upper right
  0, 0, 0, 0, 0, 0, 0, 0,  0x00, 0x80, 0x80, 0xc0, 0xe0, 0xf0, 0xf8, 0xff,  0, 0, 0, 0, 0, 0, 0, 0,    // lower left
  0, 0, 0, 0, 0, 0, 0, 0,  0x00, 0x03, 0x03, 0x03, 0x0f, 0x0f, 0x3f, 0xff,  0, 0, 0, 0, 0, 0, 0, 0,    // lower right
};

//-----------------------------------------------------------------------------------------------

/** Address of a window cell in planes 0 and 1 of the back set. */
static uint16_t cell_address(uint8_t col, uint8_t row)
{
  uint16_t address = picture_set ? 0x8000U + ROOM_OFFSET : 0x4000U + ROOM_OFFSET;

  address += (uint16_t)row * ROW_STRIDE;
  address += (uint16_t)col << 3;
  return address;
}

/** The job of dma_series_list for the four planes of the set, from the same source: two of a window bank a series. */
static void four_planes(uint16_t src, uint16_t dst)
{
  dma_series_step_src = 0;
  dma_series_step_dst = SLOT_STEP;
  dma_series_list.src = src;
  dma_series_list.dst = dst;
  dma_series_list.dst_bank = cel_bank_win_a;
  dma_series(2);
  dma_series_list.dst = dst;
  dma_series_list.dst_bank = cel_bank_win_b;
  dma_series(2);
}

/** Black cells: FILLs of at most 256 bytes. No barrel shift may be left from an actor. */
static void paint_black(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  uint8_t rows = row1 - row0 + 1;

  dma_series_list.command = DMA_FILL;
  dma_series_list.src_bank = 0;
  dma_series_list.command_hi = DMA_DST_MODULO;
  dma_series_step_src = 0;
  for (uint8_t col = col0; col <= col1; col += 16) {
    uint8_t cells = col1 - col + 1;
    uint8_t columns;
    uint8_t per;
    uint16_t dst = cell_address(col, row0);

    if (cells > 16) {
      cells = 16;
    }
    columns = cells << 3;
    per = 32 / cells;
    dma_series_list.count = columns;
    dma_series_list.modulo = ROW_STRIDE + 1 - columns;
    dma_series_list.src = 0;
    dma_series_rows = per;
    dma_series_step_dst = (uint16_t)per * ROW_STRIDE;
    for (uint8_t plane = 0; plane < 4; ++plane) {
      uint16_t plane_dst = dst;

      if (plane & 2) {
        plane_dst += SLOT_STEP;
      }
      dma_series_list.dst = plane_dst;
      dma_series_list.dst_bank = (plane & 1) ? cel_bank_win_b : cel_bank_win_a;
      dma_series_chunked(rows);
    }
  }
}

/** Cells of the canvas. A narrow column goes through the decode area in one modulo job a plane and side (the canvas and the
 *  set have different row strides, a job has one modulo), else a linear COPY a cell row. */
static void paint_canvas(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  uint8_t cells = col1 - col0 + 1;
  uint8_t rows = row1 - row0 + 1;
  uint8_t strip = (uint8_t)camera_x - 20 + col0;
  uint16_t columns = (uint16_t)cells << 3;
  uint16_t row_stride = (uint16_t)room_strips << 3;
  uint16_t plane_size = (uint16_t)room_strips << 7;
  uint16_t src = (uint16_t)strip << 3;
  uint16_t dst = cell_address(col0, row0);

  src += row0 * row_stride;
  dma_series_list.command = DMA_COPY;
  if (cells <= 2 && rows > 3 && cells * rows <= 16) {
    dma_series_list.count = columns | ((uint16_t)rows << 8);
    dma_series_list.src = src;
    dma_series_list.src_bank = cel_bank_cache;
    dma_series_list.dst = WORK_LIN;
    dma_series_list.dst_bank = cel_bank_work;
    dma_series_list.command_hi = DMA_SRC_MODULO;
    dma_series_list.modulo = row_stride + 1 - columns;
    dma_series_step_src = plane_size;
    dma_series_step_dst = 128;
    dma_series(4);
    dma_series_list.src_bank = cel_bank_work;
    dma_series_list.command_hi = DMA_DST_MODULO;
    dma_series_list.modulo = ROW_STRIDE + 1 - columns;
    dma_series_step_src = 2 * 128;
    dma_series_step_dst = SLOT_STEP;
    dma_series_list.src = WORK_LIN;
    dma_series_list.dst = dst;
    dma_series_list.dst_bank = cel_bank_win_a;
    dma_series(2);
    dma_series_list.src = WORK_LIN + 128;
    dma_series_list.dst = dst;
    dma_series_list.dst_bank = cel_bank_win_b;
    dma_series(2);
    return;
  }
  dma_series_list.count = columns;
  dma_series_list.src_bank = cel_bank_cache;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo = 0;
  dma_series_step_src = row_stride;
  dma_series_step_dst = ROW_STRIDE;
  for (uint8_t plane = 0; plane < 4; ++plane) {
    uint16_t plane_dst = dst;

    if (plane & 2) {
      plane_dst += SLOT_STEP;
    }
    dma_series_list.src = src;
    dma_series_list.dst = plane_dst;
    dma_series_list.dst_bank = (plane & 1) ? cel_bank_win_b : cel_bank_win_a;
    dma_series(rows);
    src += plane_size;
  }
}

/** Lines `line` .. `line + lines - 1` of the cells col0..col1 of a row black: COPYs of a zero byte, since a FILL with one
 *  column in modulo mode is not safe. */
static void paint_edge(uint8_t col0, uint8_t col1, uint8_t row, uint8_t line, uint8_t lines)
{
  uint16_t zero = (uint16_t)corners + BANK_OFFSET;

  dma_series_list.command = DMA_COPY;
  dma_series_list.src_bank = 1;
  dma_series_list.command_hi = DMA_SRC_HOLD | DMA_DST_MODULO;
  dma_series_list.modulo = 9 - lines;
  for (uint8_t col = col0; col <= col1; col += 16) {
    uint8_t cells = col1 - col + 1;
    uint16_t dst = cell_address(col, row) + line;

    if (cells > 16) {
      cells = 16;
    }
    dma_series_list.count = lines | ((uint16_t)cells << 8);
    four_planes(zero, dst);
  }
}

/** One round corner, its 8 lines from `line` on, in the cell rows row0..row1. */
static void paint_corner(uint8_t corner, uint8_t col, uint8_t line, uint8_t row0, uint8_t row1)
{
  uint8_t shift = line & 7;
  uint8_t first = line >> 3;
  uint8_t last = (line + 7) >> 3;
  uint8_t offset = corner * CORNER_SIZE + 8 - shift;
  uint16_t src = (uint16_t)corners + BANK_OFFSET;

  if (first < row0) {
    ++first;
    offset += 8;
  }
  if (last > row1) {
    --last;
  }
  if (first < row0 || last > row1 || first > last) {
    return;
  }
  uint8_t rows = last - first + 1;
  uint16_t dst = cell_address(col, first);

  src += offset;
  dma_series_list.command = DMA_MIX;
  dma_series_list.count = 8 | ((uint16_t)rows << 8);
  dma_series_list.src_bank = 1;
  dma_series_list.command_hi = MIN_AND_NOT | DMA_DST_MODULO;
  dma_series_list.modulo = ROW_STRIDE - 7;
  four_planes(src, dst);
}

/** Cells of the light that the back set holds: the canvas, then what the edge takes away. */
static void paint_light(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  uint8_t set = picture_set;
  uint8_t line = set_line[set];
  uint8_t end = line + set_lines[set];
  uint8_t shift = line & 7;
  uint8_t lower = end - 8;                             // the lower corners start here
  uint8_t left = set_col0[set];
  uint8_t right = set_col1[set];

  paint_canvas(col0, col1, row0, row1);
  if (shift) {
    uint8_t first_row = line >> 3;
    uint8_t last_row = end >> 3;

    if (row0 == first_row) {
      paint_edge(col0, col1, first_row, 0, shift);
    }
    if (row1 == last_row) {
      paint_edge(col0, col1, last_row, shift, 8 - shift);
    }
  }
  if (col0 == left) {
    paint_corner(0, left, line, row0, row1);
    paint_corner(2, left, lower, row0, row1);
  }
  if (col1 == right) {
    paint_corner(1, right, line, row0, row1);
    paint_corner(3, right, lower, row0, row1);
  }
}

static void paint(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1, uint8_t lit)
{
  if (lit) {
    paint_light(col0, col1, row0, row1);
  }
  else {
    paint_black(col0, col1, row0, row1);
  }
}

/** Paints the cells of `area` that are not in `keep`: at most four rectangles. */
static void paint_rest(const struct cells *area, const struct cells *keep, uint8_t lit)
{
  uint8_t col0 = area->col0;
  uint8_t col1 = area->col1;
  uint8_t row0 = area->row0;
  uint8_t row1 = area->row1;
  uint8_t keep_col0 = keep->col0;
  uint8_t keep_col1 = keep->col1;
  uint8_t top = keep->row0;
  uint8_t bottom = keep->row1;

  if (col0 > col1) {
    return;
  }
  if (keep_col0 > keep_col1 || top > bottom || keep_col0 > col1 || keep_col1 < col0 || top > row1 || bottom < row0) {
    paint(col0, col1, row0, row1, lit);
    return;
  }
  if (row0 < top) {
    paint(col0, col1, row0, top - 1, lit);
  }
  else {
    top = row0;
  }
  if (row1 > bottom) {
    paint(col0, col1, bottom + 1, row1, lit);
  }
  else {
    bottom = row1;
  }
  if (col0 < keep_col0) {
    paint(col0, keep_col0 - 1, top, bottom, lit);
  }
  if (col1 > keep_col1) {
    paint(keep_col1 + 1, col1, top, bottom, lit);
  }
}

/** The cells a light touches. */
static void light_cells(struct cells *cells, uint8_t col0, uint8_t col1, uint8_t line, uint8_t lines)
{
  cells->col0 = 1;
  cells->col1 = 0;
  cells->row0 = 0;
  cells->row1 = 0;
  if (lines) {
    uint8_t last = line + lines - 1;

    cells->col0 = col0;
    cells->col1 = col1;
    cells->row0 = line >> 3;
    cells->row1 = last >> 3;
  }
}

//-----------------------------------------------------------------------------------------------

/**
  * @brief The light in the back set as it is now (gfx_picture_begin, in a dark room).
  *
  * What it changed is left in light_change.
  *
  * @param whole The set is black: it holds no light. Else it holds that of its record, and the canvas has not changed.
  *
  * Code section: code_actor2
  */
void light_draw(uint8_t whole)
{
  uint8_t set = picture_set;
  uint8_t lines = light_lines;
  uint8_t old_col0 = set_col0[set];
  uint8_t old_col1 = set_col1[set];
  uint8_t old_line = set_line[set];
  uint8_t old_lines = set_lines[set];
  struct cells before;
  struct cells now;
  struct cells keep;

  PICTURE_GUARD();
  if (whole) {
    old_lines = 0;
  }
  if (VAR_DIRECT8(VAR_CURRENT_LIGHTS) != 12) {
    lines = 0;
  }
  light_change.changed = 0;
  light_change.keep_col0 = 1;
  light_change.keep_col1 = 0;
  if (lines == old_lines) {
    if (lines == 0 || (light_col0 == old_col0 && light_col1 == old_col1 && light_line == old_line)) {
      set_lines[set] = lines;
      return;
    }
  }
  set_col0[set] = light_col0;
  set_col1[set] = light_col1;
  set_line[set] = light_line;
  set_lines[set] = lines;
  light_cells(&before, old_col0, old_col1, old_line, old_lines);
  light_cells(&now, light_col0, light_col1, light_line, lines);

  // the cells that are the same in both lights
  light_cells(&keep, 0, 0, 0, 0);
  if (lines && old_lines) {
    uint8_t col0 = max(old_col0, light_col0);
    uint8_t col1 = min(old_col1, light_col1);

    if (light_line == old_line && lines == old_lines) {
      // moved sideways: all but the columns with corners
      if (col1 >= 2) {
        keep.col0 = col0 + 1;
        keep.col1 = col1 - 1;
        keep.row0 = now.row0;
        keep.row1 = now.row1;
        light_change.keep_col0 = keep.col0;
        light_change.keep_col1 = keep.col1;
      }
    }
    else if (lines > 16 && old_lines > 16) {
      // the rows without an edge or a corner
      uint8_t old_top = (old_line + 15) >> 3;
      uint8_t new_top = (light_line + 15) >> 3;
      uint8_t old_bottom = (old_line + old_lines - 8) >> 3;
      uint8_t new_bottom = (light_line + lines - 8) >> 3;

      keep.col0 = col0;
      keep.col1 = col1;
      keep.row0 = max(old_top, new_top);
      keep.row1 = min(old_bottom, new_bottom) - 1;
    }
  }
  paint_rest(&before, &now, 0);
  paint_rest(&now, &keep, 1);
  light_change.changed = 1;
  light_change.old_col0 = before.col0;
  light_change.old_col1 = before.col1;
  light_change.old_row0 = before.row0;
  light_change.old_row1 = before.row1;
  light_change.new_col0 = now.col0;
  light_change.new_col1 = now.col1;
  light_change.new_row0 = now.row0;
  light_change.new_row1 = now.row1;
}

/**
  * @brief Window cells of the back set as they are in the dark without actors: black, or the light the set holds.
  *
  * Code section: code_actor2
  */
void light_restore(uint8_t col0, uint8_t col1, uint8_t row0, uint8_t row1)
{
  uint8_t set = picture_set;
  struct cells light;

  PICTURE_GUARD();
  // a plain COPY first: the last job may be the blit of a pose, whose barrel shift a FILL would take over
  dma_series_list.command = DMA_COPY;
  dma_series_list.count = 1;
  dma_series_list.src = 0x9ff0;                        // a byte in the unused tail of scratch block 4
  dma_series_list.src_bank = cel_bank_scratch;
  dma_series_list.dst = 0x9ff0;
  dma_series_list.dst_bank = cel_bank_scratch;
  dma_series_list.command_hi = 0;
  dma_series_list.modulo = 0;
  dma_series(1);
  paint_black(col0, col1, row0, row1);
  light_cells(&light, set_col0[set], set_col1[set], set_line[set], set_lines[set]);
  col0 = max(col0, light.col0);
  col1 = min(col1, light.col1);
  row0 = max(row0, light.row0);
  row1 = min(row1, light.row1);
  if (light.col0 <= light.col1 && col0 <= col1 && row0 <= row1) {
    paint_light(col0, col1, row0, row1);
  }
}

/**
  * @brief The flashlight follows the cursor (gfx.c:653). If it moved, the actor pass is asked for: it makes the picture.
  *
  * The main loop calls it before the screen update, through map.s (gfx2_update_flashlight).
  *
  * Code section: code_actor2
  */
void light_follow_cursor(void)
{
  uint8_t width = vm_state.flashlight_width;
  uint8_t height = vm_state.flashlight_height;
  uint8_t cursor_column = INPUT_CURSOR_X2 >> 2;
  uint8_t half_width;
  uint8_t half_lines;
  uint8_t top;
  uint8_t col0 = 0;
  uint8_t col1;
  uint8_t line = 0;
  uint8_t lines;

  if (width > WINDOW_COLUMNS) {
    width = WINDOW_COLUMNS;
  }
  if (height > WINDOW_ROWS) {
    height = WINDOW_ROWS;
  }
  if (width == 0) {
    height = 0;                                        // no light
  }
  half_width = width >> 1;
  half_lines = height << 2;
  lines = height << 3;
  if (cursor_column > half_width) {
    uint8_t max_col = WINDOW_COLUMNS - width;

    col0 = cursor_column - half_width;
    if (col0 > max_col) {
      col0 = max_col;
    }
  }
  col1 = col0 + width - 1;
  top = input_cursor_y;
  if (top > 16 + half_lines) {                         // the room starts 16 lines below the cursor's zero
    uint8_t max_line = 128 - lines;

    line = top - 16 - half_lines;
    if (line > max_line) {
      line = max_line;
    }
  }
  if (col0 != light_col0 || col1 != light_col1 || line != light_line || lines != light_lines) {
    light_col0 = col0;
    light_col1 = col1;
    light_line = line;
    light_lines = lines;
    display_flip_hold = 0;                             // the light follows the cursor at once
    vm_update_actors();
  }
}
