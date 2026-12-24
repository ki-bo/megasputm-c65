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

#include "actor.h"
#include "costume.h"
#include "error.h"
#include "gfx.h"
#include "map.h"
#include "memory.h"
#include "resource.h"
#include "util.h"
#include "vm.h"
#include "walk_box.h"
#include <stdint.h>
#include <stdlib.h>

#pragma clang section bss="zzpage"

uint8_t __zpage cel_arrays_cur_actor;
uint8_t * __attribute__((zpage)) cel_level_animation;
uint8_t * __attribute__((zpage)) cel_level_cmd_offs;
uint8_t * __attribute__((zpage)) cel_level_first_cmd_offs;
uint8_t * __attribute__((zpage)) cel_level_num_cmd_offs;

#pragma clang section data="data_main" rodata="cdata_main" bss="zdata"

actors_t actors;
local_actors_t local_actors;

static uint16_t            level_pos_x[CEL_LEVELS];
static uint8_t             level_pos_y[CEL_LEVELS];
static struct costume_cel *cel_data[CEL_LEVELS];

// private functions
static uint8_t get_free_local_id(void);
static void activate_costume(uint8_t actor_id);
static void deactivate_costume(uint8_t actor_id);
static void start_walking(uint8_t local_id);
static void do_step(uint8_t actor_id, uint8_t local_id);
static uint8_t is_walk_to_done(uint8_t actor_id, uint8_t local_id);
static uint8_t is_next_walk_to_point_reached(uint8_t actor_id, uint8_t local_id);
static uint8_t is_point_reached(uint8_t local_id, uint8_t x, uint8_t y);
static void stop_walking(uint8_t local_id);
static void calculate_next_box_point(uint8_t local_id);
static void calculate_step(uint8_t local_id);
static void add_local_actor(uint8_t actor_id);
static void remove_local_actor(uint8_t actor_id);
static void reset_animation(uint8_t local_id);
static void update_walk_direction(uint8_t local_id);
static uint8_t correct_direction(uint8_t local_id, uint8_t dir);
static uint8_t turn_to_direction(uint8_t local_id, uint8_t target_dir);
static void turn(uint8_t local_id);
static void set_cel_arrays(uint8_t local_id);

#ifdef C65
// The composed pose of an actor is cached; a pose does not depend on the place.
static uint8_t actor_dirty[MAX_LOCAL_ACTORS];       // 1: the cels changed (or never composed): compose again
static int16_t pose_offset_x[MAX_LOCAL_ACTORS];     // the pose's box from the actor's pixel place
static int16_t pose_offset_y[MAX_LOCAL_ACTORS];
#define ACTOR_DIRTY(local_id) (actor_dirty[local_id] = 1)
#else
#define ACTOR_DIRTY(local_id)
#endif

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup actor_init Actor Init Functions
  * @{
  */
#pragma clang section text="code_init" data="data_init" rodata="cdata_init" bss="bss_init"

void actor_init(void)
{
  for (uint8_t i = 0; i < NUM_ACTORS; ++i) {
    actors.local_id[i] = 0xff;
    if (i < MAX_LOCAL_ACTORS) {
      local_actors.global_id[i] = 0xff;
    }
  }

  cel_arrays_cur_actor = 0xff;
}

/// @} // actor_init

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup actor_public Actor Public Functions
  * @{
  */
#pragma clang section text="code_main" data="data_main" rodata="cdata_main" bss="zdata"

/**
  * @brief Map a palette from one index to another for the given actor.
  *
  * This function maps a palette entry for the given actor. The palette index
  * dest_idx will be overwritten with the default palette entry at src_idx.
  *
  * Actors are using a slightly different palette than the background and object rendering, as index
  * zero needs to stay reserved for the transparent color. The default palette for actors is using
  * index 1 for black, so the color at index 1 (blue for EGA and Amiga style rendering) is not
  * available for actors. Therefore, actors that need blue in their costume need to map blue to one
  * of the other palette entries (eg. for Dave in MM).
  *
  * The palette of the actor will be reset to default again when calling actor_change_costume.
  *
  * @param actor_id The id of the actor to map the palette for.
  * @param dest_idx The destination palette index to map the source palette to.
  * @param src_idx The source palette index to map to the destination index.
  */
void actor_map_palette(uint8_t actor_id, uint8_t dest_idx, uint8_t src_idx)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_GFX
  uint8_t palette_idx = ACTOR_PALETTE(actor_id);
  gfx_copy_palette(palette_idx, src_idx, dest_idx);
}

void actor_put_in_room(uint8_t actor_id, uint8_t room_no)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV

  if (actors.room[actor_id] == room_no) {
    return;
  }

  if (actor_is_in_current_room(actor_id)) {
    remove_local_actor(actor_id);
    vm_update_actors();
  }

  actors.room[actor_id] = room_no;
  if (room_no == VAR_DIRECT8(VAR_SELECTED_ROOM)) {
    add_local_actor(actor_id);
    vm_update_actors();
  }
}

void actor_remove_all(void)
{
  SAVE_CS_AUTO_RESTORE
  SAVE_DS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV

  uint8_t new_room = VAR_DIRECT8(VAR_SELECTED_ROOM);
  for (uint8_t local_id = 0; local_id < MAX_LOCAL_ACTORS; ++local_id) {
    uint8_t global_id = local_actors.global_id[local_id];
    if (global_id != 0xff && actors.room[global_id] != new_room) {
      remove_local_actor(global_id);
    }
  }
  
  vm_update_actors();
}

void actor_new_room(void)
{
  SAVE_CS_AUTO_RESTORE
  SAVE_DS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV

  uint8_t new_room = VAR_DIRECT8(VAR_SELECTED_ROOM);
  
  vm_update_actors();

  if (new_room == 0) {
    return;
  }

  uint8_t num_actors = VAR_DIRECT8(VAR_NUMBER_OF_ACTORS);
  for (uint8_t actor_id = 0; actor_id < num_actors; ++actor_id) {
    if (actors.room[actor_id] == new_room && actors.local_id[actor_id] == 0xff) {
      add_local_actor(actor_id);
    }
  }
}

void actor_change_costume(uint8_t actor_id, uint8_t costume_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV

  uint8_t local_id = actors.local_id[actor_id];
  if (local_id != 0xff) {
    deactivate_costume(actor_id);
    actors.costume[actor_id] = costume_id;
    ACTOR_DIRTY(local_id);
    activate_costume(actor_id);
    actor_place_at(actor_id, actors.x[actor_id], actors.y[actor_id]);
    reset_animation(local_id);
    vm_update_actors();
  }
  else {
    actors.costume[actor_id] = costume_id;
  }
  SAVE_CS_AUTO_RESTORE
  MAP_CS_GFX
  gfx_reset_actor_palette(ACTOR_PALETTE(actor_id));
}

/**
  * @brief Find the actor at the given position.
  *
  * This function is used to find the actor at the given position. The actor is found by checking
  * the current position and bounding box of all local actors. If the actor is found, the actor's
  * id is returned. If no actor is found at the given position, the function returns 0.
  *
  * @param x The x position to check for an actor.
  * @param y The y position to check for an actor.
  * @return The id of the actor at the given position, or 0 if no actor is found.
  */
uint8_t actor_find(uint8_t x, uint8_t y)
{
  for (uint8_t local_id = 0; local_id < MAX_LOCAL_ACTORS; ++local_id) {
    uint8_t actor_id = local_actors.global_id[local_id];
    if (actor_id == 0xff || actor_id == last_selected_actor || !actors.costume[actor_id]) {
      continue;
    }

    uint8_t width = local_actors.bounding_box_width[local_id];
    uint8_t height = local_actors.bounding_box_height[local_id];
    uint8_t x1 = local_actors.bounding_box_x[local_id];
    uint8_t x2 = x1 + width;
    int16_t y2 = actors.y[actor_id];
    const uint8_t actor_height = 40;  // default actor height assumed to be 40*2 pixels
    int16_t y1 = y2 > actor_height ? y2 - actor_height : 0;
    if (x >= x1 && x < x2 && y > y1 && y <= y2) {
      return actor_id;
    }
  }
  return 0;
}

void actor_place_at(uint8_t actor_id, uint8_t x, uint8_t y)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV

  uint8_t local_id = actors.local_id[actor_id];
  if (local_id != 0xff) {
    uint8_t prev_walking_state = local_actors.walking[local_id];

    uint8_t cur_box = walkbox_correct_position_to_closest_box(actor_id, &x, &y);
    local_actors.walk_to_box[local_id] = cur_box;
    local_actors.cur_box[local_id]     = cur_box;
    local_actors.next_box[local_id]    = cur_box;
    local_actors.walk_to_x[local_id]   = x;
    local_actors.walk_to_y[local_id]   = y;
    local_actors.next_x[local_id]      = x;
    local_actors.next_y[local_id]      = y;
    local_actors.walk_step_x[local_id] = 0;
    local_actors.walk_step_y[local_id] = 0;
    local_actors.masking[local_id]     = walkbox_get_box_masking(cur_box);
    local_actors.walking[local_id]     = WALKING_STATE_STOPPED;
    local_actors.sound_count[local_id] = 0;
    
    update_walk_direction(local_id);
    
    actors.x[actor_id]                 = local_actors.walk_to_x[local_id];
    actors.y[actor_id]                 = local_actors.walk_to_y[local_id];
    actors.dir[actor_id]               = local_actors.walk_dir[local_id];
  
    // a finished actor stands already, and may have been given another animation since
    if (prev_walking_state != WALKING_STATE_STOPPED && prev_walking_state != WALKING_STATE_FINISHED) {
      actor_start_animation(local_id, ANIM_STANDING + actors.dir[actor_id]);
    }

    vm_update_actors();
  }
  else {
    actors.x[actor_id] = x;
    actors.y[actor_id] = y;
  }
}

void actor_walk_to(uint8_t actor_id, uint8_t x, uint8_t y, uint8_t target_dir)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV

  if (!actor_is_in_current_room(actor_id)) {
    actors.x[actor_id] = x;
    actors.y[actor_id] = y;
    if (target_dir != 0xff) {
      actors.dir[actor_id] = target_dir;
    }
    return;
  }

  uint8_t local_id = actors.local_id[actor_id];
  local_actors.walk_to_box[local_id] = walkbox_correct_position_to_closest_box(actor_id, &x, &y);
  local_actors.walk_to_x[local_id]   = x;
  local_actors.walk_to_y[local_id]   = y;
  local_actors.target_dir[local_id]  = target_dir;
  
  if (is_walk_to_done(actor_id, local_id)) {
    if (local_actors.walking[local_id] == WALKING_STATE_STOPPED && 
        (target_dir == 0xff || actors.dir[actor_id] == target_dir))
    {
      return;
    }
    local_actors.walking[local_id] = WALKING_STATE_CONTINUE;
    stop_walking(local_id);
  }
  else {
    local_actors.walking[local_id] |= WALKING_STATE_RESTART;
  }
}

void actor_walk_to_object(uint8_t actor_id, uint16_t object_id)
{
  SAVE_DS_AUTO_RESTORE

  if (!actor_is_in_current_room(actor_id)) {
    return;
  }
  __auto_type object_hdr = vm_get_room_object_hdr(object_id);
  if (!object_hdr) {
    return;
  }

  // debug_out("object: %u", object_id);

  uint8_t x             = object_hdr->walk_to_x;
  uint8_t y             = (object_hdr->walk_to_y_and_preposition & 0x1f) << 2;
  uint8_t obj_actor_dir = object_hdr->height_and_actor_dir & 0x03;

  walkbox_correct_position_to_closest_box(actor_id, &x, &y);
  actor_walk_to(actor_id, x, y, obj_actor_dir);
}

void actor_stop_and_turn(uint8_t actor_id, uint8_t dir)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV  // needed for private stop_walking() function

  uint8_t local_id = actors.local_id[actor_id];
  if (local_id == 0xff) {
    actors.dir[actor_id] = dir;
    return;
  }

  uint8_t walk_state = local_actors.walking[local_id];
  if (walk_state != WALKING_STATE_STOPPING && 
      walk_state != WALKING_STATE_FINISHED && 
      walk_state != WALKING_STATE_STOPPED)
  {
    stop_walking(local_id);
  }

  uint8_t cur_box                    = local_actors.cur_box[local_id];
  local_actors.walk_to_box[local_id] = cur_box;
  local_actors.next_box[local_id]    = cur_box;
  local_actors.walking[local_id]     = WALKING_STATE_STOPPING;
  local_actors.walk_to_x[local_id]   = actors.x[actor_id];
  local_actors.walk_to_y[local_id]   = actors.y[actor_id];
  local_actors.target_dir[local_id]  = dir;
}

void actor_next_step(uint8_t local_id)
{
  if (local_actors.walking[local_id] == WALKING_STATE_STOPPED) {
    return;
  }

  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV

  uint8_t actor_id = local_actors.global_id[local_id];
  vm_update_actors();

  if (is_walk_to_done(actor_id, local_id)) {  // if actor x/y pos equals walk_to x/y pos
    stop_walking(local_id); // handles stopping state machine (eg. turning to target dir if needed, which can take multiple frames)
    return;
  }

  uint8_t old_walk_dir = local_actors.walk_dir[local_id];

  if (local_actors.walking[local_id] & WALKING_STATE_RESTART) {
    start_walking(local_id);
  }
  else if (is_next_walk_to_point_reached(actor_id, local_id)) {
    local_actors.cur_box[local_id] = local_actors.next_box[local_id];
    start_walking(local_id);
  }

  if (local_actors.walk_dir[local_id] != old_walk_dir) {
    // If any of the start_walking calls changed the walk direction, we stop here as the turning shall only begin the following frame.
    // This behavior was validated with the original interpreter.
    return;
  }

  update_walk_direction(local_id);
  if (local_actors.walk_dir[local_id] != old_walk_dir) {
    return;
  }

  if (actors.dir[actor_id] != local_actors.walk_dir[local_id]) {
    //debug_out("turn");
    turn_to_direction(local_id, local_actors.walk_dir[local_id]);
    return;
  }

  // make sure we reset the walking state if no turning is happening, otherwise a stale walking state of a turn might trigger a 
  // restart of anmiation at the next box boundary (when start_walking is triggered again)
  local_actors.walking[local_id] = WALKING_STATE_CONTINUE;

  do_step(actor_id, local_id);
}

void actor_start_animation(uint8_t local_id, uint8_t animation)
{
  ACTOR_DIRTY(local_id);
  switch (animation & 0xfc) {
    case 0xf4: {
      // stop and turn actor to new direction
      uint8_t actor_id = local_actors.global_id[local_id];
      uint8_t new_dir = animation & 0x03;
      actor_stop_and_turn(actor_id, new_dir);
      return;
    }
    case 0xf8: {
      uint8_t new_dir = animation & 0x03;
      // keep animation and just change direction (but immediately, no turning)
      if (local_actors.walking[local_id] == WALKING_STATE_FINISHED) {
        local_actors.walking[local_id] = WALKING_STATE_STOPPED;
      }
      actor_change_direction(local_id, new_dir);
      local_actors.walk_dir[local_id] = new_dir;
      return;
    }
    case 0xfc:
      // stop walk-to animation
      local_actors.target_dir[local_id] = 0xff;   // keep direction as is when stopping
      // Stop walking will make the actor stop in this cycle already, but will only set
      // the walking state to WALKING_STATE_STOPPING, as it needs to finish turning the
      // character to its target direction in following steps. As we want to stop immediately
      // here, we set the walking state to WALKING_STATE_STOPPED directly.
      SAVE_CS
      MAP_CS_MAIN_PRIV
      stop_walking(local_id);
      RESTORE_CS
      local_actors.walking[local_id] = WALKING_STATE_STOPPED;
      return;
  }

  uint8_t actor_id = local_actors.global_id[local_id];
  if (actors.costume[actor_id] == 0) {
    return;
  }

  set_cel_arrays(local_id);

  SAVE_DS_AUTO_RESTORE
  // makes sure we can access the costume resource with MAPPED_COSTUME macro
  map_ds_resource(local_actors.res_slot[local_id]);

  //debug_out("Local actor %d start animation %d", local_id, animation);
  if (animation >= U8(MAPPED_COSTUME->num_animations + 1) || !MAPPED_COSTUME->animation_offsets[animation]) {
    return;
  }
  __auto_type anim_ptr = NEAR_U8_PTR(RES_MAPPED + MAPPED_COSTUME->animation_offsets[animation]);
  uint16_t cel_level_mask = *((uint16_t *)anim_ptr);
  anim_ptr += 2;
  for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
    if (cel_level_mask & 0x8000) {
      uint8_t cmd_offset = *anim_ptr;
      ++anim_ptr;
      //debug_out("  cel level: %d", level);
      //debug_out("    cmd offset: %x", cmd_offset);
      //debug_out("    prev anim: %x", *cel_level_animation);
      if (cmd_offset == 0xff) {
        cel_level_cmd_offs[level]       = 0xff;
        cel_level_first_cmd_offs[level] = 0;
        cel_level_num_cmd_offs[level]   = 0;
      }
      else {
        cel_level_cmd_offs[level]       = cmd_offset;
        cel_level_first_cmd_offs[level] = cmd_offset;
        cel_level_num_cmd_offs[level]   = *anim_ptr;
        ++anim_ptr;
      }
      cel_level_animation[level] = animation;
      //debug_out("    cur %d last %d cmd_ptr %x", *cel_level_cur_cmd, *cel_level_last_cmd, (uint16_t)*cel_level_cmd_ptr);
    }  
    cel_level_mask <<= 1;
  }

  vm_update_actors();
}

void actor_update_animation(uint8_t local_id)
{
  uint8_t global_id = local_actors.global_id[local_id];
  if (actors.costume[global_id] == 0) {
    return;
  }

  uint8_t redraw_needed = 0;

  map_ds_resource(local_actors.res_slot[local_id]);
  __auto_type anim_cmds = NEAR_U8_PTR(RES_MAPPED + MAPPED_COSTUME->animation_commands_offset);

  set_cel_arrays(local_id);

  for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
    uint8_t cmd_offset = cel_level_cmd_offs[level];

    if (cmd_offset != 0xff) {

      if (anim_cmds[cmd_offset] & 0x80) {
        //debug_out("anim sound");

        if (actors.sound[local_actors.global_id[local_id]]) {
          local_actors.sound_count[local_id]++;
        }
      }

      uint8_t num_cmd_offs    = cel_level_num_cmd_offs[level];
      uint8_t no_loop = num_cmd_offs & 0x80;
      num_cmd_offs &= 0x7f;
      uint8_t last_cmd_offset = cel_level_first_cmd_offs[level] + num_cmd_offs;
      while (1) {
        if (cmd_offset == last_cmd_offset) {
          if (!no_loop) {
            //debug_out("  loop to 0");
            uint8_t first_cmd_offset = cel_level_first_cmd_offs[level];
            cel_level_cmd_offs[level] = first_cmd_offset;
            if (cmd_offset != first_cmd_offset) {
              redraw_needed = 1;
            }
          }
        }
        else {
          ++cel_level_cmd_offs[level];
          //debug_out("  advance to next cmd %d", *cel_level_cur_cmd);
          redraw_needed = 1;
        }
        /*uint8_t anim = anim_cmds[cel_level_cmd_offs[level]];
        if (anim == 0x7c || anim == 0x78) {
          if (num_cmd_offs != 0) {
            cmd_offset = cel_level_cmd_offs[level];
            continue;
          }
        }*/
        break;
      }
    }
  }
  
  if (redraw_needed) {
    ACTOR_DIRTY(local_id);
    vm_update_actors();
  }
}

/**
  * @brief Sorts all local actors by their y position and draws them to the backbuffer.
  *
  * @note The function will change CS and DS and not restore them.
  */
void actor_sort_and_draw_all(void)
{
  MAP_CS_GFX
  gfx_reset_actor_drawing();
#ifdef C65
  MAP_CS_ACTOR  // the cel unit has a bank of its own
  gfx_picture_begin();
#endif

  // sorting all local actors
  uint8_t sorted_actors[MAX_LOCAL_ACTORS];
  uint8_t num_local_actors = 0;
  for (uint8_t i = 0; i < NUM_ACTORS; ++i) {
    if (actors.local_id[i] != 0xff) {
      sorted_actors[num_local_actors++] = i;
    }
  }

  for (uint8_t i = 0; i < num_local_actors; ++i) {
    for (uint8_t j = 0; j < num_local_actors; ++j) {
      uint8_t actor_id_i = sorted_actors[i];
      uint8_t actor_id_j = sorted_actors[j];
      if (actors.y[actor_id_i] < actors.y[actor_id_j]) {
        uint8_t tmp = sorted_actors[i];
        sorted_actors[i] = sorted_actors[j];
        sorted_actors[j] = tmp;
      }
    }
  }

  // iterate over all sorted actors and draw their current cels on all cel levels
  for (uint8_t i = 0; i < num_local_actors; ++i) {
    uint8_t global_id = sorted_actors[i];
    if (actors.costume[global_id]) {
      uint8_t local_id = actors.local_id[global_id];
      actor_draw(local_id);
    }
  }

  gfx_finalize_actor_drawing();
#ifdef C65
  MAP_CS_GFX  // the callers go on with the gfx unit mapped, as after the MEGA65's version
#endif
}

/**
  * @brief Draw the actor with the given local id.
  * 
  * This function draws the actor with the given local id to the backbuffer, allocating a canvas
  * of character data for the actor. The actor is drawn at its current position, using the current
  * cel animation for each cel level. The actor is drawn with the current direction and masking.
  *
  * Drawing the actor is done in the following steps:
  * 1. Determine the bounding box for all cels of the actor, relative to the actor's position.
  * 2. Allocate an empty canvas for the actor, if the actor is visible on screen.
  * 3. Draw all cels to the allocated canvas.
  * 4. Apply background and object maskings to the actor canvas.
  * 
  * @param local_id The local id of the actor to draw.
  */
void actor_draw(uint8_t local_id)
{
  uint8_t global_id = local_actors.global_id[local_id];
  
  uint16_t pos_x = actors.x[global_id];
  pos_x <<= 3; // convert to pixel position

  uint8_t pos_y = actors.y[global_id] - actors.elevation[global_id];
  pos_y <<= 1; // convert to pixel position

  uint8_t masking = local_actors.masking[local_id];
#ifdef C65
  if (!actor_dirty[local_id]) {
    // clean: the pose from the cache at the actor's place; 2: it is gone (the cache wrapped, a colour table changed)
    uint8_t drawn = gfx_draw_actor_from_cache(local_id, pos_x + pose_offset_x[local_id], pos_y + pose_offset_y[local_id], masking);
    if (drawn != 2) {
      return;
    }
  }
#endif
  int16_t min_x   = 0x7fff;
  int16_t min_y   = 0xff;
  int16_t max_x   = 0;
  int16_t max_y   = 0;

  map_ds_resource(local_actors.res_slot[local_id]);
  __auto_type anim_cmds = NEAR_U8_PTR(RES_MAPPED + MAPPED_COSTUME->animation_commands_offset);

  __auto_type cmd_offsets = local_actors.cel_level_cmd_offs[local_id];
  __auto_type cel_level_table_offset = MAPPED_COSTUME->level_table_offsets;

  // step 1: determine bounding box, relative position and image pointers for all cels
  uint8_t mirror = actors.dir[global_id] == 0 && !(MAPPED_COSTUME->disable_mirroring_and_format & 0x80);
  int16_t dx = -72;
  int16_t dy = -100;

  for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
    //debug_out("level %d", level);
    
    uint8_t cmd_offset = cmd_offsets[level];
    cel_data[level] = NULL;

    if (cmd_offset != 0xff) {
      uint8_t cmd = anim_cmds[cmd_offset] & 0x7f;

      __auto_type cel_ptrs_for_cur_level = NEAR_U16_PTR(RES_MAPPED + cel_level_table_offset[level]);

      uint16_t cel_offs = cel_ptrs_for_cur_level[cmd];

      __auto_type cur_cel_data = (struct costume_cel*)(RES_MAPPED + cel_offs);
      cel_data[level] = cur_cel_data;

      // calculate scene x position in pixels for this actor cel image
      int16_t cel_x    = pos_x;
      int16_t dx_level = dx + cur_cel_data->offset_x;
      if (mirror) {
        cel_x -= dx_level + cur_cel_data->width - 16;
      }
      else {
        cel_x += dx_level + 8;
      }

      // calculate scene y position in pixels for this actor cel image
      int16_t dy_level = dy + cur_cel_data->offset_y;
      int16_t cel_y    = pos_y + dy_level;
      
      // adjust bounding box for all cels
      //debug_out("min_y %d, cel_y %d, max_y %d", min_y, cel_y, max_y);
      min_x = min(min_x, cel_x);
      min_y = min(min_y, cel_y);
      max_x = max(max_x, cel_x + (int16_t)cur_cel_data->width);
      max_y = max(max_y, cel_y + (int16_t)cur_cel_data->height);

      // remember position for this cel level
      level_pos_x[level] = cel_x;
      level_pos_y[level] = cel_y;

      // adjust actor global cel offsets (for offsetting subsequent cels)
      dx += cur_cel_data->move_x;
      dy -= cur_cel_data->move_y;

    }
  }

  uint8_t width  = max_x - min_x;
  uint8_t height = max_y - min_y;

  local_actors.bounding_box_x[local_id]      = min_x >> 3;
  local_actors.bounding_box_y[local_id]      = min_y >> 1;
  local_actors.bounding_box_width[local_id]  = U8(width + 7) >> 3;         // rounding up to next multiple of 8 pixels
  local_actors.bounding_box_height[local_id] = U8(height + 1) >> 1; // rounding up to next multiple of 2 pixels

  // step 2: allocate an empty canvas for the actor 
  //debug_out("prepare min_x %d, min_y %d, width %d, height %d", min_x, min_y, width, height);
  uint8_t palette;
  if (VAR_DIRECT8(VAR_CURRENT_LIGHTS) >= 11) {
    palette = ACTOR_PALETTE(global_id);
  }
  else {
    palette = 15; // palette 15 is used for actor drawing in dark rooms
  }
#ifdef C65
  // the pose begins at a cell, so it needs no shift (gfx_actor.c); the bounding box above stays as it is
  uint8_t cell_x = (uint8_t)min_x & 7;
  min_x -= cell_x;
  width += cell_x;
  pose_offset_x[local_id] = min_x - pos_x;
  pose_offset_y[local_id] = min_y - pos_y;
  actor_dirty[local_id] = 1;                // off screen: stays dirty
  uint8_t prepared = gfx_prepare_actor_drawing(local_id, min_x, min_y, width, height, palette);
  if (!prepared) {
    return;
  }
  if (prepared != 2) {                      // 2: the pose of these cels is in the cache
    for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
      if (cel_data[level] != NULL) {
        uint8_t x = level_pos_x[level] - min_x;
        uint8_t y = level_pos_y[level] - min_y;
        gfx_draw_actor_cel(x, y, cel_data[level], mirror);
      }
    }
    gfx_store_actor_to_cache();
  }
  actor_dirty[local_id] = 0;
  gfx_draw_actor_from_cache(local_id, min_x, min_y, masking);
  if (masking) {
    gfx_apply_actor_masking(min_x, min_y, masking);
  }
}
#else
  if (!gfx_prepare_actor_drawing(local_id, min_x, min_y, width, height, palette)) {
    // actor is outside of screen
    return;
  }

  // step 3: draw all cels to the allocated canvas
  for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
    if (cel_data[level] != NULL) {
      uint8_t x = level_pos_x[level] - min_x;
      uint8_t y = level_pos_y[level] - min_y;
      gfx_draw_actor_cel(x, y, cel_data[level], mirror);
    }
  }

  // step 4: apply background and object maskings to actor canvas
  if (masking) {
    gfx_apply_actor_masking(min_x, min_y, masking);
  }
  //debug_out("actor done");
}
#endif

void actor_start_talking(uint8_t actor_id)
{
  uint8_t local_id = actors.local_id[actor_id];
  if (local_id != 0xff) {
    actor_start_animation(local_id, ANIM_TALKING + actors.dir[actor_id]);
  }
}

void actor_stop_talking(uint8_t actor_id)
{
  if (actor_id != 0xff) {
    uint8_t local_id = actors.local_id[actor_id];
    if (local_id == 0xff) {
      return;
    }
    actor_start_animation(local_id, ANIM_MOUTH_SHUT + actors.dir[actor_id]);
  }
  else {
    // stop talking animation for all local actors
    for (uint8_t local_id = 0; local_id < MAX_LOCAL_ACTORS; ++local_id) {
      actor_id = local_actors.global_id[local_id];
      if (actor_id != 0xff) {
        actor_start_animation(local_id, ANIM_MOUTH_SHUT + actors.dir[actor_id]);
      }
    }
  }
}

uint8_t actor_invert_direction(uint8_t dir)
{
  static const uint8_t dir_invert[4] = {FACING_RIGHT, FACING_LEFT, FACING_BACK, FACING_FRONT};
  return dir_invert[dir];
}

void actor_change_direction(uint8_t local_id, uint8_t dir)
{
  uint8_t actor_id = local_actors.global_id[local_id];
  actors.dir[actor_id] = dir;
  ACTOR_DIRTY(local_id);

  __auto_type cel_level_animation = local_actors.cel_level_animation[local_id];
  for (uint8_t level = 0; level < CEL_LEVELS; ++level) {
    uint8_t cur_anim = cel_level_animation[level];
    if (cur_anim != 0xff) {
      if ((cur_anim & 3) != dir) {
        uint8_t new_anim = (cur_anim & 0xfc) | dir;
        actor_start_animation(local_id, new_anim);
      }
    }
  }
}

uint8_t actor_get_walkbox(uint8_t actor_id)
{
  uint8_t local_id = actors.local_id[actor_id];
  if (local_id != 0xff) {
    return local_actors.cur_box[local_id];
  }
  return 0xff;
}

/// @} // actor_public

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup actor_private Actor Private Functions
  * @{
  */


/**
 * @brief Updates the cel array pointers in zero page
 * 
 * Some pointers in zero page used for cel animation starting and updating
 * are cached. They need to be updated when switching between local actors.
 *
 * The function checks if the current cached actor id matches the provided local id.
 * If they match, no action is taken. If they don't match, the cached actor id is updated
 * to the provided local id, and the cel array pointers are updated to point to
 * the arrays of the provided local id.
 *
 * @param local_id The local id of the actor to set the cel arrays for.
 */
static void set_cel_arrays(uint8_t local_id)
{
  if (cel_arrays_cur_actor == local_id) {
    return;
  }

  cel_arrays_cur_actor     = local_id;
  uint8_t actor_offset     = local_id * CEL_LEVELS;
  cel_level_animation      = (uint8_t *__attribute__((zpage)))(NEAR_U8_PTR(local_actors.cel_level_animation) + actor_offset);
  cel_level_cmd_offs       = (uint8_t *__attribute__((zpage)))(NEAR_U8_PTR(local_actors.cel_level_cmd_offs) + actor_offset);
  cel_level_first_cmd_offs = (uint8_t *__attribute__((zpage)))(NEAR_U8_PTR(local_actors.cel_level_first_cmd_offs) + actor_offset);
  cel_level_num_cmd_offs   = (uint8_t *__attribute__((zpage)))(NEAR_U8_PTR(local_actors.cel_level_num_cmd_offs) + actor_offset);
}


#pragma clang section text="code_main_private" rodata="cdata_main_private" data="code_main_private"

static uint8_t get_free_local_id(void)
{
  for (uint8_t i = 0; i < MAX_LOCAL_ACTORS; i++) {
    if (local_actors.global_id[i] == 0xff) {
      return i;
    }
  }

  fatal_error(ERR_TOO_MANY_LOCAL_ACTORS);
  return 0xff;
}

static void activate_costume(uint8_t actor_id)
{
  uint8_t local_id = actors.local_id[actor_id];
  if (actors.costume[actor_id]) {
    uint8_t res_slot = res_provide(RES_TYPE_COSTUME, actors.costume[actor_id], 0);
    res_activate_slot(res_slot);
    local_actors.res_slot[local_id] = res_slot;
  }
}

static void deactivate_costume(uint8_t actor_id)
{
  uint8_t local_id = actors.local_id[actor_id];
  uint8_t costume  = actors.costume[actor_id];
  if (!costume) {
    return;
  }

  // the costume stays active as long as another local actor wears it
  for (uint8_t i = 0; i < MAX_LOCAL_ACTORS; ++i) {
    uint8_t other_id = local_actors.global_id[i];
    if (i != local_id && other_id != 0xff && actors.costume[other_id] == costume) {
      return;
    }
  }

  res_deactivate_slot(local_actors.res_slot[local_id]);
}

static void start_walking(uint8_t local_id)
{
  uint8_t actor_id    = local_actors.global_id[local_id];

  for (;;) {
    uint8_t walk_to_box = local_actors.walk_to_box[local_id];
    if (local_actors.cur_box[local_id] == walk_to_box) {
      local_actors.next_x[local_id]   = local_actors.walk_to_x[local_id];
      local_actors.next_y[local_id]   = local_actors.walk_to_y[local_id];
      local_actors.next_box[local_id] = walk_to_box;
      break;
    }
    calculate_next_box_point(local_id);
    if (!is_next_walk_to_point_reached(actor_id, local_id)) {
      break;
    }
    local_actors.cur_box[local_id] = local_actors.next_box[local_id];
  }
  local_actors.masking[local_id] = walkbox_get_box_masking(local_actors.cur_box[local_id]);

  if (is_walk_to_done(actor_id, local_id)) {
    stop_walking(local_id);
    return;
  }
  else {
    calculate_step(local_id);
    uint8_t actor_dir = actors.dir[actor_id];
    uint8_t walk_dir  = local_actors.walk_dir[local_id];
    uint8_t walking   = local_actors.walking[local_id];
    walking &= ~WALKING_STATE_RESTART;
    if (walking != WALKING_STATE_CONTINUE) {
      actor_start_animation(local_id, ANIM_WALKING + actors.dir[actor_id]);
    }
    if (actor_dir != walk_dir) {
      walking = WALKING_STATE_TURNING;
    }
    else {
      walking = WALKING_STATE_CONTINUE;
    }
    local_actors.walking[local_id] = walking;
  }
}

/**
  * @brief Update position of the actor during walking.
  *
  * The actor is walking to the next position on a line, and the x/y updates are calculated
  * using a typical Bresenham line algorithm. The actor's accum values are updated by the calculated
  * increment values, and the walk_diff value is used to determine when to update the actor's axis
  * value.
  *
  * @param actor_id The global actor id.
  * @param local_id The local actor id matching the provided global id.
  */
static void do_step(uint8_t actor_id, uint8_t local_id)
{
  uint8_t diff = local_actors.walk_diff[local_id];

  if (actors.x[actor_id] != local_actors.next_x[local_id]) {
    if ((local_actors.x_accum[local_id] += local_actors.x_inc[local_id]) >= diff) {
      actors.x[actor_id] += local_actors.walk_step_x[local_id];
      local_actors.x_accum[local_id] -= diff;
    }
  }

  if (actors.y[actor_id] != local_actors.next_y[local_id]) {
    if ((local_actors.y_accum[local_id] += local_actors.y_inc[local_id]) >= diff) {
      actors.y[actor_id] += local_actors.walk_step_y[local_id];
      local_actors.y_accum[local_id] -= diff;
    }
  }

  //debug_out("Actor a %u position: %u.%u, %u.%u diff: %u", actor_id, actors.x[actor_id], local_actors.x_accum[local_id], actors.y[actor_id], local_actors.y_accum[local_id], local_actors.walk_diff[local_id]);
}

static uint8_t is_walk_to_done(uint8_t actor_id, uint8_t local_id)
{
  return is_point_reached(actor_id, local_actors.walk_to_x[local_id], local_actors.walk_to_y[local_id]);
}

static uint8_t is_next_walk_to_point_reached(uint8_t actor_id, uint8_t local_id)
{
  return is_point_reached(actor_id, local_actors.next_x[local_id], local_actors.next_y[local_id]);
}

static uint8_t is_point_reached(uint8_t actor_id, uint8_t x, uint8_t y)
{
  return (actors.x[actor_id] == x && actors.y[actor_id] == y);
}

static void stop_walking(uint8_t local_id)
{
  uint8_t actor_id   = local_actors.global_id[local_id];
  uint8_t target_dir = local_actors.target_dir[local_id];
  uint8_t walk_state = local_actors.walking[local_id];

  if (walk_state != WALKING_STATE_STOPPING && walk_state != WALKING_STATE_FINISHED) {
    local_actors.walking[local_id] = WALKING_STATE_STOPPING;
    actor_start_animation(local_id, ANIM_STANDING + actors.dir[actor_id]);
    uint8_t cur_box = local_actors.cur_box[local_id];
    local_actors.target_dir[local_id]  = correct_direction(local_id, local_actors.target_dir[local_id]);
    local_actors.walk_to_box[local_id] = cur_box;
    local_actors.next_box[local_id]    = cur_box;
    local_actors.walk_to_x[local_id]   = actors.x[actor_id];
    local_actors.walk_to_y[local_id]   = actors.y[actor_id];
    local_actors.masking[local_id]     = walkbox_get_box_masking(cur_box);
    return;
  }

  if (local_actors.walking[local_id] == WALKING_STATE_FINISHED) {
    //debug_out(" stopped");
    local_actors.walking[local_id] = WALKING_STATE_STOPPED;
    return;
  }

  if (target_dir != 0xff) {
    local_actors.walk_dir[local_id] = target_dir;
  }
  if (actors.dir[actor_id] != local_actors.walk_dir[local_id]) {
    if (!turn_to_direction(local_id, local_actors.walk_dir[local_id])) {
      local_actors.walking[local_id] = WALKING_STATE_STOPPING;
    }
    else {
      local_actors.walking[local_id] = WALKING_STATE_FINISHED;
    }
  }
  else {
    //debug_out(" stopping");
    local_actors.walking[local_id] = WALKING_STATE_FINISHED;
  }
}

static void calculate_next_box_point(uint8_t local_id)
{
  // no auto-restore as this functions gets inlined
  SAVE_DS
  // need to map in room data for walkbox access
  map_ds_resource(room_res_slot);

  uint8_t cur_box    = local_actors.cur_box[local_id];
  uint8_t target_box = local_actors.walk_to_box[local_id];
  uint8_t next_box   = walkbox_get_next_box(cur_box, target_box);
  
  // In case of no transition, we will be told to stay in the current box.
  // Go to the closest point to the target that we can find in the current box.
  if (next_box == cur_box) {
    uint8_t target_x = local_actors.walk_to_x[local_id];
    uint8_t target_y = local_actors.walk_to_y[local_id];

    walkbox_find_closest_box_point(cur_box, &target_x, &target_y);
    
    local_actors.walk_to_x[local_id]   = target_x;
    local_actors.next_x[local_id]      = target_x;
    local_actors.walk_to_y[local_id]   = target_y;
    local_actors.next_y[local_id]      = target_y;
    local_actors.next_box[local_id]    = cur_box;
    local_actors.walk_to_box[local_id] = cur_box;

    RESTORE_DS
    return;
  }

  uint8_t actor_id   = local_actors.global_id[local_id];
  uint8_t next_box_x = actors.x[actor_id];
  uint8_t next_box_y = actors.y[actor_id];

  //debug_out("Cur %d Next %d Target %d", cur_box, next_box, target_box);
  walkbox_find_closest_box_point(next_box, &next_box_x, &next_box_y);
  walkbox_find_closest_box_point(cur_box, &next_box_x, &next_box_y);
  //debug_out("Next box point %d, %d", next_box_x, next_box_y);
  local_actors.next_x[local_id]   = next_box_x;
  local_actors.next_y[local_id]   = next_box_y;

  // There are boxes you can't reach (either locked or no transition to them).
  // We continue walking to the transition to the next box, but then stop there
  uint8_t class = walk_box_classes[next_box];
  if ((class & WALKBOX_CLASS_BOX_LOCKED) && !((class & WALKBOX_CLASS_BOX_PLAYER_ONLY) && !vm_is_player(actor_id))) {
    local_actors.walk_to_x[local_id]   = next_box_x;
    local_actors.walk_to_y[local_id]   = next_box_y;
    local_actors.next_box[local_id]    = cur_box;
    local_actors.walk_to_box[local_id] = cur_box;
    local_actors.target_dir[local_id]  = 0xff;
  }
  else {
    // Next box is not locked
    local_actors.next_box[local_id] = next_box;
  }

  RESTORE_DS
}

/**
  * @brief Calculate the parameters needed for actor walking steps.
  *
  * This function calculates the parameters needed for actor walking steps. The function calculates
  * the step size and direction for walking to the next position. The function also calculates the
  * direction the actor should face to walk to the target position.
  *
  * The line steps are calculated using a typical Bresenham algorithm with x_accum and y_accum
  * variables to accumulate the step size for each axis. Analysing the original game behavior, the
  * actors always reach the axis with the smaller diff one step before the end of the walk. To
  * reflect this, we start with the accum variables initialized with the diff already, so we
  * are basically one step ahead.
  *
  * @param local_id The local id of the actor.
  */
static void calculate_step(uint8_t local_id)
{
  uint8_t actor_id = local_actors.global_id[local_id];
  uint8_t x        = actors.x[actor_id];
  uint8_t y        = actors.y[actor_id];
  uint8_t next_x   = local_actors.next_x[local_id];
  uint8_t next_y   = local_actors.next_y[local_id];

  int8_t x_diff  = next_x - x;
  int8_t y_diff  = next_y - y;
  uint8_t abs_x_diff = abs8(x_diff);
  uint8_t abs_y_diff = abs8(y_diff);

  local_actors.x_inc[local_id]       = abs_x_diff;
  local_actors.x_accum[local_id]     = abs_x_diff / 2;
  local_actors.y_inc[local_id]       = abs_y_diff;
  local_actors.y_accum[local_id]     = abs_y_diff / 2;
  local_actors.walk_step_x[local_id] = x_diff < 0 ? -1 : 1;
  local_actors.walk_step_y[local_id] = y_diff < 0 ? -1 : 1;

  if (abs_x_diff < abs_y_diff) {
    local_actors.walk_dir[local_id]  = (y_diff < 0) ? FACING_BACK : FACING_FRONT;
    local_actors.walk_diff[local_id] = abs_y_diff;
  }
  else {
    local_actors.walk_dir[local_id]  = (x_diff < 0) ? FACING_LEFT : FACING_RIGHT;
    local_actors.walk_diff[local_id] = abs_x_diff;
  }

  //debug_out("Actor %d step: %ld, %ld direction: %d", actor_id, x_step, y_step, local_actors.walk_dir[actor_id]);
}

static void add_local_actor(uint8_t actor_id)
{
  uint8_t local_id                   = get_free_local_id();
  actors.local_id[actor_id]          = local_id;
  ACTOR_DIRTY(local_id);
  local_actors.global_id[local_id]   = actor_id;
  local_actors.walking[local_id]     = WALKING_STATE_STOPPED;

  activate_costume(actor_id);
  
  actor_place_at(actor_id, actors.x[actor_id], actors.y[actor_id]);

  reset_animation(local_id);
}

static void remove_local_actor(uint8_t actor_id)
{
  deactivate_costume(actor_id);
  local_actors.global_id[actors.local_id[actor_id]] = 0xff;
  actors.local_id[actor_id] = 0xff;
  //debug_out("Actor %d is no longer in current room", actor_id);
}

static void reset_animation(uint8_t local_id)
{
  uint8_t global_id = local_actors.global_id[local_id];
  
  if (!actors.costume[global_id]) {
    return;
  }

  set_cel_arrays(local_id);
  uint8_t dir = actors.dir[global_id];

  for (uint8_t i = 0; i < CEL_LEVELS; ++i) {
    cel_level_animation[i] = 0xff;
    cel_level_cmd_offs[i]  = 0xff;
  }
  actor_start_animation(local_id, ANIM_STANDING   + dir);
  actor_start_animation(local_id, ANIM_HEAD       + dir);
  actor_start_animation(local_id, ANIM_MOUTH_SHUT + dir);
}

/**
  * @brief Update the walk direction of the actor.
  *
  * This function updates the local actor's walk direction if needed.
  *
  * If the actor's current walkbox forces a specific direction, the walk direction is overriden.
  * If the actor is not currently walking, the walk direction is set to the actor's current direction.
  * Otherwise the walk direction remains unchanged.
  *
  * @param local_id The local id of the actor.
  */
static void update_walk_direction(uint8_t local_id)
{
  local_actors.walk_dir[local_id] = correct_direction(local_id, local_actors.walk_dir[local_id]);
}

static uint8_t correct_direction(uint8_t local_id, uint8_t dir)
{
  uint8_t walk_box_direction = walkbox_get_box_classes(local_actors.cur_box[local_id]) & 0x07;

  switch (walk_box_direction) {
    case 0:
      if (!local_actors.walking[local_id]) {
        // If we are standing in a normal box the walk_dir shall be set to the actor's dir
        uint8_t actor_id = local_actors.global_id[local_id];
        return actors.dir[actor_id];
      }
      break;
    case 1:
      // Enforce facing left/right only
      if (local_actors.walking[local_id]) {
        return local_actors.walk_step_x[local_id] < 0 ? FACING_LEFT : FACING_RIGHT;
      }
      else {
        uint8_t actor_id = local_actors.global_id[local_id];
        return actors.dir[actor_id] == FACING_RIGHT ? FACING_RIGHT : FACING_LEFT;
      }
      break;
    case 2:
      // Enforce facing back/front only
      if (local_actors.walking[local_id]) {
        return local_actors.walk_step_y[local_id] < 0 ? FACING_BACK : FACING_FRONT;
      }
      else {
        uint8_t actor_id = local_actors.global_id[local_id];
        return actors.dir[actor_id] == FACING_FRONT ? FACING_FRONT : FACING_BACK;
      }
      break;
    case 3:
      return FACING_LEFT;
      break;
    case 4:
      return FACING_RIGHT;
      break;
    case 5:
      return FACING_BACK;
      break;
    case 6:
      return FACING_FRONT;
      break;
  }

  return dir;
}

/**
  * @brief Turn the actor to face the target direction.
  *
  * This function turns the actor to face the target direction. The function takes into account
  * the current direction of the actor and the target direction. The function will turn the actor
  * to face the target direction by either turning around or turning 90 degrees.
  *
  * @param local_id The local id of the actor.
  * @param target_dir The target direction the actor should face.
  */
static uint8_t turn_to_direction(uint8_t local_id, uint8_t target_dir)
{
  uint8_t actor_id = local_actors.global_id[local_id];

  if (target_dir == actor_invert_direction(actors.dir[actor_id])) {
    // actor is facing the opposite direction of the target direction
    // use turn to turn around by just 90 degrees
    turn(local_id);
    return 0;
  }
  else {
    // actor is facing the wrong direction, but only 90 degrees off
    actor_change_direction(local_id, target_dir);
    return 1;
  }
}

static void turn(uint8_t local_id)
{
  static const uint8_t turn_dir[4] = {FACING_FRONT, FACING_FRONT, FACING_RIGHT, FACING_LEFT};
  uint8_t actor_id = local_actors.global_id[local_id];
  uint8_t current_dir = actors.dir[actor_id];
  actor_change_direction(local_id, turn_dir[current_dir]);
}

/// @} // actor_private

//-----------------------------------------------------------------------------------------------
