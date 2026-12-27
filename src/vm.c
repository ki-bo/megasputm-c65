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

#include "vm.h"
#include "actor.h"
#include "charset.h"
#include "costume.h"
#include "diskio.h"
#include "error.h"
#include "gfx.h"
#include "input.h"
#include "inventory.h"
#include "io.h"
#include "irq.h"
#include "map.h"
#include "memory.h"
#include "resource.h"
#include "script.h"
#include "sound_mod.h"
#include "sound_sid.h"
#include "ui_strings.h"
#include "util.h"
#include "walk_box.h"
#include "c65/save_disk_config.h"
#ifdef C65
#include "c65/gfx_c65.h"
#include "c65/save_disk.h"
#endif
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct room_header {
  uint16_t chunk_size;
  uint16_t unused1;
  uint16_t bg_width;
  uint16_t bg_height;
  uint16_t unused2;            // C65: offset of the strip table (c65/gfx_bg.c)
  uint16_t bg_data_offset;
  uint16_t bg_attr_offset;
  uint16_t bg_mask_flag_offset;
  uint16_t unused3;
  uint16_t unused4;
  uint8_t  num_objects;
  uint8_t  walk_boxes_offset;
  uint8_t  num_sounds;
  uint8_t  num_scripts;
  uint16_t exit_script_offset;
  uint16_t entry_script_offset;  
};

#pragma clang section bss="zzpage"
uint16_t  bootflags;


#pragma clang section bss="zdata"

struct vm vm_state;
uint8_t vm_flags;
uint8_t proc_res_slot[NUM_SCRIPT_SLOTS];
uint8_t lang;
#ifdef C65
uint8_t data_version;   // of the game data on the disks: language and platform (make_disks.py)
#endif
uint8_t restart_key_yes;
uint8_t game_paused;

volatile uint8_t script_watchdog;
uint8_t need_fadein;
uint8_t ui_state;
uint16_t camera_x;
uint16_t camera_target;
uint8_t camera_state;
uint8_t camera_follow_actor_id;

uint8_t  active_script_slot;
uint16_t message_timer;

uint8_t message_color;
char message_buffer[256];
char *message_ptr;
char *print_message_ptr;
uint8_t print_message_num_chars;

// room and object data
uint8_t  room_res_slot;
uint8_t  room_width_chars;
uint8_t  num_objects;
uint8_t  obj_page[MAX_OBJECTS];
uint8_t  obj_offset[MAX_OBJECTS];
uint16_t obj_id[MAX_OBJECTS];
uint8_t  screen_update_needed;
uint8_t  ntsc;

// sentence queue
struct sentence_stack_t sentence_stack;
char sentence_text[41];
uint8_t prev_sentence_highlighted;
uint8_t prev_verb_highlighted;
uint8_t prev_inventory_highlighted;
uint8_t sentence_length;

uint8_t inventory_pos;
uint8_t last_selected_actor;

#ifndef C65
uint8_t use_sid_sounds;
#endif

#ifdef C65
#define ROOM_FRONT_OF_MANSION  1
#define ROOM_MANSION_ROAD     44
// cel levels that show how an actor walks: the legs (one step in four cels to the side, two to the front and back), or
// the whole tentacle (one jump in three cels)
#define CEL_LEVEL_LEGS         1
#define CEL_LEVEL_TENTACLE     3
#define FOOTSTEP_PAUSE         3    // cycles between two steps at least: more than to the other foot (2)
#endif

#define SAVEGAME_VERSION 3
static const uint8_t savegame_magic[] = {'M', '6', '5', 'M', 'C', 'M', 'N'};
static char savegame_file[] = SAVE_NAME "0";
static uint8_t savegames_image_mounted;
static const uint8_t verb_keys[] = {
  0x71, 0x77, 0x65, 0x72, 0x74, // q w e r t
  0x61, 0x73, 0x64, 0x66, 0x67, // a s d f g
  0x7a, 0x78, 0x63, 0x76, 0x62  // z x c v b
};
static const uint8_t inventory_keys[] = {
  0x69, 0x6f, // i o (inv ul, ur)
  0x6b, 0x6c, // k l (inv bl, br)
  0x75, 0x6a  // u j (inv scroll up, down)
};

// Private functions
static void reset_game_state(void);
static void set_proc_state(uint8_t slot, uint8_t state);
static void process_dialog(uint8_t jiffies_elapsed);
static void stop_current_actor_talking(void);
static void stop_all_dialog(void);
static uint8_t wait_for_jiffy(void);
static void read_objects(void);
static void redraw_screen(void);
static void handle_input(void);
static uint8_t match_parent_object_state(uint8_t parent, uint8_t expected_state);
static void update_script_timers(uint8_t elapsed_jiffies);
static const char *get_object_name(uint16_t global_object_id);
static uint8_t start_child_script_at_address(uint8_t script_slot, uint8_t res_slot, uint16_t offset);
static void execute_sentence_stack(void);
static void load_room(uint8_t room_no);
static uint8_t clamp_camera_x(uint8_t x);
#ifdef C65
static void play_footsteps(void);
#endif
static void update_actors(void);
static void animate_actors(void);
static void override_cutscene(void);
static void update_sentence_line(void);
static uint8_t is_key_code_wanted(void);
static void print_key_code(void);
static void update_sentence_highlighting(void);
static void add_string_to_sentence(const char *str, uint8_t prepend_space);
static void update_verb_interface(void);
static void update_verb_highlighting(void);
static uint8_t get_verb_slot_by_id(uint8_t verb_id);
static void select_verb(uint8_t verb_id);
static const char *get_preposition_name(uint8_t preposition);
static void update_inventory_interface();
static void update_inventory_highlighting(void);
static uint8_t get_hovered_inventory_slot(void);
static uint8_t inventory_ui_pos_to_x(uint8_t pos);
static uint8_t inventory_ui_pos_to_y(uint8_t pos);
static void inventory_scroll_up(void);
static void inventory_scroll_down(void);
static void select_inventory(uint8_t inventory_ui_slot);
static void show_helpscreen(void);

// Private functions (code_main_private)
static void read_walk_boxes(void);
static void clear_all_other_object_states(uint8_t local_object_id);
static void update_camera(void);
static uint8_t get_hovered_verb_slot(void);
static void verb_new(uint8_t slot, uint8_t verb_id, uint8_t x, uint8_t y, const char* name);
static void verb_delete(uint8_t slot);
static void freeze_non_active_scripts(void);
static void unfreeze_scripts(void);
static void add_string_to_sentence_priv(const char *str, uint8_t prepend_space);
static uint8_t resolve_position(uint16_t object_or_actor_id, uint8_t *x, uint8_t *y, uint8_t *room_id);
static void decrease_message_speed(void);
static void increase_message_speed(void);
static void output_text_rate(uint8_t color);
static uint8_t key_to_verb(uint8_t key_code);
static uint8_t key_to_inventory(uint8_t key_code);

/**
  * @defgroup vm_init VM Init Functions
  * @{
  */
#pragma clang section text="code_init" rodata="cdata_init" data="data_init" bss="bss_init"

/**
  * @brief Initializes the virtual machine
  * 
  * Initializes the virtual machine by setting all script slots to free.
  *
  * Code section: code_init
  */
void vm_init(void)
{
  if (!diskio_load_index()) {
    MAP_CS_GFX
    VICII.ctrl1 = 0x1b;
    gfx_print_dialog(0x0e, "Loading 00.lfl (Amiga) failed", 32);
    fatal_error(ERR_INDEX_LOAD_FAILED);
  }

  // init translated strings according to detected language of the index file
  switch (lang) {
    case LANG_EN:
      init_strings_en();
      break;
    case LANG_DE:
      init_strings_de();
      break;
    case LANG_ES:
      init_strings_es();
      break;
    default:
      fatal_error(ERR_LANG_NOT_SUPPORTED);
  }

  for (active_script_slot = 0; active_script_slot < NUM_SCRIPT_SLOTS; ++active_script_slot)
  {
    vm_state.proc_state[active_script_slot] = PROC_STATE_FREE;
  }

  camera_x = 20;
  camera_state = 0;
  camera_follow_actor_id = 0xff;
  ui_state = 0;
  vm_state.message_speed = 6;
  prev_verb_highlighted = 0xff;
  prev_inventory_highlighted = 0xff;

  for (uint8_t i = 0; i < MAX_VERBS; ++i) {
    vm_state.verbs.id[i] = 0xff;
  }

  game_paused = 0;
}

/** @} */ // vm_init

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup vm_public VM Public Functions
  * @{
  */
#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="zdata"

/**
  * @brief Main loop of the virtual machine
  * 
  * The main loop of the virtual machine. This function will never return and runs an infinite
  * loop processing all game logic. It is waiting for at least one jiffy to pass before
  * processing the next cycle of the active scripts.
  *
  * Graphics update is triggered if at least one script has requested a screen update by setting
  * the screen_update_needed flag.
  *
  * Defining this as task as it will never return, and __task will skip saving registers on the
  * stack when entering the function.
  *
  * Code section: code_main
  */
__task void vm_mainloop(void)
{
  // We will never return, so reset the stack pointer to the top of the stack
  __asm(" ldx #0xff\n"
        " txs"
        : /* no output operands */
        : /* no input operands */
        : "x" /* clobber list */);

  MAP_CS_GFX
  gfx_start();
  UNMAP_CS
#ifdef C65
  // irq_setup_handlers left the I flag set: the main code with the handlers is loaded now
  __asm(" cli");
#endif

  vm_flags = VM_FLAGS_RESET_RESTART | VM_FLAGS_DEBUG_SCRIPTS;

  while (1) {
    if (vm_flags & VM_FLAGS_RESET_RESTART) {
      vm_flags &= ~VM_FLAGS_RESET_RESTART;
      UNMAP_ALL
      MAP_CS_SOUND
      if (use_sid_sounds) {
        c64_stop_all_sounds();
      }
      else {
        sound_reset();
      }

      MAP_CS_GFX2
      gfx2_fade_out();
      MAP_CS_GFX
      gfx_clear_bg_image();
      gfx_reset_actor_drawing();
      gfx_reset_palettes();
      MAP_CS_DISKIO
      diskio_load_game_objects();
      MAP_CS_MAIN_PRIV
      reset_game_state();
      UNMAP_CS

      script_schedule_init_script();
#ifdef C65
      input_button_clicked = 0;
#endif
      wait_for_jiffy(); // this resets the elapsed jiffies timer
    }
  
    script_watchdog = 0;

    uint8_t elapsed_jiffies;
    uint8_t jiffy_threshold = VAR_DIRECT(VAR_TIMER_NEXT);
#ifdef C65
    if (jiffy_threshold == 0) {
      jiffy_threshold = 1; // the original waits for the raster beam in each cycle
    }
#endif
    do {
      elapsed_jiffies = jiffy_quarters >> 2;
#ifdef C65
      uint8_t needed_jiffies = elapsed_jiffies + 2;
      if (needed_jiffies < jiffy_threshold) {
        MAP_CS_GFX
        gfx_decode_ahead(); // one strip of the room that is not in view yet: less than a jiffy
        UNMAP_CS
      }
#endif
    }
    while (elapsed_jiffies < jiffy_threshold);
    jiffy_quarters = 0;
#ifdef C65
    display_start_cycle();
#endif

    if (elapsed_jiffies > 15) {
      elapsed_jiffies = 15;
    }

    //VICIV.bordercol = 0x01;

    MAP_CS_DISKIO
    diskio_check_motor_off(elapsed_jiffies);
    
    if (!use_sid_sounds) {
      MAP_CS_SOUND
      sound_stop_finished_slots();
    }
    
    UNMAP_CS

#ifdef DEBUG_SCRIPTS
    if (vm_flags & VM_FLAGS_DEBUG_SCRIPTS) {
      debug_msg("--- NEW CYCLE ---");
    }
#endif
    active_script_slot = 0xff;
    handle_input();

    update_script_timers(elapsed_jiffies);

    //debug_out("New cycle, %d scripts active", vm_state.num_active_proc_slots);

   for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot) {
      // Only execute scripts in state running which are not frozen
      uint8_t state_and_flags = vm_state.proc_state[slot];
      if ((state_and_flags & 0x07) == PROC_STATE_RUNNING &&
          (state_and_flags & PROC_FLAGS_FROZEN) == 0)
      {
        script_execute_slot(slot);
      }
      if (vm_flags & VM_FLAGS_RESET_LOADED_GAME) {
        break;
      }
    }

    if (vm_flags & VM_FLAGS_RESET_LOADED_GAME) {
      wait_for_jiffy(); // this resets the elapsed jiffies timer
      vm_flags &= ~VM_FLAGS_RESET_LOADED_GAME;
#ifdef C65
      input_button_clicked = 0; // it was for the game before
#endif
      continue; // restart game loop if new game was loaded
    }

    execute_sentence_stack();

    // Reset any PROC_FLAGS_REUSED_LAST_CYCLE in the list for the next scheduler iteration
    for (uint8_t i = 0; i < NUM_SCRIPT_SLOTS; ++i) {
      vm_state.proc_state[i] &= ~PROC_FLAGS_REUSED_LAST_CYCLE;
    }

    process_dialog(elapsed_jiffies);
#ifdef C65
    play_footsteps();
#endif
    update_actors();
    animate_actors();

    MAP_CS_MAIN_PRIV
    update_camera();
    UNMAP_CS

    if (use_sid_sounds) {
      c64_sound_handle_play_triggers();
    }
    else {
      sound_handle_play_triggers();
    }

    if (last_selected_actor != VAR_DIRECT8(VAR_SELECTED_ACTOR)) {
      if (last_selected_actor != 0xff) { // makes sure inventory pos is kept when loading a savegame
        inventory_pos = 0;
      }
      last_selected_actor = VAR_DIRECT8(VAR_SELECTED_ACTOR);
    }

    // Special variable just for the intro timing correction hack
    uint8_t objects_drawn = (num_objects_drawn > 0);


    uint8_t flashlight_on = VAR_DIRECT8(VAR_CURRENT_LIGHTS) == 12;
    //debug_out("Flashlight on: %d", flashlight_on);
#ifdef C65
    if (flashlight_on) {
      gfx2_update_flashlight(); // a moved light sets the actors flag: the actor pass makes the picture
    }
#endif

    if (screen_update_needed) {
      //VICIV.bordercol = 0x01;
      MAP_CS_GFX
      if (screen_update_needed & SCREEN_UPDATE_FLASHLIGHT) {
        if (flashlight_on) {
          gfx_enable_flashlight();
        }
        else {
          gfx_disable_flashlight();
        }
        // whenever flashlight is toggled, we need to redraw the screen
        // as the rrb layout will change
        vm_update_bg();
        vm_update_actors();
      }
      if (screen_update_needed & SCREEN_UPDATE_BG) {
        objects_drawn++;
        redraw_screen();
#ifdef C65
        vm_update_actors();   // the actor pass makes the picture
#endif
      }
      if (screen_update_needed & SCREEN_UPDATE_ACTORS) {
        objects_drawn++;
        actor_sort_and_draw_all();
      }

#ifdef C65
      if (screen_update_needed & (SCREEN_UPDATE_BG | SCREEN_UPDATE_ACTORS)) {
        gfx_update_main_screen();   // the flip comes by itself, before the next cycle (display_start_cycle)
      }
#endif
      //VICIV.bordercol = 0x00;
      irq_wait_vsync();
      //VICIV.bordercol = 0x03;
      if (screen_update_needed & SCREEN_UPDATE_DIALOG) {
        if (print_message_ptr) {
          gfx_print_dialog(message_color, print_message_ptr, print_message_num_chars);
        }
        else {
          gfx_clear_dialog();
        }
      }

      if (screen_update_needed & (SCREEN_UPDATE_BG | SCREEN_UPDATE_ACTORS)) {
        if (need_fadein) {
          MAP_CS_GFX2
          gfx2_fade_in();
          MAP_CS_GFX
          need_fadein = 0;
        }
#ifndef C65
        gfx_update_main_screen();
#endif
      }

      if (screen_update_needed & SCREEN_UPDATE_VERBS) {
        objects_drawn += 60;
        update_verb_interface();
      }

      if (screen_update_needed & SCREEN_UPDATE_INVENTORY) {
        update_inventory_interface();
      }

      if (screen_update_needed & SCREEN_UPDATE_SENTENCE) {
        objects_drawn++;
        update_sentence_line();
      }

      UNMAP_CS

      screen_update_needed = 0;
    }

#ifndef C65
    if (flashlight_on) {
      //VICIV.bordercol = 0x01;
      MAP_CS_GFX2
      gfx2_update_flashlight();
      UNMAP_CS
      //VICIV.bordercol = 0x00;
      //gfx_flashlight_irq_update(1);
    }
#endif

    update_sentence_highlighting();
    update_verb_highlighting();
    update_inventory_highlighting();

#ifndef C65 // for the intro of Zak
    //dengland Here we are going to try to emulate the A500's terrible time at drawing objects, playing music and 
    //loading all at once...?  The method seems pretty good now, giving good audio cues and visual updates.  This is 
    //for NTSC though.  PAL could be slightly different again...
    uint8_t curRoom = VAR_DIRECT8(VAR_REAL_SELECTED_ROOM);
    uint8_t intro_playing = vm_is_script_running(1);
    if (intro_playing &&
       (curRoom == 49 || curRoom == 51 || curRoom == 55 || curRoom == 56 || curRoom == 58)) {
      if (use_sid_sounds) {
        //debug_out("Checking music timer...");
        uint8_t timer = c64_get_music_timer();

        //It goes nowhere to the Amiga scripts...  But its technically "correct" (although we're doing a degrade
        //not reset on read it would still be compatible as the scripts check for >= 2 on the C64 at least)
        //vm_write_var(VAR_MUSIC_TIMER, timer);

        //This may seem coutner-intuitive but the C64 scripts would wait until timer is 2, delaying the current tick
        //but we can only delay after the fact, into the next cycle...
        objects_drawn += (timer > 1) ? 3 : (timer) ? 15 : 0; 
      }

      if (objects_drawn) {
        //debug_out("most important code in the game... %d", objects_drawn);
        for (uint8_t i = 0; i < objects_drawn; i++) {
          irq_wait_vsync();
        }
        wait_for_jiffy();
      }
    }
#endif
    //VICIV.bordercol = 0x00;
  }
}

#ifdef DEBUG_SCRIPTS
void vm_print_slots(void)
{
  if (!(vm_flags & VM_FLAGS_DEBUG_SCRIPTS)) {
    return;
  }

  for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot) {
    uint8_t state = vm_get_proc_state(slot);
    if (state == PROC_STATE_FREE) {
      continue;
    }
    uint16_t id = make16(vm_state.proc_script_or_object_id[slot], vm_state.proc_object_id_msb[slot]);
    debug_out2(" %d(%d)", slot, id);
    if (!(vm_state.proc_type[slot] & PROC_TYPE_GLOBAL)) {
      debug_msg2("o");
    }
    if (state == PROC_STATE_FREE) {
      debug_msg2("X");
    }
    else if (state == PROC_STATE_WAITING_FOR_TIMER) {
      debug_msg2("W");
    }
    else if (state == PROC_STATE_RUNNING) {
      debug_msg2("R");
    }
    else {
      debug_out2("?%d", state);
    }
    if (vm_state.proc_state[slot] & PROC_FLAGS_FROZEN) {
      debug_msg2("F");
    }
  }
  debug_out("");
}
#endif

uint8_t vm_get_proc_state(uint8_t slot)
{
  return vm_state.proc_state[slot] & 0x07;
}

/**
  * @brief Returns the current state of the active process
  * 
  * The returned value is the complete state variable of the currently active process.
  * This includes the state in the lower bits and the additional state flags in the
  * upper bits.
  *
  * @return The current state of the active process
  *
  * Code section: code_main
  */
uint8_t vm_get_active_proc_state_and_flags(void)
{
  return vm_state.proc_state[active_script_slot];
}

void vm_change_ui_flags(uint8_t flags)
{
  if (flags & UI_FLAGS_APPLY_FREEZE) {
    SAVE_CS
    MAP_CS_MAIN_PRIV
    if (flags & UI_FLAGS_ENABLE_FREEZE) {
      freeze_non_active_scripts();
    }
    else {
      unfreeze_scripts();
    }
    RESTORE_CS
  }

  if (flags & UI_FLAGS_APPLY_CURSOR) {
    ui_state = (ui_state & ~UI_FLAGS_ENABLE_CURSOR) | (flags & UI_FLAGS_ENABLE_CURSOR);
#ifdef C65
    if (!(ui_state & UI_FLAGS_ENABLE_CURSOR)) {
      input_button_clicked = 0; // a click before a cut-scene must not act behind it
    }
#endif
  }

  if (flags & UI_FLAGS_APPLY_INTERFACE) {
    ui_state = (ui_state & ~(UI_FLAGS_ENABLE_INVENTORY | UI_FLAGS_ENABLE_SENTENCE | UI_FLAGS_ENABLE_VERBS)) |
                (flags & (UI_FLAGS_ENABLE_INVENTORY | UI_FLAGS_ENABLE_SENTENCE | UI_FLAGS_ENABLE_VERBS));
    screen_update_needed |= SCREEN_UPDATE_SENTENCE | SCREEN_UPDATE_VERBS | SCREEN_UPDATE_INVENTORY;
    MAP_CS_GFX
    if (ui_state & UI_FLAGS_ENABLE_SENTENCE) {
      vm_print_sentence();
    } else {
      gfx_clear_sentence();
    }
    if (!(ui_state & UI_FLAGS_ENABLE_VERBS)) {
      gfx_clear_verbs();
    }
    if (!(ui_state & UI_FLAGS_ENABLE_INVENTORY)) {
      gfx_clear_inventory();
    }
    UNMAP_CS
  }

  //debug_out("UI state enable-cursor: %d", ui_state & UI_FLAGS_ENABLE_CURSOR);
  //debug_out("cursor state: %d", VAR_DIRECT8(VAR_CURSOR_STATE));
}

/**
  * @brief Switches the scene to another room
  * 
  * Switches the scene to another room by deactivating the current room and activating the new
  * room. The new room number is stored in VAR_ROOM_NO. The function will also decode the new
  * background image and redraw the screen, including drawing all objects currently visible.
  *
  * Code section: code_main
  */
void vm_set_current_room(uint8_t room_no)
{
  if (room_no == VAR_DIRECT8(VAR_SELECTED_ROOM)) {
    return;
  }

  // save DS
  SAVE_DS_AUTO_RESTORE

  __auto_type room_hdr = (struct room_header *)RES_MAPPED;

  if (script_is_room_object_script(active_script_slot)) {
    script_stop_slot(active_script_slot);
  }

#ifdef C65
  if (room_no != 0 && room_no < 0x80) {
    MAP_CS_DISKIO
    diskio_expect_room(room_no); // the motor gets its speed while the old room is left
    UNMAP_CS
  }
#endif

  // exit and free old room
  //debug_out("Deactivating old room %d", VAR_DIRECT8(VAR_SELECTED_ROOM));
  stop_all_dialog();
  vm_revert_sentence();

  MAP_CS_GFX
  gfx_clear_dialog();
  MAP_CS_GFX2
  gfx2_fade_out();
  MAP_CS_GFX
  gfx_reset_room_palette();
  UNMAP_CS

  if (VAR_DIRECT8(VAR_SELECTED_ROOM) != 0) {
    map_ds_resource(room_res_slot);
    uint16_t exit_script_offset = room_hdr->exit_script_offset;
    if (exit_script_offset) {
      UNMAP_CS
      script_execute_room_script(exit_script_offset);
    }

    // stop all room scripts before deactivating the room
    for (uint8_t i = 0; i < NUM_SCRIPT_SLOTS; ++i) {
      if (vm_get_proc_state(i) != PROC_STATE_FREE && script_is_room_object_script(i)) {
        script_stop_slot(i);
      }
    }

    res_deactivate_slot(room_res_slot);
  }

  vm_write_var(VAR_SELECTED_ROOM, room_no);
  vm_write_var(VAR_REAL_SELECTED_ROOM, room_no & 0x80 ? vm_state.pseudo_room_map[room_no & 0x7f] : room_no);
  vm_write_var(VAR_CAMERA_MIN, 20);
  vm_write_var(VAR_CAMERA_MAX, 0xff);
  actor_remove_all();

  if (room_no == 0) {
    MAP_CS_GFX
    room_width_chars = 120;
    gfx_clear_bg_image();
    num_objects = 0;
  }
  else {
    //debug_out("Activating new room %d", room_no);
    // activate new room data - note this will also map room_res_slot to DS
    load_room(VAR_DIRECT8(VAR_REAL_SELECTED_ROOM));
    camera_x = clamp_camera_x(camera_x);
    vm_write_var(VAR_CAMERA_X, camera_x);
    actor_new_room();
  
    // run entry script
    uint16_t entry_script_offset = room_hdr->entry_script_offset;
    if (entry_script_offset) {
      UNMAP_CS
      script_execute_room_script(entry_script_offset);
    }
  }

  need_fadein = 1;

  vm_update_bg();
  vm_print_sentence();
  UNMAP_CS

  script_start(5);
}

uint8_t vm_get_room_object_script_offset(uint8_t verb, uint8_t local_object_id, uint8_t is_inventory)
{
  SAVE_DS_AUTO_RESTORE

  uint8_t *ptr;

  if (is_inventory) {
    UNMAP_DS
    ptr = NEAR_U8_PTR(vm_state.inv_objects[local_object_id]);
  }
  else {
    map_ds_resource(obj_page[local_object_id]);
    ptr = NEAR_U8_PTR(RES_MAPPED + obj_offset[local_object_id]);
  }
  ptr += 15;
  
  uint8_t script_offset = 0;

  //debug_out("Searching for verb %x in object %d", verb, local_object_id);

  while (*ptr != 0) {
    //debug_out("Verb %x, offset %x", *ptr, *(ptr + 1));
    if (*ptr == verb || *ptr == 0xff) {
      script_offset = *(ptr + 1);
      break;
    }
    ptr += 2;
  }

  return script_offset;
}

/**
  * @brief Delays the currently active script
  *
  * Initializes the delay timer for the currently active script. Note that the timer
  * is actually counting up, so the script will provide a negative number of ticks
  * as parameter to this function.
  *
  * The scheduler will suspend execution of the currently active process until the
  * timer becomes zero or positive.
  *
  * The process state of the currently active process is set to PROC_STATE_WAITING_FOR_TIMER
  * when this function returns.
  * 
  * @param timer_value The negative amount of ticks to suspend
  *
  * Code section: code_main
  */
void vm_set_script_wait_timer(int32_t negative_ticks)
{
  vm_state.proc_state[active_script_slot] = PROC_STATE_WAITING_FOR_TIMER;
  vm_state.proc_wait_timer[active_script_slot] = negative_ticks;
}

/**
  * @brief Starts a cutscene
  *
  * Starts a cutscene by saving the current game state and setting the cursor and interface
  * state to the cutscene state. The cutscene state is stored in the cutscene variables.
  *
  * Code section: code_main
  */
void vm_cut_scene_begin(void)
{
  vm_state.cs_cursor_state = VAR_DIRECT8(VAR_CURSOR_STATE);
  vm_state.cs_proc_slot = 0xff;
  vm_state.cs_override_pc = 0;
  vm_state.cs_camera_state = camera_state;
  vm_state.cs_ui_state = ui_state;
  vm_write_var(VAR_CURSOR_STATE, 0x80);
  vm_change_ui_flags(UI_FLAGS_APPLY_FREEZE | UI_FLAGS_ENABLE_FREEZE |
                     UI_FLAGS_APPLY_CURSOR |
                     UI_FLAGS_APPLY_INTERFACE);
  // make sure current activity is stopped when entering cutscene
  vm_revert_sentence();
  sentence_stack.num_entries = 0;
  script_stop(SCRIPT_ID_SENTENCE);
}

void vm_cut_scene_end(void)
{
  //debug_out("cut-scene ended");
  vm_write_var(VAR_OVERRIDE_HIT, 0);
  camera_state = vm_state.cs_camera_state;
  vm_set_camera_follow_actor(VAR_DIRECT8(VAR_SELECTED_ACTOR));
  vm_write_var(VAR_CURSOR_STATE, vm_state.cs_cursor_state);
  vm_change_ui_flags(vm_state.cs_ui_state | UI_FLAGS_APPLY_CURSOR | UI_FLAGS_APPLY_FREEZE | UI_FLAGS_APPLY_INTERFACE);
  vm_state.cs_proc_slot = 0xff;
  vm_state.cs_override_pc = 0;

  //debug_out("  cursor state %d, ui state %d", VAR_DIRECT8(VAR_CURSOR_STATE), ui_state);
}

void vm_begin_override(void)
{
  vm_state.cs_proc_slot = active_script_slot;
  vm_state.cs_override_pc = script_get_current_pc();
}

uint8_t vm_is_player(uint8_t actor_id)
{
  return actor_id >= VAR_DIRECT8(42) && actor_id <= VAR_DIRECT8(43);
}

/**
  * @brief Outputs a text message on screen for the specified actor
  * 
  * Outputs dialog on screen for the specified actor. The text message is stored in the 
  * text message buffer and the text timer is set to the number of jiffies needed to display
  * the message. The variable VAR_MESSAGE_GOING is set to 1 while the message is presented on
  * screen. It will be reset back to 0 in the main loop once the message timer expires.
  * 
  * For general text outputs, actor_id 0xff can be used. No talking animation will be triggered
  * in that case.
  *
  * The text message is directly printed on screen without waiting for a redraw event.

  * @param actor_id ID of the actor talking, will be used to select the configured text color
  *                 for the text output on screen.
  *
  * Code section: code_main
  */
void vm_say_line(uint8_t actor_id)
{
  // check if there is already a message going on
  if (VAR_DIRECT8(VAR_MESSAGE_GOING)) {
    stop_current_actor_talking();
  }

  vm_write_var(VAR_ACTOR_TALKING, actor_id);
 
  if (actor_id == 0xff) {
    // print-line " " will shut everybody's mouth
    if (message_buffer[0] == ' ' && message_buffer[1] == '\0') {
      stop_all_dialog();
      return;
    }

    message_color = actors.talk_color[0];
  } else {
    actor_start_talking(actor_id);
    message_color = actors.talk_color[actor_id];
  }

  print_message_ptr = NULL;
  message_ptr = message_buffer;
  message_timer = 0;
  vm_write_var(VAR_MSGLEN, 0);
}

uint8_t vm_get_first_script_slot_by_script_id(uint8_t script_id)
{
  for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot) {
    if (vm_state.proc_state[slot] != PROC_STATE_FREE &&
        vm_state.proc_type[slot] == PROC_TYPE_GLOBAL &&
        vm_state.proc_script_or_object_id[slot] == script_id)
    {
      return slot;
    }
  }

  return 0xff;
}

uint8_t vm_is_script_running(uint8_t script_id)
{
  for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot)
  {
    if (vm_state.proc_script_or_object_id[slot] == script_id &&
        vm_state.proc_type[slot] == PROC_TYPE_GLOBAL &&
        vm_state.proc_state[slot] != PROC_STATE_FREE)
    {
      return 1;
    }
  }
  return 0;
}

/**
  * @brief Requests that the screen is updated
  *
  * The screen update flag is set to 1, which will trigger a screen update in the main loop.
  * The redraw will happen after all active scripts have finished their current execution cycle.
  *
  * Code section: code_main
  */
void vm_update_bg(void)
{
  screen_update_needed |= SCREEN_UPDATE_BG;
}

void vm_update_flashlight(void)
{
  screen_update_needed |= SCREEN_UPDATE_FLASHLIGHT;
}

void vm_update_dialog(void)
{
  screen_update_needed |= SCREEN_UPDATE_DIALOG;
}

void vm_update_actors(void)
{
  screen_update_needed |= SCREEN_UPDATE_ACTORS;
}

void vm_update_sentence(void)
{
  screen_update_needed |= SCREEN_UPDATE_SENTENCE;
}

void vm_update_verbs(void)
{
  screen_update_needed |= SCREEN_UPDATE_VERBS;
}

void vm_update_inventory(void)
{
  screen_update_needed |= SCREEN_UPDATE_INVENTORY;
}

/**
 * @brief Provides pointer to an object header
 *
 * This function is used to get access to an object's header code.
 * It will first check if the object is part of the inventory and if not will
 * check in the current room.
 *
 * @note This function changes DS to map in the memory containing the object_code, so
 * be aware you have to save DS before calling this function if you still need to
 * restore it again afterwards.
 *
 * @param global_object_id ID of the object to get access to
 * @return Pointer to the object header in the mapped DS or NULL if object is not
 * available at the moment.
 */
struct object_code *vm_get_object_hdr(uint16_t global_object_id)
{
  struct object_code *obj_hdr = inv_get_object_by_id(global_object_id);
  if (obj_hdr == NULL) {
    obj_hdr = vm_get_room_object_hdr(global_object_id);
  }
  return obj_hdr;
}

struct object_code *vm_get_room_object_hdr(uint16_t global_object_id)
{
  uint8_t id = vm_get_local_object_id(global_object_id);
  if (id == 0xff) {
    return NULL;
  }

  map_ds_resource(obj_page[id]);
  return (struct object_code *)NEAR_U8_PTR(RES_MAPPED + obj_offset[id]);
}

/**
  * @brief Returns the object id at the given position
  *
  * Returns the object id of the object at the given position. The function will iterate over
  * all objects and check if the object is currently active and if the object position matches
  * the one provided. If a match is found, the object id is returned.
  *
  * @param x The x position of the object in scene coordinates
  * @param y The y position of the object in scene coordinates
  * @return The object id of the object at the given position
  *
  * Code section: code_main
  */
uint16_t vm_get_object_at(uint8_t x, uint8_t y)
{
  SAVE_DS_AUTO_RESTORE

  uint16_t found_obj_id = 0;
  y >>= 2;


  for (uint8_t i = 0; i < num_objects; ++i) {
    map_ds_resource(obj_page[i]);
    __auto_type obj_hdr = (struct object_code *)(RES_MAPPED + obj_offset[i]);
    //debug_out("Checking object %d at %d, %d state %d - parent_state %d", obj_hdr->id, obj_hdr->pos_x, obj_hdr->pos_y_and_parent_state & 0x7f, vm_state.global_game_objects[obj_hdr->id] & OBJ_STATE, obj_hdr->pos_y_and_parent_state & 0x80);
    //debug_out("  obj_state %x", vm_state.global_game_objects[obj_hdr->id]);
    if (vm_state.global_game_objects[obj_hdr->id] & OBJ_CLASS_UNTOUCHABLE) {
      continue;
    }
    if (obj_hdr->parent != 0) {
      if (!match_parent_object_state(obj_hdr->parent - 1, obj_hdr->pos_y_and_parent_state & 0x80)) {
        continue;
      }
    }

    uint8_t width  = obj_hdr->width;
    uint8_t height = obj_hdr->height_and_actor_dir >> 3;
    uint8_t obj_x  = obj_hdr->pos_x;
    uint8_t obj_y  = obj_hdr->pos_y_and_parent_state & 0x7f;

    if (x >= obj_x && x < obj_x + width && y >= obj_y && y < obj_y + height)
    {
      found_obj_id = obj_hdr->id;
      break;
    }
  }

  return found_obj_id;
}

uint8_t vm_get_object_position(uint16_t global_object_id, uint8_t *x, uint8_t *y)
{
  SAVE_DS_AUTO_RESTORE

  // check if object is an actor
  if (global_object_id < NUM_ACTORS) {
    // in current room?
    if (actors.local_id[global_object_id] == 0xff) {
      return 0;
    }
    *x = actors.x[global_object_id];
    *y = actors.y[global_object_id] - actors.elevation[global_object_id];
    return 1;
  }

  // check if object is in current room
  __auto_type obj_hdr = vm_get_room_object_hdr(global_object_id);
  if (!obj_hdr) {
    return 0;
  }
  *x = obj_hdr->walk_to_x;
  *y = obj_hdr->walk_to_y_and_preposition & 0x7f;
  return 2;
}

void vm_set_object_name(uint16_t global_object_id, const char *name)
{
  SAVE_DS_AUTO_RESTORE

  char *name_ptr = (char *)get_object_name(global_object_id);
  if (name_ptr) {
    strcpy(name_ptr, name);
  }
}

char *vm_append_object_name(uint16_t global_object_id, char *str)
{
  SAVE_DS_AUTO_RESTORE

  const char *name_ptr = get_object_name(global_object_id);
  if (name_ptr) {
    char c;
    while ((c = *name_ptr)) {
      if (c != '@') {
        *str = c;
        ++str;
      }
      ++name_ptr;
    }
  }
  return str;
}

uint8_t vm_get_local_object_id(uint16_t global_object_id)
{
  for (uint8_t i = 0; i < num_objects; ++i)
  {
    if (obj_id[i] == global_object_id)
    {
      return i;
    }
  }

  return 0xff;
}

uint8_t vm_get_actor_or_object_room(uint16_t actor_or_object_id)
{
  SAVE_DS_AUTO_RESTORE
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  uint8_t x, y, room_id;
  resolve_position(actor_or_object_id, &x, &y, &room_id);
  return room_id;
}

uint8_t vm_calc_proximity(uint16_t actor_or_object_id1, uint16_t actor_or_object_id2)
{
  SAVE_DS_AUTO_RESTORE

  uint8_t x1, y1, x2, y2, room_id1, room_id2;
  uint8_t is_actor1 = 0;
  uint8_t is_actor2 = 0;

  // resolve the positions of the objects (or actors if id < number of actors)
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  is_actor1 = resolve_position(actor_or_object_id1, &x1, &y1, &room_id1);
  is_actor2 = resolve_position(actor_or_object_id2, &x2, &y2, &room_id2);

  // if one of the objects is not found, we set the distance to 0xff (maximum)
  if (room_id1 == 0xff || room_id2 == 0xff) {
    return 0xff;
  }

  // actors/objects in different rooms report maximum distance, as well
  if (room_id1 != room_id2) {
    return 0xff;
  }

  if (is_actor1 && !is_actor2) {
    // if object1 is an actor and object2 is an object, we need to correct the walk-to position
    // of the object to be in the closest box (seems walk-to positions are often outside of
    // walk boxes, eg. the doorbell in MM). Use the actor id of #1 in that case, as this is
    // then considering all reachable boxes for that actor. 
    walkbox_correct_position_to_closest_box(actor_or_object_id1, &x2, &y2);
  }

  // calculate the distance between the two objects
  uint8_t dx = abs8((int8_t)x1 - (int8_t)x2);
  uint8_t dy = abs8((int8_t)y1 - (int8_t)y2);

  return max(dx, dy);
}

void vm_draw_object(uint8_t local_id, uint8_t x, uint8_t y)
{
  SAVE_DS_AUTO_RESTORE
  SAVE_CS_AUTO_RESTORE

  uint16_t global_id = obj_id[local_id];
  vm_state.global_game_objects[global_id] |= OBJ_STATE;

  map_ds_resource(obj_page[local_id]);
  __auto_type obj_hdr = (struct object_code *)NEAR_U8_PTR(RES_MAPPED + obj_offset[local_id]);
  
  uint8_t width  = obj_hdr->width;
  uint8_t height = obj_hdr->height_and_actor_dir >> 3;

  if (x == 0xff) {
    x = obj_hdr->pos_x;
    y = obj_hdr->pos_y_and_parent_state & 0x7f;
  }
  else {
    // if a position is provided, we overwrite the default object position in the room data
    uint8_t old_pos_x = obj_hdr->pos_x;
    uint8_t old_pos_y = obj_hdr->pos_y_and_parent_state & 0x7f;
    uint8_t old_walk_to_y = obj_hdr->walk_to_y_and_preposition & 0x1f;

    obj_hdr->walk_to_x = obj_hdr->walk_to_x + x - old_pos_x;
    obj_hdr->walk_to_y_and_preposition = (obj_hdr->walk_to_y_and_preposition & 0xe0) | (old_walk_to_y + y - old_pos_y);

    obj_hdr->pos_x = x;
    obj_hdr->pos_y_and_parent_state = (obj_hdr->pos_y_and_parent_state & 0x80) | y;
  }

  MAP_CS_MAIN_PRIV
  clear_all_other_object_states(local_id);
    
  int8_t screen_x = (int8_t)x - camera_x + 20;

#ifdef C65
  if (y >= 16) {   // the object is queued: the next redraw tests the window, with the camera it has then
    return;
  }
#else
  if (screen_x >= 40 || screen_x + width <= 0 || y >= 16) {
    return;
  }
#endif
  
  UNMAP_DS
  MAP_CS_GFX
  gfx_draw_object(local_id, x, y, screen_x);

  vm_update_actors();
#ifdef C65
  vm_update_bg();
#endif
}

void vm_set_camera_follow_actor(uint8_t actor_id)
{
  //debug_out("set-camera-follow-actor %d", actor_id);
  uint8_t room_of_actor = actors.room[actor_id];
  if (room_of_actor != VAR_DIRECT8(VAR_SELECTED_ROOM)) {
    vm_set_current_room(room_of_actor);
    vm_set_camera_to(actors.x[actor_id]);
  }
  else {
    vm_camera_at(actors.x[actor_id]);
  }

  camera_follow_actor_id = actor_id;
  camera_state           = CAMERA_STATE_FOLLOW_ACTOR;
}

void vm_camera_at(uint8_t x)
{
  if (abs((int16_t)camera_x - (int16_t)x) > 20) {
    vm_set_camera_to(x);
  }
  else {
    vm_camera_pan_to(x);
  }
}

void vm_set_camera_to(uint8_t x)
{
  camera_x = clamp_camera_x(x);
  vm_write_var(VAR_CAMERA_X, camera_x);
  vm_update_bg();
  vm_update_actors();
  camera_state = 0;
}

void vm_camera_pan_to(uint8_t x)
{
  camera_target          = clamp_camera_x(x);
  camera_follow_actor_id = 0xff;
  camera_state           = CAMERA_STATE_MOVE_TO_TARGET_POS | CAMERA_STATE_MOVING;
}

void vm_print_sentence(void)
{
  SAVE_DS_AUTO_RESTORE

  sentence_length = 0;

  //debug_out("Printing sentence");
  uint8_t verb_slot = get_verb_slot_by_id(VAR_DIRECT8(VAR_SENTENCE_VERB));
  //debug_out("  Verb id %d slot %d", VAR_DIRECT8(VAR_SENTENCE_VERB), verb_slot);
  if (verb_slot != 0xff) {
    UNMAP_DS
    add_string_to_sentence(vm_state.verbs.name[verb_slot], 0);
  }

  uint16_t noun1 = VAR_DIRECT(VAR_SENTENCE_NOUN1);
  if (noun1) {
    const char *noun1_name = get_object_name(noun1);
    if (noun1_name) {
      //debug_out("  Noun1 name: %s", noun1_name);
      add_string_to_sentence(noun1_name, 1);
    }
  }
  
  uint8_t preposition = VAR_DIRECT8(VAR_SENTENCE_PREPOSITION);
  if (preposition) {
    UNMAP_DS
    const char *preposition_name = get_preposition_name(preposition);
    if (preposition_name) {
      //debug_out("  Preposition name: %s", preposition_name);
      add_string_to_sentence(preposition_name, 1);
    }
  }

  uint16_t noun2 = VAR_DIRECT(VAR_SENTENCE_NOUN2);
  if (noun2) {
    const char *noun2_name = get_object_name(noun2);
    if (noun2_name) {
      //debug_out("  Noun2 name: %s", noun2_name);
      add_string_to_sentence(noun2_name, 1);
    }
  }

  uint8_t num_chars = sentence_length;
  while (num_chars < 40) {
    sentence_text[num_chars] = '@';
    ++num_chars;
  }  
  sentence_text[40] = '\0';

  vm_update_sentence();
}

void vm_revert_sentence(void)
{
  //debug_out("revert-sentence");
  vm_write_var(VAR_SENTENCE_VERB, VAR_DIRECT(VAR_DEFAULT_VERB));
  vm_write_var(VAR_SENTENCE_NOUN1, 0);
  vm_write_var(VAR_SENTENCE_NOUN2, 0);
  vm_write_var(VAR_SENTENCE_PREPOSITION, 0);
}

void vm_verb_new(uint8_t slot, uint8_t verb_id, uint8_t x, uint8_t y, const char* name)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  verb_new(slot, verb_id, x, y, name);
}

void vm_verb_delete(uint8_t slot)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  verb_delete(slot);
}

void vm_verb_set_state(uint8_t slot, uint8_t state)
{
  vm_state.verbs.state[slot] = state;
}

char *vm_verb_get_name(uint8_t slot)
{
  return vm_state.verbs.name[slot];
}

void vm_insert_savegames_image(void)
{
  if (savegames_image_mounted) {
    return;
  }
  SAVE_CS_AUTO_RESTORE
  MAP_CS_DISKIO
  diskio_insert_savegames_image();
  savegames_image_mounted = 1;
}

uint8_t vm_savegame_exists(uint8_t slot)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SAVE
  savegame_file[SLOT_AT] = slot + FIRST_SLOT;
  uint8_t exists = diskio_file_exists(savegame_file);
  return exists;
}

#ifdef C65
// runs in the bank of the save disk (c65/save_disk.c), code_main is full
#pragma clang section text="code_save"
static uint8_t save_game(uint8_t slot)
{
#else
uint8_t vm_save_game(uint8_t slot)
{
#endif
  uint8_t version = SAVEGAME_VERSION;

  uint8_t   heap_slot;
  uint16_t *locked_resources;
  uint8_t   num_locked_resources;

#ifndef C65
  SAVE_DS_AUTO_RESTORE
  SAVE_CS_AUTO_RESTORE
  MAP_CS_DISKIO
#endif

  heap_slot            = res_reserve_heap(5);
  map_ds_resource(heap_slot);
  locked_resources     = NEAR_U16_PTR(RES_MAPPED);
  num_locked_resources = res_get_locked_resources(locked_resources, 255);

  uint8_t *pal_ptr = NEAR_U8_PTR(RES_MAPPED + 0x200);
#ifdef C65
  memset(pal_ptr, 0, 0x300);
  memcpy(pal_ptr, room_palette, 16);     // the palette registers cannot be read
  pal_ptr[16] = data_version + 1;        // not used by palettes: who made this file (savegame_open)
#else
  memcpy(pal_ptr, (const void *)0xd100, 0x300);
#endif

  savegame_file[SLOT_AT] = slot + FIRST_SLOT;
  diskio_open_for_writing();
  diskio_write((uint8_t __huge *)savegame_magic, sizeof(savegame_magic));
  diskio_write((uint8_t __huge *)&version, 1);

  // write global vm state
  diskio_write((uint8_t __huge *)&vm_state, sizeof(vm_state));

  // write inventory objects
  UNMAP_DS
  for (uint8_t i = 0; i < MAX_INVENTORY; ++i) {
    __auto_type object = vm_state.inv_objects[i];
    if (object) {
      diskio_write((uint8_t __huge *)object, object->chunk_size);
    } 
  }

  // write actors
  diskio_write((uint8_t __huge *)&actors, sizeof(actors));

  // write locked resources states
  diskio_write((uint8_t __huge *)&num_locked_resources, 1);
  diskio_write(res_get_huge_ptr(heap_slot), num_locked_resources * 2);

  // write palettes
  diskio_write(res_get_huge_ptr(heap_slot + 2), 0x300);

#ifdef C65
  uint8_t status = diskio_close_for_writing(savegame_file, FILE_TYPE_SEQ);
  res_free_heap(heap_slot);

  return status;
}

#pragma clang section text="code_main"
uint8_t vm_save_game(uint8_t slot)
{
  SAVE_DS_AUTO_RESTORE
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SAVE
  return save_game(slot);
}
#else
  diskio_close_for_writing(savegame_file, FILE_TYPE_SEQ);

  res_free_heap(heap_slot);

  return 0;
}
#endif

uint8_t vm_load_game(uint8_t slot)
{
#ifndef C65
  uint8_t  magic_hdr[8];
#endif
  uint8_t  num_locked_resources;

  uint8_t      cur_script_id    = vm_state.proc_script_or_object_id[active_script_slot];
  uint8_t      heap_slot        = res_reserve_heap(5);
  __auto_type  heap_obj_huge    = (struct object_code __huge *)res_get_huge_ptr(heap_slot);
  __auto_type  heap_obj_near    = (struct object_code *)RES_MAPPED;
  uint16_t    *locked_resources = NEAR_U16_PTR(RES_MAPPED);
  uint8_t     *pal_ptr          = NEAR_U8_PTR(RES_MAPPED + 0x200);

  SAVE_CS_AUTO_RESTORE
  savegame_file[SLOT_AT] = slot + FIRST_SLOT;
#ifdef C65
  // the whole file is read and checked before anything of the game that runs is changed
  MAP_CS_SAVE
  if (savegame_open(savegame_file, savegame_magic, SAVEGAME_VERSION)) {
    res_free_heap(heap_slot);
    return 1;
  }
#endif

  MAP_CS_SOUND
  if (use_sid_sounds) {
    c64_stop_all_sounds();
  }
  else {
    sound_reset();
  }

#ifndef C65
  MAP_CS_DISKIO

  diskio_open_for_reading(savegame_file, FILE_TYPE_SEQ);
  diskio_read(magic_hdr, sizeof(magic_hdr));
  for (uint8_t i = 0; i < 7; ++i) {
    if (magic_hdr[i] != savegame_magic[i]) {
      diskio_close_for_reading();
      return 1;
    }
  }
  // check version
  if (magic_hdr[7] != SAVEGAME_VERSION) {
    diskio_close_for_reading();
    return 1;
  }
#endif

  MAP_CS_MAIN_PRIV
  reset_game_state();
  MAP_CS_SAVE

  // read data from disk
  diskio_read((uint8_t *)&vm_state, sizeof(vm_state));

  // read inventory objects
  map_ds_resource(heap_slot);
  for (uint8_t i = 0; i < MAX_INVENTORY; ++i) {
    if (!vm_state.inv_objects[i]) {
      continue;
    }
    diskio_read((uint8_t *)heap_obj_near, 2);
    diskio_read(((uint8_t *)heap_obj_near) + 2, heap_obj_near->chunk_size - 2);
    // This will overwrite the inventory pointer vm_state.inv_objects[i] as it will
    // allocate new memory for the object via malloc.
    inv_copy_object_data(i, heap_obj_huge);
  }

  // read actors
  diskio_read((uint8_t *)&actors, sizeof(actors));

  // read locked resources states
  diskio_read((uint8_t *)&num_locked_resources, 1);
  map_ds_resource(heap_slot);
  diskio_read((uint8_t *)locked_resources, num_locked_resources * 2);

  // read palettes
  diskio_read(pal_ptr, 0x300);

  diskio_close_for_reading();

  // restore palettes
#ifdef C65
  memcpy(room_palette, pal_ptr, 16);
  vm_update_bg();
#else
  memcpy((void *)0xd100, pal_ptr, 0x300);
#endif

  load_room(VAR_DIRECT8(VAR_SELECTED_ROOM));
  map_ds_resource(heap_slot); // load_room is mapping the room data to DS, so we need to restore it

  // ensure active scripts are in memory and update their res_slot
  for (uint8_t proc_slot = 0; proc_slot < NUM_SCRIPT_SLOTS; ++proc_slot) {
    if (vm_state.proc_state[proc_slot] == PROC_STATE_FREE) {
      continue;
    }
    uint8_t proc_type = vm_state.proc_type[proc_slot];
    if (proc_type & PROC_TYPE_INVENTORY) {
      // We are not fixing any script offsets of inventory scripts in the process list, but there should be no
      // such script running at the moment of saving, anyway. Should never happen...
      fatal_error(ERR_UNEXPECTED_INVENTORY_SCRIPT_IN_SAVEGAME);
    }
    
    if (proc_type == PROC_TYPE_GLOBAL) {
      uint8_t script_id = vm_state.proc_script_or_object_id[proc_slot];
      if (script_id == cur_script_id) {
        // found the slot where the active script is running
        active_script_slot = proc_slot;
      }
      uint8_t script_page = res_provide(RES_TYPE_SCRIPT, script_id, 0);
      res_activate_slot(script_page);
      proc_res_slot[proc_slot] = script_page;
    }
    else {
      // We also need to fix any room scripts, as their res_slots were pointing to the slot holding the room data
      // when saving. This has now changed, of course.
      proc_res_slot[proc_slot] = room_res_slot;
    }
  }

  // lock resources
  for (uint8_t i = 0; i < num_locked_resources; ++i, ++locked_resources) {
    uint8_t  type  = MSB(*locked_resources);
    uint8_t  index = LSB(*locked_resources);
    res_provide(type, index, 0);
    res_lock(type, index, 0);
  }
  
  res_free_heap(heap_slot);

  UNMAP_CS
  script_break();

  vm_flags |= VM_FLAGS_RESET_LOADED_GAME;

  return 0;
}

void vm_handle_error_wrong_disk(uint8_t expected_disk)
{
  SAVE_CS_AUTO_RESTORE
  SAVE_DS_AUTO_RESTORE
  UNMAP_DS

  char error_str[81];
#ifdef C65
  const char *text = ui_strings[UI_STR_SWITCH_DISK];
  if (expected_disk == 0) {
    text = ui_strings[UI_STR_DISK_ERROR]; // not another disk is wanted, this one could not be read (diskio.c)
  }
  else if (expected_disk >= UI_STR_SAVE_DISK) {
    text = ui_strings[expected_disk];     // the save disk (c65/save_disk.c)
  }
  uint8_t num_chars = sprintf(error_str, text, expected_disk);
#else
  uint8_t num_chars = sprintf(error_str, ui_strings[UI_STR_SWITCH_DISK], expected_disk);
#endif

  input_key_pressed = 0; // ack the latest key in the queue
  MAP_CS_GFX
  gfx_clear_dialog();
  gfx_print_dialog(TEXT_STYLE_SENTENCE, error_str, num_chars);
  script_watchdog = WATCHDOG_TIMEOUT;
  wait_for_jiffy();  // this resets the elapsed jiffies timer

  MAP_CS_DISKIO
  while (1) {
    if (input_key_pressed) {
      if (input_key_pressed == 0x0d) {
        wait_for_jiffy();  // this resets the elapsed jiffies timer
        break;
      }
#ifdef C65
      else if (expected_disk >= UI_STR_SAVE_DISK && input_key_pressed == VAR_DIRECT8(VAR_OVERRIDE_KEY)) {
        break;
      }
#endif
      else {
        // ack all other key presses
        input_key_pressed = 0;
      }
    }
    uint8_t elapsed_jiffies = wait_for_jiffy();
    diskio_check_motor_off(elapsed_jiffies);
  }

#ifdef C65
  if (input_key_pressed == 0x0d) {
    input_key_pressed = 0; // the scripts shall not see this RETURN: they load the input script, maybe from the other disk
  } // else the override key: save_disk.c gives up, then handle_input leaves the save screen by it
  input_button_clicked = 0; // no click from before or during the prompt
#endif

  MAP_CS_GFX
  gfx_clear_dialog();
}

/// @} // vm_public

//-----------------------------------------------------------------------------------------------

/**
  * @defgroup vm_private VM Private Functions
  * @{
  */

#pragma clang section text="code_main" rodata="cdata_main" data="data_main" bss="zdata"
static void set_proc_state(uint8_t slot, uint8_t state)
{
  vm_state.proc_state[slot] &= ~0x07; // clear state without changing flags
  vm_state.proc_state[slot] |= state;
}

static uint8_t is_room_object_script(uint8_t slot)
{
  return (vm_state.proc_type[slot] & PROC_TYPE_GLOBAL) == 0;
}

/**
  * @brief Processes the dialog timer
  *
  * Decreases the dialog timer by the number of jiffies elapsed since the last call. Clears
  * the dialog area on screen and resets the dialog active variable when the timer reaches
  * zero. Note that the dialog timer is counting down.
  *
  * Parsing handles special control characters:
  * - 0x01: Next line
  * - 0x02: Keep dialog - no dialog timer will elapse, new messages will be appended
  * - 0x03: Break dialog - break dialog into multiple parts, each part to be displayed
  *                        one after another and with its own dialog timer
  * 
  * @param jiffies_elapsed The number of jiffies elapsed since the last call
  *
  * Code section: code_main
  */
static void process_dialog(uint8_t jiffies_elapsed)
{
  if (message_ptr == NULL && message_timer == 0) {
    // no new dialog to process and no recent one to handle
    return;
  }

  // If the message is still to be finalised, return if we already processed it
  if (!VAR_DIRECT8(VAR_MESSAGE_GOING) && print_message_ptr) {
    return;
  }

  if (message_ptr && message_timer == 0) {
    print_message_num_chars = 0;
    uint8_t timer_chars = 0;
    while (1) {
      char c = message_ptr[print_message_num_chars];
      if (c == '\0') {
        break;
      }
      if (c == 0x02 || c == 0x03) {
        break;
      }
      ++print_message_num_chars;
      if (c == 0x01 || c == 0x20) {
        continue;
      }
      ++timer_chars;
    }

    vm_write_var(VAR_MSGLEN, VAR_DIRECT8(VAR_MSGLEN) + print_message_num_chars);

    print_message_ptr = message_ptr;
    vm_update_dialog();

    if (VAR_DIRECT8(VAR_MESSAGE_GOING)) {
      message_ptr += print_message_num_chars;
      if (*message_ptr == '\0') {
        message_ptr = NULL;
      }
      else if (*message_ptr == 0x03) {
        ++message_ptr;
      }
      
      // Message timer is only started if we have a completed message in message_ptr 
      // (VAR_MESSAGE_GOING is set)
      message_timer = 60 + (uint16_t)timer_chars * (uint16_t)vm_state.message_speed;
    }
    return;
  }

  if (!message_ptr || *message_ptr != 0x02) {
    if (message_timer >= jiffies_elapsed)
    {
      message_timer -= jiffies_elapsed;
    }
    else
    {
      message_timer = 0;
    }
  }

  if (!message_timer && !message_ptr) {
    stop_current_actor_talking();
  }
}

static void stop_current_actor_talking(void)
{
  uint8_t actor_talking = VAR_DIRECT8(VAR_ACTOR_TALKING);
  if (actor_talking != 0xff) {
    actor_stop_talking(actor_talking);
  }
  print_message_ptr = NULL;
  vm_update_dialog();
  vm_write_var(VAR_MESSAGE_GOING, 0);
  vm_write_var(VAR_MSGLEN, 0);
  vm_write_var(VAR_ACTOR_TALKING, 0);
}

static void stop_all_dialog(void)
{
  print_message_ptr = NULL;
  message_ptr = NULL;
  message_timer = 0;
  vm_update_dialog();
  // stop talking animation for all actors
  actor_stop_talking(0xff);
  vm_write_var(VAR_MESSAGE_GOING, 0);
  vm_write_var(VAR_MSGLEN, 0);
  vm_write_var(VAR_ACTOR_TALKING, 0);
}

/**
  * @brief Waits for at least one jiffy to have passed since the last call
  *
  * Waits until at least one jiffy has passed since the last call. The function will return
  * the number of jiffies elapsed since the last call. If at least one jiffy has passed
  * already since the last call, the function will return immediately.
  * 
  * @return The number of jiffies elapsed since the last call
  *
  * Code section: code_main
  */
static uint8_t wait_for_jiffy(void)
{
  uint8_t num_jiffies_elapsed = irq_wait_for_jiffy_timer();
  jiffy_quarters = 0;
  return num_jiffies_elapsed;
}

/**
  * @brief Reads object data for the current room
  *
  * Reads all offsets for object images and object data from the current room resource. The
  * function will read the number of objects from the room header and then read the object
  * offsets and image offsets from the room resource. The function will then read the object
  * metadata and image data for each object and store it in the object data arrays.
  *
  * The images are decoded and kept in gfx memory for fast drawing on screen.
  *
  * Needs cs_gfx mapped and the room resource mapped to DS.
  *
  * Code section: code_main
  */
static void read_objects(void)
{
  struct offset {
    uint8_t lsb;
    uint8_t msb;
  };

  uint8_t __huge* room_ptr = res_get_huge_ptr(room_res_slot);

  __auto_type room_hdr = (struct room_header *)RES_MAPPED;
  num_objects = room_hdr->num_objects;

  uint16_t *image_offset = NEAR_U16_PTR(RES_MAPPED + sizeof(struct room_header));
  struct offset *obj_hdr_offset = (struct offset *)(image_offset + num_objects);

  for (uint8_t i = 0; i < num_objects; ++i)
  {
    // read object and image offsets
    uint8_t cur_obj_offset = obj_hdr_offset->lsb;
    uint8_t cur_obj_page = room_res_slot + obj_hdr_offset->msb;
    uint16_t cur_image_offset = *image_offset;
    ++obj_hdr_offset;
    ++image_offset;
    obj_offset[i] = cur_obj_offset;
    obj_page[i] = cur_obj_page;

    // read object metadata from header
    map_ds_resource(cur_obj_page);
    __auto_type obj_hdr = (struct object_code *)NEAR_U8_PTR(RES_MAPPED + cur_obj_offset);
    obj_id[i] = obj_hdr->id;
    //debug_out("obj %u is local %u", obj_id[i], i);

    // read object image
    gfx_set_object_image(room_ptr + cur_image_offset, 
                         obj_hdr->width, 
                         obj_hdr->height_and_actor_dir >> 3);

    // reset ds back to room header
    map_ds_resource(room_res_slot);
  }
}

/**
  * @brief Redraws the screen
  *
  * Redraws the screen by redrawing the background and all objects currently visible on screen.
  * The function will read the object data from the object data arrays and draw the objects
  * on screen at their current position.
  *
  * @note This function will change CS and DS but won't restore them.
  *
  * Code section: code_main
  */
static void redraw_screen(void)
{
  MAP_CS_GFX

  uint8_t lights_on = VAR_DIRECT8(VAR_CURRENT_LIGHTS) == 11;

  if (!lights_on) {
    need_fadein = 0;
  }

  // draw background
  gfx_draw_bg(lights_on);

  // draw all visible room objects
  for (int8_t i = num_objects - 1; i >= 0; --i)
  {
    map_ds_resource(obj_page[i]);
    __auto_type obj_hdr = (struct object_code *)NEAR_U8_PTR(RES_MAPPED + obj_offset[i]);
    // OBJ_STATE is used to determine visibility of object in this room
    if (!(vm_state.global_game_objects[obj_hdr->id] & OBJ_STATE)) {
      continue;
    }
    if (obj_hdr->parent != 0) {
      if (!match_parent_object_state(obj_hdr->parent - 1, obj_hdr->pos_y_and_parent_state & 0x80)) {
        continue;
      }
    }
    uint8_t x = obj_hdr->pos_x;
    int8_t screen_x = x - camera_x + 20;
    if (screen_x >= 40 || screen_x + obj_hdr->width <= 0) {
      continue;
    }
    int8_t screen_y = obj_hdr->pos_y_and_parent_state & 0x7f;
    UNMAP_DS

    gfx_draw_object(i, x, screen_y, screen_x);
  }
#ifdef C65
  gfx_end_redraw();
#endif
}

static void handle_input(void)
{
  // mouse cursor handling
#ifdef C65
  uint8_t current_button_pressed = input_button_clicked; // also a press during a load that is over by now, once if held
#else
  static uint8_t last_input_button_pressed = 0;
  uint8_t current_button_pressed = input_button_pressed;
#endif
  uint8_t current_key_pressed    = input_key_pressed;

  uint8_t camera_offset = camera_x - 20;

  vm_write_var(VAR_SCENE_CURSOR_X, (INPUT_CURSOR_X2 >> 2) + camera_offset);
  vm_write_var(VAR_SCENE_CURSOR_Y, (input_cursor_y >> 1) - 8);

  // keyboard handling
  if (current_key_pressed) {
    if (current_key_pressed == VAR_DIRECT8(VAR_OVERRIDE_KEY)) {
      override_cutscene();
    }
    else if (current_key_pressed == 0x20) {
      // handle space key, pause
      //static const char pause_str[] = "Game paused, press SPACE to continue.";

      input_key_pressed = 0; // ack the space key
      MAP_CS_GFX
      UNMAP_DS
      gfx_print_interface_text(0, 18, ui_strings[UI_STR_PAUSED], prev_sentence_highlighted ? TEXT_STYLE_HIGHLIGHTED : TEXT_STYLE_SENTENCE);
      script_watchdog = WATCHDOG_TIMEOUT;

      game_paused = 1;
      if (use_sid_sounds) {
        c64_mute_sounds(1);
      }
      else {
        sound_mute_sounds(1);
      }

      while (1) {
        if (input_key_pressed) {
          if (input_key_pressed == 0x20) {
            game_paused = 0;
            
            if (use_sid_sounds) {
              c64_mute_sounds(0);
            }
            else {
              sound_mute_sounds(0);
            }

            wait_for_jiffy();  // this resets the elapsed jiffies timer
            break;
          }
          else {
            // ack all other key presses
            input_key_pressed = 0;
          }
        }
      }
#ifdef C65
      input_button_clicked = 0; // only SPACE counts in a pause
#endif
      
      vm_print_sentence();
    }
    else if (current_key_pressed == 0x1f) {
      if (use_sid_sounds) {
        c64_mute_sounds(1);
      }
      
      // handle HELP key
      show_helpscreen();
#ifdef C65
      input_button_clicked = 0;
#endif

      if (use_sid_sounds) {
        c64_mute_sounds(0);
      }

      wait_for_jiffy(); // this resets the elapsed jiffies timer
    }
    else if (current_key_pressed == 8) {
      // handle restart key, ask user confirmation
      input_key_pressed = 0; // ack the F8 restart key

      uint8_t actor_talking = VAR_DIRECT8(VAR_ACTOR_TALKING);
      if (actor_talking != 0xff) {
        actor_stop_talking(actor_talking);
      }
      MAP_CS_GFX
      UNMAP_DS
      gfx_print_dialog(2, ui_strings[UI_STR_RESTART], strlen(ui_strings[UI_STR_RESTART]));
      script_watchdog = WATCHDOG_TIMEOUT;
      
      while (1) {
        if (input_key_pressed) {
          if (input_key_pressed == restart_key_yes) {
            vm_flags |= VM_FLAGS_RESET_RESTART;
            break;
          }
          else {
            wait_for_jiffy();  // this resets the elapsed jiffies timer
            break;
          }
        }
      }
#ifdef C65
      input_button_clicked = 0;
#endif
      
      gfx_clear_dialog();
    }
    // handle < and > keys, change message speed
    else if (current_key_pressed == 0x3c) {
      MAP_CS_MAIN_PRIV
      decrease_message_speed();
    }
    else if (current_key_pressed == 0x3e) {      
      MAP_CS_MAIN_PRIV
      increase_message_speed();
    }
    else {
      MAP_CS_MAIN_PRIV
      uint8_t idx = key_to_verb(current_key_pressed);
      if (idx != 0xff) {
        UNMAP_CS
        select_verb(vm_state.verbs.id[idx]);
      }
      else if ((idx = key_to_inventory(current_key_pressed)) != 0xff) {
        UNMAP_CS
        select_inventory(idx);
      }
      else {
        UNMAP_CS
        // handle other key presses
        vm_write_var(VAR_INPUT_EVENT, INPUT_EVENT_KEYPRESS);
        vm_write_var(VAR_CURRENT_KEY, current_key_pressed);
        script_start(SCRIPT_ID_INPUT_EVENT);
      }
    }
    UNMAP_CS
    // ack the key press
    input_key_pressed = 0;
    // no further processing of joystick/mouse input as those might have happened as phantom input of key presses
    return;
  }

  // joystick/mouse button handling is only done if no keyboard activity was detected
#ifdef C65
  if (current_button_pressed)
  {
    input_button_clicked = 0; // taken
#else
  if (current_button_pressed != last_input_button_pressed)
  {
    last_input_button_pressed = current_button_pressed;
#endif

    if (current_button_pressed == INPUT_BUTTON_LEFT)
    {
      if (input_cursor_y >= 16 && input_cursor_y < 144) {
        // clicked in gfx scene
        vm_write_var(VAR_INPUT_EVENT, INPUT_EVENT_SCENE_CLICK);
        script_start(SCRIPT_ID_INPUT_EVENT);
        return;
      }
      else if (input_cursor_y >= 18 * 8 && input_cursor_y < 19 * 8) {
        // clicked on sentence line
        if (ui_state & UI_FLAGS_ENABLE_SENTENCE) {
          vm_write_var(VAR_INPUT_EVENT, INPUT_EVENT_SENTENCE_CLICK);
          script_start(SCRIPT_ID_INPUT_EVENT);
          return;
        }
      }
      else if (input_cursor_y >= 19 * 8 && input_cursor_y < 22 * 8) {
        // clicked in verb zone
        if (ui_state & UI_FLAGS_ENABLE_VERBS) {
          MAP_CS_MAIN_PRIV
          uint8_t verb_slot = get_hovered_verb_slot();
          UNMAP_CS
          if (verb_slot != 0xff) {
            select_verb(vm_state.verbs.id[verb_slot]);
          }
          return;
        }
      }
      else if (input_cursor_y >= 22 * 8 && input_cursor_y < 24 * 8) {
        // clicked in inventory zone
        if (ui_state & UI_FLAGS_ENABLE_INVENTORY) {
          select_inventory(get_hovered_inventory_slot());
        }
      }
    }
  }
}

static uint8_t match_parent_object_state(uint8_t parent, uint8_t expected_state)
{
  SAVE_DS_AUTO_RESTORE
  map_ds_resource(obj_page[parent]);

  __auto_type obj_hdr  = (struct object_code *)NEAR_U8_PTR(RES_MAPPED + obj_offset[parent]);
  uint8_t new_parent   = obj_hdr->parent;
  uint8_t cur_state    = vm_state.global_game_objects[obj_hdr->id] & OBJ_STATE;
  uint8_t parent_state = obj_hdr->pos_y_and_parent_state & 0x80;

  //debug_out("  check parent %d state %d - expected_state %d", obj_hdr->id, cur_state, expected_state);

  if (cur_state != expected_state) {
    return 0;
  }
  if (new_parent == 0) {
    //debug_out("  no further parent, match");
    return 1;
  }

  return match_parent_object_state(new_parent - 1, parent_state);
}

static void update_script_timers(uint8_t elapsed_jiffies)
{
  for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot)
  {
    // checking for equality will also make sure we won't update slots that are frozen
    if (vm_state.proc_state[slot] == PROC_STATE_WAITING_FOR_TIMER)
    {
      vm_state.proc_wait_timer[slot] += elapsed_jiffies;
      if (vm_state.proc_wait_timer[slot] >= 0)
      {
        set_proc_state(slot, PROC_STATE_RUNNING);
      }
    }
  }
}

static const char *get_object_name(uint16_t global_object_id)
{
  if (global_object_id < NUM_ACTORS) {
    return actors.name[global_object_id];
  }

  uint8_t owner = vm_state.global_game_objects[global_object_id] & 0x0f;
  
  if (owner == 0x0f) {
    // is room object
    struct object_code *obj_hdr = obj_hdr = vm_get_room_object_hdr(global_object_id);
    if (obj_hdr) {
      uint16_t name_offset = obj_hdr->name_offset;
      return ((const char *)obj_hdr) + name_offset;
    }
  }

  // is inventory object
  uint8_t inv_pos = inv_get_position_by_id(global_object_id);
  if (inv_pos != 0xff) {
    return inv_get_object_name(inv_pos);
  }

  // not found
  return NULL;
}

static void execute_sentence_stack(void)
{
  if (sentence_stack.num_entries == 0) {
    return;
  }

  uint8_t sentence_script_slot = vm_get_first_script_slot_by_script_id(SCRIPT_ID_SENTENCE);
  if (sentence_script_slot != 0xff && !(vm_state.proc_state[sentence_script_slot] & PROC_FLAGS_FROZEN)) {
    return;
  }

  --sentence_stack.num_entries;
  uint8_t  verb  = sentence_stack.verb[sentence_stack.num_entries];
  uint16_t noun1 = sentence_stack.noun1[sentence_stack.num_entries];
  uint16_t noun2 = sentence_stack.noun2[sentence_stack.num_entries];

  vm_write_var(VAR_CURRENT_VERB, verb);
  vm_write_var(VAR_CURRENT_NOUN1, noun1);
  vm_write_var(VAR_CURRENT_NOUN2, noun2);
  
  uint8_t script_offset   = 0;
  uint8_t local_object_id = vm_get_local_object_id(noun1);
  uint8_t is_inventory;

  if (local_object_id != 0xff) {
    is_inventory = 0;
  }
  else {
    is_inventory = 1;
    local_object_id = inv_get_position_by_id(noun1);
  }

  if (local_object_id != 0xff) {
    script_offset = vm_get_room_object_script_offset(verb, local_object_id, is_inventory);
  }
  
  vm_write_var(VAR_VALID_VERB, script_offset != 0);

  //debug_out(" verb %d, noun1 %d, noun2 %d, valid_verb %d", verb, noun1, noun2, script_offset != 0);

  uint8_t slot = script_start(SCRIPT_ID_SENTENCE);
  //debug_out("Sentence script verb %d noun1 %d noun2 %d valid-verb %d", verb, noun1, noun2, script_offset != 0);
}

/**
 * @brief Loads the room data and does basic initialisation
 *
 * Will load the room identified by room_no into resource memory, init bg image and mask, read all objects, and
 * load walkbox data.
 *
 * The function will make the room data available at RES_MAPPED, so DS will be mapped to room_res_slot when returning.
 * Be aware that this means DS is not restored!
 */
static void load_room(uint8_t room_no)
{
  __auto_type room_hdr = (struct room_header *)RES_MAPPED;

  // reset flag indicating that a savegame image was already mounted when loading any room
  savegames_image_mounted = 0;

  room_res_slot = res_provide(RES_TYPE_ROOM, room_no, 0);
  res_activate_slot(room_res_slot);
  map_ds_resource(room_res_slot);
  uint16_t room_width_px = room_hdr->bg_width;
  room_width_chars = room_width_px / 8;
  uint16_t bg_data_offset = room_hdr->bg_data_offset;
  uint16_t bg_masking_offset = room_hdr->bg_attr_offset;

  MAP_CS_GFX
  uint8_t __huge* bg_data = res_get_huge_ptr(room_res_slot) + bg_data_offset;
  gfx_decode_bg_image(bg_data, room_width_px);
  gfx_decode_masking_buffer(bg_masking_offset, room_width_px);

  map_ds_resource(room_res_slot);

  read_objects();
  MAP_CS_MAIN_PRIV
  read_walk_boxes();
}

static uint8_t clamp_camera_x(uint8_t x)
{
  uint8_t max_camera_x = VAR_DIRECT8(VAR_CAMERA_MAX);
  if (max_camera_x == 0xff) {
    max_camera_x = room_width_chars - 20;
  }
  
  if (x > max_camera_x) {
    return max_camera_x;
  }
  else {
    uint8_t min_camera_x = max(VAR_DIRECT8(VAR_CAMERA_MIN), U8(20));
    return max(x, min_camera_x);
  }
  return x;
}

#ifdef C65
/**
  * @brief Tells whether an actor walks and has a footstep sound.
  *
  * An actor that turns on the spot, or has arrived and turns, does not walk. One without a costume has no feet.
  *
  * @param local_id The local id of the actor, may be a free one.
  * @return 1 if footsteps of this actor can be heard, otherwise 0
  */
static uint8_t has_footsteps(uint8_t local_id)
{
  uint8_t actor_id = local_actors.global_id[local_id];
  if (actor_id == 0xff || !actors.sound[actor_id] || !actors.costume[actor_id]) {
    return 0;
  }
  uint8_t walking = local_actors.walking[local_id];
  return (walking & WALKING_STATE_RESTART) || walking == WALKING_STATE_TURNING || walking == WALKING_STATE_CONTINUE;
}

/**
  * @brief Starts the footstep sound when a foot comes down.
  *
  * The costumes of Maniac Mansion have no sound triggers. The C64 version starts a step every 12 frames, whatever
  * the feet do; here it follows the walk that is on the screen. This has to run before update_actors and
  * animate_actors: until then the actors have the pose of the last cycle, which has just come on the screen.
  *
  * A walk begins with the picture at position 1 (position 0 is passed in the cycle that starts it): it has the first
  * step, once the actor looks where it walks. Then there is one step a loop: to the left and right at position 0; to
  * the front and back at 1, or at 3 if a step was just before, the pause keeps the other foot silent. A tentacle lands
  * on its last position.
  *
  * Of several actors that walk one is heard, so that its rhythm stays: the selected kid, or else the last local actor.
  * There are no steps in the two rooms outside with the crickets, which a footstep would stop.
  */
static void play_footsteps(void)
{
  static uint8_t footstep_pause; // cycles until the next step may sound

  if (footstep_pause) {
    --footstep_pause;
  }

  uint8_t room = VAR_DIRECT8(VAR_SELECTED_ROOM);
  if (footstep_pause || room == ROOM_FRONT_OF_MANSION || room == ROOM_MANSION_ROAD) {
    return;
  }

  uint8_t selected_actor = VAR_DIRECT8(VAR_SELECTED_ACTOR);
  uint8_t local_id       = actors.local_id[selected_actor];
  if (local_id == 0xff || !has_footsteps(local_id)) {
    local_id = MAX_LOCAL_ACTORS;
    do {
      if (!local_id) {
        return;
      }
      --local_id;
    }
    while (!has_footsteps(local_id));
  }

  uint8_t level = local_id * CEL_LEVELS + CEL_LEVEL_LEGS;
  if (NEAR_U8_PTR(local_actors.cel_level_cmd_offs)[level] == 0xff) {
    level += CEL_LEVEL_TENTACLE - CEL_LEVEL_LEGS;
  }
  uint8_t animation = NEAR_U8_PTR(local_actors.cel_level_animation)[level];
  if (animation >= ANIM_STANDING) { // the walk has not begun
    return;
  }

  uint8_t actor_id = local_actors.global_id[local_id];
  uint8_t position = NEAR_U8_PTR(local_actors.cel_level_cmd_offs)[level];
  position -= NEAR_U8_PTR(local_actors.cel_level_first_cmd_offs)[level];
  if (position == 1) {
    if (level & (CEL_LEVEL_TENTACLE - CEL_LEVEL_LEGS)) { // a tentacle is in the air
      return;
    }
    if (actors.dir[actor_id] != local_actors.walk_dir[local_id]) { // still turning
      return;
    }
  }
  else {
    uint8_t contact = 0;
    if (animation >= ANIM_WALKING + FACING_FRONT || (level & (CEL_LEVEL_TENTACLE - CEL_LEVEL_LEGS))) {
      contact = NEAR_U8_PTR(local_actors.cel_level_num_cmd_offs)[level];
    }
    if (position != contact) {
      return;
    }
  }

  footstep_pause = FOOTSTEP_PAUSE;
  c64_start_sound(actors.sound[actor_id], 0);
}
#endif

static void update_actors(void)
{
  uint8_t played_sound = 0;

  for (uint8_t i = 0; i < MAX_LOCAL_ACTORS; ++i)
  {
    uint8_t actor_id = local_actors.global_id[i];
    if (actor_id != 0xff) {
      actor_next_step(i);

      if (!played_sound && local_actors.sound_count[i]) {
        if (use_sid_sounds) {
          c64_start_sound(actors.sound[actor_id], 0);
        }
        else {
          sound_play(actors.sound[actor_id]);
        }

        played_sound = 1;
      } 
      local_actors.sound_count[i] = 0;
    }
  }
}

static void animate_actors(void)
{
  uint8_t redraw_needed = 0;
  for (uint8_t local_id = 0; local_id < MAX_LOCAL_ACTORS; ++local_id)
  {
    if (local_actors.global_id[local_id] != 0xff) {
      actor_update_animation(local_id);
    }
  }
}

static void override_cutscene(void)
{
  if (vm_state.cs_override_pc) {
    vm_state.proc_pc[vm_state.cs_proc_slot] = vm_state.cs_override_pc;
    vm_state.cs_override_pc = 0;
    vm_state.proc_state[vm_state.cs_proc_slot] &= ~PROC_FLAGS_FROZEN;
    if (vm_state.proc_state[vm_state.cs_proc_slot] == PROC_STATE_WAITING_FOR_TIMER) {
      vm_state.proc_state[vm_state.cs_proc_slot] = PROC_STATE_RUNNING;
    }
    vm_write_var(VAR_OVERRIDE_HIT, 1);
  }
  else {
    UNMAP_CS
    // no cutscene was running, provide override key press to input event script
    vm_write_var(VAR_INPUT_EVENT, INPUT_EVENT_KEYPRESS);
    vm_write_var(VAR_CURRENT_KEY, VAR_DIRECT8(VAR_OVERRIDE_KEY));
    script_start(SCRIPT_ID_INPUT_EVENT);
  }
}

static void update_sentence_line(void)
{
  if (!(ui_state & UI_FLAGS_ENABLE_SENTENCE)) {
    gfx_clear_sentence();
    if (is_key_code_wanted()) {
      print_key_code();
    }
    return;
  }

  gfx_print_interface_text(0, 18, sentence_text, TEXT_STYLE_SENTENCE);

  prev_sentence_highlighted = 0;
}

/**
  * @brief Is the keypad of the security door open?
  *
  * Script 44 is the same for all keypads of the game: it sets VAR_KEYPAD_ACTIVE while it waits for the
  * four keys. Only script 167, the security door, sets VAR_KEYPAD_WITH_SYMBOLS for it.
  *
  * Code section: code_main
  */
static uint8_t is_key_code_wanted(void)
{
  if (VAR_DIRECT8(VAR_KEYPAD_ACTIVE) != 1) {
    return 0;
  }
  return VAR_DIRECT8(VAR_KEYPAD_WITH_SYMBOLS) == 1;
}

/**
  * @brief Shows the right code of the security door in the sentence line.
  *
  * In place of the code table that came with the game. The player may still enter another one, with what
  * follows from it. The script has the four keys (0-11) in VAR_KEYPAD_CODE and the variables behind it.
  *
  * Code section: code_main
  */
static void print_key_code(void)
{
  char keys[8];
  uint8_t at = 0;

  for (uint8_t i = 0; i < 4; ++i) {
    uint8_t key = VAR_DIRECT8(VAR_KEYPAD_CODE + i);
    keys[at] = CHAR_CODE_KEY + key;
    ++at;
    keys[at] = ' ';
    ++at;
  }
  keys[7] = 0;

  UNMAP_DS // the string is in the heap
  gfx_print_interface_text(12, 18, ui_strings[UI_STR_KEY_CODE], TEXT_STYLE_SENTENCE);
  gfx_print_interface_text(20, 18, keys, TEXT_STYLE_HIGHLIGHTED);
}

static void update_sentence_highlighting(void)
{
  if (!(ui_state & UI_FLAGS_ENABLE_CURSOR)) {
    return;
  }

  if (input_cursor_y >= 18 * 8 && input_cursor_y < 19 * 8) {
    if (!prev_sentence_highlighted) {
      MAP_CS_GFX
      gfx_change_interface_text_style(0, 18, 40, TEXT_STYLE_HIGHLIGHTED);
      UNMAP_CS
      prev_sentence_highlighted = 1;
    }
  }
  else {
    if (prev_sentence_highlighted) {
      MAP_CS_GFX
      gfx_change_interface_text_style(0, 18, 40, TEXT_STYLE_SENTENCE);
      UNMAP_CS
      prev_sentence_highlighted = 0;
    }
  }
}

static void add_string_to_sentence(const char *str, uint8_t prepend_space)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_MAIN_PRIV
  add_string_to_sentence_priv(str, prepend_space);
}

static void update_verb_interface(void)
{
  gfx_clear_verbs();
  if (ui_state & UI_FLAGS_ENABLE_VERBS) {
    //debug_out("Updating verbs");
    UNMAP_DS
    for (uint8_t i = 0; i < MAX_VERBS; ++i) {
      if (vm_state.verbs.id[i] != 0xff) {
        gfx_print_interface_text(vm_state.verbs.x[i], vm_state.verbs.y[i], vm_state.verbs.name[i], TEXT_STYLE_NORMAL);
      }
    }
    prev_verb_highlighted = 0xff;
  }
}

static void update_verb_highlighting(void)
{
  if (!(ui_state & UI_FLAGS_ENABLE_VERBS)) {
    return;
  }

  uint8_t cur_verb = 0xff;
  if (input_cursor_y >= 19 * 8 && input_cursor_y < 22 * 8) {
    MAP_CS_MAIN_PRIV
    cur_verb = get_hovered_verb_slot();
  }

  if (cur_verb != prev_verb_highlighted) {
    MAP_CS_GFX
    if (prev_verb_highlighted != 0xff) {
      gfx_change_interface_text_style(vm_state.verbs.x[prev_verb_highlighted], 
                                      vm_state.verbs.y[prev_verb_highlighted], 
                                      vm_state.verbs.len[prev_verb_highlighted], 
                                      TEXT_STYLE_NORMAL);
    }
    if (cur_verb != 0xff) {
      gfx_change_interface_text_style(vm_state.verbs.x[cur_verb], 
                                      vm_state.verbs.y[cur_verb], 
                                      vm_state.verbs.len[cur_verb], 
                                      TEXT_STYLE_HIGHLIGHTED);
    }
    prev_verb_highlighted = cur_verb;
  }

  UNMAP_CS
}

static uint8_t get_verb_slot_by_id(uint8_t verb_id)
{
  for (uint8_t i = 0; i < MAX_VERBS; ++i) {
    if (vm_state.verbs.id[i] == verb_id) {
      return i;
    }
  }
  return 0xff;
}

static void select_verb(uint8_t verb_id)
{
  if (verb_id == 0xff) {
    return;
  }
  vm_write_var(VAR_INPUT_EVENT, INPUT_EVENT_VERB_SELECT);
  vm_write_var(VAR_SELECTED_VERB, verb_id);
  script_start(SCRIPT_ID_INPUT_EVENT);
}

static const char *get_preposition_name(uint8_t preposition)
{
  if (preposition == 0) {
    return NULL;
  }
  return ui_strings[UI_STR_PREP_IN + preposition - 1];
}

static void update_inventory_interface()
{
  UNMAP_DS

  struct inventory_display entries;

  gfx_clear_inventory();

  if (ui_state & UI_FLAGS_ENABLE_INVENTORY) {
    inv_update_displayed_inventory();

    char buf[19];
    buf[18] = '\0';
    for (uint8_t ui_pos = 0; ui_pos < inv_ui_entries.num_entries; ++ui_pos) {
      const char *name = inv_get_object_name(inv_ui_entries.displayed_ids[ui_pos]);
      for (uint8_t j = 0; j < 18; ++j) {
        buf[j] = name[j];
        if (buf[j] == '\0') {
          break;
        }
      }
      gfx_print_interface_text(inventory_ui_pos_to_x(ui_pos), 
                               inventory_ui_pos_to_y(ui_pos), 
                               buf, 
                               TEXT_STYLE_INVENTORY);
    }
    
    if (inv_ui_entries.prev_id != 0xff) {
      gfx_print_interface_text(19, 22, "\xfc\xfd", TEXT_STYLE_INVENTORY_ARROW);
    }

    if (inv_ui_entries.next_id != 0xff) {
      gfx_print_interface_text(19, 23, "\xfe\xff", TEXT_STYLE_INVENTORY_ARROW);
    }
    prev_inventory_highlighted = 0xff;
  }
}

static void update_inventory_highlighting(void)
{
  if (!(ui_state & UI_FLAGS_ENABLE_INVENTORY)) {
    return;
  }

  uint8_t cur_inventory = get_hovered_inventory_slot();

  if (cur_inventory != prev_inventory_highlighted) {
    MAP_CS_GFX
    if (prev_inventory_highlighted != 0xff) {
      uint8_t col = (prev_inventory_highlighted & 4) ? TEXT_STYLE_INVENTORY_ARROW : TEXT_STYLE_INVENTORY;
      gfx_change_interface_text_style(inventory_ui_pos_to_x(prev_inventory_highlighted), 
                                      inventory_ui_pos_to_y(prev_inventory_highlighted), 
                                      prev_inventory_highlighted & 4 ? 4 : 18, 
                                      col);
    }
    if (cur_inventory != 0xff) {
      gfx_change_interface_text_style(inventory_ui_pos_to_x(cur_inventory), 
                                      inventory_ui_pos_to_y(cur_inventory), 
                                      cur_inventory & 4 ? 4 : 18, 
                                      TEXT_STYLE_HIGHLIGHTED);
    }
    UNMAP_CS
    prev_inventory_highlighted = cur_inventory;
  }
}

/**
  * @brief Returns the inventory slot currently hovered by the cursor
  *
  * @return The inventory slot currently hovered by the cursor
  *
  * The following return codes are possible:
  * - 0xff: Cursor is not hovering over any inventory slot
  * - 0-3: Cursor is hovering over an inventory slot
  *   - 0: Top-left slot
  *   - 1: Top-right slot
  *   - 2: Bottom-left slot
  *   - 3: Bottom-right slot 
  * - 4: Cursor is hovering over the scroll-up button
  * - 5: Cursor is hovering over the scroll-down button
  *
  * Code section: code_main
  */
static uint8_t get_hovered_inventory_slot(void)
{
  uint8_t cur_inventory = 0xff;
  
  if (input_cursor_y >= 22 * 8 && input_cursor_y < 24 * 8) {
    if (INPUT_CURSOR_X2 >= 22 * 4) {
      cur_inventory = 1;
    }
    else if (INPUT_CURSOR_X2 < 18 * 4) {
      cur_inventory = 0;
    }
    else {
      cur_inventory = 4;
    }
    if (cur_inventory != 0xff && input_cursor_y >= 23 * 8) {
      cur_inventory += cur_inventory < 4 ? 2 : 1;
    }
  }

  return cur_inventory;
}

static uint8_t inventory_ui_pos_to_x(uint8_t pos)
{
  if (pos & 4) {
    // arrow buttons
    return 18;
  }
  // even slots are on the left, odd slots are on the right
  return (pos & 1) ? 22 : 0;
}

static uint8_t inventory_ui_pos_to_y(uint8_t pos)
{
  if (pos & 4) {
    // arrow buttons
    return 22 + (pos & 1);
  }
  // top slots are at 22, bottom slots are at 23
  return 22 + (pos >> 1);
}

static void inventory_scroll_up(void)
{
  if (inv_ui_entries.prev_id != 0xff) {
    inventory_pos -= 2;
    vm_update_inventory();
    prev_inventory_highlighted = 0xff;
  }
}

static void inventory_scroll_down(void)
{
  if (inv_ui_entries.next_id != 0xff) {
    inventory_pos += 2;
    vm_update_inventory();
    prev_inventory_highlighted = 0xff;
  }
}

static void select_inventory(uint8_t inventory_ui_slot)
{
  if (inventory_ui_slot < 4 && 
      inventory_ui_slot < inv_ui_entries.num_entries) {
    uint8_t inventory_item_id = inv_ui_entries.displayed_ids[inventory_ui_slot];
    if (inventory_item_id < vm_state.inv_num_objects) {
      vm_write_var(VAR_INPUT_EVENT, INPUT_EVENT_INVENTORY_CLICK);
      vm_write_var(VAR_CLICKED_NOUN, inv_get_global_object_id(inventory_item_id));
      script_start(SCRIPT_ID_INPUT_EVENT);
      return;
    }
  }
  else if (inventory_ui_slot == 4) {
    inventory_scroll_up();
    return;
  }
  else if (inventory_ui_slot == 5) {
    inventory_scroll_down();
    return;
  }
}

static void show_helpscreen(void)
{
#ifdef C65
  // the game's screen stays as it is behind the page (c65/gfx_help.c); the page begins behind the line 252 handler, which
  // has muted the sound
  irq_wait_vsync();
#else
  MAP_CS_GFX2
  gfx2_fade_out();
  MAP_CS_GFX
  gfx_clear_dialog();
  gfx_clear_sentence();
  gfx_clear_verbs();
  gfx_clear_inventory();
#endif

  // map 0xFF82000 to 0x2000 (CS)
  __disable_interrupts();
  MAP_CS_GFX_HELPSCREEN
  gfx_helpscreen();
  UNMAP_CS_GFX_HELPSCREEN
  __enable_interrupts();

#ifndef C65
  vm_update_actors();
  vm_update_bg();
  vm_update_dialog();
  vm_update_sentence();
  vm_update_verbs();
  vm_update_inventory();
#endif
}

/// @} // vm_private

#pragma clang section text="code_main_private"
static void reset_game_state(void)
{
  for (uint8_t i = 0; i < NUM_SCRIPT_SLOTS; ++i) {
    vm_state.proc_state[i]               = PROC_STATE_FREE;
    vm_state.proc_script_or_object_id[i] = 0xff;
    vm_state.proc_wait_timer[i]          = 0;
  }

  memset(vm_state.pseudo_room_map, 0, sizeof(vm_state.pseudo_room_map));

  UNMAP_DS
  for (uint8_t i = 0; i < MAX_VERBS; ++i) {
    vm_state.verbs.id[i] = 0xff;
    free(vm_state.verbs.name[i]);
  }
  memset(&vm_state.verbs.name, 0, sizeof(vm_state.verbs.name));
  for (uint8_t i = 0; i < MAX_INVENTORY; ++i) {
    free(vm_state.inv_objects[i]);
  }
  memset(&vm_state.inv_objects, 0, sizeof(vm_state.inv_objects));
  res_deactivate_and_unlock_all();

  uint8_t var_idx = 0;
  do {
    vm_write_var(var_idx, 0);
  }
  while (++var_idx != 0);

  vm_state.num_actor_palettes = 1;
  memset(&actors, 0, sizeof(actors));
  for (uint8_t i = 0; i < NUM_ACTORS; ++i) {
    actors.local_id[i] = 0xff;
    if (i < MAX_LOCAL_ACTORS) {
      local_actors.global_id[i] = 0xff;
    }
  }

  vm_state.inv_num_objects   = 0;
  vm_state.flashlight_width  = 6;
  vm_state.flashlight_height = 4;

  active_script_slot         = 0xff;
  camera_x                   = 20;
  camera_state               = 0;
  camera_follow_actor_id     = 0xff;
  // this ensures that inventory_pos won't get reset to 0
  // (which should not happen when loading a savegame)
  last_selected_actor        = 0xff;
  vm_state.message_speed     = 6;
  message_timer              = 0;
  message_ptr                = NULL;
  print_message_ptr          = NULL;
  prev_verb_highlighted      = 0xff;
  prev_inventory_highlighted = 0xff;

  ui_state = UI_FLAGS_ENABLE_CURSOR | UI_FLAGS_ENABLE_INVENTORY | UI_FLAGS_ENABLE_SENTENCE | UI_FLAGS_ENABLE_VERBS;
}

static void read_walk_boxes(void)
{
  __auto_type room_hdr = (struct room_header *)RES_MAPPED;
  __auto_type box_ptr = NEAR_U8_PTR(RES_MAPPED + room_hdr->walk_boxes_offset);
  num_walk_boxes = *box_ptr++;
  walk_boxes = (struct walk_box *)box_ptr;
  //debug_out("Reading %d walk boxes", num_walk_boxes);
  for (uint8_t i = 0; i < num_walk_boxes; ++i) {
    __auto_type box = (struct walk_box *)box_ptr;
    //debug_out("Walk box %d:", i);
    //debug_out("  uy:  %d", box->top_y);
    //debug_out("  ly:  %d", box->bottom_y);
    //debug_out("  ulx: %d", box->topleft_x);
    //debug_out("  urx: %d", box->topright_x);
    //debug_out("  llx: %d", box->bottomleft_x);
    //debug_out("  lrx: %d", box->bottomright_x);
    //debug_out("  mask: %x", box->mask);
    //debug_out("  classes: %x", box->classes);

    walk_box_classes[i] = box->classes;

    box_ptr += sizeof(struct walk_box);
  }
  walk_box_matrix = box_ptr;
  /*
  for (uint8_t i = 0; i < num_walk_boxes; ++i) {
    debug_out("  row offset %d = %d", i, *box_ptr++);
  }
  for (uint8_t src_box = 0; src_box < num_walk_boxes; ++src_box) {
    for (uint8_t dst_box = 0; dst_box < num_walk_boxes; ++dst_box) {
      uint8_t next_box = *box_ptr++;
      debug_out("  box matrix[%d][%d] = %d", src_box, dst_box, next_box);
    }
  }*/
}

/**
  * @brief Clears state of objects matching position and size
  *
  * Clears the state of all objects that match the given position and size. The function will
  * iterate over all objects and check if the object is currently active and if the object
  * position and size matches the one provided. If a match is found, the object state is
  * cleared.
  * 
  * @param local_object_id Object in current room to compare with
  */
static void clear_all_other_object_states(uint8_t local_object_id)
{
  SAVE_DS_AUTO_RESTORE

  map_ds_resource(obj_page[local_object_id]);
  __auto_type obj_hdr = (struct object_code *)(RES_MAPPED + obj_offset[local_object_id]);
  uint8_t width = obj_hdr->width;
  uint8_t height = obj_hdr->height_and_actor_dir >> 3;
  uint8_t x = obj_hdr->pos_x;
  uint8_t y = obj_hdr->pos_y_and_parent_state & 0x7f;
  uint16_t global_object_id = obj_hdr->id;

  for (uint8_t i = 0; i < num_objects; ++i)
  {
    if (obj_id[i] == global_object_id)
    {
      continue;
    }

    map_ds_resource(obj_page[i]);
    __auto_type obj_hdr = (struct object_code *)(RES_MAPPED + obj_offset[i]);
    if (obj_hdr->width == width && 
       (obj_hdr->height_and_actor_dir >> 3) == height &&
        obj_hdr->pos_x == x && 
       (obj_hdr->pos_y_and_parent_state & 0x7f) == y)
    {
      vm_state.global_game_objects[obj_hdr->id] &= ~OBJ_STATE;
      // since actors could potentially be affected, we need to redraw those as well
      vm_update_actors();
      //debug_out("Cleared state of object %d due to identical position and size", obj_hdr->id);
    }
  }
}

static void update_camera(void)
{
  if (camera_state == CAMERA_STATE_FOLLOW_ACTOR && camera_follow_actor_id == 0xff)
  {
    camera_state = 0;
    return;
  }

  uint16_t old_camera_x = camera_x;
  uint16_t max_camera_x = 0xff;
  uint16_t min_camera_x = 0;
  max_camera_x = clamp_camera_x(max_camera_x);
  min_camera_x = clamp_camera_x(min_camera_x);

  if (camera_state & CAMERA_STATE_FOLLOW_ACTOR)
  {
    camera_target = actors.x[camera_follow_actor_id];
    //debug_out("Camera following actor %d at x %d, cur camera: %d", camera_follow_actor_id, camera_target, camera_x);
  }
  else if (camera_state & CAMERA_STATE_MOVE_TO_TARGET_POS)
  {
    //debug_out("Camera moving to target %d", camera_target);
  }
  else
  {
    return;
  }

  if (camera_state & CAMERA_STATE_MOVING) {
    if (camera_target > camera_x || camera_x < min_camera_x) {
      //debug_msg("Camera continue moving right");
      if (camera_x < max_camera_x) {
        camera_x += 1;
      }
      else {
        camera_state &= ~CAMERA_STATE_MOVING;
        return;
      }
    }
    else if (camera_target < camera_x || camera_x > max_camera_x) {
      //debug_msg("Camera continue moving left");
      if (camera_x > min_camera_x) {
        camera_x -= 1;
      }
      else {
        camera_state &= ~CAMERA_STATE_MOVING;
        return;
      }
    }
    else {
      //debug_msg("Camera reached target");
      camera_state &= ~CAMERA_STATE_MOVING;
      if (camera_state & CAMERA_STATE_MOVE_TO_TARGET_POS) {
        camera_state &= ~CAMERA_STATE_MOVE_TO_TARGET_POS;
      }
      return;
    }
  }
  else {
    if ((camera_target < camera_x - 10 && camera_x > min_camera_x) || camera_x > max_camera_x) {
      //debug_msg("Camera start moving left");
      --camera_x;
      camera_state |= CAMERA_STATE_MOVING;
    }
    else if ((camera_target > camera_x + 10 && camera_x < max_camera_x) || camera_x < min_camera_x) {
      //debug_msg("Camera start moving right");
      ++camera_x;
      camera_state |= CAMERA_STATE_MOVING;
    }
    else {
      return;
    }
  }

  if (camera_x != old_camera_x) {
    vm_write_var(VAR_CAMERA_X, camera_x);
    //debug_out("camera_x: %d", camera_x);
    vm_update_bg();
    vm_update_actors();
  }
}

static uint8_t get_hovered_verb_slot(void)
{
  uint8_t row = input_cursor_y >> 3;
  uint8_t col = INPUT_CURSOR_X2 >> 2;
  for (uint8_t i = 0; i < MAX_VERBS; ++i) {
    if (vm_state.verbs.id[i] != 0xff) {
      uint8_t verb_x = vm_state.verbs.x[i];
      uint8_t verb_x_end = verb_x + vm_state.verbs.len[i];
      if (row == vm_state.verbs.y[i] && col >= verb_x && col < verb_x_end) {
        return i;
      }
    }
  }
  return 0xff;
}

/**
  * @brief Creates a new verb in the verb table
  *
  * Creates a new verb in the verb table at the specified slot. The verb will have the given
  * verb id, position and name. The verb will be added to the verb table and the verb interface
  * will be updated.
  *
  * @param slot The slot in the verb table to create the verb in
  * @param verb_id The verb id of the verb
  * @param x The x position of the verb
  * @param y The y position of the verb
  * @param name The name of the verb
  *
  * Code section: code_main_private
  */
static void verb_new(uint8_t slot, uint8_t verb_id, uint8_t x, uint8_t y, const char* name)
{
  SAVE_DS_AUTO_RESTORE
  UNMAP_DS

  if (vm_state.verbs.id[slot] != 0xff) {
    verb_delete(slot);
  }
  vm_state.verbs.id[slot] = verb_id;
  vm_state.verbs.x[slot]  = x;
  vm_state.verbs.y[slot]  = y;

  uint8_t len = strlen(name);
  vm_state.verbs.len[slot] = len;
  ++len; // include null terminator
  __auto_type heap_ptr = (char *)malloc(len);
  if (!heap_ptr) {
    fatal_error(ERR_OUT_OF_HEAP_MEMORY);
  }
  strcpy(heap_ptr, name);
  vm_state.verbs.name[slot] = heap_ptr;

  vm_update_verbs();
}

/**
  * @brief Deletes a verb from the verb table
  *
  * Deletes the verb at the specified slot from the verb table. The verb will be removed from
  * the verb table and the verb interface will be updated.
  *
  * @param slot The slot in the verb table to delete the verb from
  *
  * Code section: code_main_private
  */
static void verb_delete(uint8_t slot)
{
  SAVE_DS_AUTO_RESTORE

  vm_state.verbs.id[slot] = 0xff;
  UNMAP_DS
  free(vm_state.verbs.name[slot]);
  vm_state.verbs.name[slot] = NULL;

  vm_update_verbs();
}

static void freeze_non_active_scripts(void)
{
  for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot) {
    // Mark script slot as frozen (paused during cutscenes) if
    // - the slot is not executing the currently active script
    // - the slot has an active script (not a free slot)
    // - the script in the slot does not have the background flag set
    if (slot != active_script_slot && 
        vm_get_proc_state(slot) != PROC_STATE_FREE && 
        !(vm_state.proc_type[slot] & PROC_TYPE_BACKGROUND)) {
      vm_state.proc_state[slot] |= PROC_FLAGS_FROZEN;
    }
  }
}

static void unfreeze_scripts(void)
{
  for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot) {
    vm_state.proc_state[slot] &= ~PROC_FLAGS_FROZEN;
  }
}

static void add_string_to_sentence_priv(const char *str, uint8_t prepend_space)
{
  if (!str) {
    return;
  }

  if (prepend_space && sentence_length < 40) {
    sentence_text[sentence_length++] = ' ';
  }
  while (*str != '\0' && sentence_length < 40) {
    if (*str == '@') {
      ++str;
      continue;
    }
    sentence_text[sentence_length++] = *str++;
  }
}

static uint8_t resolve_position(uint16_t object_or_actor_id, uint8_t *x, uint8_t *y, uint8_t *room_id)
{
  uint8_t is_actor = 0;
  uint8_t actor_id = 0xff;
  if (object_or_actor_id < VAR_DIRECT(VAR_NUMBER_OF_ACTORS)) {
    // is an actor
    is_actor = 1;
    actor_id = object_or_actor_id;
  }
  else {
    // is an object
    if (inv_object_available(object_or_actor_id)) {
      // is inventory, return position of owner actor if in current room, but report as object
      is_actor = 0;
      actor_id = vm_state.global_game_objects[object_or_actor_id] & 0x0f;
    }
  }

  // if it is an actor or an inventory object owned by an actor, return (owner) actor position and room
  if (actor_id != 0xff) {
    *x       = actors.x[actor_id];
    *y       = actors.y[actor_id];
    *room_id = actors.room[actor_id];
    return is_actor;
  }

  // is room object
  __auto_type obj_hdr = vm_get_room_object_hdr(object_or_actor_id);
  if (!obj_hdr) {
    *room_id = 0xff;
  } 
  else {
    *x       = obj_hdr->walk_to_x;
    *y       = (obj_hdr->walk_to_y_and_preposition & 0x1f) << 2;
    *room_id = VAR_DIRECT(VAR_SELECTED_ROOM);
  }
  return 0;
}

static void decrease_message_speed(void)
{
  if (vm_state.message_speed < 9) {
    ++vm_state.message_speed;
  }
  output_text_rate(0x0a);
}

static void increase_message_speed(void)
{
  if (vm_state.message_speed > 0) {
    --vm_state.message_speed;
  }
  output_text_rate(0x0f);
}

static void output_text_rate(uint8_t color)
{
  uint8_t color_save = actors.talk_color[0];
  actors.talk_color[0] = color;
  sprintf(message_buffer, "TextRate %u", 9 - vm_state.message_speed);
  vm_say_line(0xff);
  vm_write_var(VAR_MESSAGE_GOING, 1);
  actors.talk_color[0] = color_save;
}

static uint8_t key_to_verb(uint8_t key_code)
{
  if (ui_state & UI_FLAGS_ENABLE_VERBS) {
    for (uint8_t i = 0; i < sizeof(verb_keys); ++i) {
      if (verb_keys[i] == key_code) {
        return i;
      }
    }
  }
  return 0xff;
}

static uint8_t key_to_inventory(uint8_t key_code)
{
  if (ui_state & UI_FLAGS_ENABLE_INVENTORY) {
    for (uint8_t i = 0; i < sizeof(inventory_keys); ++i) {
      if (inventory_keys[i] == key_code) {
        return i;
      }
    }
  }
  return 0xff;
}

//-----------------------------------------------------------------------------------------------
