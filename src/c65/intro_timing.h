/* Paces the intro of Zak by its sounds, as the C64 version does (intro_timing.c). All functions run in
 * the bank of the sound driver: map it with MAP_CS_SOUND.
 */

#pragma once

#include <stdint.h>

#define INTRO_SCRIPT_ID 1
#define NO_INTRO_POSITION 0xffff

/**
  * @brief The frames (50 Hz) played so far of the music or, without a music, of sound 81, the snores (sound.s)
  *
  * NO_INTRO_POSITION if neither plays.
  * It stands still while the game is paused. Always mapped.
  *
  * Code section: code
  */
uint16_t c64_get_intro_position(void);

/**
  * @brief Tells whether script 1 has to wait for its sound in this cycle
  *
  * Also skips the startSound of the title that would start the snores again.
  *
  * @param slot The slot of a script or object with the number INTRO_SCRIPT_ID that would run now
  * @return 1 if the slot shall not run in this cycle
  *
  * Code section: code_sound_sid
  */
uint8_t intro_timing_hold(uint8_t slot);

/**
  * @brief The length of a game cycle while the intro runs: near the C64's, so that the actors arrive when they do there
  *
  * Also scales a delay that script 1 has begun since the last call. To be called once a cycle, before the script timers run.
  *
  * @param jiffies The length the scripts ask for (VAR_TIMER_NEXT)
  * @return The length to use, jiffies itself where the intro is not paced (no sound, 60 Hz)
  *
  * Code section: code_sound_sid
  */
uint8_t intro_timing_cycle(uint8_t jiffies);

/**
  * @brief Waits in the black picture before the last room of the intro until the C64 version loads it too
  *
  * To be called when the old room is faded out. The music plays on. Does nothing outside the intro, without its sound,
  * when script 1 is late, for the other rooms; the override key ends the wait.
  *
  * @param room_no The room that will be loaded
  *
  * Code section: code_sound_sid
  */
void intro_timing_change_room(uint8_t room_no);

/**
  * @brief Stops the music for a disk prompt or disk error message in the intro. Does nothing outside the intro.
  *
  * It goes on with the next cycle of vm_mainloop, so the time that the disk still takes behind the prompt is not lost.
  *
  * Code section: code_sound_sid
  */
void intro_timing_pause_music(void);
