/* MEGASPUTM - Graphic Adventure Engine for the MEGA65
 *
 * MEGASPUTM is the legal property of its developers, whose names
 * are too numerous to list here. Please refer to the COPYRIGHT
 * file distributed with this source distribution.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "gfx.h"
#include "actor.h"
#include "charset.h"
#include "costume.h"
#include "dma.h"
#include "error.h"
#include "gfxmem.h"
#include "input.h"
#include "io.h"
#include "irq.h"
#include "map.h"
#include "memory.h"
#include "resource.h"
#include "util.h"
#include "vm.h"
#include <string.h>
#include <stdint.h>

//-----------------------------------------------------------------------------------------------

#define GFX_HEIGHT 128
#define CHRCOUNT 120
#define MAX_DRAW_OBJECTS 40
#define NUM_RRB_OBJS MAX_LOCAL_ACTORS
#define SCREEN_RAM_SENTENCE (SCREEN_RAM + CHRCOUNT * 2 * 18)
#define SCREEN_RAM_VERBS (SCREEN_RAM + CHRCOUNT * 2 * 19)
#define SCREEN_RAM_INVENTORY (SCREEN_RAM + CHRCOUNT * 2 * 22)
#define UNBANKED_PTR(ptr) ((void __far *)((uint32_t)(ptr) - 0x2000UL + GFX_SECTION))
#define UNBANKED_SPR_PTR(ptr) ((void *)(((uint32_t)(ptr)  - 0x2000UL + GFX_SECTION) / 64))
#define UNBANKED_SCR_PTR(ptr) ((void *)(((uint32_t)(ptr)  - 0x2000UL + SCREEN_RAM) / 64))

//-----------------------------------------------------------------------------------------------

#pragma clang section bss="bss_screenram"
struct screen_rows {
  union {
    uint8_t  bytes[CHRCOUNT * 2];
    uint16_t chars[CHRCOUNT];
  };
};

union screenram {
  uint8_t            bytes[CHRCOUNT * 2 * 25];
  uint16_t           chars[CHRCOUNT * 25];
  struct screen_rows rows[25];
} screenram;

struct rrb_obj {
  uint16_t char_num[NUM_RRB_OBJS];
  uint16_t prev_char_num[NUM_RRB_OBJS];
};

#pragma clang section rodata="cdata_init"
const char palette_red[16] = {
  0x0, 0x0, 0x0,  0x0,   0x0bb, 0x0bb, 0xbb, 0xbb,  0x77, 0x77, 0x0,  0x0,   0xef, 0xef, 0xef, 0xef
};
const char palette_green[16] = {
  0x0, 0x0, 0xbb, 0xbb,  0x0,   0x0,   0x77, 0xbb,  0x77, 0x77, 0xff, 0xff,  0x88, 0x0,  0x7f, 0xff
};
const char palette_blue[16] = {
  0x0, 0xbb, 0x0, 0xbb,  0x0,   0xbb,  0x0,  0xbb,  0x77, 0xff, 0x0,  0xff,  0x88, 0xff, 0x0,  0xff
};

static const uint8_t cursor_snail_init[] = {
  0x11,0x11,0x11,0x10,0x00,0x00,0x01,0x11,
  0x11,0x11,0x11,0x06,0x66,0x66,0x60,0x11,
  0x11,0x11,0x10,0x66,0x06,0x00,0x66,0x01,
  0x11,0xf1,0x06,0x60,0x66,0x66,0x06,0x60,
  0xf1,0x1f,0x06,0x06,0x60,0x06,0x60,0x60,
  0x1f,0x1f,0x06,0x06,0x66,0x60,0x60,0x60,
  0x1f,0x1f,0x06,0x06,0x06,0x60,0x60,0x60,
  0x1f,0x1f,0x06,0x66,0x06,0x06,0x66,0x60,
  0x1f,0xff,0x06,0x06,0x66,0x66,0x06,0x60,
  0xf6,0xff,0x06,0x60,0x60,0x00,0x66,0x01,
  0xff,0xff,0x06,0x60,0x66,0x66,0x60,0x11,
  0x11,0xff,0xf0,0x66,0x00,0x60,0x66,0x01,
  0x11,0xff,0xff,0x06,0x66,0x66,0x60,0x01,
  0x11,0x1f,0xff,0xf0,0x00,0x00,0x0f,0x11,
  0x11,0x11,0xff,0xff,0xff,0xff,0xff,0xf1,
  0x11,0x11,0x1f,0xff,0xff,0xff,0xff,0xff,
};

static const uint8_t cursor_cross_init[] = {
  0b00000001,0b00000000,0b00000000,
  0b00000001,0b00000000,0b00000000,
  0b00000101,0b01000000,0b00000000,
  0b00000011,0b10000000,0b00000000,
  0b00000001,0b00000000,0b00000000,
  0b00100000,0b00001000,0b00000000,
  0b00010000,0b00010000,0b00000000,
  0b11111000,0b00111110,0b00000000,
  0b00010000,0b00010000,0b00000000,
  0b00100000,0b00001000,0b00000000,
  0b00000001,0b00000000,0b00000000,
  0b00000011,0b10000000,0b00000000,
  0b00000101,0b01000000,0b00000000,
  0b00000001,0b00000000,0b00000000,
  0b00000001,0b00000000,0b00000000,
  0b00000000,0b00000000,0b00000000,
};

static const uint8_t flashlight_corner_tl_init[] = {
    0b11111111,
    0b11111000,
    0b11110000,
    0b11100000,
    0b11000000,
    0b10000000,
    0b10000000,
    0b00000000
};

static const uint8_t flashlight_corner_tr_init[] = {
    0b11111111,
    0b00111111,
    0b00001111,
    0b00001111,
    0b00000011,
    0b00000011,
    0b00000011,
    0b00000000
};

//-----------------------------------------------------------------------------------------------

#pragma clang section bss="zzpage"
// ZP variables used for fade in and out
uint32_t singularity;
uint8_t __far *screenptr1;
uint8_t __far *screenptr2;
uint8_t *bufferptr1;
uint8_t *bufferptr2;

//-----------------------------------------------------------------------------------------------

#pragma clang section data="data_gfx" rodata="cdata_gfx" bss="bss_gfx"

__attribute__((aligned(64))) static uint8_t cursor_snail[sizeof(cursor_snail_init)];
__attribute__((aligned(64))) static uint8_t cursor_cross[sizeof(cursor_cross_init)];
__attribute__((aligned(64))) static uint8_t blank_sprite[53];

//-----------------------------------------------------------------------------------------------

__attribute__((aligned(16))) static uint8_t *sprite_pointers[8];
static uint8_t color_strip[GFX_HEIGHT];
static int8_t obj_draw_list_first;
static int8_t obj_draw_list_last;
static uint8_t obj_draw_list[MAX_DRAW_OBJECTS];
static int8_t obj_draw_list_next[MAX_DRAW_OBJECTS];
static uint8_t obj_x[MAX_DRAW_OBJECTS];
static uint8_t obj_y[MAX_DRAW_OBJECTS];
static uint8_t __huge *obj_src_data[MAX_OBJECTS];
static uint8_t __huge *obj_mask_data[MAX_OBJECTS];
static uint16_t obj_first_char[MAX_OBJECTS];
static uint8_t obj_width[MAX_OBJECTS];
static uint8_t obj_height[MAX_OBJECTS];
static uint8_t obj_draw_refcount[MAX_OBJECTS];
static uint8_t next_obj_slot = 0;
static uint8_t flashlight_irq_update;
static uint8_t bg_chars_per_row;
static uint8_t num_chars_at_row[16];
static uint8_t masking_cache_iterations[119];
static uint16_t masking_cache_data_offset[119];
static uint8_t num_masking_cache_cols = 0;
static uint8_t masking_column[GFX_HEIGHT];
static uint16_t masking_data_room_offset;
static uint32_t masking_char_data;
static uint16_t screen_pixel_offset_x;
static struct rrb_obj rrb_objs;
static uint8_t actor_width;
static uint8_t actor_height;
static uint8_t actor_palette;
static uint32_t actor_char_data;

static dmalist_single_option_t dmalist_copy_gfx[2];
static dmalist_single_option_t dmalist_copy_gfx_dark[3];
static dmalist_t dmalist_clear_dialog_screen;
static dmalist_t dmalist_clear_actor_chars;
static dmalist_three_options_no_3rd_arg_t dmalist_rle_strip_copy;
static dmalist_t dmalist_reset_rrb;
static dmalist_t dmalist_clear_sentence;
static dmalist_t dmalist_clear_verbs;
static dmalist_t dmalist_clear_inventory;
static dmalist_two_options_t dmalist_clear_dialog_colram;

#pragma clang section bss="zdata"
// Putting this into zdata to make it visible both to code_gfx and code_gfx2 functions
static uint16_t times_chrcount[25];
uint8_t num_objects_drawn;

//-----------------------------------------------------------------------------------------------

// Private init functions
static void setup_irq(void);
static void init_dma_lists(void);
static void decode_flashlight_char(uint8_t *char_data, uint8_t __far *dst, uint8_t flip_y);
// Private gfx functions
static uint8_t __huge *decode_rle_bitmap(uint8_t __huge *src, uint8_t __huge *dst, uint16_t width, uint8_t height);
static void reset_objects(void);
static void reset_gfxmem(uint16_t char_start);
static void update_cursor(uint8_t snail_override);
static void set_dialog_color(uint8_t color);
static void place_rrb_object(uint16_t char_num, int16_t screen_pos_x, int8_t screen_pos_y, uint8_t width_chars, uint8_t height_chars);
static void apply_actor_masking(void);
static void decode_single_mask_column(int16_t col, int8_t y_start, uint8_t num_lines);
static void decode_object_mask_column(uint8_t local_id, int16_t col, int8_t y_start, uint8_t num_lines, uint8_t idx_dst);
// Private gfx2 functions
static void draw_fade_line(uint8_t copy, uint8_t count);
static uint32_t fade_get_screen(uint8_t line);
static uint16_t fade_get_backbuf(uint8_t line);
static void draw_fade_box(uint8_t top, uint8_t left, uint8_t bottom, uint8_t right, uint8_t copy);
static void prepare_fade(void);
// private gfx helpscreen functions
static void draw_helpscreen_border(void);
static void print_helpscreen_text(uint8_t x, uint8_t y, const char *text, uint8_t color);
static void print_helpscreen_en(void);
static void print_helpscreen_de(void);
static void print_helpscreen_es(void);

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup gfx_init GFX Init Functions
  * @{
  */
#pragma clang section text="code_init" rodata="cdata_init" data="data_init" bss="bss_init"

/**
  * @brief Initialises the gfx module.
  *
  * This function must be called before any other gfx function.
  *
  * Code section: code_init
  */
void gfx_init()
{
  MAP_CS_GFX

  init_dma_lists();

  ntsc = VICIV.rasline0 & VIC4_PALNTSC_MASK;

  VICIV.sdbdrwd_msb  &= ~VIC4_HOTREG_MASK;
  VICII.ctrl1        &= ~0x10; // disable video output
  VICII.ctrl2        &= ~0x10; // disable multi-colour mode
  VICIV.palsel        = 0x00; // select and map palette 0 (for both text and sprites)
  VICIV.ctrla        |= 0x04; // enable RAM palette
  VICIV.ctrlb         = VIC3_FAST_MASK;
  VICIV.ctrlc        &= ~VIC4_FCLRLO_MASK;
  VICIV.ctrlc        |= VIC4_FCLRHI_MASK | VIC4_CHR16_MASK;
  VICIV.xpos_msb     &= ~(VIC4_NORRDEL_MASK | VIC4_DBLRR_MASK);
  VICIV.tbdrpos       = ntsc ? 0x2a : 0x68;
  VICIV.textypos_lsb  = VICIV.tbdrpos - 1; 

  memset20(FAR_U8_PTR(BG_BITMAP), 0, 0 /* 0 means 64kb */);
  memset20(FAR_U8_PTR(COLRAM), 0, 2000);

  __auto_type screen_ptr    = FAR_U16_PTR(SCREEN_RAM);
  __auto_type colram_ptr    = FAR_U16_PTR(COLRAM);
  for (uint16_t i = 0; i < CHRCOUNT * 25; ++i) {
    *screen_ptr++    = 0x0000;
    *colram_ptr++    = 0xff00;
  }

  __auto_type screen_bb_ptr = NEAR_U16_PTR(BACKBUFFER_SCREEN);
  __auto_type colram_bb_ptr = NEAR_U16_PTR(BACKBUFFER_COLRAM);
  for (uint16_t i = 0; i < CHRCOUNT * 16; ++i) {
    *screen_bb_ptr++ = 0x0000;
    *colram_bb_ptr++ = 0xff00;
  }

  bg_chars_per_row = 41;
  for (uint8_t i = 0; i < 16; ++i) {
    num_chars_at_row[i] = bg_chars_per_row;
  }

  VICIV.scrnptr   = (uint32_t)SCREEN_RAM; // implicitly sets CHRCOUNT(9..8) to 0
  VICIV.bordercol = COLOR_BLACK;
  VICIV.screencol = COLOR_BLACK;
  VICIV.colptr    = 0x800;
  VICIV.chrcount  = CHRCOUNT;     // 120 chars per row
  VICIV.linestep  = CHRCOUNT * 2; // 240 bytes per row (2 bytes per char)

  // setup EGA palette
  for (uint8_t j = 0; j < 16; ++j) {
    for (uint8_t i = 0; i < sizeof(palette_red); ++i) {
      uint8_t idx = (j << 4) | i;
      PALETTE.red[idx]   = palette_red[i];
      PALETTE.green[idx] = palette_green[i];
      PALETTE.blue[idx]  = palette_blue[i];
    }
  }

  // actor-in-the-dark palette
  for (uint8_t i = 0xf0; i != 0; ++i) {
    uint8_t src_index = (i == 0xfc) ? 0 : 8;
    PALETTE.red[i]   = palette_red[src_index];
    PALETTE.green[i] = palette_green[src_index];
    PALETTE.blue[i]  = palette_blue[src_index];
  }

  // setup cursors / sprites
  VICII.spr_bg_prio     = 0;                                       // sprites have priority over background
  VICII.spr_exp_x       = 0;                                       // no sprite expansion X
  VICII.spr_exp_y       = 0;                                       // no sprite expansion Y
  VICIV.ctrlc          &= ~VIC4_SPR_H640_MASK;                     // no sprite H640 mode
  VICIV.spr_hgten       = 0xf3;                                    // enable variable height for sprites 0 and 1, 4-74
  VICIV.spr_hght        = 16;                                      // 16 pixels high
  VICIV.spr_x64en       = 0x01;                                    // enable 8 bytes per row for sprite 0

  // charset & spr16 enable
  VICIV.charptr         = 0x1000UL;                                // will overwrite SPREN16, so set this first
  VICIV.spr_16en        = 0x01;                                    // enable 16 colors for sprite 0
  // 16 bit sprite pointers
  uint8_t rasline0_save = VICIV.rasline0;
  VICIV.spr_ptradr      = (uint32_t)UNBANKED_PTR(sprite_pointers);
  VICIV.spr_ptradr_bnk |= 0x80;                                    // enable 16 bit sprite pointers (SPRPTR16)
  VICIV.rasline0        = rasline0_save;
  
  VICIV.spr_yadj        = 0x00;                                    // no vertical adjustment
  VICIV.spr_enalpha     = 0x00;                                    // no alpha blending
  VICIV.spr_env400      = 0x00;                                    // no V400 mode
  VICIV.spr0_color      = 0x01;                                    // set color for sprite 0
  VICIV.spr4_color      = 0x00;
  VICIV.spr5_color      = 0x00;
  VICIV.spr6_color      = 0x00;
  VICIV.spr7_color      = 0x00;
  VICIV.textxpos_msb   &= ~0xf0;                                   // disable tile mode for sprites 0-3
  VICIV.textypos_msb   |= 0xf0;                                    // enable tile mode for sprites 4-7
  VICIV.spr_exp_y      |= 0xf0;                                    // vertical expansion for sprites 4-7

  memcpy(cursor_snail, cursor_snail_init, sizeof(cursor_snail_init));
  memcpy(cursor_cross, cursor_cross_init, sizeof(cursor_cross_init));
  memset(blank_sprite, 0xff, sizeof(blank_sprite));

  sprite_pointers[0] = UNBANKED_SPR_PTR(cursor_snail);
  sprite_pointers[1] = UNBANKED_SPR_PTR(cursor_cross);
  sprite_pointers[4] = UNBANKED_SPR_PTR(blank_sprite);
  sprite_pointers[5] = UNBANKED_SPR_PTR(blank_sprite);
  sprite_pointers[6] = UNBANKED_SPR_PTR(blank_sprite);
  sprite_pointers[7] = UNBANKED_SPR_PTR(blank_sprite);

  uint8_t sprite_miny = ntsc ? 26 : 50;
  VICIV.spr4_x = 24;
  VICIV.spr5_x = 24;
  VICIV.spr6_x = 24;
  VICIV.spr7_x = 24;
  VICIV.spr4_y = sprite_miny + 16 + 0 * 32;
  VICIV.spr5_y = sprite_miny + 16 + 1 * 32;
  VICIV.spr6_y = sprite_miny + 16 + 2 * 32;
  VICIV.spr7_y = sprite_miny + 16 + 3 * 32;
  VICII.spr_ena = 0xf0; // enable sprites 4-7
  VICII.spr_bg_prio = 0xf0;
  
  for (uint8_t i = 0; i < 25; ++i) {
    times_chrcount[i] = CHRCOUNT * i;
  }

  decode_flashlight_char((uint8_t *)flashlight_corner_tl_init, (uint8_t __far *)(FLASHLIGHT_CHARS +   0), 0);
  decode_flashlight_char((uint8_t *)flashlight_corner_tr_init, (uint8_t __far *)(FLASHLIGHT_CHARS +  64), 0);
  decode_flashlight_char((uint8_t *)flashlight_corner_tl_init, (uint8_t __far *)(FLASHLIGHT_CHARS + 128), 1);
  decode_flashlight_char((uint8_t *)flashlight_corner_tr_init, (uint8_t __far *)(FLASHLIGHT_CHARS + 192), 1);

  UNMAP_CS
}

//-----------------------------------------------------------------------------------------------

/**
  * @brief Initialises the DMA lists.
  * 
  * Code section: code_init
  */
static void init_dma_lists(void)
{
  dmalist_copy_gfx[0] = (dmalist_single_option_t) {
    .opt_token  = 0x81,
    .opt_arg    = 0x00,
    .command    = DMA_CMD_COPY | DMA_CMD_CHAIN,
    .count      = CHRCOUNT * 2 * 16,
    .src_addr   = BACKBUFFER_SCREEN,
    .src_bank   = 0x00,
    .dst_addr   = LSB16(SCREEN_RAM + CHRCOUNT * 2 * 2),
    .dst_bank   = BANK(SCREEN_RAM)
  };
  dmalist_copy_gfx[1] = (dmalist_single_option_t) {
    .opt_token  = 0x81,
    .opt_arg    = 0xff,
    .command    = DMA_CMD_COPY,
    .count      = CHRCOUNT * 2 * 16,
    .src_addr   = BACKBUFFER_COLRAM,
    .src_bank   = 0x00,
    .dst_addr   = LSB16(COLRAM + CHRCOUNT * 2 * 2),
    .dst_bank   = BANK(COLRAM)
  };

  dmalist_copy_gfx_dark[0] = (dmalist_single_option_t) {
    .opt_token  = 0x81,
    .opt_arg    = 0x00,
    .command    = DMA_CMD_FILL | DMA_CMD_CHAIN,
    .count      = 80,
    .src_addr   = 0x0000,
    .src_bank   = 0x00,
    .dst_addr   = LSB16(SCREEN_RAM + CHRCOUNT * 2 * 2),
    .dst_bank   = BANK(SCREEN_RAM)
  };
  dmalist_copy_gfx_dark[1] = (dmalist_single_option_t) {
    .opt_token  = 0x81,
    .opt_arg    = 0x00,
    .command    = DMA_CMD_COPY | DMA_CMD_CHAIN,
    .count      = CHRCOUNT * 2 * 16,
    .src_addr   = BACKBUFFER_SCREEN,
    .src_bank   = 0x00,
    .dst_addr   = LSB16(SCREEN_RAM + CHRCOUNT * 2 * 2),
    .dst_bank   = BANK(SCREEN_RAM)
  };
  dmalist_copy_gfx_dark[2] = (dmalist_single_option_t) {
    .opt_token  = 0x81,
    .opt_arg    = 0xff,
    .command    = DMA_CMD_COPY,
    .count      = CHRCOUNT * 2 * 16,
    .src_addr   = BACKBUFFER_COLRAM,
    .src_bank   = 0x00,
    .dst_addr   = LSB16(COLRAM + CHRCOUNT * 2 * 2),
    .dst_bank   = BANK(COLRAM)
  };

  dmalist_clear_dialog_screen = (dmalist_t) {
    .command  = DMA_CMD_FILL,
    .count    = CHRCOUNT * 4,
    .src_addr = 0x0000,
    .src_bank = 0x00,
    .dst_addr = LSB16(SCREEN_RAM),
    .dst_bank = BANK(SCREEN_RAM),
  };

  dmalist_clear_actor_chars = (dmalist_t) {
    .command  = DMA_CMD_FILL,
    .count    = 0,
    .src_addr = 0x0000,
    .src_bank = 0x00,
    .dst_addr = 0x0000,
    .dst_bank = 0x00
  };

  dmalist_rle_strip_copy = (dmalist_three_options_no_3rd_arg_t) {
    .opt_token1     = 0x85,                   // destination skip rate
    .opt_arg1       = 0x08,                   // = 8 bytes
    .opt_token2     = 0x86,                   // transparent color handling
    .opt_arg2       = 0x00,                   // transparent color
    .opt_token3     = 0x06,                   // enable (7) or disable (6) transparent color handling
    .end_of_options = 0x00,
    .command        = DMA_CMD_COPY,
    .count          = 0,
    .src_addr       = LSB16(UNBANKED_PTR(color_strip)),
    .src_bank       = BANK(UNBANKED_PTR(color_strip)),
    .dst_addr       = 0x0000,
    .dst_bank       = 0x00
  };

  dmalist_reset_rrb = (dmalist_t) {
    .command        = DMA_CMD_FILL,
    .count          = (CHRCOUNT - 41) * 2,
    .src_addr       = 0x0000,
    .src_bank       = 0x00,
    .dst_addr       = 0x0000,
    .dst_bank       = 0x00
  };

  dmalist_clear_sentence = (dmalist_t) {
    .command  = DMA_CMD_FILL,
    .count    = 80,
    .src_addr = 0x0000,
    .src_bank = 0x00,
    .dst_addr = LSB16(SCREEN_RAM_SENTENCE),
    .dst_bank = BANK(SCREEN_RAM_SENTENCE),
  };

  dmalist_clear_verbs = (dmalist_t) {
    .command  = DMA_CMD_FILL,
    .count    = CHRCOUNT * 2 * 3,
    .src_addr = 0x0000,
    .src_bank = 0x00,
    .dst_addr = LSB16(SCREEN_RAM_VERBS),
    .dst_bank = BANK(SCREEN_RAM_VERBS),
  };

  dmalist_clear_inventory = (dmalist_t) {
    .command  = DMA_CMD_FILL,
    .count    = CHRCOUNT * 2 * 2,
    .src_addr = 0x0000,
    .src_bank = 0x00,
    .dst_addr = LSB16(SCREEN_RAM_INVENTORY),
    .dst_bank = BANK(SCREEN_RAM_INVENTORY),
  };

  dmalist_clear_dialog_colram = (dmalist_two_options_t) {
    .opt_token1 = 0x80,
    .opt_arg1   = 0xff,
    .opt_token2 = 0x81,
    .opt_arg2   = 0xff,
    .command    = DMA_CMD_COPY,
    .count      = CHRCOUNT * 2 * 2 - 2,
    .src_addr   = LSB16(COLRAM),
    .src_bank   = BANK(COLRAM),
    .dst_addr   = LSB16(COLRAM + 2),
    .dst_bank   = BANK(COLRAM + 2)
  };
}

/**
  * @brief Decodes a flashlight character.
  *
  * This function decodes a flashlight character from a 8x8 bitmap to a 64 byte
  * character data. The character data is stored in the destination buffer.
  *
  * @param char_data Pointer to the 8x8 bitmap data.
  * @param dst Pointer to the destination buffer.
  * @param flip_y If true, the bitmap is flipped vertically.
  */
static void decode_flashlight_char(uint8_t *char_data, uint8_t __far *dst, uint8_t flip_y)
{
  if (flip_y) {
    char_data += 7;
  }
  for (uint8_t i = 0; i < 8; ++i) {
    uint8_t mask = 0x80;
    for (uint8_t j = 0; j < 8; ++j) {
      if (*char_data & mask) {
        *dst = 0xff;
      }
      else {
        *dst = 0x00;
      }
      mask >>= 1;
      ++dst;
    }
    if (flip_y) {
      --char_data;
    }
    else {
      ++char_data;
    }
  }
}

/** @} */ // gfx_init

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup gfx_runtime GFX Functions in code_main segment
  * @{
  */
#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="zdata"

void fwd_gfx_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_GFX
  gfx_copy_palette(dst_palette, src_idx, dst_idx);
}

/** @} */ // gfx_runtime

//-----------------------------------------------------------------------------------------------

#pragma clang section text="code_gfx2" rodata="cdata_gfx2" data="data_gfx2" bss="zdata"

void gfx2_fade_in(void) 
{
  //debug_out("fade in")
  SAVE_DS_AUTO_RESTORE
  UNMAP_DS

  prepare_fade();

  uint8_t col = 19;
  uint8_t row = 7;
  while (col) {
    draw_fade_box(row, col, 15 - row, 39 - col, 1);

    if (row && (col & 0x01))
      --row;

    if (col) {
      --col;
    }

    irq_wait_vsync();
  }
}

/**
  * @brief Fades out the graphics area of the screen.
  *
  * Code section: code_gfx
  */
void gfx2_fade_out(void)
{
  SAVE_DS_AUTO_RESTORE
  UNMAP_DS

  prepare_fade();

  uint8_t row = 0;
  uint8_t col = 0;
  while ((col < 20)) {
    draw_fade_box(row, col, 15 - row, 39 - col, 0);

    if (row < 7) 
      ++row;

    if (col < 20)
      ++col;

    irq_wait_vsync();
  }
}

/**
  * @brief Draws the flashlight overlay in a dark room.
  *
  * This function is called from the main loop when the flashlight is enabled.
  * It draws a flashlight overlay on the screen. The overlay is created by copying
  * the covered background characters to an own rrb layer. The flashlight overlay
  * is then drawn on top of the background characters.
  * Round corners are added to the flashlight overlay as a separate rrb layer.
  * The rrb layers are put before any actor rrb layers in the screen rows so the
  * actors will appear in front of them.
  */
void gfx2_update_flashlight(void)
{
  SAVE_DS_AUTO_RESTORE

  static uint8_t row_masks[8] = {0xff, 0xfe, 0xfc, 0xf8, 0xf0, 0xe0, 0xc0, 0x80};

  // screen ram is banked to 0x2000 when mapping the gfx2 memory block
  //__auto_type bg_scr_ptr = NEAR_U16_PTR(0x2000) + CHRCOUNT * 2 + 1;
  __auto_type bg_scr_ptr = &(screenram.rows[2].chars[1]);
  // map color ram to 0x8000
  __auto_type bg_col_ptr = FAR_U16_PTR(COLRAM) + CHRCOUNT * 2 + 41;

  uint8_t fl_width   = vm_state.flashlight_width;
  uint8_t pos_x_char = (INPUT_CURSOR_X2 / 4) - (fl_width / 2);
  if (pos_x_char & 0x80 ) {
    // result was negative
    pos_x_char = 0;
  }
  else {
    uint8_t max_x = 40 - fl_width;
    if (pos_x_char > max_x) {
      pos_x_char = max_x;
    }
  }

  uint8_t fl_rows_left = vm_state.flashlight_height;
  uint8_t fl_height_4  = fl_rows_left * 4;
  uint8_t pos_y_pixels = input_cursor_y;
  uint8_t min_y        = 16 + fl_height_4;
  if (pos_y_pixels < min_y) {
    pos_y_pixels = 0;
  }
  else {
    uint8_t max_y = 16 + 128 - fl_height_4;
    if (pos_y_pixels > max_y) {
      pos_y_pixels = 128 - fl_height_4 * 2;
    }
    else {
      pos_y_pixels -= min_y;
    }
  }

  uint8_t first_row = pos_y_pixels / 8;
  uint8_t shift_y   = pos_y_pixels & 0x07;
  uint8_t y_offset  = shift_y ? (8 - shift_y) << 5 : 0;
  uint8_t rowmask   = row_masks[shift_y];

  ++fl_rows_left;

  uint16_t gotox_scr     = pos_x_char << 3;
  uint16_t fl_corner_col = 0x1100; // color 0x61 is 2nd col in alternate palette and is always black
  for (uint8_t y = 0; y < 16; ++y) {
    uint16_t col_val;
    uint16_t scr_val;
    uint8_t  scr_idx_corner_left  = 41 + fl_width;
    uint8_t  scr_idx_corner_right = scr_idx_corner_left + 2;
    uint16_t corner_char = 0;
    uint8_t  corner_rowmask;
    
    if (y < first_row || !fl_rows_left) {
      // row outside of flashlight area: move rrb outside of screen
      col_val = 0x0010;
      scr_val = 0x0140;
    }
    else {
      // row inside flashlight area
      --fl_rows_left;
      scr_val = gotox_scr;

      // copy background chars to flashlight rrb area
      uint16_t *bg_scr = bg_scr_ptr + pos_x_char;
      uint16_t *fl_scr = bg_scr_ptr + 41;

      for (uint8_t x = 0; x < fl_width; ++x) {
        *fl_scr = *bg_scr;
        ++fl_scr;
        ++bg_scr;
      }

      if (y == first_row) {
        col_val        = make16(0x18, rowmask);
        corner_char    = FLASHLIGHT_CHARS / 64;
        corner_rowmask = rowmask;
        if (shift_y) {
          --corner_char;
        }
      }
      else if ((y == first_row + 1) && shift_y) {
        corner_char    = FLASHLIGHT_CHARS / 64;
        corner_rowmask = ~rowmask;
        col_val        = 0x0010;
      }
      else if (fl_rows_left == 1) {
        col_val        = 0x0010;
        corner_char    = FLASHLIGHT_CHARS / 64 + 2;
        corner_rowmask = rowmask;
        if (shift_y) {
          --corner_char;
        }
      }
      else if (fl_rows_left == 0) {
        col_val = make16(0x18, ~rowmask);
        if (shift_y) {
          corner_char    = FLASHLIGHT_CHARS / 64 + 2;
          corner_rowmask = ~rowmask;
        }
      }
      else {
        col_val = 0x0010;
      }
    }

    // draw flashlight corner overlay characters
    if (!corner_char) {
      bg_scr_ptr[scr_idx_corner_left]  = 0x0140;
      bg_scr_ptr[scr_idx_corner_right] = 0x0140;
    }
    else {
      __auto_type fl_col = bg_col_ptr + 1 + fl_width;

      // left corner
      uint16_t gotox_scr_corner_left = make16(LSB(gotox_scr), MSB(gotox_scr) | y_offset);
      bg_scr_ptr[scr_idx_corner_left]     = gotox_scr_corner_left;
      bg_scr_ptr[scr_idx_corner_left + 1] = corner_char;
      *fl_col = make16(0x98, corner_rowmask);
      ++fl_col;
      *fl_col = fl_corner_col;
      ++fl_col;

      // right corner
      uint16_t x_position = gotox_scr + fl_width * 8 - 8;
      bg_scr_ptr[scr_idx_corner_right]     = make16(LSB(x_position), MSB(x_position) | y_offset);
      bg_scr_ptr[scr_idx_corner_right + 1] = corner_char + 1;
      *fl_col = make16(0x98, corner_rowmask);
      ++fl_col;
      *fl_col = fl_corner_col;
      ++fl_col;
    }

    *bg_col_ptr = col_val;
    bg_col_ptr += CHRCOUNT;
    bg_scr_ptr[40] = scr_val;
    bg_scr_ptr += CHRCOUNT;
  }
}

/**
  * @defgroup gfx_public GFX Public Functions 
  */
#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"

/**
  * @brief Starts the gfx module and enables video output.
  * 
  * This function must be called after gfx_init. It enables the raster interrupt and video output.
  *
  * Code section: code_gfx
  */
void gfx_start(void)
{
  // Be careful with this register, as using rmw instructions just enabling the BLANK
  // bit will also read and write the other bits. The upper bit will read the current
  // bit8 of the current raster line, and writing it again will set the raster line
  // for the raster interrupt. This can lead to strange errors where the wrong raster line
  // might get set depending on when the write happens. To avoid all this, we just set
  // the whole byte directly, making sure we keep the MSB clear.
  VICII.ctrl1 = 0x1b; // enable video output
  __enable_interrupts();
}

/**
  * @brief Resets the actor palettes to the default EGA colors.
  *
  * The first palette is the default palette, the remaining palettes are used for actors
  * that need color remapping. The last palette is used for rendering actors in dark rooms
  * and is already initialized in the init function.
  *
  * The first color in each actor palette is reserved for transparency. Color index 1 is
  * always black for actors.
  *
  * Code section: code_gfx
  */
void gfx_reset_palettes(void)
{
  // We use 13 actor palettes
  for (uint8_t p = 1; p < 14; ++p) {
    gfx_reset_actor_palette(p);
  }
}

void gfx_reset_room_palette(void)
{
  // copy the color data back from the text palette 0 (which is never modified)
  for (uint8_t i = 0; i < 16; ++i) {
    uint8_t r = PALETTE.red[i];
    uint8_t g = PALETTE.green[i];
    uint8_t b = PALETTE.blue[i];
    uint8_t dest = (14 << 4) | i;
    PALETTE.red[dest]   = r;
    PALETTE.green[dest] = g;
    PALETTE.blue[dest]  = b;
  }
}

void gfx_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx)
{
  // Copying a color from the text palette 0 to the destination palette
  uint8_t r = PALETTE.red[src_idx];
  uint8_t g = PALETTE.green[src_idx];
  uint8_t b = PALETTE.blue[src_idx];

  dst_idx |= dst_palette << 4;
  PALETTE.red[dst_idx]   = r;
  PALETTE.green[dst_idx] = g;
  PALETTE.blue[dst_idx]  = b;
}

void gfx_reset_actor_palette(uint8_t palette_idx)
{
  uint8_t target_idx = palette_idx * 16;
  for (uint8_t src_idx = 0; src_idx < 16; ++src_idx, ++target_idx) {
    if (src_idx == 1) {
      PALETTE.red[target_idx]   = 0;
      PALETTE.green[target_idx] = 0;
      PALETTE.blue[target_idx]  = 0;
    }
    else {
      // copy the color data back from the text palette 0 (which is the default EGA palette still)
      uint8_t r = PALETTE.red[src_idx];
      uint8_t g = PALETTE.green[src_idx];
      uint8_t b = PALETTE.blue[src_idx];
      PALETTE.red[target_idx]   = r;
      PALETTE.green[target_idx] = g;
      PALETTE.blue[target_idx]  = b;      
    }
  }
}

/**
  * @brief Clears the background image.
  *
  * The pixel data memory is cleared so the background image is blank. This routine
  * is used when selecting room 0 (also called "the-void" in SCUMM).
  *
  * Code section: code_gfx
  */
void gfx_clear_bg_image(void)
{
  uint32_t num_quad_pixels = 16UL * 120UL * 64UL / 4;
  __auto_type ptr = HUGE_U32_PTR(BG_BITMAP);
  do {
    *ptr = 0;
    ++ptr;
    --num_quad_pixels;
  }
  while (num_quad_pixels);

  uint16_t gfxmem_start_char = (BG_BITMAP / 64) + (120 * 16);
  reset_gfxmem(gfxmem_start_char);

  // reset object pointers
  reset_objects();
}

/**
  * @brief Decodes a room background image and stores it in the background bitmap.
  * 
  * The background bitmap is located at BG_BITMAP. The static pointer next_char_data
  * will point to the next byte following the last byte written to the background bitmap.
  * Object images will be stored as char data following the room background image
  * (starting at next_char_data).
  * 
  * @param src The encoded bitmap data in the room resource.
  * @param width The width of the bitmap in pixels.
  *
  * Code section: code_gfx
  */
void gfx_decode_bg_image(uint8_t __huge *src, uint16_t width)
{
  //debug_out("Decoding bg image, width: %d\n", width)
  // when decoding a room background image, we always start over at the
  // beginning of the char data memory (BG_BITMAP)
  decode_rle_bitmap(src, HUGE_U8_PTR(BG_BITMAP), width, GFX_HEIGHT);

  uint16_t gfxmem_start_char = (BG_BITMAP / 64) + (width / 8 * 16);
  reset_gfxmem(gfxmem_start_char);
  
  reset_objects();
}

/**
  * @brief Decodes the binary masking data after the background image.
  *
  * The masking data is stored in the room resource following the background image.
  * It is used to mask out actor pixels that should not be drawn over the background.
  * That way, actors can be placed behind background image objects by not drawing
  * their pixels where the masking buffer is set.
  *
  * The result is not cached in memory, but the masking_cache_iterations and
  * masking_cache_data_offset arrays are filled with the data for each column.
  * Those arrays allow starting the actual decoding of the masking data at
  * arbitrary columns.
  * 
  * @param bg_masking_offset Room offset to background masking data.
  * @param width Width of the masking data in characters.
  *
  * Code section: code_gfx
  */
void gfx_decode_masking_buffer(uint16_t bg_masking_offset, uint16_t width)
{
  SAVE_DS_AUTO_RESTORE

  masking_data_room_offset = bg_masking_offset;
  uint8_t *src = map_ds_room_offset(bg_masking_offset);
  //debug_out("Decode masking buffer, width: %d\n", width);
  uint8_t mask_col = 0;
  uint16_t num_bytes = width * (GFX_HEIGHT / 8);
  uint8_t remaining_pixels = GFX_HEIGHT;
  uint16_t mask_data_offset = 0;
  uint8_t iterations;
  uint8_t count_byte;

  while (num_bytes) {
    uint8_t count_byte = *src++;
    ++mask_data_offset;
    iterations = count_byte & 0x7f;

    // count_byte &= 0x80;
    // uint8_t data_byte = *src;
    //debug_out("  remaining pixels[%d]: %d\n", mask_col - 1, remaining_pixels);
    //debug_out("bytes left: %d fill: %d, iterations: %d, data_byte: %d @offset %d", num_bytes, count_byte!=0, iterations, data_byte, mask_data_offset);

    if (iterations > remaining_pixels) {
      num_bytes -= iterations;
      iterations -= remaining_pixels;
      uint8_t cache_iterations = iterations;
      uint16_t cache_data_offset = mask_data_offset;
      if (count_byte & 0x80) {
        cache_iterations |= 0x80;
      }
      else {
        cache_data_offset += remaining_pixels;
      }
      masking_cache_iterations[mask_col] = cache_iterations;
      masking_cache_data_offset[mask_col] = cache_data_offset;
      //debug_out("  cache_iterations[%d] = %d (%d)\n", mask_col, masking_cache_iterations[mask_col] & 0x7f, masking_cache_iterations[mask_col]);
      //debug_out("  cache_offset[%d]     = %d\n", mask_col, masking_cache_data_offset[mask_col]);
      ++mask_col;
      remaining_pixels = GFX_HEIGHT - iterations;
    }
    else {
      num_bytes -= iterations;
      remaining_pixels -= iterations;
    }

    if (!(count_byte & 0x80)) {
      mask_data_offset += iterations;
      src += iterations;
    }
    else {
      ++mask_data_offset;
      ++src;
    }
  }
  num_masking_cache_cols = mask_col;
}

/**
  * @brief Registers an object image for decode-on-first-use.
  *
  * Reserves space in char data memory for the object and records its encoded data
  * pointer in obj_mask_data. The MSB of obj_first_char is set to indicate that the
  * object image has not yet been decoded. Actual decoding is deferred until the
  * object is first drawn by gfx_draw_object.
  *
  * @param src Pointer to the encoded object image data.
  * @param width Width of the object image in characters.
  * @param height Height of the object image in characters.
  *
  * Code section: code_gfx
  */
void gfx_set_object_image(uint8_t __huge *src, uint8_t width, uint8_t height)
{
  obj_width[next_obj_slot]      = width;
  obj_height[next_obj_slot]     = height;
  obj_src_data[next_obj_slot]   = src;
  obj_mask_data[next_obj_slot]  = NULL;
  obj_first_char[next_obj_slot] = 0;

  ++next_obj_slot;
}

/**
  * @brief Clears the dialog area of the screen.
  *
  * Code section: code_gfx
  */
void gfx_clear_dialog(void)
{
  dma_trigger(&dmalist_clear_dialog_screen);
}

/**
  * @brief Prints a dialog to the screen.
  *
  * The text is printed to the dialog area of the screen. The dialog area is located
  * at the top of the screen and is 2 lines high. The text is printed in the given color.
  *
  * If character code 0x01 is encountered in the text, the text will continue on the next
  * line.
  * 
  * @param color The color palette index of the dialog text.
  * @param text The dialog text as ASCII string.
  * @param num_chars The number of characters to print.
  *
  * Code section: code_gfx
  */
void gfx_print_dialog(uint8_t color, const char *text, uint8_t num_chars)
{
  gfx_clear_dialog();
  set_dialog_color(color);

  uint8_t first_line = 1;
  __auto_type screen_ptr = FAR_U16_PTR(SCREEN_RAM);
  for (uint8_t i = 0; i < num_chars; ++i) {
    char c = text[i];
    if (c == 1 || (i == 40 && first_line)) {
      screen_ptr = FAR_U16_PTR(SCREEN_RAM) + CHRCOUNT;
      first_line = 0;
      if (c == 1) {
        continue;
      }
    }
    *screen_ptr++ = (uint16_t)c;
  }
}

/**
  * @brief Draws the current room's background image
  *
  * The background image is drawn to the backbuffer screen memory. The horizontal
  * camera position is taken into account.
  *
  * The room's background image is drawn with lights on if the lights parameter is non-zero.
  * If lights is zero, the room is drawn with lights off. The room's background image is
  * hidden by a layer of black sprites if lights are off. This is controlled via gotox
  * characters in the first column of each row, determining whether the background layer
  * or the sprite layer gets priority.
  * 
  * @param lights If non-zero, the room is drawn with lights on.
  *
  * Code section: code_gfx
  */
void gfx_draw_bg(uint8_t lights)
{
  SAVE_DS_AUTO_RESTORE
  UNMAP_DS

  uint16_t left_char_offset = camera_x - 20;
  screen_pixel_offset_x = left_char_offset * 8;

  __auto_type screen_ptr = NEAR_U16_PTR(BACKBUFFER_SCREEN);
  __auto_type colram_ptr = NEAR_U16_PTR(BACKBUFFER_COLRAM);
  uint16_t char_data = BG_BITMAP / 64 + left_char_offset * 16;

  for (uint8_t x = 0; x < 41; ++x) {
    for (uint8_t y = 0; y < 16; ++y) {
      if (x == 0) {
        // first char of each row is gotox character setting sprite/char priority
        *screen_ptr = 0x0000;
        *colram_ptr = lights ? 0x0010 : 0x0050;
        colram_ptr += CHRCOUNT;
      }
      else {
        *screen_ptr = char_data++;
      }
      screen_ptr += CHRCOUNT;
    }
    screen_ptr -= CHRCOUNT * 16 - 1;
  }

  memset(num_chars_at_row, bg_chars_per_row, 16);
  reset_objects();
}

/**
  * @brief Draws an object to the backbuffer.
  *
  * The object is drawn to the backbuffer screen memory. The coordinates x and y are
  * the position relative to the visible screen area (top/left being 0,0). The object
  * is drawn with the given width and height in characters.
  *
  * If the object image has not yet been decoded (indicated by MSB of obj_first_char),
  * the RLE bitmap is decoded into char data memory on first draw. DS will be mapped
  * during decoding and unmapped afterwards.
  *
  * @note This function needs DS to be unmapped before calling it so it can access
  *       backbuffer memory!
  * 
  * @param local_id The local object ID (0-based position in the room's objects list)
  * @param x The x position of the object in characters.
  * @param y The y position of the object in characters.
  * @param screen_x The screen x position of the object in characters.
  *
  * Code section: code_gfx
  */
void gfx_draw_object(uint8_t local_id, uint8_t x, uint8_t y, int8_t screen_x)
{
  //debug_out("Obj %d at %d, %d", local_id, x, y);
  uint16_t *screen_ptr;
  uint16_t char_num_col;
  uint16_t char_num_row   = obj_first_char[local_id];
  uint8_t  width          = obj_width[local_id];
  uint8_t  height         = obj_height[local_id];
  uint8_t  initial_width  = width;
  uint8_t  initial_height = height;
  int8_t   row            = y;
  int8_t   col;
  uint8_t  first;

  if (!width || !height) {
    fatal_error(ERR_DRAW_EMPTY_OBJ);
  }

  // Do we have that object already available in gfx memory from drawing in the current or previous frame?
  if (!char_num_row) {
    // not yet available, allocate memory for it
    //debug_out("Allocate for local obj %u", local_id);
    char_num_row = fwd_gfxmem_alloc(hw_mul16(width, height));
    if (!char_num_row) {
      fatal_error(ERR_GFXMEM_ALLOC_FAILED);
    }
    obj_first_char[local_id] = char_num_row;
    __auto_type dst = HUGE_U8_PTR(U32(char_num_row) * 64);
    obj_mask_data[local_id] = decode_rle_bitmap(obj_src_data[local_id], dst, width * 8, height * 8);
    UNMAP_DS
  }

  //debug_out("draw obj %u at %u, %u", local_id, x, y);

  int8_t list_pos = obj_draw_list_first;
  
  if (num_objects_drawn > 0) {
    // reuse draw list entry if duplicate exists (ie. objects with same position and size)
    int8_t prev_list_pos = -1;
    int8_t next_list_pos = obj_draw_list_next[list_pos];

    do {
      uint8_t id_compare = obj_draw_list[list_pos];
      if (obj_x[list_pos] == x &&
          obj_y[list_pos] == y &&
          obj_width[id_compare] == width &&
          obj_height[id_compare] == height)
      {
        if (list_pos != obj_draw_list_last) {
          if (list_pos == obj_draw_list_first) {
            obj_draw_list_first = next_list_pos;
          }
          else {
            obj_draw_list_next[prev_list_pos] = next_list_pos;
          }
          // put our node at end of list
          obj_draw_list_next[obj_draw_list_last] = list_pos; // adapt current last node's next pointer
          obj_draw_list_last = list_pos; // remember we are now the new last node in the list
          obj_draw_list_next[list_pos] = -1; // set our new last node's next pointer to -1
        }
        
        if (!obj_draw_refcount[id_compare]) {
          fatal_error(ERR_REFCOUNT_ERROR);
        }
        //debug_out("replacing %u(%u) with %u(%u)", id_compare, obj_draw_refcount[id_compare]-1, local_id, obj_draw_refcount[local_id]+1);
        --obj_draw_refcount[id_compare]; // decrement refcount of object we replace
        obj_draw_list[list_pos] = local_id;
        ++obj_draw_refcount[local_id]; // increment out own refcount
        break;
      }

      prev_list_pos = list_pos;
      list_pos = obj_draw_list_next[list_pos];
      next_list_pos = (list_pos >= 0) ? obj_draw_list_next[list_pos] : -1;
    }
    while (list_pos >= 0);
  }

  if (list_pos < 0) {
    // no existing node found to be reused, put a new one in the list
    if (num_objects_drawn == MAX_DRAW_OBJECTS) {
      fatal_error(ERR_MAX_OBJECTS_DRAWN)
    }
    ++obj_draw_refcount[local_id];
    //debug_out("add new %u(%u)", local_id, obj_draw_refcount[local_id]);
    obj_draw_list[num_objects_drawn] = local_id;
    obj_x[num_objects_drawn] = x;
    obj_y[num_objects_drawn] = y;
    if (num_objects_drawn) {
      obj_draw_list_next[obj_draw_list_last] = num_objects_drawn;
    }
    else {
      obj_draw_list_first = 0;
    }
    obj_draw_list_next[num_objects_drawn] = -1;
    obj_draw_list_last = num_objects_drawn;
    ++num_objects_drawn;
  }

  // print out list:
  /*list_pos = obj_draw_list_first;
  debug_out("list (size %u):", num_objects_drawn)
  while (list_pos >= 0) {
    uint8_t id = obj_draw_list[list_pos];
    debug_out(" [%u]: li %u, x %u, y %u, w %u, h %u", list_pos, obj_draw_list[list_pos], obj_x[list_pos], obj_y[list_pos], obj_width[id], obj_height[id]);
    list_pos = obj_draw_list_next[list_pos];
  }*/

  do {
    if (row >= 0 && row < 16) {
      screen_ptr = NEAR_U16_PTR(BACKBUFFER_SCREEN) + times_chrcount[row] + 1;
      width = initial_width;
      col = screen_x;
      char_num_col = char_num_row;
      first = 1;
      do {
        if (col >= 0 && col < 40) {
          if (first) {
            first = 0;
            screen_ptr += col;
          }
          *screen_ptr = char_num_col;
          ++screen_ptr;
        }
        ++col;
        char_num_col += initial_height;
      }
      while (--width);
    }
    ++row;
    ++char_num_row;
  }
  while (--height);
}

void gfx_free_unused_objects(void)
{
  uint8_t i;

  for (i = 0; i < MAX_OBJECTS; ++i) {
    if (!obj_draw_refcount[i] && obj_first_char[i]) {
      fwd_gfxmem_free(obj_first_char[i]);
      obj_draw_refcount[i] = 0;
      obj_first_char[i] = 0;
    }
  }

  for (i = 0; i < NUM_RRB_OBJS; ++i) {
    __auto_type char_num = rrb_objs.prev_char_num[i];
    if (char_num) {
      fwd_gfxmem_free(char_num);
      rrb_objs.prev_char_num[i] = 0;
    }
  }
}

/**
  * @brief Enables the flashlight rendering mode.
  *
  * The flashlight mode is used to render the flashlight effect in dark rooms. The
  * flashlight is a rectangular area of light that shows the background gfx in the otherwise
  * black/dark room.
  *
  * The flashlight is rendered by an additional rrb layer that is placed directly after the 
  * background chars (which in turn are hidden by the black sprite layer). The flashlight
  * layer is copying characters from the background image to the flashlight rrb layer.
  *
  * Actor characters will be placed after the flashlight layer. In order to update and move
  * the flashlight area quickly, we reserve width characters in each row of the image. Only
  * characters in the rows where we show the flashlight rectangle will actually be made visible,
  * though (which is controlled via gotox positioniong).
  *
  * Code section: code_gfx
  */
void gfx_enable_flashlight(void)
{
  UNMAP_DS
  __auto_type screen_ptr = NEAR_U16_PTR(BACKBUFFER_SCREEN) + 41;
  __auto_type colram_ptr = NEAR_U16_PTR(BACKBUFFER_COLRAM) + 41;

  // 1x gotox for flashlight (+ flashlight_width for flashlight chars),
  // 2x gotox + 2x char for flashlight corners
  bg_chars_per_row  = 41 + 5 + vm_state.flashlight_width;

  for (uint8_t i = 0; i < 16; ++i) {
    num_chars_at_row[i] = bg_chars_per_row;
    *screen_ptr = 0x0140;
    *colram_ptr = 0x0010;
    __auto_type screen_ptr2 = screen_ptr + 1;
    __auto_type colram_ptr2 = colram_ptr + 1;
    for (uint8_t x = 0; x < vm_state.flashlight_width; ++x) {
      *screen_ptr2 = 0x0000;
      *colram_ptr2 = 0xff00;
      ++screen_ptr2;
      ++colram_ptr2;
    }

    // prepare two characers for flashlight corners (incl. GOTOX)
    *screen_ptr2++ = 0x0140;
    *colram_ptr2++ = 0x0010;
    *screen_ptr2++ = 0x0000;
    *colram_ptr2++ = 0xff00;
    *screen_ptr2++ = 0x0140;
    *colram_ptr2++ = 0x0010;
    *screen_ptr2++ = 0x0000;
    *colram_ptr2++ = 0xff00;

    screen_ptr += CHRCOUNT;
    colram_ptr += CHRCOUNT;
  }
}

void gfx_disable_flashlight(void)
{
  bg_chars_per_row  = 41;
  flashlight_irq_update = 0;
}

void gfx_flashlight_irq_update(uint8_t enable)
{
  flashlight_irq_update = enable;
}

uint8_t gfx_prepare_actor_drawing(uint8_t rrb_idx, int16_t pos_x, int8_t pos_y, uint8_t width, uint8_t height, uint8_t palette)
{
  int16_t screen_pos_x = pos_x - screen_pixel_offset_x;
  rrb_objs.prev_char_num[rrb_idx] = rrb_objs.char_num[rrb_idx];
  if (screen_pos_x >= 320 || screen_pos_x + width < 0 || pos_y + height < 0) {
    rrb_objs.char_num[rrb_idx] = 0;
    return 0;
  }

  uint8_t rrb_width_chars  = (width  + 7) >> 3;
  uint8_t rrb_height_chars = (height + 7) >> 3;

  actor_width   = rrb_width_chars  * 8;
  actor_height  = rrb_height_chars * 8;
  actor_palette = palette << 4;

  uint16_t num_chars = hw_mul16(rrb_width_chars, rrb_height_chars);

  uint16_t char_num = fwd_gfxmem_alloc(num_chars);
  if (!char_num) {
    fatal_error(ERR_GFXMEM_ALLOC_FAILED);
  }
  rrb_objs.char_num[rrb_idx] = char_num;
  actor_char_data = hw_32mul16(char_num, 64);

  dmalist_clear_actor_chars.count    = num_chars * 64;
  dmalist_clear_actor_chars.dst_addr = LSB16(actor_char_data);
  dmalist_clear_actor_chars.dst_bank = BANK(actor_char_data);
  dma_trigger(&dmalist_clear_actor_chars);

  place_rrb_object(char_num, screen_pos_x, pos_y, rrb_width_chars, rrb_height_chars);
  
  return 1;
}

void gfx_draw_actor_cel(uint8_t xpos, uint8_t ypos, struct costume_cel *cel_data, uint8_t mirror)
{
  //debug_out(" cel x %d y %d width %d height %d", xpos, ypos, cel_data->width, cel_data->height);

  uint8_t width = cel_data->width;
  uint8_t height = cel_data->height;

  if (mirror) {
    xpos += width - 1;
  }

  uint32_t char_data = actor_char_data;
  if (xpos / 8) {
    char_data += xpos / 8 * actor_height * 8;
  }
  char_data += ypos * 8 + (xpos & 0x07);

  uint16_t char_data_incr = (actor_height - 1) * 8 + 1;

  uint8_t run_length_counter = 1;
  uint8_t current_color;
  int16_t x = 0;
  int16_t y = 0;
  dmalist_rle_strip_copy.count = height;
  dmalist_rle_strip_copy.opt_token3 = 0x07; // enable transparent color handling
  dmalist_rle_strip_copy.opt_arg2   = 0x00; // transparent color

  uint8_t *rle_data = ((uint8_t *)cel_data) + sizeof(struct costume_cel);
  do {
    if (--run_length_counter == 0)
    {
      uint8_t data_byte = *rle_data++;
      run_length_counter = data_byte & 0x0f;
      current_color = data_byte >> 4;
      if (current_color) {
        current_color |= actor_palette;
      }
      if (run_length_counter == 0)
      {
        run_length_counter = *rle_data++;
      }
    }
    color_strip[y] = current_color;
    ++y;
    if (y == height) {
      dmalist_rle_strip_copy.dst_addr = LSB16(char_data);
      dmalist_rle_strip_copy.dst_bank = BANK(char_data);
      dma_trigger(&dmalist_rle_strip_copy);
      y = 0;
      ++x;
      if (mirror) {
        char_data -= ((uint8_t)char_data & 7) == 0 ? char_data_incr : 1;
      }
      else {
        char_data += ((uint8_t)char_data & 7) == 7 ? char_data_incr : 1;
      }
    }
  }
  while (x != width);
}

void gfx_apply_actor_masking(int16_t xpos, int8_t ypos, uint8_t masking)
{
  __auto_type cur_char_data = (uint32_t)actor_char_data;

  uint8_t  cur_x    = 0;
  uint8_t  cur_y    = 0;
  uint8_t  mask     = 0x80;
  uint16_t col_incr = (actor_height - 1) * 8;

  decode_single_mask_column(i16_div_by_8(xpos), ypos, actor_height);
  mask >>= xpos & 7;
  dmalist_rle_strip_copy.count = actor_height;
  dmalist_rle_strip_copy.opt_token3 = 0x07; // enable transparent color handling
  dmalist_rle_strip_copy.opt_arg2   = 0x01; // transparent color

  do {
    color_strip[cur_y] = (masking_column[cur_y] & mask) ? 0x00 : 0x01;
    ++cur_y;
    if (cur_y == actor_height) {
      dmalist_rle_strip_copy.dst_addr = LSB16(cur_char_data);
      dmalist_rle_strip_copy.dst_bank = BANK(cur_char_data);
      dma_trigger(&dmalist_rle_strip_copy);
      ++cur_char_data;
      if ((((uint8_t)cur_char_data) & 0x07) == 0) {
        cur_char_data += col_incr;
      }
      ++cur_x;
      cur_y = 0;
      mask >>= 1;
      if (!mask) {
        decode_single_mask_column(i16_div_by_8(xpos + cur_x), ypos, actor_height);
        mask = 0x80;
      }
    }
  }
  while (cur_x != actor_width);
}

/**
  * @brief Finalizes drawing of all actors of the current screen.
  *
  * Needs to be called after all actors were drawn to the backbuffer. It will reposition
  * the RRB position (GOTOX) to the right edge of the screen.
  *
  * Code section: code_gfx
  */
void gfx_finalize_actor_drawing(void)
{
  SAVE_DS_AUTO_RESTORE
  UNMAP_DS
  //static uint8_t max_end_of_row = 0;

  __auto_type screen_start_ptr = NEAR_U16_PTR(BACKBUFFER_SCREEN);
  __auto_type colram_start_ptr = NEAR_U16_PTR(BACKBUFFER_COLRAM);
  for (uint8_t y = 0; y < 16; ++y) {
    uint8_t end_of_row = num_chars_at_row[y];
    //max_end_of_row = max(max_end_of_row, end_of_row);
    if (end_of_row >= CHRCOUNT - 2) {
      fatal_error(ERR_CHRCOUNT_EXCEEDED);
    }
    __auto_type screen_ptr = screen_start_ptr + end_of_row;
    __auto_type colram_ptr = colram_start_ptr + end_of_row;
    *screen_ptr++ = 0x0140; // gotox to right screen edge (x=320)
    *colram_ptr++ = 0x0010;
    // set next row pointers
    screen_start_ptr += CHRCOUNT;
    colram_start_ptr += CHRCOUNT;
  }

  //debug_out("max_end_of_row: %d", max_end_of_row);
}

/**
  * @brief Resets RRB write pointers to the end of the background image.
  *
  * This function needs to be called before the actor cels are drawn to the backbuffer.
  * It will reset the position of the RRB write positions for each character row to the
  * end of the background image.
  * Any new cels drawn will therefore overwrite any previously placed RRB objects.
  * We also zeroize the colram bytes beyond the 40 background picture chars each row.
  * This is to prevent accidental gotox back into the visual area.
  *
  * Code section: code_gfx
  */
void gfx_reset_actor_drawing(void)
{
  memset20(UNBANKED_PTR(num_chars_at_row), bg_chars_per_row, 16);

  // Next, zeroise all colram bytes beyond the 40 (+1 gotox) background picture chars each row.
  // This is to prevent the RRB to accidently do any gotox back into the visual area.
  // As we will be beyond the right edge of the screen, anyway, we don't need to 
  // worry about the screen ram values, as those chars won't be visible, anyway.
  // The actor drawing will then use this zeroed area to place their actor
  // cels into, making them visible on the screen with prepended gotox.

  // start at the end of the first row of the background image
  uint8_t num_bg_bytes = bg_chars_per_row * 2;
  uint16_t colram_addr = BACKBUFFER_COLRAM + num_bg_bytes;
  dmalist_reset_rrb.count = (CHRCOUNT * 2) - num_bg_bytes;
  for (uint8_t y = 0; y < 16; ++y) {
    dmalist_reset_rrb.dst_addr = colram_addr;
    DMA.addrmsb = MSB(&dmalist_reset_rrb);
    DMA.etrig_mapped = LSB(&dmalist_reset_rrb);
    colram_addr += CHRCOUNT * 2;
  }
}

/**
  * @brief Copies the backbuffer to the screen.
  *
  * Copies the backbuffer screen and color RAM to the actual screen and color RAM.
  * Should be called after gfx_wait_vsync to avoid tearing.
  * 
  * Code section: code_gfx
  */
void gfx_update_main_screen(void)
{
  dma_trigger(&dmalist_copy_gfx);
  // Screen is now referencing all gfx drawn with new chars. We can now safely delete all
  // gfx memory of objects that are no longer needed.
  gfx_free_unused_objects();
}

void gfx_print_interface_text(uint8_t x, uint8_t y, const char *name, uint8_t color)
{
  if (y >= 25) {
    // Don't draw outside of screen
    return;
  }

  uint16_t __far *screen_ptr = FAR_U16_PTR(SCREEN_RAM) + (times_chrcount[y] + x);
  uint8_t __far *colram_ptr = FAR_U8_PTR(COLRAM) + 2 * (times_chrcount[y] + x);
  while (*name) {
    *screen_ptr = *name++;
    ++screen_ptr;
    *colram_ptr = 0;
    ++colram_ptr;
    *colram_ptr = color;
    ++colram_ptr;
  }
}

void gfx_change_interface_text_style(uint8_t x, uint8_t y, uint8_t size, uint8_t color)
{
  uint8_t __far *colram_ptr = FAR_U8_PTR(COLRAM) + 2 * (times_chrcount[y] + x);
  while (size--) {
    *colram_ptr = 0;
    ++colram_ptr;
    *colram_ptr = color;
    ++colram_ptr;
  }
}

void gfx_clear_sentence(void)
{
  dma_trigger(&dmalist_clear_sentence);
}

void gfx_clear_verbs(void)
{
  dma_trigger(&dmalist_clear_verbs);
}

void gfx_clear_inventory(void)
{
  dma_trigger(&dmalist_clear_inventory);
}

/**
  * @brief Updates the cursor.
  *
  * This function is called every frame by the raster interrupt. It updates the cursor position and
  * appearance. It will hide and show the cursor based on ui_state flag UI_FLAGS_ENABLE_CURSOR.
  *
  * Code section: code_gfx
  */
void gfx_update_cursor(uint8_t snail_override)
{
  if (!(ui_state & UI_FLAGS_ENABLE_CURSOR)) {
    VICII.spr_ena = 0xf0;
    return;
  }

  uint16_t spr_pos_x = input_cursor_x + 24               - HOTSPOT_OFFSET_X;
  uint8_t  spr_pos_y = input_cursor_y + (ntsc ? 26 : 50) - HOTSPOT_OFFSET_Y;
  // cursor_image bit 1 = snail/regular cursor
  if (!snail_override) {
    // enable sprite 2 only = regular cursor
    VICII.spr_ena  = 0xf2;
    VICII.spr1_x   = LSB(spr_pos_x);
    VICII.spr_hi_x = MSB(spr_pos_x) == 0 ? 0x00 : 0x02;
    VICII.spr1_y   = spr_pos_y;
  }
  else {
    // enable sprite 1 only = snail cursor
    VICII.spr_ena  = 0xf1;
    VICII.spr0_x   = LSB(spr_pos_x);
    VICII.spr_hi_x = MSB(spr_pos_x) == 0 ? 0x00 : 0x01;
    VICII.spr0_y   = spr_pos_y;
  }

  static const uint8_t cursor_color_rotate[] = { 8, 7, 15, 7 };
  static uint8_t cursor_color_index = 0;
  static uint8_t wait_frames = 8;

  VICII.spr1_color = cursor_color_rotate[cursor_color_index];
  if (--wait_frames == 0) {
    wait_frames = 8;
    ++cursor_color_index;
    if (cursor_color_index == sizeof(cursor_color_rotate)) {
      cursor_color_index = 0;
    }
  }
}

#pragma clang section text="code_gfx_helpscreen" rodata="cdata_gfx_helpscreen" data="data_gfx_helpscreen" bss="bss_gfx_helpscreen"

void gfx_helpscreen(void)
{
  memset32(FAR_U16_PTR(SCREEN_RAM), 0x00, 6000);
  memset32(FAR_U16_PTR(COLRAM),     0x00, 6000);
  VICIV.spr_ena  = 0; // disable sprites
  VICIV.ctrlb   |= VIC3_H640_MASK;
  DMA.aud_ctrl  &= 0x7f;

  draw_helpscreen_border();

  switch (lang) {
    case LANG_DE:
      print_helpscreen_de();
      break;
    case LANG_ES:
      print_helpscreen_es();
      break;
    default:
      print_helpscreen_en();
      break;
  }
  print_helpscreen_text(71,  23, "2.0-ZAK", 0x0d);


  ASCIIKEY = 0; // ack any keypress still pending
  for (;!ASCIIKEY;); // wait for new keypress
  ASCIIKEY = 0; // ack keypress

  memset32(FAR_U16_PTR(SCREEN_RAM), 0x00, 6000);
  memset32(FAR_U16_PTR(COLRAM), 0x00, 6000);
  VICIV.ctrlb &= ~VIC3_H640_MASK;
  DMA.aud_ctrl |= 0x80;
}

/** @} */ // gfx_public

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup gfx_private GFX Private Functions
  * @{
  */

#pragma clang section text="code_gfx" rodata="cdata_gfx" data="data_gfx" bss="bss_gfx"

static uint8_t __huge *decode_rle_bitmap(uint8_t __huge *src, uint8_t __huge *dst, uint16_t width, uint8_t height)
{
  uint8_t rle_counter = 1;
  uint8_t keep_color = 0;
  uint8_t col_byte;
  uint8_t y = 0;
  uint16_t x = 0;
  uint16_t col_addr_inc = (height - 1) * 8;

  if (height > 128) {
    fatal_error(ERR_OBJECT_TOO_LARGE);
  }

  dmalist_rle_strip_copy.count = height;
  dmalist_rle_strip_copy.opt_token3 = 0x06; // disable transparent color handling

  do {
    --rle_counter;
    if (rle_counter == 0) {
      col_byte = *src++;
      keep_color = col_byte & 0x80;
      if (keep_color) {
        rle_counter = col_byte & 0x7f;
      }
      else {
        rle_counter = col_byte >> 4;
        col_byte &= 0x0f;
      }
      if (rle_counter == 0) {
        rle_counter = *src++;
      }
    }
    if (!keep_color) {
      color_strip[y] = col_byte | (14 << 4);
    }

    ++y;
    if (y == height) {
      dmalist_rle_strip_copy.dst_addr = LSB16(dst);
      dmalist_rle_strip_copy.dst_bank = BANK(dst);
      dma_trigger(&dmalist_rle_strip_copy);
      y = 0;
      ++x;
      ++dst;
      if (!(LSB(x) & 0x07)) {
        dst += col_addr_inc;
      }
    }
  }
  while (x != width);

  return src;
}

void reset_objects(void)
{
  next_obj_slot = 0;
  num_objects_drawn = 0;
  obj_draw_list_first = -1;
  memset(obj_draw_refcount, 0, sizeof(obj_draw_refcount));
}

static void reset_gfxmem(uint16_t char_start)
{
  fwd_gfxmem_reset(char_start, MUSIC_DATA / 64);

  for (uint8_t i = 0; i < NUM_RRB_OBJS; ++i) {
    rrb_objs.prev_char_num[i] = 0;
    rrb_objs.char_num[i] = 0;
  }

  memset(obj_first_char, 0, sizeof(obj_first_char));
}

/**
  * @brief Sets the color of the dialog text.
  * 
  * Fills the colram of the dialog area with the given color.
  *
  * @param color The color palette index.
  *
  * Code section: code_gfx
  */
void set_dialog_color(uint8_t color)
{
  __auto_type ptr = FAR_U8_PTR(COLRAM);
  *ptr = 0;
  *(ptr+1) = color;
  dma_trigger(&dmalist_clear_dialog_colram);
}

static void place_rrb_object(uint16_t char_num, int16_t screen_pos_x, int8_t screen_pos_y, uint8_t width_chars, uint8_t height_chars)
{
  static uint8_t row_masks[8] = {0xff, 0x7f, 0x3f, 0x1f, 0x0f, 0x07, 0x03, 0x01};

  //debug_out("place rrb object: char_num %d, x %d, y %d, width %d, height %d", char_num, screen_pos_x, screen_pos_y, width_chars, height_chars);

  // place cel using rrb features
  int8_t char_row;
  if (screen_pos_y < 0) {
    char_row = (int8_t)(screen_pos_y + 7) >> 3;  // This is the same as  char_row = screen_pos_y / 8;  for negative values
    --char_row;
  }
  else {
    char_row = screen_pos_y >> 3;
  }
  screen_pos_x &= 0x3ff;
  int8_t last_but_one_row = height_chars - 2;
  uint8_t shift_y = (uint8_t)screen_pos_y & 0x07;
  if (shift_y) {
    shift_y = 8 - shift_y;
  }
  else {
    if (screen_pos_y >= 0) { 
      --char_row;
    }
  }
  if (char_row > 15) {
    return;
  }

  uint8_t  rowmask   = ~row_masks[shift_y];
  uint16_t gotox_col = make16(0x98, rowmask);
  uint16_t gotox_scr = make16(0, shift_y << 5); // gotox_scr = shift_y << 13
  --char_num;

  SAVE_DS_AUTO_RESTORE
  UNMAP_DS
  
  __auto_type screen_start_ptr = NEAR_U16_PTR(BACKBUFFER_SCREEN);
  
  uint8_t  start_row = char_row >= 0 ? U8(char_row) : 0;
  uint16_t offset    = times_chrcount[start_row];
  screen_start_ptr += offset;

  __auto_type colram_start_ptr = screen_start_ptr + (BACKBUFFER_COLRAM - BACKBUFFER_SCREEN) / 2;
  for (int8_t y = -1; y < height_chars; ++y) {
    if (char_row >= 0 && char_row < 16) {
      uint8_t num_chars_cur_row = num_chars_at_row[char_row];
      __auto_type screen_ptr = screen_start_ptr + num_chars_cur_row;
      __auto_type colram_ptr = colram_start_ptr + num_chars_cur_row;
      *screen_ptr = screen_pos_x | gotox_scr;
      *colram_ptr = gotox_col;
      ++screen_ptr;
      ++colram_ptr;
      uint16_t cur_char = char_num;
      for (uint8_t x = 0; x < width_chars; ++x) {
        *screen_ptr++ = cur_char;
        *colram_ptr++ = 0xff00;
        cur_char += height_chars;
      }
      num_chars_at_row[char_row] += width_chars + 1;
      screen_start_ptr += CHRCOUNT;
      colram_start_ptr += CHRCOUNT;
    }
    if (y == last_but_one_row) {
      rowmask   = row_masks[shift_y];
      gotox_col = make16(0x98, rowmask);
    }
    else if (y == -1) {
      gotox_col = 0x0090;
    }
    ++char_num;
    ++char_row;
  }
}

static void decode_single_mask_column(int16_t col, int8_t y_start, uint8_t num_lines)
{
  if (col < 0 || col > num_masking_cache_cols || y_start <= -num_lines) {
    memset20(UNBANKED_PTR(masking_column), 0, num_lines);
    return;
  }

  SAVE_DS_AUTO_RESTORE
  uint8_t *data = map_ds_room_offset(masking_data_room_offset);
  uint8_t cur_mask;
  uint8_t iterations;
  uint8_t fill;
  uint8_t idx_src = 0;
  uint8_t idx_dst_start = 0;
  int8_t  y_start_save = y_start;
  uint8_t idx_dst;

  if (y_start < 0) {
    memset20(UNBANKED_PTR(masking_column), 0, -y_start);
    idx_dst_start = -y_start;
    y_start = 0;
  }
  idx_dst = idx_dst_start;

  if (col == 0) {
    iterations = data[idx_src++];
  }
  else {
    iterations = masking_cache_iterations[(uint8_t)col - 1];
    data += masking_cache_data_offset[(uint8_t)col - 1];
  }
  fill = iterations & 0x80;
  iterations &= 0x7f;

  while (y_start) {
    if (iterations <= y_start) {
      y_start -= iterations;
      if (!(fill & 0x80)) {
        idx_src += iterations;
      }
      else {
        ++idx_src;
      }
      iterations = data[idx_src++];
      fill = iterations & 0x80;
      iterations &= 0x7f;
    }
    else {
      iterations -= y_start;
      if (!(fill & 0x80)) {
        idx_src += y_start;
      }
      y_start = 0;
    }
  }
  cur_mask = data[idx_src++];

  while (idx_dst != num_lines) {
    masking_column[idx_dst++] = cur_mask;
    --iterations;
    if (!iterations) {
      iterations = data[idx_src++];
      cur_mask = data[idx_src++];
      fill = iterations & 0x80;
      iterations &= 0x7f;
    }
    else if (!fill) {
      cur_mask = data[idx_src++];
    }
  }

  for (int8_t id = obj_draw_list_first; id >= 0; id = obj_draw_list_next[id]) {
    decode_object_mask_column(id, col, y_start_save, num_lines, idx_dst_start);
  }
}

static void decode_object_mask_column(uint8_t draw_list_id, int16_t col, int8_t y_start, uint8_t num_lines, uint8_t idx_dst)
{
  uint8_t local_id = obj_draw_list[draw_list_id];
  if (!obj_width[local_id] || !obj_height[local_id]) {
    fatal_error(ERR_NO_OBJECT_MASK)
  }
  uint8_t obj_x1 = obj_x[draw_list_id];
  uint8_t obj_x2 = obj_x1 + obj_width[local_id];

  if (obj_x1 > col || obj_x2 <= col) {
    return;
  }

  uint8_t obj_y1     = obj_y[draw_list_id] * 8;
  uint8_t obj_y2     = obj_y1 + obj_height[local_id] * 8;
  uint8_t iterations = 1;
  uint8_t cur_mask;
  uint8_t fill;

  if (obj_y1 > y_start) {
    uint8_t diff = obj_y1 - y_start;
    if (y_start < 0) {
      diff += y_start;
    }

    if (diff >= num_lines) {
      return;
    }
    num_lines -= diff;
    idx_dst   += diff;
    y_start    = obj_y1;
  }
  
  __auto_type src = map_ds_ptr(obj_mask_data[local_id]);
  //debug_out("obj mask %u at %lX (%X)", local_id, (uint32_t)obj_mask_data[local_id], (uint16_t)src);

  while (obj_x1 <= col) {
    for (uint8_t y = obj_y1; y < obj_y2; ++y) {
      --iterations;
      if (!iterations) {
        iterations  = *src++;
        cur_mask    = *src++;
        fill        = iterations & 0x80;
        iterations &= 0x7f;
      }
      else if (!fill) {
        cur_mask = *src++;
      }
      if (obj_x1 == col && y >= y_start) {
        masking_column[idx_dst++] = cur_mask;
        --num_lines;
        if (!num_lines) {
          return;
        }
      }
    }
    ++obj_x1;
  }
}

#pragma clang section text="code_gfx2" rodata="cdata_gfx2" data="data_gfx2" bss="zdata"

static void draw_fade_line(uint8_t copy, uint8_t count)
{
  __asm volatile (
        "  ldx #0    \n" 
        "`loop`:    \n"
        "  phx       \n"
        "  lda %0    \n"
        "  beq `clear` \n"
        "  ldz #0    \n"
        "  ldy #0    \n"
        "  lda (bufferptr1), y \n"
        "  sta [screenptr1], z \n"
        "  inz       \n"
        "  iny       \n"
        "  lda (bufferptr1), y \n"
        "  bra `finish` \n"
        "`clear`: \n"
        "  ldz #0    \n"
        "  lda #0x20 \n"
        "  sta [screenptr1], z \n"
        "  inz       \n"
        "  lda #0x00 \n"
        "`finish`: \n"
        "  sta [screenptr1], z \n"
        "`skip`: \n"
        "  clc \n"
        "  ldq screenptr1 \n"
        "  adcq singularity \n"
        "  stq screenptr1 \n"
        "  clc \n"
        "  lda bufferptr1 \n"
        "  adc singularity \n"
        "  sta bufferptr1 \n"
        "  lda bufferptr1 + 1 \n"
        "  adc singularity + 1 \n"
        "  sta bufferptr1 + 1 \n"
        "  plx \n"
        "  inx \n"
        "  cpx %1 \n"
        "  bne `loop`"
        : 
        : "Kzp8" (copy), "Kzp8" (count)
        : "a", "x", "y", "z");
}

static uint32_t fade_get_screen(uint8_t line) 
{
  uint32_t screenoffs = SCREEN_RAM + times_chrcount[2 + line] * 2;
  return screenoffs;
} 

static uint16_t fade_get_backbuf(uint8_t line) 
{
  uint32_t bufferoffs = BACKBUFFER_SCREEN + times_chrcount[line] * 2;
  return bufferoffs;
} 

static void draw_fade_box(uint8_t top, uint8_t left, uint8_t bottom, uint8_t right, uint8_t copy)
{
  //debug_out("fb %d, %d %d %d %d", copy, top, left, bottom, right);

  uint8_t left2 = (left + 1) * 2;
  uint8_t right2 = (right + 1) * 2;

  singularity = CHRCOUNT * 2;

  __auto_type screenoffs = fade_get_screen(top);
  __auto_type bufferoffs = fade_get_backbuf(top);

  screenptr1 = FAR_U8_PTR(screenoffs + left2);
  bufferptr1 = NEAR_U8_PTR(bufferoffs + left2);
  screenptr2 = screenptr1;
  bufferptr2 = bufferptr1;
  draw_fade_line(copy, bottom - top + 1);

  screenptr1 = FAR_U8_PTR(screenoffs + right2);
  bufferptr1 = NEAR_U8_PTR(bufferoffs + right2);
  draw_fade_line(copy, bottom - top + 1);

  singularity = 2;
  screenptr1 = screenptr2;
  bufferptr1 = bufferptr2;
  draw_fade_line(copy, right - left + 1);

  screenptr1 = FAR_U8_PTR(fade_get_screen(bottom) + left2);
  bufferptr1 = NEAR_U8_PTR(fade_get_backbuf(bottom) + left2);
  draw_fade_line(copy, right - left + 1);
} 

static void prepare_fade(void)
{
  uint16_t bgoffs = CHRCOUNT * 2 * 2;
  uint16_t lineoffs = 40 * 2;

  screenptr1 = FAR_U8_PTR(SCREEN_RAM + bgoffs);
  screenptr2 = FAR_U8_PTR(COLRAM + bgoffs);
  singularity = 2;
  uint8_t colram_val = VAR_DIRECT8(VAR_CURRENT_LIGHTS) == 11 ? 0x10 : 0x50;

  for (uint8_t j = 0; j < 16; ++j) {
    // *(screenptr1++) = 0x00;
    // *(screenptr1++) = 0x00;
    // *(screenptr2++) = 0x10;
    // *(screenptr2++) = 0x00;
    __asm(
        " ldz #0 \n"
        " lda #0 \n"
        " sta [screenptr1], z \n"
        " lda %0 \n"
        " sta [screenptr2], z \n"
        " inz \n"
        " lda #0 \n"
        " sta [screenptr1], z \n"
        " sta [screenptr2], z \n"
        " clc \n"
        " ldq screenptr1 \n"
        " adcq singularity \n"
        " stq screenptr1 \n"
        " clc \n"
        " ldq screenptr2 \n"
        " adcq singularity \n"
        " stq screenptr2 \n"
        :
        : "Kzp8" (colram_val)
        : "a", "x", "y", "z");

    // screenptr1 += lineoffs;
    // screenptr2 += lineoffs;

    singularity = lineoffs;
    __asm(
        " clc \n"
        " ldq screenptr1 \n"
        " adcq singularity \n"
        " stq screenptr1 \n"
        " clc \n"
        " ldq screenptr2 \n"
        " adcq singularity \n"
        " stq screenptr2 \n"
        :
        :
        : "a", "x", "y", "z"
      );


    // for (uint8_t i = 0; i < 40; i++) {
    //   *(screenptr1++) = 0x2e;
    //   *(screenptr1++) = 0x00;
    //   *(screenptr2++) = 0x00;
    //   *(screenptr2++) = 0xff;
    // }

    // bufferptr1 += times_chrcount[2];

    // *(screenptr1++) = 0x40;
    // *(screenptr1++) = 0x01;
    // *(screenptr2++) = 0x10;
    // *(screenptr2++) = 0x00;

    singularity = 2;

    for (uint16_t x = 0; x < CHRCOUNT - 41; x++) {
      // *(screenptr1++) = 0x00;
      // *(screenptr1++) = 0x00;
      // *(screenptr2++) = 0x00;
      // *(screenptr2++) = 0xff;

    __asm(
        " ldz #0 \n"
        " lda #0 \n"
        " sta [screenptr1], z \n"
        " sta [screenptr2], z \n"
        " inz \n"
        " sta [screenptr1], z \n"
        " sta [screenptr2], z \n"
        " clc \n"
        " ldq screenptr1 \n"
        " adcq singularity \n"
        " stq screenptr1 \n"
        " clc \n"
        " ldq screenptr2 \n"
        " adcq singularity \n"
        " stq screenptr2 \n"
        :
        :
        : "a", "x", "y", "z");
    }

    // screenptr1 += (CHRCOUNT - 42) * 2;
    // screenptr2 += (CHRCOUNT - 42) * 2;
  } 
}

#pragma clang section text="code_gfx_helpscreen" rodata="cdata_gfx_helpscreen" data="data_gfx_helpscreen" bss="bss_gfx_helpscreen"

static void draw_helpscreen_border(void)
{
  uint16_t color = 0x0e00;
  uint16_t __far *screen_ptr = FAR_U16_PTR(SCREEN_RAM);
  uint16_t __far *colram_ptr = FAR_U16_PTR(COLRAM);
  screen_ptr[0]  = 0x000d;
  colram_ptr[0]  = color;
  screen_ptr[79] = 0x000e;
  colram_ptr[79] = color;
  screen_ptr[24 * CHRCOUNT] = 0x0010;
  colram_ptr[24 * CHRCOUNT] = color;
  screen_ptr[24 * CHRCOUNT + 79] = 0x000f;
  colram_ptr[24 * CHRCOUNT + 79] = color;

  for (uint8_t x = 1; x < 79; ++x) {
    screen_ptr[x] = 0x001b;
    colram_ptr[x] = color;
    screen_ptr[24 * CHRCOUNT + x] = 0x001b;
    colram_ptr[24 * CHRCOUNT + x] = color;
  }
  for (uint8_t y = 1; y < 24; ++y) {
    screen_ptr[y * CHRCOUNT] = 0x001a;
    colram_ptr[y * CHRCOUNT] = color;
    screen_ptr[y * CHRCOUNT + 79] = 0x001a;
    colram_ptr[y * CHRCOUNT + 79] = color;
  }
}

static void print_helpscreen_text(uint8_t x, uint8_t y, const char *text, uint8_t color)
{
  uint16_t offset = CHRCOUNT * y + x;
  uint16_t colram_val = color << 8;
  uint16_t __far *screen_ptr = FAR_U16_PTR(SCREEN_RAM) + offset;
  uint16_t __far *colram_ptr = FAR_U16_PTR(COLRAM) + offset;
  while (*text) {
    *screen_ptr++ = *text++;
    *colram_ptr++ = colram_val;
  }
}

static void print_helpscreen_en(void)
{
  uint8_t y = 1;
  const uint8_t color1 = 0x02;
  const uint8_t color2 = 0x0d;

  print_helpscreen_text(14, y, "MEGASPUTM - Graphic Adventure Engine for the MEGA65", color1);
  y = 3;
  print_helpscreen_text( 2, y  , "Coding:", color2);
  print_helpscreen_text(16, y++, "Robert Steffens (kibo), Daniel England (M3wP)", color1);
  print_helpscreen_text( 2, y  , "Testers:", color2);
  print_helpscreen_text(16, y++, "Nico, Robert Hennig (kjubert), Sarah, Thomas Runge (Lefty64)", color1);
  print_helpscreen_text( 2, y  , "L10n Support:", color2);
  print_helpscreen_text(16, y  , "Bieno", color1);
  y += 2;
  print_helpscreen_text( 2, y++, "Special Thanks:", color2);
  print_helpscreen_text( 2, y++, "ScummVM Team - This project was made possible thanks to their extensive", color1);
  print_helpscreen_text( 2, y++, "wiki and codebase, which provided invaluable insights into the details ", color1);
  print_helpscreen_text( 2, y  , "of SCUMM games.", color1);
  y = 12;
  print_helpscreen_text( 2, y++, "Key Controls:", color2);
  print_helpscreen_text( 2, y++, "F1,F3,F5     Select kid", color1);
  print_helpscreen_text( 2, y++, "F8           Restart game", color1);
  print_helpscreen_text( 2, y++, "F9           Load/save game", color1);
  print_helpscreen_text( 2, y++, "ESC,STOP,F4  Skip cutscene", color1);
  print_helpscreen_text( 2, y++, "<,>          Change text rate", color1);
  print_helpscreen_text( 2, y++, "SPACE        Pause game", color1);
  print_helpscreen_text( 2, y++, "RETURN       Execute sentence", color1);
  y = 13;
  print_helpscreen_text(40, y++, "Q,W,E,R,T   Select verb 1st row", color1);
  print_helpscreen_text(40, y++, "A,S,D,F,G   Select verb 2nd row", color1);
  print_helpscreen_text(40, y++, "Z,X,C,V,B   Select verb 3rd row", color1);
  print_helpscreen_text(40, y++, "U,J         Scroll inventory up/down", color1); 
  print_helpscreen_text(40, y++, "I,O         Upper left/right inventory", color1);
  print_helpscreen_text(40, y++, "K,L         Lower left/right inventory", color1);
  y += 2;
  print_helpscreen_text(22, y++, "Port 1 - Mouse     Port 2 - Joystick", color1);
  print_helpscreen_text( 2,  23, "codeberg.org/kibo/megasputm", color2);
  print_helpscreen_text(63,  23, "Version", color2);
}

static void print_helpscreen_de(void)
{
  uint8_t y = 1;
  const uint8_t color1 = 0x02;
  const uint8_t color2 = 0x0d;

  print_helpscreen_text(14, y, "MEGASPUTM - Grafische Adventure-Engine f\x5br den MEGA65", color1);
  y = 3;
  print_helpscreen_text( 2, y  , "Programmierung:", color2);
  print_helpscreen_text(18, y++, "Robert Steffens (kibo), Daniel England (M3wP)", color1);
  print_helpscreen_text( 2, y  , "Tester:", color2);
  print_helpscreen_text(18, y++, "Nico, Robert Hennig (kjubert), Sarah, Thomas Runge (Lefty64)", color1);
  print_helpscreen_text( 2, y  , "L10n Helfer:", color2);
  print_helpscreen_text(18, y  , "Bieno", color1);
  y += 2;
  print_helpscreen_text( 2, y++, "Besonderer Dank an:", color2);
  print_helpscreen_text( 2, y++, "Das ScummVM-Team - Dieses Projekt wurde durch das umfassende ScummVM-Wiki", color1);
  print_helpscreen_text( 2, y++, "und den ScummVM-Quellcode erm\x7bglicht, die wertvolle Einblicke in die", color1);
  print_helpscreen_text( 2, y++, "Details von SCUMM-Spielen lieferten.", color1);
  y = 12;
  print_helpscreen_text( 2, y++, "Steuerung:", color2);
  print_helpscreen_text( 2, y++, "F1,F3,F5     Charakter ausw\x5chlen", color1);
  print_helpscreen_text( 2, y++, "F8           Spiel neu starten", color1);
  print_helpscreen_text( 2, y++, "F9           Spiel laden/speichern", color1);
  print_helpscreen_text( 2, y++, "ESC,STOP,F4  Szene \x5b""berspringen", color1);
  print_helpscreen_text( 2, y++, "<,>          Texttempo \x5cndern", color1);
  print_helpscreen_text( 2, y++, "Leertaste    Spiel pausieren", color1);
  print_helpscreen_text( 2, y++, "RETURN       Befehl ausf\x5bhren", color1);
  y = 13;
  print_helpscreen_text(40, y++, "Q,W,E,R,T  Verb 1. Reihe", color1);
  print_helpscreen_text(40, y++, "A,S,D,F,G  Verb 2. Reihe", color1);
  print_helpscreen_text(40, y++, "Z,X,C,V,B  Verb 3. Reihe", color1);
  print_helpscreen_text(40, y++, "U,J        Inventar scrollen", color1); 
  print_helpscreen_text(40, y++, "I,O        Inventar oben links/rechts", color1);
  print_helpscreen_text(40, y++, "K,L        Inventar unten links/rechts", color1);
  y += 2;
  print_helpscreen_text(22, y++, "Port 1 - Maus     Port 2 - Joystick", color1);
  print_helpscreen_text( 2,  23, "codeberg.org/kibo/megasputm", color2);
  print_helpscreen_text(63,  23, "Version", color2);
}

static void print_helpscreen_es(void)
{
  uint8_t y = 1;
  const uint8_t color1 = 0x02;
  const uint8_t color2 = 0x0d;

  print_helpscreen_text(14, y, "MEGASPUTM - Graphic Adventure Engine para el MEGA65", color1);
  y = 3;
  print_helpscreen_text( 2, y  , "Programaci\xfbn:", color2);
  print_helpscreen_text(16, y++, "Robert Steffens (kibo), Daniel England (M3wP)", color1);
  print_helpscreen_text( 2, y  , "Testeo:", color2);
  print_helpscreen_text(16, y++, "Nico, Robert Hennig (kjubert), Sarah, Thomas Runge (Lefty64)", color1);
  print_helpscreen_text( 2, y  , "Soporte L10n:", color2);
  print_helpscreen_text(16, y  , "Bieno", color1);
  y += 2;
  print_helpscreen_text( 2, y++, "Agradecimientos especiales:", color2);
  print_helpscreen_text( 2, y++, "ScummVM Team - Este proyecto fue posible gracias a su completa WIKI y", color1);
  print_helpscreen_text( 2, y++, "base de datos que nos han dado todos los detalles impagables de sus", color1);
  print_helpscreen_text( 2, y++, "juegos en SCUMM.", color1);
  y = 12;
  print_helpscreen_text( 2, y++, "Controles de las teclas:", color2);
  print_helpscreen_text( 2, y++, "F1,F3,F5     Seleccionar personaje", color1);
  print_helpscreen_text( 2, y++, "F8           Reiniciar partida", color1);
  print_helpscreen_text( 2, y++, "F9           Cargar/Grabar partida", color1);
  print_helpscreen_text( 2, y++, "ESC,STOP,F4  Esquivar entreactos", color1);
  print_helpscreen_text( 2, y++, "<,>          Velocidad de los textos", color1);
  print_helpscreen_text( 2, y++, "SPACE        Pausar la partida", color1);
  print_helpscreen_text( 2, y++, "RETURN       Ejecutar frase", color1);
  y = 13;
  print_helpscreen_text(40, y++, "Q,W,E,R,T   Verbos de la 1a l\xfanea", color1);
  print_helpscreen_text(40, y++, "A,S,D,F,G   Verbos de la 2a l\xfanea", color1);
  print_helpscreen_text(40, y++, "Z,X,C,V,B   Verbos de la 3a l\xfanea", color1);
  print_helpscreen_text(40, y++, "U,J         Subir/bajar en el inv", color1); 
  print_helpscreen_text(40, y++, "I,O         Ir Arriba IZQ/DER del inv", color1);
  print_helpscreen_text(40, y++, "K,L         Ir Abajo IZQ/DER del inv", color1);
  y += 2;
  print_helpscreen_text(22, y++, "Port 1 - Rat\xfbn     Port 2 - Joystick", color1);
  print_helpscreen_text( 2,  23, "codeberg.org/kibo/megasputm", color2);
  print_helpscreen_text(64,  23, "Version", color2);
}

/** @} */ // gfx_private

//-----------------------------------------------------------------------------------------------
