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

#pragma once

#include "costume.h"
#include <stdint.h>

enum text_color {
  TEXT_STYLE_NORMAL = 0x02,
  TEXT_STYLE_HIGHLIGHTED = 0x0e,
  TEXT_STYLE_SENTENCE = 0x0d,
  TEXT_STYLE_INVENTORY = 0x0d,
  TEXT_STYLE_INVENTORY_ARROW = 0x01
};

extern uint8_t num_objects_drawn;

#ifdef C65
// C65: the text functions are in their own bank (src/c65/text.c). The callers reach them
// through forwarders in the runtime (src/c65/text_bank.s) that map the bank and restore the code window.
#define gfx_print_dialog fwd_gfx_print_dialog
#define gfx_print_interface_text fwd_gfx_print_interface_text
#define gfx_change_interface_text_style fwd_gfx_change_interface_text_style
#define gfx_clear_dialog fwd_gfx_clear_dialog
#define gfx_clear_sentence fwd_gfx_clear_sentence
#define gfx_clear_verbs fwd_gfx_clear_verbs
#define gfx_clear_inventory fwd_gfx_clear_inventory
#endif


// code_init functions
void gfx_init(void);

// code_main functions:
void fwd_gfx_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx);

// code_gfx2 functions
void gfx2_fade_in(void);
void gfx2_fade_out(void);
void gfx2_update_flashlight(void);

// code_gfx functions
void gfx_start(void);
void gfx_reset_palettes(void);
void gfx_reset_room_palette(void); 
void gfx_copy_palette(uint8_t dst_palette, uint8_t src_idx, uint8_t dst_idx);
void gfx_reset_actor_palette(uint8_t palette_idx);
void gfx_clear_bg_image(void);
void gfx_decode_bg_image(uint8_t __huge *src, uint16_t width);
void gfx_decode_masking_buffer(uint16_t bg_masking_offset, uint16_t width);
void gfx_set_object_image(uint8_t __huge *src, uint8_t width, uint8_t height);
void gfx_clear_dialog(void);
void gfx_print_dialog(uint8_t color, const char *text, uint8_t num_chars);
void gfx_draw_bg(uint8_t lights);
void gfx_draw_object(uint8_t local_id, uint8_t x, uint8_t y, int8_t screen_x);
void gfx_free_unused_objects(void);
#ifdef C65
void gfx_end_redraw(void);     // C65: the objects of redraw_screen are drawn
void fwd_gfx_lights(void);                         // C65: every lights op (same value too) makes the next pass a full redraw
void fwd_gfx_object_state_changed(uint8_t local_id);   // C65: state-of, also with the state it had (code_main)
#endif
void gfx_enable_flashlight(void);
void gfx_disable_flashlight(void);
void gfx_flashlight_irq_update(uint8_t enable);
#ifdef C65
uint8_t gfx_prepare_actor_drawing(uint8_t rrb_idx, int16_t screen_pos_x, int16_t screen_pos_y, uint8_t width, uint8_t height, uint8_t palette);  // 0 off screen, 1 compose, 2 cached
void gfx_store_actor_to_cache(void);
uint8_t gfx_draw_actor_from_cache(uint8_t local_id, int16_t pos_x, int16_t pos_y, uint8_t masking);  // 0 off screen, 1 drawn, 2 not cached
void gfx_picture_begin(void);                      // C65: starts the picture of the actor pass
#else
uint8_t gfx_prepare_actor_drawing(uint8_t rrb_idx, int16_t screen_pos_x, int8_t screen_pos_y, uint8_t width, uint8_t height, uint8_t palette);
#endif
void gfx_draw_actor_cel(uint8_t xpos, uint8_t ypos, struct costume_cel *cel_data, uint8_t mirror);
void gfx_apply_actor_masking(int16_t xpos, int8_t ypos, uint8_t masking);
void gfx_finalize_actor_drawing(void);
void gfx_reset_actor_drawing(void);
void gfx_update_main_screen(void);
void gfx_print_interface_text(uint8_t x, uint8_t y, const char *name, uint8_t color);
void gfx_change_interface_text_style(uint8_t x, uint8_t y, uint8_t size, uint8_t color);
void gfx_clear_sentence(void);
void gfx_clear_verbs(void);
void gfx_clear_inventory(void);

void gfx_update_cursor(uint8_t snail_override);

void gfx_helpscreen(void);

