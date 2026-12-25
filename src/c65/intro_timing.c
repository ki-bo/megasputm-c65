/* Pacing of the intro of Zak. The Amiga's script 1 never looks at its sounds: on a fast machine the
 * pictures run away from them. The script of the C64 version waits for its sounds, and its delays and game cycles are
 * longer. Here the way to each of 28 marks in the sound has two scales, so that script 1 comes to the mark when the C64
 * version does: the length of a game cycle (pace: walks, animation, camera) and the length of the script's delays
 * (pause). What script 1 is late at a mark, it catches up on the way to the next ones. If it is early, it is held.
 * The C64's long load of the last room is waited for behind the fade-out, not in the picture before it.
 */

#include "intro_timing.h"
#include "input.h"
#include "irq.h"
#include "map.h"
#include "memory.h"
#include "script.h"
#include "sound_sid.h"
#include "util.h"
#include "vm.h"

struct hold_point {
  uint8_t  room;      // the room shown ...
  uint8_t  opcode;    // ... and the opcode at which script 1 goes on: its offset is another one in each language
  uint8_t  pace;      // length of a game cycle on the way to this point, in 1/8 frames, 0: the script's
  uint8_t  pause;     // length of a delay on the way to this point, in 1/16 of the script's
  uint16_t position;  // frames of the sound from which on it may: of sound 81 in the title room, else of music 95 (128 a bar)
};

#define TITLE_ROOM         58
#define GLASSES_ROOM       56   // Zak meets the glasses again: the last room
#define GLASSES_ROOM_LOAD  3612 // frames of music 95 from which on this room may be loaded
#define NUM_TITLE_POINTS   4
#define OPCODE_START_SOUND 0x1c

#define PACE_FRAME         8    // pace of one frame a cycle
#define PACE_START         (6 * PACE_FRAME)
#define PACE_MIN           (5 * PACE_FRAME)
#define MAX_CATCH_UP       (2 * PACE_FRAME)
#define MAX_DELAY          897  // jiffies: the longest delay that can be multiplied in 16 bits (the intro's: 180)

#pragma clang section text="code_sound_sid" rodata="cdata_sound_sid" data="data_sound_sid" bss="bss_sound_sid"

static const struct hold_point hold_points[] = {
  // sound 81 holds the three snores, at 0, 312 and 624: one for each part of the title
  {58, 0x05,  0, 51,  166},   // title, "Zak McKracken". The marks are the C64's times less what our picture takes to change
  {58, 0x05,  0, 18,  339},   // "and the Alien Mindbenders"
  {58, 0x05,  0, 25,  581},   // the last part
  {58, 0x72,  0, 22,  760},   // the planets: the sound ends before, at 729
  {51, 0x78,  0, 16,  417},   // planets, before the map
  {55, 0x08,  0, 16,  590},   // map, pictures 1 to 4
  {55, 0x08,  0, 16,  721},
  {55, 0x08,  0, 16,  854},
  {55, 0x08,  0, 16,  983},
  {55, 0x9a,  0, 13, 1111},   // picture 5: the Amiga's credit and the last one share it, the C64 has only the last one
  {55, 0x72,  0, 16, 1216},   // to the dream room
  {49, 0xd8,  0, 23, 1340},   // dream: "Hey! That's ME!"
  {49, 0x11,  0, 32, 1505},   // "TABLOID REPORTER ..."
  {49, 0x1e, 56, 73, 1750},   // Zak walks to the bed
  {49, 0x1e, 60, 29, 1962},   // Zak walks back
  {49, 0x1e, 54, 22, 2090},   // Zak walks behind the ankh
  {49, 0x47, 52, 18, 2285},   // alien and ankh go, then Annie comes: bar 19, the quiet part
  {49, 0x47, 48, 17, 2500},   // four of the five Annies go
  {49, 0x47, 48, 31, 2670},   // the machine goes
  {49, 0x3b, 44, 16, 2732},   // the last Annie goes (Zak has walked up to her), then the hat comes down
  {49, 0xd8, 52, 24, 3070},   // "AIEEEEE!", Zak runs from the hat
  {49, 0x11, 56, 16, 3243},   // Zak turns
  {49, 0x1e, 58, 12, 3265},   // Zak runs to the door
  {49, 0x36, 60, 59, 3430},   // Zak goes through the door
  {56, 0x43, 60, 16, 3632},   // Zak comes into the room (GLASSES_ROOM_LOAD): a load that took longer is known here
  {56, 0x1e, 68, 16, 3893},   // Zak leaves the hat
  {56, 0x12, 58, 16, 4000},   // pan to the glasses
  {56, 0x1e, 64, 69, 4460}    // Zak walks away
};
#define NUM_HOLD_POINTS (sizeof(hold_points) / sizeof(hold_points[0]))

static uint8_t  next_point;           // index of the hold point that comes next
static uint16_t held_position;        // the sound at the last look in a hold, 0: no hold
static uint16_t behind;               // frames that script 1 is late and has not caught up yet
static uint8_t  caught_up;            // 1/8 frames caught up by shorter cycles, not taken off behind yet
static uint8_t  current_pace;         // moves by 1 a cycle towards the pace wanted: no jumps
static uint8_t  pace_fraction;        // 1/8 frames left over from the last cycle
static uint16_t scaled_delay_pc;      // where script 1 stands in the delay that was scaled last

#ifdef INPUT_TEST
// for the host: the sound's position when script 1 came to each point and when it went on
uint16_t intro_timing_log[NUM_HOLD_POINTS][2];
#endif

uint8_t intro_timing_hold(uint8_t slot)
{
  if (vm_state.proc_type[slot] != PROC_TYPE_GLOBAL) {
    return 0; // the script of an object
  }

  uint16_t position = c64_get_intro_position();
  if (position == NO_INTRO_POSITION) {
    // script 1 always runs before it starts a sound, so this is the start value too
    next_point = 0;
    held_position = 0;
    behind = 0;
    caught_up = 0;
    current_pace = PACE_START;
    pace_fraction = 0;
    scaled_delay_pc = 0;
    return 0;
  }
  if (next_point >= NUM_HOLD_POINTS) {
    return 0;
  }
  uint8_t room = VAR_DIRECT8(VAR_SELECTED_ROOM);
  if (next_point < NUM_TITLE_POINTS && room != TITLE_ROOM) {
    next_point = NUM_TITLE_POINTS;
  }

  const struct hold_point *point = &hold_points[next_point];
  if (room != point->room) {
    return 0;
  }

  SAVE_DS_AUTO_RESTORE
  map_ds_resource(proc_res_slot[slot]);
  uint8_t *pc = NEAR_U8_PTR(RES_MAPPED) + vm_state.proc_pc[slot];
  uint8_t opcode = *pc;
  if (room == TITLE_ROOM && opcode == OPCODE_START_SOUND) {
    // The Amiga starts its sound of one snore again for each part of the title. The driver would stop the game for 64 frames.
    vm_state.proc_pc[slot] += 2;
    return 0;
  }
  if (opcode != point->opcode) {
    return 0;
  }

#ifdef INPUT_TEST
  if (held_position == 0) {
    intro_timing_log[next_point][0] = position;
  }
  intro_timing_log[next_point][1] = position;
#endif

  // a position before the last one: the music has started again, the mark is not waited for
  if (position < point->position && position >= held_position) {
    held_position = position;
    return 1;
  }

  held_position = 0;
  behind = 0;
  if (position > point->position) {
    behind = position - point->position;
  }
  ++next_point;
  return 0;
}

/**
  * @brief Scales the delay that script 1 has begun in the last cycle, once
  *
  * Up to half of the delay is left out to catch up what the script is late.
  *
  * @param pause The scale in 1/16
  *
  * Code section: code_sound_sid
  */
static void scale_new_delay(uint8_t pause)
{
  for (uint8_t slot = 0; slot < NUM_SCRIPT_SLOTS; ++slot) {
    if (vm_state.proc_script_or_object_id[slot] != INTRO_SCRIPT_ID ||
        vm_state.proc_type[slot] != PROC_TYPE_GLOBAL ||
        vm_state.proc_state[slot] != PROC_STATE_WAITING_FOR_TIMER) {
      continue;
    }

    // no delay of the intro comes twice in a row: another place is another delay
    uint16_t pc = vm_state.proc_pc[slot];
    if (pc == scaled_delay_pc) {
      return;
    }
    scaled_delay_pc = pc;

    int32_t timer = vm_state.proc_wait_timer[slot];
    if (timer < -MAX_DELAY) {
      return;
    }
    uint16_t delay = (uint16_t)-timer;
    delay *= pause;
    delay >>= 4;
    uint16_t cut = delay >> 1;
    if (cut > behind) {
      cut = behind;
    }
    behind -= cut;
    delay -= cut;
    timer = delay;
    vm_state.proc_wait_timer[slot] = -timer;
    return;
  }
}

uint8_t intro_timing_cycle(uint8_t jiffies)
{
  if (ntsc || next_point >= NUM_HOLD_POINTS) {
    return jiffies;
  }
  if (c64_get_intro_position() == NO_INTRO_POSITION) {
    return jiffies;
  }

  const struct hold_point *point = &hold_points[next_point];
  scale_new_delay(point->pause);
  uint8_t pace = point->pace;
  if (pace == 0) {
    return jiffies;
  }

  // late: shorter cycles, less so the less is left
  uint8_t catch_up = MAX_CATCH_UP;
  uint16_t quarter = behind >> 2;
  if (quarter < MAX_CATCH_UP) {
    catch_up = (uint8_t)quarter;
  }
  pace -= catch_up;
  if (pace < PACE_MIN) {
    pace = PACE_MIN;
  }
  caught_up += catch_up;
  behind -= caught_up / PACE_FRAME;
  caught_up %= PACE_FRAME;

  if (current_pace < pace) {
    ++current_pace;
  }
  else if (current_pace > pace) {
    --current_pace;
  }

  // whole frames, the rest is carried on: 6.5 gives 6, 7, 6, 7
  pace_fraction += current_pace;
  uint8_t frames = pace_fraction / PACE_FRAME;
  pace_fraction %= PACE_FRAME;

  // a frame is 1.25 jiffies: the jiffies that are full after so many frames, not before
  if (frames < 9) {
    return frames + 1;
  }
  return frames + 2;
}

void intro_timing_change_room(uint8_t room_no)
{
  if (room_no != GLASSES_ROOM || !vm_is_script_running(INTRO_SCRIPT_ID)) {
    return;
  }
  while (!game_paused) { // paused by a disk prompt in this cycle: the position stands still
    uint16_t position = c64_get_intro_position();
    if (position >= GLASSES_ROOM_LOAD) { // also NO_INTRO_POSITION
      return;
    }
    if (input_key_pressed && input_key_pressed == VAR_DIRECT8(VAR_OVERRIDE_KEY)) {
      return; // vm_mainloop takes the key in its next cycle
    }
    irq_wait_vsync();
  }
}

void intro_timing_pause_music(void)
{
  if (!vm_is_script_running(INTRO_SCRIPT_ID)) {
    return;
  }
  uint16_t position = c64_get_intro_position();
  if (position != NO_INTRO_POSITION) {
    // vm_mainloop ends the pause at the start of its next cycle
    game_paused = 1;
    c64_mute_sounds(1);
  }
}
