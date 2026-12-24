/* The C part of the SID driver of the C65 (sound_c65.c). The driver's entries are those of sound_sid.h (sound.s). */

#pragma once

/**
  * @brief Loads the sound file (54.LFL) into the REC, where it stays. At start-up, the diskio bank mapped, the heap still empty.
  *
  * Code section: code_init
  */
void sound_load(void);
