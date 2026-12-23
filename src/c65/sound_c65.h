/* The C part of the SID driver of the C65 (sound_c65.c). The driver's entries are those of sound_sid.h (sound.s). */

#pragma once

/**
  * @brief Loads the sound file (60.LFL) into the REC, where it stays. At start-up, the diskio bank mapped, the heap still empty.
  *
  * Code section: code_init
  */
void sound_load(void);

/**
  * @brief Notes the room and the running script or object for the driver's map_sound_id. Called by the driver only.
  *
  * Code section: code_sound_sid
  */
void sound_script_context(void);
