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


#include "sound_mod.h"
#include "dma.h"
#include "index.h"
#include "io.h"
#include "map.h"
#include "memory.h"
#include "resource.h"
#include "util.h"
#include <stdint.h>

#define DMA_TIMER(f) \
    ((uint16_t)((double)(3579545.0 / (f) * 16777215.0 / 40500000.0) + 0.5))

#define BYTE_SWAP16(x) \
    ((((x) & 0xff) << 8) | (((x) >> 8) & 0xff))

#define READ_BE16_LSB(far_ptr) \
    (((uint8_t __far *)(far_ptr))[1])

#define NUM_SOUND_SLOTS 4
#define NUM_MUSIC       8

#pragma clang section data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"

enum
{
  SOUND_TYPE_NONE,
  SOUND_TYPE_SAMPLE,
  SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP,
  SOUND_TYPE_FADE_OUT_LOOP,
  SOUND_TYPE_ALARM,
  SOUND_TYPE_DING,
  SOUND_TYPE_TENTACLE,
  SOUND_TYPE_EXPLOSION,
  SOUND_TYPE_OLD_RECORD,
  SOUND_TYPE_PHONE,
  SOUND_TYPE_TYPEWRITER,
  SOUND_TYPE_METEORSWITCH,
  SOUND_TYPE_PITCHBEND_LOOP,
  SOUND_TYPE_WRENCH_ON_PIPE,
  SOUND_TYPE_MARS_ORB,
  SOUND_TYPE_PROJECTOR_MOTOR,
  SOUND_TYPE_DEPRESSURIZE_HOSTEL,
  SOUND_TYPE_YELLOW_CRYSTAL,
  SOUND_TYPE_MUSIC
};

enum
{
  PAN_LEFT,
  PAN_CENTER,
  PAN_RIGHT
};

struct sound_header {
  uint16_t chunk_size;
  uint8_t  unused1[4];
  uint16_t sample_size;
  uint16_t code_size;
};

struct channel_config {
  uint8_t        sound_id; 
  int8_t __huge *data;
  uint16_t       size;    
  uint16_t       timer; 
  uint8_t        vol;
  uint8_t        flags;   
  uint16_t       loop_offset;
  uint8_t        pan;
};

struct params_sample {
  uint16_t timer;
  uint8_t  vol;
  uint8_t  loop;
  uint16_t loop_offset;
};

struct params_dual_sample_timed_loop {
  uint16_t timer2;
  uint8_t  vol2;
  uint16_t frames;
};

struct params_ding {
  uint8_t  fade_in_step;
  uint8_t  fade_out_step;
};

struct params_tentacle {
  uint8_t step;
};

struct params_phone {
  uint16_t freq;
};

struct params_typewriter {
  uint8_t loop;
  const uint8_t *durations;
};

struct params_pitchbend_loop {
  uint16_t freq_end;
  uint16_t step;
};

struct params_yellow_crystal {
  uint16_t freq_start;
  int8_t   freq_step;
};

struct sound_params {
  uint8_t type;
  struct params_sample sample;
  union {
    struct params_dual_sample_timed_loop dual_sample_timed_loop;
    struct params_ding ding;
    struct params_tentacle tentacle;
    struct params_phone phone;
    struct params_typewriter typewriter;
    struct params_pitchbend_loop pitchbend_loop;
    struct params_yellow_crystal yellow_crystal;
  };
};

struct music_params {
  uint8_t  music_id;
  uint16_t instoff;
  uint16_t voloff;
  uint16_t chan1off;
  uint16_t chan2off;
  uint16_t chan3off;
  uint16_t chan4off;
  uint16_t sampoff;
  uint8_t  loop;
};

struct priv_sample {
  uint8_t ch;
};

struct priv_dual_sample_timed_loop {
  uint8_t ch1;
  uint8_t ch2;
  uint8_t num_frames;
};

struct priv_fade_out_loop {
  uint8_t ch;
  uint8_t vol;
};

struct priv_alarm {
  uint16_t freq1;
  uint16_t freq2;
  int8_t   step1;
  uint8_t  int_ctr;
  uint8_t  ch1;
  uint8_t  ch2;
};

struct priv_ding {
  uint8_t fade_in_step;
  uint8_t fade_out_step;
  uint8_t ch;
  int8_t  vol;
};

struct priv_tentacle {
  uint8_t  ch;
  uint16_t freq;
  uint8_t  step;
};

struct priv_explosion {
  uint8_t  ch;
  uint16_t freq;
  int8_t   vol;
};

struct priv_old_record {
  int8_t __huge *data;
  uint8_t        ch1;
  uint8_t        ch2;
  uint16_t       freq;
  uint8_t        step;
  uint8_t        frame;
};

struct priv_phone {
  uint8_t              ch1;
  uint8_t              ch2;
  uint8_t              loop;
  uint8_t              frames;
};

struct priv_typewriter {
  uint8_t ch;
  uint8_t frames;
  uint8_t loop;
  uint8_t iteration;
};

struct priv_meteorswitch {
  uint8_t  ch;
  uint16_t freq;
  uint8_t  vol;
};

struct priv_pitchbend_loop {
  uint8_t  ch;
  uint16_t cur_freq;
};

struct priv_wrench_on_pipe {
  uint8_t ch;
  uint8_t frame;
  uint8_t iteration;
};

struct priv_mars_orb {
  uint8_t        ch1;
  uint8_t        ch2;
  int8_t __huge *data;
  uint16_t       freq;
  int8_t         freq_step;
  uint8_t        iteration;
};

struct priv_depressurize_hostel {
  int8_t __huge *data;
  uint8_t        ch;
  uint8_t        vol;
  uint8_t        num_iterations;
};

struct priv_projector_motor {
  uint8_t  ch;
  uint16_t freq;
};

struct priv_yellow_crystal {
  uint8_t  ch1;
  uint8_t  ch2;
  uint16_t freq;
  uint8_t  iteration;
};

struct music_channel_state {
  int8_t   __far  *dataptr_i;
  int8_t   __far  *dataptr;
  uint16_t __far  *volbase;
  uint8_t          volptr;
  uint16_t         dur;
  uint16_t         ticks;
};

struct priv_music {
  struct music_params *params;
  struct music_channel_state ch[4];
  int8_t __far *data;
};

struct sound_slot {
  union {
    struct priv_sample sample;
    struct priv_dual_sample_timed_loop dual_sample_timed_loop;
    struct priv_fade_out_loop fade_out_loop;
    struct priv_alarm alarm;
    struct priv_ding ding;
    struct priv_tentacle tentacle;
    struct priv_explosion explosion;
    struct priv_old_record old_record;
    struct priv_phone phone;
    struct priv_typewriter typewriter;
    struct priv_meteorswitch meteorswitch;
    struct priv_pitchbend_loop pitchbend_loop;
    struct priv_wrench_on_pipe wrench_on_pipe;
    struct priv_mars_orb mars_orb;
    struct priv_projector_motor projector_motor;
    struct priv_depressurize_hostel depressurize_hostel;
    struct priv_yellow_crystal yellow_crystal;
  };
  
  uint8_t id;
  uint8_t type;
  uint8_t finished;
  
  struct sound_params *params;

  void (*update)(void);
} sound_slots[NUM_SOUND_SLOTS];

static struct priv_music music_state;
static struct channel_config update_cfg;
static uint8_t channel_use[4] = {0xff, 0xff, 0xff, 0xff};
static uint8_t sound_triggers[NUM_SOUND_SLOTS];
static const uint8_t typewriter_durations_46[] = {0x0f, 0x0b, 0x04, 0x0f, 0x1e, 0x0f, 0x66, 0x00};
static const uint8_t typewriter_durations_66[] = {0x20, 0x41, 0x04, 0x21, 0x08, 0x10, 0x13, 0x07, 0x00};
static const uint8_t typewriter_durations_79[] = {0x14, 0x11, 0x00};
struct sound_params sounds[119] = {
  [2]   = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0078), .vol = 0x28, .loop = 0}}, // cat clock
  [3]   = {.type = SOUND_TYPE_DING, .sample = {.timer = DMA_TIMER(0x012c), .vol = 1, .loop = 1}, .ding = {.fade_in_step = 8, .fade_out_step = 4}},
  [4]   = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01f4), .vol = 0x3f, .loop = 0}},
  [5]   = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0168), .vol = 0x3f, .loop = 0}},
  [6]   = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x007f), .vol = 0x32, .loop = 0}}, // footsteps
  [7]   = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x007f), .vol = 0x1e, .loop = 0}},
  [8]   = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x007f), .vol = 0x1e, .loop = 0}},
  [9]   = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x023c), .vol = 0x14, .loop = 0}},
  [10]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01ac), .vol = 0x3f, .loop = 0}},
  [11]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01ac), .vol = 0x3f, .loop = 0}},
  [12]  = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x012c), .vol= 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x0149), .vol2 = 0x3f, .frames = 0x001e}},
  [13]  = {.type = SOUND_TYPE_PHONE, .sample = {.timer = DMA_TIMER(0x007c), .loop = 1, .vol = 0x3f}, .phone = {.freq = 0x007c}}, // phone ring 1
  [14]  = {.type = SOUND_TYPE_PHONE, .sample = {.timer = DMA_TIMER(0x00be), .loop = 1, .vol = 0x37}, .phone = {.freq = 0x00be}}, // phone ring 2
  [15]  = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x007c), .vol= 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x007b), .vol2 = 0x3f, .frames = 0x001e}},
  [16]  = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x00f8), .vol= 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x00f7), .vol2 = 0x3f, .frames = 0x000a}},
  [17]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x016e), .vol = 0x3f, .loop = 1, .loop_offset = 0}},
  [18]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0594), .vol = 0x3f, .loop = 1, .loop_offset = 0}},
  [19]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x012c), .vol = 0x3f, .loop = 1, .loop_offset = 7124}},
  [20]  = {.type = SOUND_TYPE_DING, .sample = {.timer = DMA_TIMER(0x00c8), .vol = 1, .loop = 1}, .ding = {.fade_in_step = 16, .fade_out_step = 2}},
  [21]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x012c), .vol = 0x32, .loop = 0}},
  [22]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0258), .vol = 0x32, .loop = 0}},
  [23]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x017c), .vol = 0x39, .loop = 0}},
  [24]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01fc), .vol = 0x3f, .loop = 0}},
  [25]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01f4), .vol = 0x3f, .loop = 0}},
  [26]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01ac), .vol = 0x3f, .loop = 0}},
  [27]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x017c), .vol = 0x3f, .loop = 0}},
  [28]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01c2), .vol = 0x1e, .loop = 1, .loop_offset = 0}},
  [29]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01cb), .vol = 0x3f, .loop = 0}},
  [30]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x012a), .vol = 0x3f, .loop = 0}},
  [31]  = {.type = SOUND_TYPE_OLD_RECORD, .sample = {.timer = DMA_TIMER(0x00c8), .vol = 0x3f, .loop = 1}},
  [32]  = {.type = SOUND_TYPE_MARS_ORB, .sample = {.timer = DMA_TIMER(0x00c8), .vol = 0x3f, .loop = 1}},
  // [33] is music
  [34]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x00c8), .vol = 0x32, .loop = 0}},
  [35]  = {.type = SOUND_TYPE_WRENCH_ON_PIPE, .sample = {.timer = DMA_TIMER(0x0080), .vol = 0x3f}},
  [36]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x012e), .vol = 0x3f, .loop = 0}},
  [37]  = {.type = SOUND_TYPE_FADE_OUT_LOOP, .sample = {.timer = DMA_TIMER(0x01f4), .vol = 0x3f, .loop = 1}},
  [38]  = {.type = SOUND_TYPE_DING, .sample = {.timer = DMA_TIMER(0x012c), .vol = 1, .loop = 1}, .ding = {.fade_in_step = 8, .fade_out_step = 4}}, // this is the same sound as #3, just on the other disk to prevent disk swap
  [39]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01f4), .vol = 0x3f, .loop = 0}},
  [40]  = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x0080), .vol = 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x0090), .vol2 = 0x3b, .frames = 0x0000}},
  [41]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0168), .vol = 0x3c, .loop = 1}},
  [42]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x012c), .vol = 0x3f, .loop = 1}},
  [43]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x016e), .vol = 0x3f, .loop = 0}},
  [44]  = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x007c), .vol = 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x007b), .vol2 = 0x3f, .frames = 0x000a}},
  [45]  = {.type = SOUND_TYPE_ALARM, .sample = {.timer = DMA_TIMER(0x00fa), .vol = 0x3f, .loop = 1}},
  [46]  = {.type = SOUND_TYPE_TYPEWRITER, .sample = {.timer = DMA_TIMER(0x00be), .vol = 0x3f}, .typewriter = {.loop = 0, .durations = typewriter_durations_46}},
  [47]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0168), .vol = 0x3f, .loop = 0}},
  [48]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01f8), .vol = 0x3f, .loop = 0}},
  // [49] is music
  [50]  = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x023d), .vol = 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x0224), .vol2 = 0x3f, .frames = 0x0000}},
  [51]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0168), .vol = 0x3f, .loop = 0}},
  [52]  = {.type = SOUND_TYPE_PROJECTOR_MOTOR, .sample = {.timer = DMA_TIMER(0x0312), .vol = 0x3f}},
  [53]  = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x0080), .vol = 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x0090), .vol2 = 0x3f, .frames = 0x0168}},
  [54]  = {.type = SOUND_TYPE_DEPRESSURIZE_HOSTEL, .sample = {.timer = DMA_TIMER(0x01f4), .vol = 0x3f, .loop = 1}},
  [55]  = {.type = SOUND_TYPE_PITCHBEND_LOOP, .sample = {.timer = DMA_TIMER(0x03e8), .vol = 0x3f, .loop = 1}, .pitchbend_loop = {.freq_end = 0x00c8, .step = 3}},
  [56]  = {.type = SOUND_TYPE_METEORSWITCH, .sample = {.timer = DMA_TIMER(0x00c8), .vol = 0x3f, .loop = 1}}, // meteor room switch
  [57]  = {.type = SOUND_TYPE_PITCHBEND_LOOP, .sample = {.timer = DMA_TIMER(0x03e8), .vol = 0x3f, .loop = 1}, .pitchbend_loop = {.freq_end = 0x0190, .step = 5}},
  [58]  = {.type = SOUND_TYPE_EXPLOSION, .sample = {.timer = DMA_TIMER(0x0190), .vol = 0x3f, .loop = 1}},
  [59]  = {.type = SOUND_TYPE_TENTACLE, .sample = {.timer = DMA_TIMER(0x007c), .vol = 0x3f, .loop = 1}, .tentacle = {.step = 1}}, // record with tentacle mating call
  [60]  = {.type = SOUND_TYPE_TENTACLE, .sample = {.timer = DMA_TIMER(0x007c), .vol = 0x3f, .loop = 1}, .tentacle = {.step = 7}},
  [61]  = {.type = SOUND_TYPE_YELLOW_CRYSTAL, .sample = {.timer = DMA_TIMER(0x01f4), .vol = 0x3f, .loop = 1}, .yellow_crystal = {.freq_start = 0x01f4, .freq_step = 4}},
  [62]  = {.type = SOUND_TYPE_YELLOW_CRYSTAL, .sample = {.timer = DMA_TIMER(0x0080), .vol = 0x3f, .loop = 1}, .yellow_crystal = {.freq_start = 0x0080, .freq_step = -4}},
  [63]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0140), .vol = 0x32, .loop = 0}}, // window shades open
  [64]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0190), .vol = 0x32, .loop = 0}}, // window shades close
  [65]  = {.type = SOUND_TYPE_PITCHBEND_LOOP, .sample = {.timer = DMA_TIMER(0x03e8), .vol = 0x3f, .loop = 1}, .pitchbend_loop = {.freq_end = 0x00c8, .step = 3}},
  [66]  = {.type = SOUND_TYPE_TYPEWRITER, .sample = {.timer = DMA_TIMER(0x023c), .vol = 0x3f}, .typewriter = {.loop = 1, .durations = typewriter_durations_66}},
  [67]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x023d), .vol = 0x3f, .loop = 0}},
  [68]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01fc), .vol = 0x1e, .loop = 1}},
  [69]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0078), .vol = 0x3f, .loop = 0}},
  [78]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x02bc), .vol = 0x3f, .loop = 0}},
  [79]  = {.type = SOUND_TYPE_TYPEWRITER, .sample = {.timer = DMA_TIMER(0x023c), .vol = 0x3c}, .typewriter = {.loop = 0, .durations = typewriter_durations_79}},
  [81]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0478), .vol = 0x3f, .loop = 0}},
  [88]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x06a4), .vol = 0x3f, .loop = 1}},
  [89]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x02a8), .vol = 0x3f, .loop = 0}},
  [90]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x017c), .vol = 0x3f, .loop = 0}},
  [91]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x015e), .vol = 0x3f, .loop = 0}},
  [92]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0140), .vol = 0x3f, .loop = 0}},
  [93]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x0100), .vol = 0x3f, .loop = 0}},
  [94]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x00f0), .vol = 0x3f, .loop = 0}},
  [97]  = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x00e1), .vol = 0x3f, .loop = 0}},
  [100] = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x016e), .vol = 0x3f, .loop = 1, .loop_offset = 4120}},
  [103] = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x007c), .vol = 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x007b), .vol2 = 0x3f, .frames = 0x000a}},
  [106] = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x025b), .vol = 0x3f, .loop = 0}},
  [107] = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x04e2), .vol = 0x3f, .loop = 0}},
  [108] = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x044c), .vol = 0x3f, .loop = 0}},
  [113] = {.type = SOUND_TYPE_FADE_OUT_LOOP, .sample = {.timer = DMA_TIMER(0x0228), .vol = 0x3f, .loop = 1}},
  [115] = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x00f8), .vol = 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x00f7), .vol2 = 0x3f, .frames = 0x000a}},
  [116] = {.type = SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP, .sample = {.timer = DMA_TIMER(0x023d), .vol = 0x3f, .loop = 1}, .dual_sample_timed_loop = {.timer2 = DMA_TIMER(0x0224), .vol2 = 0x3f, .frames = 0x0000}},
  [117] = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x017c), .vol = 0x3f, .loop = 0}},
  [118] = {.type = SOUND_TYPE_SAMPLE, .sample = {.timer = DMA_TIMER(0x01cb), .vol = 0x3f, .loop = 0}},
};

struct music_params music[NUM_MUSIC] = {
  {.music_id = 33, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 49, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 85, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 87, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 95, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 96, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 112, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 114, .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0}
};


#pragma clang section bss="zzpage"

// parameters for start functions (used outside of irq context)
struct sound_slot * __attribute__((zpage)) start_slot;
struct sound_params * __attribute__((zpage)) start_params;
struct channel_config __attribute__((zpage)) start_cfg;

// parameters for update functions (used in irq context)
struct sound_slot * __attribute__((zpage)) update_slot;
struct sound_params * __attribute__((zpage)) update_params;


// private functions
static void play(uint8_t sound_id);
static void stop(uint8_t sound_id);
static void play_music(uint8_t music_id);
static void stop_music(void);
static void stop_all(void);
static uint8_t is_playing(uint8_t sound_id);
static uint8_t get_free_sound_slot(void);
static uint8_t get_free_channel(void);
static void stop_slot(struct sound_slot *slot);
static uint16_t read_be16(void __far *ptr);
static uint16_t freq_to_timer(uint16_t freq);
static void set_ch_freq(uint8_t ch, uint16_t freq);
static uint8_t alloc_and_start_channel(struct channel_config *cfg);
static void start_channel(uint8_t ch, struct channel_config *cfg);
static void restart_channel(uint8_t ch);
static void stop_channel(uint8_t ch);
static void set_channel_vol_and_pan(uint8_t ch, uint8_t vol, uint8_t pan_left);
static void start_sample(void);
static void update_sample(void);
static void start_dual_sample_timed_loop(void);
static void update_dual_sample_timed_loop(void);
static void start_fade_out_loop(void);
static void update_fade_out_loop(void);
static void start_music(uint8_t slot_id, int8_t __huge *data, struct music_params *params);
static void update_music(void);
static void start_alarm(void);
static void update_alarm(void);
static void start_ding(void);
static void update_ding(void);
static void start_tentacle(void);
static void update_tentacle(void);
static void start_explosion(void);
static void update_explosion(void);
static void start_old_record(void);
static void update_old_record(void);
static void start_phone(void);
static void update_phone(void);
static void start_typewriter(void);
static void update_typewriter(void);
static void start_meteorswitch(void);
static void update_meteorswitch(void);
static void start_pitchbend_loop(void);
static void update_pitchbend_loop(void);
static void start_wrench_on_pipe(void);
static void update_wrench_on_pipe(void);
static void start_mars_orb(void);
static void update_mars_orb(void);
static void start_projector_motor(void);
static void update_projector_motor(void);
static void start_depressurize_hostel(void);
static void update_depressurize_hostel(void);
static void start_yellow_crystal(void);
static void update_yellow_crystal(void);
static void print_slots(void);

/**
  * @defgroup sound_init Sound Init Functions
  * @{
  */
#pragma clang section text="code_init" data="data_init" rodata="cdata_init" bss="bss_init"
void sound_init(void)
{
  for (uint8_t ch = 0; ch < 4; ++ch) {
    DMA.aud_ch[ch].ctrl = 0;
    DMA.aud_ch_pan_vol[ch] = 0;
  }

  DMA.aud_ctrl |= 0x90; // Enable audio, set NOMIX
}

/// @} // sound_init

/**
  * @defgroup sound_public Sound Public Functions
  * @{
  */
#pragma clang section text="code_main" data="data_main" rodata="cdata_main" bss="zdata"
void sound_play(uint8_t sound_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SOUND
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i) {
    if (!sound_triggers[i]) {
      sound_triggers[i] = sound_id;
      // we do a first res_provide() for each sound to avoid loading latency in sound_handle_play_triggers() later
      res_provide(RES_TYPE_SOUND, sound_id, 0);
      return;
    }
  }
}

void sound_stop(uint8_t sound_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SOUND
  stop(sound_id);
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i) {
    if (sound_triggers[i] == sound_id) {
      sound_triggers[i] = 0;
    }
  }
}

void sound_play_music(uint8_t music_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SOUND
  play_music(music_id);
}

void sound_stop_music(void)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SOUND
  stop_music();
}

uint8_t sound_is_playing(uint8_t sound_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SOUND
  return is_playing(sound_id);
}

void sound_handle_play_triggers(void)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SOUND
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i) {
    if (sound_triggers[i]) {
      play(sound_triggers[i]);
      sound_triggers[i] = 0;
    }
  }
}

#pragma clang section text="code_sound_mod" data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"
void sound_reset(void)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->type != SOUND_TYPE_NONE) {
      stop_slot(&sound_slots[i]);
    }
    sound_triggers[i] = 0;
  }
}

uint8_t sound_is_music_id(uint8_t sound_id)
{
  for (uint8_t i = 0; i < NUM_MUSIC; ++i) {
    if (music[i].music_id == sound_id) {
      return 1;
    }
  }
  return 0;
}

void sound_stop_finished_slots(void)
{
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i) {
    if (sound_slots[i].finished) {
      // debug_out("stop finished slot %d id %d", i, sound_slots[i].id);
      stop_slot(&sound_slots[i]);
    }
  }
}

void sound_process(void)
{
  update_slot = &sound_slots[0];
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++update_slot) {
    if (update_slot->type != SOUND_TYPE_NONE && !update_slot->finished) {
      update_params = update_slot->params;
      update_slot->update();
    }
  }
}

/// @} // sound_public

/**
  * @defgroup sound_private Sound Private Functions
  * @{
  */
#pragma clang section text="code_sound_mod" data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"
static void play(uint8_t sound_id)
{
  debug_out("sound play %d", sound_id);
  if (sounds[sound_id].type == SOUND_TYPE_NONE) {
    fatal_error(ERR_UNIMPLEMENTED_SOUND);
  }
  if (sound_is_music_id(sound_id)) {
    fatal_error(ERR_PLAYING_MUSIC_AS_SFX);
  }

  uint8_t slot = get_free_sound_slot();
  if (slot == 0xff) {
    return;
  }

  start_slot   = &sound_slots[slot];
  start_params = &sounds[sound_id];

  start_slot->id       = sound_id;
  start_slot->finished = 0;
  start_slot->params   = start_params;

  // stop all already running instances of this sound
  // do this before we allocate the resource as stopping will dectivate/deallocate it
  stop(sound_id);

  // Load sound resource and get 32 bit pointer to it
  uint8_t res_page = res_provide(RES_TYPE_SOUND, sound_id, 0);
  res_activate_slot(res_page);
  __auto_type data = (struct sound_header __far *)res_get_huge_ptr(res_page);

  // Determine offset in the resource where actual sample data begins
  uint16_t sample_offset = BYTE_SWAP16(data->code_size) + sizeof(struct sound_header);

  start_cfg.sound_id    = sound_id;
  start_cfg.data        = (int8_t __huge *)(data) + sample_offset;
  start_cfg.size        = BYTE_SWAP16(data->sample_size);
  start_cfg.timer       = start_params->sample.timer;
  start_cfg.vol         = start_params->sample.vol;
  start_cfg.flags       = start_params->sample.loop ? ADMA_CHLOOP_MASK : 0;
  start_cfg.loop_offset = start_params->sample.loop_offset;
  start_cfg.pan         = PAN_CENTER;

  switch (start_slot->params->type) {
    case SOUND_TYPE_SAMPLE:
      start_sample();
      break;
    case SOUND_TYPE_DUAL_SAMPLE_TIMED_LOOP:
      start_dual_sample_timed_loop();
      break;
    case SOUND_TYPE_FADE_OUT_LOOP:
      start_fade_out_loop();
      break;
    case SOUND_TYPE_PITCHBEND_LOOP:
      start_pitchbend_loop();
      break;
    case SOUND_TYPE_ALARM:
      start_alarm();
      break;
    case SOUND_TYPE_DING:
      start_ding();
      break;
    case SOUND_TYPE_TENTACLE:
      start_tentacle();
      break;
    case SOUND_TYPE_EXPLOSION:
      start_explosion();
      break;
    case SOUND_TYPE_OLD_RECORD:
      start_old_record();
      break;
    case SOUND_TYPE_PHONE:
      start_phone();
      break;
    case SOUND_TYPE_TYPEWRITER:
      start_typewriter();
      break;
  //   case SOUND_TYPE_LABATMO:
  //     start_labatmo();
  //     break;
    case SOUND_TYPE_METEORSWITCH:
      start_meteorswitch();
      break;
    case SOUND_TYPE_WRENCH_ON_PIPE:
      start_wrench_on_pipe();
      break;
    case SOUND_TYPE_MARS_ORB:
      start_mars_orb();
      break;
    case SOUND_TYPE_PROJECTOR_MOTOR:
      start_projector_motor();
      break;
    case SOUND_TYPE_DEPRESSURIZE_HOSTEL:
      start_depressurize_hostel();
      break;
    case SOUND_TYPE_YELLOW_CRYSTAL:
      start_yellow_crystal();
      break;
  }

  // setting the type will enable updates from within the irq, so we only set it once everything else is done
  start_slot->type = start_slot->params->type;
}

static void stop(uint8_t sound_id)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->type != SOUND_TYPE_NONE && slot->id == sound_id) {
      stop_slot(slot);
    }
  }
}

static void play_music(uint8_t music_id)
{
  debug_out("music play %d", music_id);

  struct music_params *params;
  uint8_t i;
  for (i = 0; i < NUM_MUSIC; ++i) {
    if (music[i].music_id == music_id) {
      params = &music[i];
      break;
    }
  }
  if (i == NUM_MUSIC) {
    fatal_error(ERR_UNDEFINED_MUSIC);
  }

  uint8_t slot = get_free_sound_slot();
  if (slot == 0xff) {
    return;
  }

  sound_slots[slot].id       = music_id;
  sound_slots[slot].finished = 0;

  res_provide_music(music_id);
  __auto_type data = (int8_t __huge *)MUSIC_DATA;
  start_music(slot, data, params);
}

static void stop_music(void)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->type == SOUND_TYPE_MUSIC) {
      stop_slot(slot);
    }
  }
}

static void stop_all(void)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->type != SOUND_TYPE_NONE && slot->id != 0) {
      stop_slot(slot);
    }
  }
}

static uint8_t is_playing(uint8_t sound_id)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->type != SOUND_TYPE_NONE && slot->id == sound_id) {
      return 1;
    }
  }
  return 0;
}

static uint8_t get_free_sound_slot(void)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->id == 0) {
      return i;
    }
  }
  return 0xff;
}

static uint8_t get_free_channel(void)
{
  for (uint8_t ch = 0; ch < 4; ++ch) {
    if (channel_use[ch] == 0xff) {
      return ch;
    }
  }
  return 0xff;
}

static void stop_slot(struct sound_slot *slot)
{
  // debug_out("stop slot sound id %d", slot->id);
  if (slot->type == SOUND_TYPE_NONE) {
    fatal_error(ERR_STOPPING_EMPTY_SOUND_SLOT);
  }
  uint8_t is_music = slot->type == SOUND_TYPE_MUSIC;
  slot->type       = SOUND_TYPE_NONE; // will prevent irq from calling update()
  for (uint8_t i = 0; i < 4; ++i) {
    if (channel_use[i] == slot->id) {
      stop_channel(i);
      channel_use[i] = 0xff;
    }
  }
  if (!is_music) {
    res_deactivate(RES_TYPE_SOUND, slot->id, 0);
  }
  slot->id       = 0;
  slot->finished = 0;
  //print_slots();
}

static uint16_t read_be16(void __far *ptr)
{
  uint8_t __far *p8 = ptr;
  uint8_t msb = p8[0];
  uint8_t lsb = p8[1];
  return (msb << 8) | lsb;
}

static uint16_t freq_to_timer(uint16_t freq)
{
  static const uint32_t base = (uint32_t)(3579545ULL * 16777215ULL / 40500000ULL);
  *(volatile uint32_t *)0xd770 = base;
  *(volatile uint32_t *)0xd774 = freq;
  while (PEEK(0xd70f) & 0x80) continue;
  return *(volatile uint16_t *)0xd76c;
}

static void set_ch_freq(uint8_t ch, uint16_t freq)
{
  if (ch >= 4) {
    return;
  }
  DMA.aud_ch[ch].freq.lsb16 = freq_to_timer(freq);
}

static uint8_t alloc_and_start_channel(struct channel_config *cfg)
{
  uint8_t ch = get_free_channel();
  if (ch != 0xff) {
    channel_use[ch] = cfg->sound_id;
    start_channel(ch, cfg);
    //debug_out("start channel %d base %lx, size %d, timer %d, vol %d, flags %02x taddr %x\n", ch, (uint32_t)data, size, timer, vol, flags, DMA.aud_ch[ch].top_addr);
  }
  return ch;
}

static void start_channel(uint8_t ch, struct channel_config *cfg)
{
  if (ch >= 4) {
    return;
  }

  // we re-enable audio again each time a channel is started, because the user could enter the FREEZER at any time which will always
  // disable audio DMA again...
  DMA.aud_ctrl |= 0x90;

  __auto_type data = cfg->data;
  __auto_type loop_address = data;
  if (cfg->flags & ADMA_CHLOOP_MASK) {
    loop_address += cfg->loop_offset;
  }

  //debug_out("loop sample %lx, %lx, %lx, %d", (uint32_t)data, (uint32_t)loop_address, (uint32_t)(data+size), loop_offset);

  stop_channel(ch);
  __auto_type dma_ch = &DMA.aud_ch[ch];
  dma_ch->freq.lsb16          = cfg->timer;
  dma_ch->freq.msb            = 0;
  dma_ch->base_addr.addr16    = LSB16(loop_address);
  dma_ch->base_addr.bank      = BANK(loop_address);
  dma_ch->current_addr.addr16 = LSB16(data);
  dma_ch->current_addr.bank   = BANK(data);
  dma_ch->top_addr            = LSB16(data) + cfg->size - 1;

  set_channel_vol_and_pan(ch, cfg->vol, cfg->pan);

  dma_ch->ctrl                = ADMA_CHEN_MASK | ADMA_SBITS_8 | cfg->flags;

  //debug_out("start channel looped %d base %lx, loop_offset %d, size %d, timer %d, vol %d, taddr %x\n", ch, (uint32_t)data, loop_offset, size, timer, vol, DMA.aud_ch[ch].top_addr);
}

static void restart_channel(uint8_t ch)
{
  if (ch >= 4) {
    return;
  }
  __auto_type dma_ch = &DMA.aud_ch[ch];

  uint8_t flags = dma_ch->ctrl & ADMA_CHLOOP_MASK;
  dma_ch->ctrl = 0;
  dma_ch->current_addr.addr16 = dma_ch->base_addr.addr16;
  dma_ch->current_addr.bank   = dma_ch->base_addr.bank;
  dma_ch->ctrl = ADMA_CHEN_MASK | ADMA_SBITS_8 | flags;
}

static void stop_channel(uint8_t ch)
{
  if (ch >= 4) {
    return;
  }
  // we don't set ctrl to 0 but just disable the ENABLE flag, because we want to keep the other settings
  // (to be able to easily restart the channel without complete reconfiguring, see restart_channel())
  DMA.aud_ch[ch].ctrl &= ~ADMA_CHEN_MASK;
}

static void set_channel_vol_and_pan(uint8_t ch, uint8_t vol, uint8_t pan)
{
  if (ch >= 4) {
    return;
  }
  __auto_type dma_ch = &DMA.aud_ch[ch];
  if (pan == PAN_CENTER) {
    DMA.aud_ch_pan_vol[ch] = vol;
    dma_ch->volume  = vol;
  }
  else if ((ch < 2 && pan == PAN_LEFT) || (ch >= 2 && pan == PAN_RIGHT)) {
    DMA.aud_ch_pan_vol[ch] = 0;
    dma_ch->volume  = vol;
  }
  else {
    DMA.aud_ch_pan_vol[ch] = vol;
    dma_ch->volume  = 0;
  }
}

static void start_sample(void)
{
  start_slot->update = update_sample;

  //debug_out("start sample %d, %d, %d\n", slot_id, size, params->sample.timer);
  start_slot->sample.ch = alloc_and_start_channel(&start_cfg);
  //debug_out("playing ch %d", priv->ch)
}

static void update_sample(void)
{
  uint8_t ch = update_slot->sample.ch;
  if (ch >= 4 || DMA.aud_ch[ch].ctrl & ADMA_CHSTP_MASK) {
    update_slot->finished = 1;
  }
}

static void start_dual_sample_timed_loop(void)
{
  __auto_type priv = &start_slot->dual_sample_timed_loop;

  start_slot->update = update_dual_sample_timed_loop;

  priv->num_frames = start_params->dual_sample_timed_loop.frames;
  
  start_cfg.pan = PAN_LEFT;
  priv->ch1     = alloc_and_start_channel(&start_cfg);

  start_cfg.timer = start_params->dual_sample_timed_loop.timer2;
  start_cfg.vol   = start_params->dual_sample_timed_loop.vol2;
  start_cfg.pan   = PAN_RIGHT;
  priv->ch2       = alloc_and_start_channel(&start_cfg);
}

static void update_dual_sample_timed_loop(void)
{
  __auto_type priv = &update_slot->dual_sample_timed_loop;

  uint8_t num_frames = priv->num_frames;
  if (num_frames > 0) {
    --num_frames;
    if (num_frames == 0) {
      stop_channel(priv->ch1);
      stop_channel(priv->ch2);
      update_slot->finished = 1;
    }
  }
  priv->num_frames = num_frames;
}

static void start_fade_out_loop(void)
{
  __auto_type priv = &start_slot->fade_out_loop;

  start_slot->update  = update_fade_out_loop;

  // We take the volume times four which will have an effective decrease of the volume every four frames
  priv->vol = start_cfg.vol << 2;

  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_fade_out_loop(void)
{
  __auto_type priv = &update_slot->fade_out_loop;

  if (!--priv->vol) {
    update_slot->finished = 1;
    return;
  }
  // correct the volume when applying, we want to decrease vol by one every four frames.
  set_channel_vol_and_pan(priv->ch, priv->vol >> 2, PAN_CENTER);
}

static void start_music(uint8_t slot_id, int8_t __huge *data, struct music_params *params)
{
  __auto_type slot = &sound_slots[slot_id];

  // music playback is exclusive, so stop all other sounds
  stop_all();

  slot->update     = update_music;

  music_state.params          = params;
  music_state.data            = FAR_I8_PTR(data);
  music_state.ch[0].dataptr_i = FAR_I8_PTR(data) + params->chan1off;
  music_state.ch[1].dataptr_i = FAR_I8_PTR(data) + params->chan2off;
  music_state.ch[2].dataptr_i = FAR_I8_PTR(data) + params->chan3off;
  music_state.ch[3].dataptr_i = FAR_I8_PTR(data) + params->chan4off;
  for (uint8_t i = 0; i < 4; ++i) {
    __auto_type chan = &music_state.ch[i];
    chan->dataptr = chan->dataptr_i;
    chan->volbase = 0;
    chan->volptr  = 0;
    chan->dur     = 0;
    chan->ticks   = 0;
  }

  // pre-allocating all four DMA channels for music playback (although we are not yet starting any samples in this function)
  for (uint8_t i = 0; i < 4; ++i) {
    channel_use[i] = slot->id;
  }

  // setting the type will enable updates from within the irq, so we only set it once everything else is done
  slot->type = SOUND_TYPE_MUSIC;
}

static void update_music(void)
{
  uint8_t channels_finished = 0;

  for (uint8_t i = 0; i < 4; ++i) {
    __auto_type chan = &music_state.ch[i];
    update_cfg.pan = (i & 1) ? PAN_LEFT : PAN_RIGHT;

    if (chan->dur) {
      if (!--chan->dur) {
        stop_channel(i);
      }
      else {
        uint8_t vol = READ_BE16_LSB(chan->volbase + chan->volptr);
        set_channel_vol_and_pan(i, vol, update_cfg.pan);

        if (++chan->volptr == 0) {
          stop_channel(i);
          chan->dur = 0;
        }
      }
    }

    if (!chan->dataptr) {
      ++channels_finished;
      continue;
    }

    if (read_be16(chan->dataptr) <= chan->ticks) {
      uint16_t freq = read_be16(chan->dataptr + 2);
      if (freq == 0xffff) {
        if (music_state.params->loop) {
          chan->dataptr = chan->dataptr_i;
          chan->ticks   = 0;
          if (read_be16(chan->dataptr) > 0) {
            ++chan->ticks;
            continue;
          }
          freq = read_be16(chan->dataptr + 2);
        }
        else {
          chan->dataptr = NULL;
          ++channels_finished;
          continue;
        }
      }

      update_cfg.timer    = freq_to_timer(freq);
      uint16_t inst       = read_be16(chan->dataptr + 8);
      __auto_type instptr = music_state.data + music_state.params->instoff + (inst << 5);
      chan->volbase       = (uint16_t __far *)(music_state.data + music_state.params->voloff + (read_be16(instptr) << 9));
      chan->volptr        = 0;
      uint8_t ch          = U8(read_be16(chan->dataptr + 6)) & U8(0x03);
      /*debug_out("got ch %u, exp %u", ch, i);
      if (ch != i) {
        fatal_error(ERR_MUSIC_CHANNEL_MISMATCH);
      }*/
      if (chan->dur) {
        stop_channel(i);
      }
      chan->dur = read_be16(chan->dataptr + 4);
      
      update_cfg.vol = READ_BE16_LSB(chan->volbase + chan->volptr);
      ++chan->volptr;

      uint16_t offset = read_be16(instptr + 0x14);
      update_cfg.size = read_be16(instptr + 0x18);

      update_cfg.data        = HUGE_I8_PTR(music_state.data) + music_state.params->sampoff + offset;
      update_cfg.flags       = 0;
      update_cfg.loop_offset = 0;

      start_channel(i, &update_cfg);

      chan->dataptr += 16;
    }
    ++chan->ticks;
  }

  if (channels_finished == 4) {
    update_slot->finished = 1;
  }
}

static void start_alarm(void)
{
  __auto_type priv = &start_slot->alarm;

  start_slot->update = update_alarm;
  
  priv->freq1 = 0x00fa;
  priv->step1 = -10;
  priv->freq2 = 0x0060;

  start_cfg.size = 32;
  start_cfg.pan  = PAN_LEFT;

  priv->ch1 = alloc_and_start_channel(&start_cfg);

  start_cfg.data += 28;
  start_cfg.size  = 40;
  start_cfg.timer = DMA_TIMER(0x0060);
  start_cfg.vol   = 0x23;
  start_cfg.pan   = PAN_RIGHT;

  priv->ch2 = alloc_and_start_channel(&start_cfg);

  priv->int_ctr = 0;
}

static void update_alarm(void)
{
  __auto_type priv = &update_slot->alarm;

  // freq1
  const uint16_t freq1_min = 0x00aa;
  const uint16_t freq1_max = 0x00fa;
  priv->freq1 += priv->step1;
  if (priv->freq1 <= freq1_min) {
    priv->freq1 = freq1_min;
    priv->step1 = -priv->step1;
  }
  else if (priv->freq1 >= freq1_max) {
    priv->freq1 = freq1_max;
    priv->step1 = -priv->step1;
  }
  set_ch_freq(priv->ch1, priv->freq1);

  // freq2 is updated every 9th frame
  if (++priv->int_ctr == 9) {
    priv->int_ctr = 0;
    if (priv->freq2 == 0xffff) {
      priv->freq2 = 0x0060;
    }
    else {
      priv->freq2 = 0xffff;
    }
    set_ch_freq(priv->ch2, priv->freq2);
  }
}

static void start_ding(void)
{
  __auto_type priv = &start_slot->ding;

  priv->fade_in_step  = start_params->ding.fade_in_step;
  priv->fade_out_step = start_params->ding.fade_out_step;

  start_slot->update = update_ding;
  
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_ding(void)
{
  __auto_type priv = &update_slot->ding;

  uint8_t step = priv->fade_in_step;
  int8_t  vol  = priv->vol;

  if (step) {
    vol += step;
    if (vol > 0x3f) {
      vol = 0x3f;
      priv->fade_in_step = 0;
    }
  }
  else {
    step = priv->fade_out_step;
    vol -= step;
    if (vol < 1) {
      vol = 0;
      update_slot->finished = 1;
    }
  }

  set_channel_vol_and_pan(priv->ch, vol, PAN_CENTER);
  priv->vol = vol;
}

static void start_tentacle(void)
{
  __auto_type priv = &start_slot->tentacle;
  
  priv->freq = 0x007c;
  priv->step = start_params->tentacle.step;

  start_slot->update = update_tentacle;
  
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_tentacle(void)
{
  __auto_type priv = &update_slot->tentacle;

  uint8_t ch = priv->ch;

  const uint16_t target_freq = 0x016d;

  if (priv->freq > target_freq) {
    int8_t vol = 0x3f - (priv->freq - target_freq);
    if (vol < 1) {
      update_slot->finished = 1;
      return;
    }
    set_channel_vol_and_pan(ch, vol, PAN_CENTER);  
  }
  priv->freq += priv->step;
  set_ch_freq(ch, priv->freq);
}

static void start_explosion(void)
{
  __auto_type priv = &start_slot->explosion;

  priv->freq = 0x0190;
  priv->vol  = 0x3f;

  start_slot->update = update_explosion;
  
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_explosion(void)
{
  __auto_type priv = &update_slot->explosion;

  uint8_t ch    = priv->ch;
  uint16_t freq = priv->freq;
  uint8_t  vol  = priv->vol;

  freq += 2;
  set_ch_freq(ch, freq);

  --vol;
  if (vol == 0) {
    update_slot->finished = 1;
    return;
  }

  priv->freq = freq;
  priv->vol  = vol;

  set_channel_vol_and_pan(ch, vol, PAN_CENTER);
}

static void start_old_record(void)
{
  __auto_type priv = &start_slot->old_record;

  start_slot->update = update_old_record;

  priv->data  = start_cfg.data;
  priv->freq  = 0x00c8;
  priv->step  = 2;
  priv->frame = 1;

  start_cfg.size = 0x0010;
  start_cfg.pan  = PAN_LEFT;
  priv->ch1 = alloc_and_start_channel(&start_cfg);

  start_cfg.timer = DMA_TIMER(0x00cb);
  start_cfg.pan   = PAN_RIGHT;
  priv->ch2 = alloc_and_start_channel(&start_cfg);
}

static void update_old_record(void)
{
  static const uint8_t steps[8] = {0, 2, 2, 3, 4, 8, 15, 2};

  __auto_type priv = &update_slot->old_record;

  uint8_t  ch1   = priv->ch1;
  uint8_t  ch2   = priv->ch2;
  uint16_t freq  = priv->freq;
  uint16_t step  = priv->step;
  uint8_t  frame = priv->frame;

  set_ch_freq(ch1, freq);
  set_ch_freq(ch2, freq + 3);
  freq -= step;
  if (frame == 7) {
    if (freq < 0x37) {
      update_slot->finished = 1;
      return;
    }
  }
  else if (freq < 0x0080) {
    freq = 0x00c8;
    step = steps[++frame];
    if (frame == 7) {
      update_cfg.sound_id    = update_slot->id;
      update_cfg.data        = priv->data + 0x0010;
      update_cfg.size        = 0x0020;
      update_cfg.timer       = freq_to_timer(freq);
      update_cfg.vol         = 0x3f;
      update_cfg.flags       = ADMA_CHLOOP_MASK;
      update_cfg.loop_offset = 0;
      update_cfg.pan         = PAN_LEFT;
      start_channel(ch1, &update_cfg);

      update_cfg.timer       = freq_to_timer(freq + 3);
      update_cfg.pan         = PAN_RIGHT;
      start_channel(ch2, &update_cfg);
    }
  }
  priv->freq  = freq;
  priv->step  = step;
  priv->frame = frame;
}

static void start_phone(void)
{
  __auto_type priv = &start_slot->phone;

  priv->loop   = 0;
  priv->frames = 0;

  start_slot->update = update_phone;
  
  start_cfg.pan = PAN_LEFT;
  priv->ch1 = alloc_and_start_channel(&start_cfg);

  start_cfg.timer = freq_to_timer(start_params->phone.freq - 1);
  start_cfg.pan   = PAN_RIGHT;
  priv->ch2 = alloc_and_start_channel(&start_cfg);
}

static void update_phone(void)
{
  __auto_type priv = &update_slot->phone;

  uint8_t ch1 = priv->ch1;
  uint8_t ch2 = priv->ch2;

  uint8_t loop   = priv->loop;
  uint8_t frames = priv->frames;

  if (loop == 5) {
    stop_channel(ch1);
    stop_channel(ch2);
  }
  else if (loop == 6) {
    loop = 0;
    restart_channel(ch1);
    restart_channel(ch2);
  }
  ++loop;
  ++frames;
  if (frames >= 0x3c) {
    update_slot->finished = 1;
  }
  priv->loop   = loop;
  priv->frames = frames;
}

static void start_typewriter(void)
{
  __auto_type priv = &start_slot->typewriter;

  priv->frames    = start_params->typewriter.durations[0];
  priv->loop      = start_params->typewriter.loop;
  priv->iteration = 0;

  start_slot->update = update_typewriter;
  
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_typewriter(void)
{
  __auto_type priv = &update_slot->typewriter;

  const uint8_t *dur = update_params->typewriter.durations;
  uint8_t frames     = priv->frames;
  uint8_t iteration  = priv->iteration;

  --frames;
  if (!frames) {
    ++iteration;
    frames = dur[iteration];
    if (!frames) {
      if (priv->loop) {
        iteration = 0;
        frames = dur[0];
      }
      else {
        update_slot->finished = 1;
        return;
      }
    }
    restart_channel(priv->ch);
  }

  priv->frames    = frames;
  priv->iteration = iteration;
}

static void start_meteorswitch(void)
{
  __auto_type priv = &start_slot->meteorswitch;

  priv->freq = 0x00c8;
  priv->vol  = 0x3f;

  start_slot->update = update_meteorswitch;
  
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_meteorswitch(void)
{
  __auto_type priv = &update_slot->meteorswitch;

  uint16_t freq = priv->freq;
  uint8_t  vol  = priv->vol;
  ++freq;
  if (!(freq & 3)) {
    --vol;
  }
  if (freq == 0x01c2 || vol == 0) {
    update_slot->finished = 1;
    return;
  }
  uint8_t ch = priv->ch;
  set_ch_freq(ch, freq);
  set_channel_vol_and_pan(ch, vol, PAN_CENTER);
  priv->freq = freq;
  priv->vol  = vol;
}

static void start_pitchbend_loop(void)
{
  __auto_type priv = &start_slot->pitchbend_loop;

  priv->cur_freq = 0x3e8;

  start_slot->update = update_pitchbend_loop;
  
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_pitchbend_loop(void)
{
  __auto_type priv = &update_slot->pitchbend_loop;

  uint16_t cur_freq = priv->cur_freq;
  cur_freq -= update_params->pitchbend_loop.step;

  uint16_t freq_end = update_params->pitchbend_loop.freq_end;
  if (cur_freq < freq_end) {
    cur_freq = freq_end;
  }
  
  set_ch_freq(priv->ch, cur_freq);
  priv->cur_freq = cur_freq;
}

static void start_wrench_on_pipe(void)
{
  __auto_type priv = &start_slot->wrench_on_pipe;

  start_slot->update = update_wrench_on_pipe;

  priv->frame     = 0;
  priv->iteration = 0;

  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_wrench_on_pipe(void)
{
  __auto_type priv = &update_slot->wrench_on_pipe;

  uint8_t frame     = priv->frame;
  uint8_t iteration = priv->iteration;

  ++frame;
  if (frame == 0x28) {
    frame = 0;
    ++iteration;
    if (iteration == 3) {
      update_slot->finished = 1;
      return;
    }
    restart_channel(priv->ch);
  }

  priv->frame     = frame;
  priv->iteration = iteration;
}

static void start_mars_orb(void)
{
  __auto_type priv = &start_slot->mars_orb;

  start_slot->update = update_mars_orb;

  priv->data      = start_cfg.data;
  priv->freq      = 0x00c8;
  priv->freq_step = -4;
  priv->iteration = 0;

  start_cfg.size  = 0x0010;
  start_cfg.pan   = PAN_LEFT;
  priv->ch1 = alloc_and_start_channel(&start_cfg);

  start_cfg.timer = DMA_TIMER(0x00cb);
  start_cfg.pan   = PAN_RIGHT;
  priv->ch2 = alloc_and_start_channel(&start_cfg);
}

static void update_mars_orb(void)
{
  __auto_type priv = &update_slot->mars_orb;

  uint16_t freq      = priv->freq;
  int8_t   freq_step = priv->freq_step;
  uint8_t  iteration = priv->iteration;

  set_ch_freq(priv->ch1, freq);
  set_ch_freq(priv->ch2, freq + 3);

  if (iteration < 6) {
    freq += freq_step;
    if (freq == 0x0080) {
      freq_step = 4;
    }
    else if (freq == 0x00c8) {
      freq_step = -4;
      ++iteration;
    }
  }
  else {
    if (iteration == 6) {
      static struct channel_config cfg = {
        .sound_id = 0,
        .data = 0,
        .size = 0x0010,
        .timer = DMA_TIMER(0x00c8),
        .flags = ADMA_CHLOOP_MASK,
        .vol = 0x3f,
        .pan = PAN_LEFT,
        .loop_offset = 0
      };

      cfg.data  = priv->data + 0x10;
      cfg.timer = DMA_TIMER(0x00c8);
      cfg.pan   = PAN_LEFT;
      start_channel(priv->ch1, &cfg);
      cfg.timer = DMA_TIMER(0x00cb);
      cfg.pan   = PAN_RIGHT;
      start_channel(priv->ch2, &cfg);

      freq = 0x00c6;
      ++iteration;
    }
    else {
      freq -= 2;
      if (freq == 0) {
        update_slot->finished = 1;
      }
    }
  }

  priv->freq      = freq;
  priv->freq_step = freq_step;
  priv->iteration = iteration;
}

static void start_projector_motor(void)
{
  __auto_type priv = &start_slot->projector_motor;

  start_slot->update = update_projector_motor;

  priv->freq = 0x0312;

  start_cfg.pan = PAN_LEFT;
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_projector_motor(void)
{
  __auto_type priv = &update_slot->projector_motor;

  uint8_t  ch   = priv->ch;
  uint16_t freq = priv->freq;

  uint8_t vol = (freq - 0xc8) >> 3;
  if (vol > 0x3f) {
    vol = 0x3f;
  }
  
  set_channel_vol_and_pan(ch, vol, PAN_LEFT);
  set_ch_freq(ch, freq);

  --freq;
  if (freq == 0x0106) {
    update_slot->finished = 1;
    return;
  }

  priv->freq = freq;
}

static void start_depressurize_hostel(void)
{
  __auto_type priv = &start_slot->depressurize_hostel;

  start_slot->update = update_depressurize_hostel;

  priv->data = start_cfg.data;
  priv->vol = 0x3f << 2;
  priv->num_iterations = 0x1a25UL * 0x01f4UL * 60 / 3579545;

  start_cfg.size = 0x1a1b;
  priv->ch = alloc_and_start_channel(&start_cfg);
}

static void update_depressurize_hostel(void)
{
  __auto_type priv = &update_slot->depressurize_hostel;

  uint8_t ch             = priv->ch;
  uint8_t vol            = priv->vol;
  uint8_t num_iterations = priv->num_iterations;

  if (!num_iterations) {
    --vol;
    set_channel_vol_and_pan(ch, vol >> 2, PAN_CENTER);
    if (!vol) {
      update_slot->finished = 1;
    }
  }
  else {
    --num_iterations;
    if (!num_iterations) {
      update_cfg.sound_id = update_slot->id;
      update_cfg.data = priv->data + 0x1d40;
      update_cfg.size = 0x0b80;
      update_cfg.timer = DMA_TIMER(0x01f4);
      update_cfg.vol = vol >> 2;
      update_cfg.flags = ADMA_CHLOOP_MASK;
      update_cfg.loop_offset = 0;
      update_cfg.pan = PAN_CENTER;
      start_channel(ch, &update_cfg);
    }
  }

  priv->vol            = vol;
  priv->num_iterations = num_iterations;
}

static void start_yellow_crystal(void)
{
  __auto_type priv = &start_slot->yellow_crystal;

  start_slot->update = update_yellow_crystal;

  priv->freq      = start_params->yellow_crystal.freq_start;
  priv->iteration = 1;

  start_cfg.pan = PAN_LEFT;
  priv->ch1 = alloc_and_start_channel(&start_cfg);

  start_cfg.vol = 0;
  start_cfg.pan = PAN_RIGHT;
  priv->ch2 = alloc_and_start_channel(&start_cfg);
}

static void update_yellow_crystal(void)
{
  __auto_type priv = &update_slot->yellow_crystal;

  uint8_t  ch1       = priv->ch1;
  uint8_t  ch2       = priv->ch2;
  uint16_t freq      = priv->freq;
  uint8_t  iteration = priv->iteration;
  int8_t   freq_step = update_params->yellow_crystal.freq_step;

  uint16_t new_freq = iteration == 0 ? freq : freq + 16;
  uint16_t new_vol  = (freq_step < 0) ? new_freq - 0x0076 : 0x0200 - new_freq;
  uint8_t vol = (new_vol > 0x3f) ? 0x3f : new_vol;

  if (!iteration) {
    set_ch_freq(ch1, freq);
    set_channel_vol_and_pan(ch1, vol, PAN_LEFT);
  }
  else if(iteration == 1) {
   set_ch_freq(ch2, new_freq);
   set_channel_vol_and_pan(ch2, vol, PAN_RIGHT);
  }

  iteration = (iteration + 1) & 3;
  if (!iteration) {
    freq += freq_step;
    if (freq == 0x0080 || freq == 0x1f4) {
      update_slot->finished = 1;
    }
  }

  priv->freq      = freq;
  priv->iteration = iteration;
}

// static void print_slots(void)
// {
//   for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i) {
//     debug_out("slot %d: id %d, type %d, finished %d\n", i, sound_slots[i].id, sound_slots[i].type, sound_slots[i].finished);
//   }
// }


/// @} // sound_private

