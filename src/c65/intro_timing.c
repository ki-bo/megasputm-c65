/* Pacing of the intro of Zak. The Amiga's script 1 never looks at its sounds: on a fast machine the
 * pictures run away from them. The script of the C64 version waits for its sounds, and its delays and game cycles are
 * longer. Here script 1 is held at given places until the sound is where the C64 version has it at that place, and the
 * cycles on the way there are as long as the C64's: the actors walk as slowly as there instead of standing at the end.
 */

#include "intro_timing.h"
#include "map.h"
#include "memory.h"
#include "script.h"
#include "sound_sid.h"
#include "util.h"
#include "vm.h"

struct hold_point {
  uint8_t  room;      // the room shown ...
  uint8_t  opcode;    // ... and the opcode at which script 1 goes on: its offset is another one in each language
  uint8_t  cycle;     // jiffies of a game cycle on the way to this point (5: 4 frames, 6: 5, 7: 6, 8: 7, 9: 8), 0: the script's
  uint16_t position;  // frames of the sound from which on it may: of sound 81 in the title room, else of music 95 (128 a bar)
};

#define TITLE_ROOM         58
#define NUM_TITLE_POINTS   4
#define OPCODE_START_SOUND 0x1c

#pragma clang section text="code_sound_sid" rodata="cdata_sound_sid" data="data_sound_sid" bss="bss_sound_sid"

static const struct hold_point hold_points[] = {
  // sound 81 holds the three snores, at 0, 312 and 624: one for each part of the title
  {58, 0x05,  0,  166},   // title, "Zak McKracken". The marks are the C64's times less what our picture takes to change
  {58, 0x05,  0,  339},   // "and the Alien Mindbenders"
  {58, 0x05,  0,  581},   // the last part
  {58, 0x72,  0,  760},   // the planets: the sound ends before, at 729
  {51, 0x78,  0,  417},   // planets, before the map
  {55, 0x08,  0,  590},   // map, pictures 1 to 4
  {55, 0x08,  0,  721},
  {55, 0x08,  0,  854},
  {55, 0x08,  0,  983},
  {55, 0x9a,  0, 1216},   // picture 5
  {49, 0xd8,  0, 1340},   // dream: "Hey! That's ME!"
  {49, 0x11,  0, 1505},   // "TABLOID REPORTER ..."
  {49, 0x1e,  0, 1750},   // Zak walks to the bed
  {49, 0x1e,  9, 1962},   // Zak walks back
  {49, 0x1e,  7, 2090},   // Zak walks behind the ankh
  {49, 0x47,  7, 2283},   // alien and ankh go, then Annie comes: bar 19, the quiet part
  {49, 0x47,  7, 2500},   // four of the five Annies go
  {49, 0x47,  7, 2670},   // the machine goes
  {49, 0x3b,  7, 2732},   // the last Annie goes (Zak has walked up to her), then the hat comes down
  {49, 0xd8,  8, 3064},   // "AIEEEEE!", Zak runs from the hat
  {49, 0x11,  8, 3243},   // Zak turns
  {49, 0x1e,  8, 3265},   // Zak runs to the door
  {49, 0x36,  9, 3430},   // Zak goes through the door
  {49, 0x3b,  8, 3630},   // the next room
  {56, 0x1e,  9, 3918},   // Zak leaves the hat
  {56, 0x12,  6, 4000},   // pan to the glasses
  {56, 0x1e,  9, 4460}    // Zak walks away
};
#define NUM_HOLD_POINTS (sizeof(hold_points) / sizeof(hold_points[0]))

static uint8_t  next_point;           // index of the hold point that comes next
static uint16_t held_position;        // the sound at the last look in a hold, 0: no hold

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
  ++next_point;
  return 0;
}

uint8_t intro_timing_cycle(uint8_t jiffies)
{
  if (next_point >= NUM_HOLD_POINTS) {
    return jiffies;
  }
  uint8_t cycle = hold_points[next_point].cycle;
  if (cycle == 0 || c64_get_intro_position() == NO_INTRO_POSITION) {
    return jiffies;
  }
  return cycle;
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
