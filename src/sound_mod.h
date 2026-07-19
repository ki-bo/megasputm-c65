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

#include <stdint.h>

enum {
  SOUND_FLAGS_INIT = 0x10,
  SOUND_FLAGS_DEFERRABLE = 0x20,
  SOUND_FLAGS_FINISHED = 0x80
};

struct sound_slot {
  uint8_t       id;
  uint8_t       slot_id;
  uint8_t       flags;
  uint8_t       priority;
  uint8_t       sfx_slot;
  uint8_t      *priv_data;
  int8_t __far *sample_data;
};

extern uint8_t sfx_slot_id[3];

// code_init functions
void sound_init(void);

// code_main functions
void sound_play(uint8_t sound_id);
void sound_stop(uint8_t sound_id);
void sound_play_music(uint8_t music_id);
void sound_stop_music(void);
uint8_t sound_is_playing(uint8_t sound_id);
void sound_handle_play_triggers(void);
void sound_mute_sounds(uint8_t enable_mute);

// code_sound functions
void sound_reset(void);
uint8_t sound_is_music_id(uint8_t sound_id);
void sound_stop_finished_slots(void);
void sound_process(void);
void sound_enable_channel(uint8_t ch, uint8_t flags);
void sound_stop_channel(uint8_t ch);
uint16_t sound_freq_to_timer(uint16_t freq);
void sound_set_channel_vol(uint8_t ch, uint8_t vol);

