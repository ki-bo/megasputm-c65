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

#include "vm.h"
#include <stdint.h>

#define NUM_ACTORS         25
#define MAX_LOCAL_ACTORS    6
#define ACTOR_NAME_LEN     16
#define CEL_LEVELS         16
// Actors 0-12 have a palette of their own, palette 14 is the room's and 15 the one of dark rooms. The other actors share
// palette 1 of actor 0, who is nobody: the scripts change colours of actor 3 (Dave) only.
#define ACTOR_PALETTE(id)  ((id) < 13 ? (id) + 1 : 1)

typedef struct {
  uint8_t       sound[NUM_ACTORS];
  char          name[NUM_ACTORS][ACTOR_NAME_LEN];
  uint8_t       costume[NUM_ACTORS];
  uint8_t       talk_color[NUM_ACTORS];
  uint8_t       room[NUM_ACTORS];
  uint8_t       local_id[NUM_ACTORS];
  uint8_t       x[NUM_ACTORS];
  uint8_t       y[NUM_ACTORS];
  uint8_t       elevation[NUM_ACTORS]; // distance above ground
  uint8_t       dir[NUM_ACTORS];
} actors_t;

typedef struct {
  uint8_t       global_id[MAX_LOCAL_ACTORS];                              // index into actors_t
  uint8_t       res_slot[MAX_LOCAL_ACTORS];                               // resource slot where actor's costume is loaded
  uint8_t       bounding_box_x[MAX_LOCAL_ACTORS];                         // bounding box for actor collision detection (upper left x), in chars (8 pixels)
  uint8_t       bounding_box_y[MAX_LOCAL_ACTORS];                         // bounding box for actor collision detection (upper left y), in 2-pixel units
  uint8_t       bounding_box_width[MAX_LOCAL_ACTORS];                     // bounding box for actor collision detection (width), in chars (8 pixels)
  uint8_t       bounding_box_height[MAX_LOCAL_ACTORS];                    // bounding box for actor collision detection (height), in 2-pixel units
  uint8_t       cel_level_animation[MAX_LOCAL_ACTORS][CEL_LEVELS];        // current animation for each cel level
  uint8_t       cel_level_cmd_offs[MAX_LOCAL_ACTORS][CEL_LEVELS];         // current command offset for each cel level
  uint8_t       cel_level_first_cmd_offs[MAX_LOCAL_ACTORS][CEL_LEVELS];   // first command offset for each cel level
  uint8_t       cel_level_num_cmd_offs[MAX_LOCAL_ACTORS][CEL_LEVELS];     // number of commands for each cel level
  uint8_t       walking[MAX_LOCAL_ACTORS];                                // current walking state (see enum WALKING_STATE_*)
  uint8_t       x_accum[MAX_LOCAL_ACTORS];                                // accumulator for walking steps in x direction
  uint8_t       y_accum[MAX_LOCAL_ACTORS];                                // accumulator for walking steps in y direction
  uint8_t       x_inc[MAX_LOCAL_ACTORS];                                  // increment per walking step in x direction, added to x_accum each frame
  uint8_t       y_inc[MAX_LOCAL_ACTORS];                                  // increment per walking step in y direction, added to y_accum each frame
  uint8_t       walk_diff[MAX_LOCAL_ACTORS];                              // diff that accum needs to reach to move the actor one step on the screen
  int8_t        walk_step_x[MAX_LOCAL_ACTORS];                            // walk direction for x axis (-1 = left, 0 = none, 1 = right)
  int8_t        walk_step_y[MAX_LOCAL_ACTORS];                            // walk direction for y axis (-1 = up, 0 = none, 1 = down)
  uint8_t       cur_box[MAX_LOCAL_ACTORS];                                // current walk box index the actor is in
  uint8_t       target_dir[MAX_LOCAL_ACTORS];                             // target direction to turn to when walking end position is reached
  uint8_t       walk_dir[MAX_LOCAL_ACTORS];                               // direction the actor should face next while walking, will be used to turn the actor
  uint8_t       walk_to_box[MAX_LOCAL_ACTORS];                            // walk box index of the walking end position
  uint8_t       walk_to_x[MAX_LOCAL_ACTORS];                              // x position of the walking end position (in chars)
  uint8_t       walk_to_y[MAX_LOCAL_ACTORS];                              // y position of the walking end position (in 2-pixel units)
  uint8_t       next_box[MAX_LOCAL_ACTORS];                               // next walk box the actor will walk to, will be equal to cur_box if actor already reached the box of the walking end position
  uint8_t       next_x[MAX_LOCAL_ACTORS];                                 // next x position the actor will walk to (in chars)
  uint8_t       next_y[MAX_LOCAL_ACTORS];                                 // next y position the actor will walk to (in 2-pixel units)
  uint8_t       masking[MAX_LOCAL_ACTORS];                                // masking value for the actor, defined in the walk box it is currently in (only true/false)
  uint8_t       sound_count[MAX_LOCAL_ACTORS];
} local_actors_t;

//-----------------------------------------------------------------------------------------------

enum {
  WALKING_STATE_STOPPED  = 0,
  WALKING_STATE_TURNING  = 1,
  WALKING_STATE_CONTINUE = 2,
  WALKING_STATE_STOPPING = 3,
  WALKING_STATE_FINISHED = 4,
  WALKING_STATE_RESTART  = 0x80
};

enum {
  FACING_LEFT  = 0,
  FACING_RIGHT = 1,
  FACING_FRONT = 2,
  FACING_BACK  = 3
};

//-----------------------------------------------------------------------------------------------

extern actors_t actors;
extern local_actors_t local_actors;

//-----------------------------------------------------------------------------------------------

// init functions
void actor_init(void);

// main functions
void actor_map_palette(uint8_t actor_id, uint8_t dest_idx, uint8_t src_idx);
void actor_put_in_room(uint8_t actor_id, uint8_t room_no);
void actor_remove_all(void);
void actor_new_room(void);
void actor_change_costume(uint8_t actor_id, uint8_t costume_id);
uint8_t actor_find(uint8_t x, uint8_t y);
void actor_place_at(uint8_t actor_id, uint8_t x, uint8_t y);
void actor_walk_to(uint8_t actor_id, uint8_t x, uint8_t y, uint8_t target_dir);
void actor_walk_to_object(uint8_t actor_id, uint16_t object_id);
void actor_stop_and_turn(uint8_t actor_id, uint8_t dir);
void actor_next_step(uint8_t local_id);
void actor_start_animation(uint8_t local_id, uint8_t animation);
void actor_update_animation(uint8_t local_id);
void actor_sort_and_draw_all(void);
void actor_draw(uint8_t local_id);
void actor_start_talking(uint8_t actor_id);
void actor_stop_talking(uint8_t actor_id);
uint8_t actor_invert_direction(uint8_t dir);
void actor_change_direction(uint8_t local_id, uint8_t dir);
uint8_t actor_get_walkbox(uint8_t actor_id);

// inline main functions
#pragma clang section text="code_main" data="data_main" rodata="cdata_main" bss="zdata"
static inline uint8_t actor_is_in_current_room(uint8_t actor_id)
{
  // This will return 0 (false) if local_id is 0xff, otherwise non-zero (true)
  return actors.local_id[actor_id] + 1;
}
