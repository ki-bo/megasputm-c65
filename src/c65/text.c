/* MEGASPUTM on the C65: the text screen: dialog, sentence line, verbs, inventory.
 *
 * Replaces the text functions of gfx.c (gfx_print_dialog :1070, gfx_print_interface_text :1601,
 * gfx_change_interface_text_style :1620, gfx_clear_dialog :1050, gfx_clear_sentence, gfx_clear_verbs,
 * gfx_clear_inventory :1631-1646) behind gfx.h. The text screen is two matrices of the VIC window (40 screen codes a
 * row, window A: $0800 the dialog, $3800 the rows below the room) and the colour data (window B $f800), all written by DMA: the MEGA65's screen RAM has 120 characters a
 * row, 16 bit each, with the colour in colour RAM. Rows 0-1 are the dialog, 18 the sentence, 19-21 the verbs, 22-23 the
 * inventory (gfx.c:42-48). The game's rows 18 and up are matrix rows one lower: the black line below the room takes
 * matrix row 18, so the sentence is matrix row 19. Row 24 is not shown. Text colours are the engine's EGA indices (gfx.h text_color); the text rows use the VIC-III
 * palette entries 0-15, so each index goes to the nearest of them (text_colour_map).
 *
 * Code section: code_text, the text bank (chip $1c000, c65-sputm.scm); the callers reach it through the forwarders of
 * text_bank.s (gfx.h). The staging buffer and the DMA list are in zdata: DMA sees physical RAM, not the code window.
 */
#include "gfx.h"
#include "dma.h"
#include <stdint.h>

// gfx.h gives the callers the names of the forwarders; this unit defines the names of gfx.c
#undef gfx_print_dialog
#undef gfx_print_interface_text
#undef gfx_change_interface_text_style
#undef gfx_clear_dialog
#undef gfx_clear_sentence
#undef gfx_clear_verbs
#undef gfx_clear_inventory

#define TEXT_COLUMNS    40
#define TEXT_ROWS       24            // game rows 0-23; row 24 is not shown
#define DIALOG_CELLS    (2 * TEXT_COLUMNS)
#define SENTENCE_ROW    18            // game rows (gfx.c:42-48)
#define VERBS_ROW       19
#define INVENTORY_ROW   22
#define MATRIX_TOP      0x0800        // window A: screen codes of the dialog (display.s)
#define MATRIX_BOTTOM   0x3800        // window A: screen codes of the rows below the room
#define COLOURS         0xf800        // window B: colour data
#define BLANK           0x20          // screen code of a space (MEGASPUTM clears with code 0, redefined blank by charset.c)

#define DMA_COPY        0x00
#define DMA_FILL        0x03

extern const uint8_t text_bank_win_a;       // text_bank.s
extern const uint8_t text_bank_win_b;

#pragma clang section text="code_text" rodata="cdata_text" data="data_text" bss="zdata"

static uint8_t text_stage[DIALOG_CELLS];    // the characters of one print, copied to the matrix
static uint8_t text_list[12];               // F018B list of the job

// EGA index (gfx.c palette_red/green/blue) -> nearest entry of the VIC-III palette 0-15
static const uint8_t text_colour_map[16] = {
  0, 6, 5, 3, 2, 4, 9, 15, 12, 14, 5, 3, 10, 4, 7, 1
};

// matrix offset of the start of each game row: rows 0-1 are matrix rows 0-1, row n from 18 on is matrix row n + 1; the
// rows between are the room's (never printed)
static const uint16_t text_row_offset[TEXT_ROWS] = {
  0, 40, 120, 160, 200, 240, 280, 320, 360, 400, 440, 480, 520, 560, 600, 640, 680, 720, 760, 800, 840, 880, 920, 960
};

/** Runs the job in text_list. */
static void text_run(uint8_t command, uint16_t count, uint16_t source, uint8_t destination_bank, uint16_t destination)
{
  text_list[0] = command;
  text_list[1] = (uint8_t)count;
  text_list[2] = (uint8_t)(count >> 8);
  text_list[3] = (uint8_t)source;
  text_list[4] = (uint8_t)(source >> 8);
  text_list[5] = 0;
  text_list[6] = (uint8_t)destination;
  text_list[7] = (uint8_t)(destination >> 8);
  text_list[8] = destination_bank;
  text_list[9] = 0;
  text_list[10] = 0;
  text_list[11] = 0;
  dma_trigger(text_list);
}

/** The address of a cell: the dialog and the rows below the room have a matrix each. */
static uint16_t text_matrix_address(uint16_t offset)
{
  if (offset < DIALOG_CELLS) {
    return MATRIX_TOP + offset;
  }
  return MATRIX_BOTTOM + offset;
}

/** Fills count cells of the matrix, from the offset, with value. */
static void text_fill_matrix(uint16_t offset, uint16_t count, uint8_t value)
{
  uint16_t destination = text_matrix_address(offset);

  text_run(DMA_FILL, count, value, text_bank_win_a, destination);
}

/** Fills the colour data of count cells, from the offset, with the colour (an EGA index). */
static void text_fill_colour(uint16_t offset, uint16_t count, uint8_t color)
{
  uint8_t index = color & 15;
  uint8_t value = text_colour_map[index];
  uint16_t destination = COLOURS + offset;

  text_run(DMA_FILL, count, value, text_bank_win_b, destination);
}

/** Copies count characters of text_stage to the matrix, from the offset. */
static void text_copy_stage(uint16_t offset, uint16_t count)
{
  uint16_t source = (uint16_t)text_stage;
  uint16_t destination = text_matrix_address(offset);

  text_run(DMA_COPY, count, source, text_bank_win_a, destination);
}

/**
  * @brief Clears the dialog area of the screen.
  *
  * Code section: code_text
  */
void gfx_clear_dialog(void)
{
  text_fill_matrix(0, DIALOG_CELLS, BLANK);
}

/**
  * @brief Prints a dialog to the screen.
  *
  * The text is printed to the dialog area of the screen, 2 lines of 40 characters, in the given color. If character
  * code 0x01 is encountered in the text, the text will continue on the next line.
  *
  * @param color The color of the dialog text, an index of the engine's palette.
  * @param text The dialog text as ASCII string.
  * @param num_chars The number of characters to print.
  *
  * Code section: code_text
  */
void gfx_print_dialog(uint8_t color, const char *text, uint8_t num_chars)
{
  uint8_t first_line = 1;
  uint8_t row_start = 0;
  uint8_t column = 0;

  for (uint8_t i = 0; i < DIALOG_CELLS; ++i) {
    text_stage[i] = BLANK;
  }
  for (uint8_t i = 0; i < num_chars; ++i) {
    char c = text[i];
    if (c == 1 || (i == 40 && first_line)) {
      row_start = TEXT_COLUMNS;
      column = 0;
      first_line = 0;
      if (c == 1) {
        continue;
      }
    }
    if (column < TEXT_COLUMNS) {
      uint8_t cell = row_start + column;

      text_stage[cell] = (uint8_t)c;
    }
    ++column;
  }
  text_copy_stage(0, DIALOG_CELLS);
  text_fill_colour(0, DIALOG_CELLS, color);
}

/**
  * @brief Prints a string of the interface at a text position, in the given color.
  *
  * The part of the string that is past column 39 is not shown.
  *
  * Code section: code_text
  */
void gfx_print_interface_text(uint8_t x, uint8_t y, const char *name, uint8_t color)
{
  if (y >= TEXT_ROWS) {
    // Don't draw outside of screen
    return;
  }
  if (x >= TEXT_COLUMNS) {
    return;
  }

  uint8_t room = TEXT_COLUMNS - x;
  uint8_t length = 0;

  while (name[length] != 0 && length < room) {
    text_stage[length] = (uint8_t)name[length];
    ++length;
  }
  if (length == 0) {
    return;
  }

  uint16_t offset = text_row_offset[y];

  offset += x;
  text_copy_stage(offset, length);
  text_fill_colour(offset, length, color);
}

/**
  * @brief Changes the color of size characters at a text position.
  *
  * Code section: code_text
  */
void gfx_change_interface_text_style(uint8_t x, uint8_t y, uint8_t size, uint8_t color)
{
  if (y >= TEXT_ROWS) {
    return;
  }
  if (x >= TEXT_COLUMNS) {
    return;
  }

  uint8_t room = TEXT_COLUMNS - x;

  if (size > room) {
    size = room;
  }
  if (size == 0) {
    return;
  }

  uint16_t offset = text_row_offset[y];

  offset += x;
  text_fill_colour(offset, size, color);
}

/** Clears the sentence line (row 18). Code section: code_text */
void gfx_clear_sentence(void)
{
  uint16_t offset = text_row_offset[SENTENCE_ROW];

  text_fill_matrix(offset, TEXT_COLUMNS, BLANK);
}

/** Clears the verbs (rows 19-21). Code section: code_text */
void gfx_clear_verbs(void)
{
  uint16_t offset = text_row_offset[VERBS_ROW];

  text_fill_matrix(offset, 3 * TEXT_COLUMNS, BLANK);
}

/** Clears the inventory (rows 22-23). Code section: code_text */
void gfx_clear_inventory(void)
{
  uint16_t offset = text_row_offset[INVENTORY_ROW];

  text_fill_matrix(offset, 2 * TEXT_COLUMNS, BLANK);
}
