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
#include "io.h"
#include "map.h"
#include "memory.h"
#include "resource.h"
#include "util.h"
#include "vm68k.h"
#include <stdint.h>

#define BYTE_SWAP16(x) \
    ((((x) & 0xff) << 8) | (((x) >> 8) & 0xff))

#define READ_BE16_LSB(far_ptr) \
    (((uint8_t __far *)(far_ptr))[1])

#define NUM_SOUND_SLOTS     3
#define NUM_MUSIC           8
#define NUM_SOUND_TRIGGERS 10

#pragma clang section data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"

struct sound_header {
  uint16_t chunk_size;
  uint8_t  unused1;
  uint8_t  unused2;
  uint8_t  priority;
  uint8_t  defer_flag;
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

static struct sound_slot sound_slots[3];
uint8_t sfx_slot_id[3];

static union {
  uint8_t slot[2][64];
  struct priv_music music;
} priv_data;

static uint8_t sound_triggers[NUM_SOUND_TRIGGERS];
static uint8_t active_sound_triggers;
static uint8_t music_playing;
struct music_params music[NUM_MUSIC] = {
  {.music_id = 33,  .instoff = 0x0678, .voloff = 0x06b8, .chan1off = 0x0458, .chan2off = 0x0648, .chan3off = 0x0658, .chan4off = 0x0668, .sampoff = 0x0eb8, .loop = 0},
  {.music_id = 49,  .instoff = 0x088e, .voloff = 0x092e, .chan1off = 0x048e, .chan2off = 0x05ee, .chan3off = 0x074e, .chan4off = 0x07ee, .sampoff = 0x112e, .loop = 1},
  {.music_id = 85,  .instoff = 0x054e, .voloff = 0x05ce, .chan1off = 0x044e, .chan2off = 0x04be, .chan3off = 0x052e, .chan4off = 0x053e, .sampoff = 0x0bce, .loop = 1},
  {.music_id = 87,  .instoff = 0x0626, .voloff = 0x0686, .chan1off = 0x0446, .chan2off = 0x04f6, .chan3off = 0x0606, .chan4off = 0x0616, .sampoff = 0x0c86, .loop = 1},
  {.music_id = 95,  .instoff = 0x634a, .voloff = 0x64ca, .chan1off = 0x049a, .chan2off = 0x18fa, .chan3off = 0x398a, .chan4off = 0x511a, .sampoff = 0x6cca, .loop = 0},
  {.music_id = 96,  .instoff = 0x05f6, .voloff = 0x0636, .chan1off = 0x0456, .chan2off = 0x0516, .chan3off = 0x05d6, .chan4off = 0x05e6, .sampoff = 0x0a36, .loop = 1},
  {.music_id = 112, .instoff = 0x08d0, .voloff = 0x0950, .chan1off = 0x0440, .chan2off = 0x07e0, .chan3off = 0x08b0, .chan4off = 0x08c0, .sampoff = 0x1350, .loop = 0},
  {.music_id = 114, .instoff = 0x0636, .voloff = 0x0696, .chan1off = 0x0446, .chan2off = 0x0576, .chan3off = 0x0616, .chan4off = 0x0626, .sampoff = 0x0e96, .loop = 1}
};

#define MAPPED_SOUND ((struct sound_header *)RES_MAPPED)

// private functions
static void play(uint8_t sound_id);
static void __far *get_sfx_slot_addr(uint8_t sfx_slot);
static void stop(uint8_t sound_id);
static void play_music(uint8_t music_id);
static void start_slot(struct sound_slot *slot);
static void stop_music(void);
static void defer_for_music(void);
static uint8_t is_playing(uint8_t sound_id);
static uint8_t stop_slot(struct sound_slot *slot);
static uint16_t read_be16(void __far *ptr);
static void set_ch_freq(uint8_t ch, uint16_t freq);
static void start_channel(uint8_t ch, struct channel_config *cfg);
static void restart_channel(uint8_t ch);
static void handle_deferred_sound_slot(void);
static void start_music(struct music_params *params);
static void update_music(void);

/**
  * @defgroup sound_init Sound Init Functions
  * @{
  */
#pragma clang section text="code_init" data="data_init" rodata="cdata_init" bss="bss_init"
void sound_init(void)
{
  MAP_CS_SOUND

  for (uint8_t ch = 0; ch < 4; ++ch) {
    DMA.aud_ch[ch].ctrl = 0;
    DMA.aud_ch_pan_vol[ch] = 0;
  }

  DMA.aud_ctrl |= 0x90; // Enable audio, set NOMIX

  for (uint8_t i = 0; i < 3; ++i) {
    sound_slots[i].id = 0xff;
    sound_slots[i].slot_id = i;
    sound_slots[i].sfx_slot = i;
    sfx_slot_id[i] = 0xff;
  }
  sound_slots[0].flags = 0x03; // Slot 0 uses ADMA channels 0/1
  sound_slots[0].priv_data = priv_data.slot[0];
  sound_slots[1].flags = 0x0c; // Slot 1 uses ADMA channels 2/3
  sound_slots[1].priv_data = priv_data.slot[1];
  sound_slots[2].flags = 0x00; // Slot 2 is deferred sound slot, and is not using any DMA channels
  sound_slots[2].priv_data = NULL;

  DMA.aud_ch_pan_vol[0] = 0;
  DMA.aud_ch_pan_vol[2] = 0;
  DMA.aud_ch[1].volume = 0;
  DMA.aud_ch[3].volume = 0;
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
  // No action if all sound triggers are already used
  if (active_sound_triggers == NUM_SOUND_TRIGGERS) {
    return;
  }

  sound_triggers[active_sound_triggers] = sound_id;
  ++active_sound_triggers;
  res_provide(RES_TYPE_SOUND, sound_id, 0);
}

void sound_stop(uint8_t sound_id)
{
  SAVE_CS_AUTO_RESTORE
  MAP_CS_SOUND
  stop(sound_id);
  for (uint8_t i = 0; i < active_sound_triggers; ++i) {
    if (sound_triggers[i] == sound_id) {
      sound_triggers[i] = 0xff;
    }
  }

  handle_deferred_sound_slot();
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
  for (uint8_t i = 0; i < active_sound_triggers; ++i) {
    if (sound_triggers[i] != 0xff) {
      play(sound_triggers[i]);
    }
  }
  active_sound_triggers = 0;
}

void sound_mute_sounds(uint8_t enable_mute)
{
  DMA.aud_ctrl = enable_mute ? 0 : 0x90;
}

#pragma clang section text="code_sound_mod" data="data_sound_mod" rodata="cdata_sound_mod" bss="bss_sound_mod"
void sound_reset(void)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i< NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->id != 0xff) {
      stop_slot(slot);
    }
  }
  active_sound_triggers = 0;
  music_playing = 0;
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
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i< NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->id != 0xff && (slot->flags & SOUND_FLAGS_FINISHED)) {
      // debug_out("stop finished sound %u in slot %u", slot->id, i);
      stop_slot(slot);
    }
  }

  handle_deferred_sound_slot();
}

void sound_enable_channel(uint8_t ch, uint8_t flags)
{
  __auto_type dma_ch = &DMA.aud_ch[ch];

  dma_ch->ctrl = ADMA_CHEN_MASK | ADMA_SBITS_8 | flags;
}

void sound_stop_channel(uint8_t ch)
{
  if (ch >= 4) {
    return;
  }
  // debug_out("stop channel %u", ch);
  // we don't set ctrl to 0 but just disable the ENABLE flag, because we want to keep the other settings
  // (to be able to easily restart the channel without complete reconfiguring, see restart_channel())
  DMA.aud_ch[ch].ctrl &= ~ADMA_CHEN_MASK;
}

void sound_process(void)
{
  if (music_playing && sound_slots[0].id != 0xff) {
    update_music();
    return;
  }

  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < 2; ++i, ++slot) {
    if (slot->id != 0xff && !(slot->flags & SOUND_FLAGS_FINISHED)) {
      // POKE(0xd020, 1);
      if (vm68k_run(slot)) {
        slot->flags |= SOUND_FLAGS_FINISHED;
      }
      // POKE(0xd020, 0);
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
  SAVE_DS_AUTO_RESTORE

  // debug_out("sound play %d", sound_id);
  if (!sound_id) {
    // sound id 0 is not valid
    return;
  }

  if (sound_is_music_id(sound_id)) {
    // fatal_error(ERR_PLAYING_MUSIC_AS_SFX);
    play_music(sound_id);
    return;
  }

  // stop all already running instances of this sound
  // do this before we allocate the resource as stopping will dectivate/deallocate it
  stop(sound_id);

  // check if sound is already available in a buffer
  uint8_t sfx_buffer = 0xff;
  for (uint8_t i = 0; i < 3; ++i) {
    if (sfx_slot_id[i] == sound_id) {
      sfx_buffer = i;
      break;
    }
  }

  uint8_t res_slot;
  if (sfx_buffer != 0xff) {
    // sound already available
    map_ds_sfx(sfx_buffer);
  }
  else {
    // sound not yet available, load its sound resource, but don't activate it as we will copy it to an SFX buffer
    res_slot = res_provide(RES_TYPE_SOUND, sound_id, 0);
    map_ds_resource(res_slot);
  }

  // Determine sound slot to use
  uint8_t slot_id;
  if (sound_slots[0].id == 0xff) {
    slot_id = 0;
  }
  else if (sound_slots[1].id == 0xff) {
    slot_id = 1;
  }
  else {
    slot_id = 2;
  }

  struct sound_slot *slot;
  if (slot_id != 2) {
    slot = slot_id == 0 ? &sound_slots[0] : &sound_slots[1];
  }
  else {
    // No free sound slot available, determine the one with the lower priority
    slot = sound_slots[0].priority < sound_slots[1].priority ? &sound_slots[0] : &sound_slots[1];

    if (MAPPED_SOUND->priority >= slot->priority) {

      // Now check if we need to keep the previously running sound in the backup slot
      // Needs to be deferrable but shall not have finished playing
      
      uint8_t id = slot->id; // remember old id
      // We need to stop the slot that is selected for our new sound
      uint8_t still_playing = stop_slot(slot);
      uint8_t deferrable = slot->flags & SOUND_FLAGS_DEFERRABLE;

      if (deferrable && still_playing) {
        // slot was still playing when we stopped it, needs to be deferred if priority allows for it
        if (sound_slots[2].id == 0xff || slot->priority >= sound_slots[2].priority) {
          // move previously playing sound to backup slot
          sound_slots[2].id = id;
          sound_slots[2].priority = slot->priority;
          uint8_t tmp = slot->sfx_slot;
          slot->sfx_slot = sound_slots[2].sfx_slot;
          sound_slots[2].sfx_slot = tmp;
        }
      }
    }
    else {
      // our new sound has lower priority than both currently playing sounds, check backup slot next

      if (!(MAPPED_SOUND->defer_flag)) {
        // we are not supposed to be deferred, just exit and ignore the new sound completely
        return;
      }

      if (sound_slots[2].id == 0xff || MAPPED_SOUND->priority >= sound_slots[2].priority) {
        slot = &sound_slots[2];
      }
      else {
        // no slot found, and defer-slot is also already taken, nothing to do
        return;
      }
    }
  }

  // check if sfx_buffer needs to be swapped to make it available in our selected slot
  slot_id = slot->slot_id;
  if (sfx_buffer != 0xff) {
    if (slot->sfx_slot != sfx_buffer) {
      uint8_t i;
      // if neither slot 0 or 1 hold sfx_buffer then slot 2 must, loop will fall through with i=2
      for (i = 0; i < 2; ++i) {
        if (i == slot_id) {
          continue;
        }
        if (sound_slots[i].sfx_slot == sfx_buffer) {
          break;
        }
      }
      // swap buffer indices
      sound_slots[i].sfx_slot = slot->sfx_slot;
      slot->sfx_slot = sfx_buffer;
    }
  }
  else {
    if (!music_playing) {
      sfx_buffer = slot->sfx_slot;
      sfx_slot_id[sfx_buffer] = sound_id;

      __auto_type sfx_slot_addr = get_sfx_slot_addr(sfx_buffer);
      memcpy_far(sfx_slot_addr, FAR_U8_PTR(res_get_huge_ptr(res_slot)), MAPPED_SOUND->chunk_size);

      music_res_loaded = 0;
    }
  }
  
  slot->priority = MAPPED_SOUND->priority;
  if (MAPPED_SOUND->defer_flag) {
    slot->flags |= SOUND_FLAGS_DEFERRABLE;
  }
  else {
    slot->flags &= ~SOUND_FLAGS_DEFERRABLE;
  }

  // debug_out("start sound %u in slot %u", sound_id, i);
  start_slot(slot);

  // setting the id will enable updates from within the irq, so we only set it once everything else is done
  slot->id = sound_id;
}

static void __far *get_sfx_slot_addr(uint8_t sfx_slot)
{
  switch (sfx_slot) {
    case 0:
      return (void __far *)MOD_SFX0;
    case 1:
      return (void __far *)MOD_SFX1;
    case 2:
    default:
      return (void __far *)MOD_SFX2;
  }
}

static void start_slot(struct sound_slot *slot)
{
  uint8_t slot_id = slot->slot_id;
  if (slot_id == 2) {
    // Nothing to do for deferred slot
    return;
  }

  // determine offset in the resource where actual sample data begins
  uint16_t sample_offset = BYTE_SWAP16(MAPPED_SOUND->code_size) + sizeof(struct sound_header);
  slot->sample_data = FAR_I8_PTR(get_sfx_slot_addr(slot->sfx_slot)) + sample_offset;

  slot->flags |= SOUND_FLAGS_INIT;
  // POKE(0xd020, 2);
  vm68k_run(slot);
  // POKE(0xd020, 0);
  slot->flags &= ~SOUND_FLAGS_INIT;
}

static void stop(uint8_t sound_id)
{
  if (music_playing && sound_id == sound_slots[0].id) {
    stop_music();
    return;
  }

  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->id != 0xff && slot->id == sound_id) {
      stop_slot(slot);
    }
  }
}

static void play_music(uint8_t music_id)
{
  // debug_out("music play %d", music_id);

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

  // this will stop all playing sounds and keep the highest prio one in the deferred slot
  defer_for_music();

  res_provide_music(music_id);
  
  uint16_t music_res_size = ((struct sound_header __far *)MUSIC_DATA)->chunk_size;
  sfx_slot_id[0] = 0xff;
  if (music_res_size > (MOD_SFX1 - MOD_SFX0)) {
    // music data is spanning more than the first sfx data buffer -> invalidate all music memory
    sfx_slot_id[1] = 0xff;
    sfx_slot_id[2] = 0xff;
  }

  start_music(params);

  music_playing = 1;
  // Music is exclusive: it uses all 4 channels and the whole priv_data union.
  // Manually set the priority of the slots to 0xff so sounds will never override music.
  // Note there are no sounds with that high priority values, so they will never
  // interfere with music playing.
  sound_slots[0].id       = music_id;
  sound_slots[0].priority = 0xff;
  sound_slots[1].id       = music_id;
  sound_slots[1].priority = 0xff;
}

static void stop_music(void)
{
  if (!music_playing) {
    return;
  }

  stop_slot(&sound_slots[0]);
  stop_slot(&sound_slots[1]);
  music_playing = 0;

  handle_deferred_sound_slot();
}

static void defer_for_music(void)
{
  // Find the highest priority deferrable candidate among the two playing slots.
  // Skip this when music is already playing: slots 0/1 then hold music, not sounds.
  struct sound_slot *best = NULL;
  if (!music_playing) {
    __auto_type slot = sound_slots;
    for (uint8_t i = 0; i < 2; ++i, ++slot) {
      if (slot->id != 0xff && (slot->flags & (SOUND_FLAGS_DEFERRABLE | SOUND_FLAGS_FINISHED)) == SOUND_FLAGS_DEFERRABLE) {
        if (!best || slot->priority > best->priority) {
          best = slot;
        }
      }
    }
  }

  uint8_t best_id = best ? best->id : 0xff;

  // stop the two playing slots to free all audio channels for the music
  // (we exploit the fact that priority will still be preserved, as stop_slot is not resetting it)
  stop_slot(&sound_slots[0]);
  stop_slot(&sound_slots[1]);

  if (best && (sound_slots[2].id == 0xff || best->priority >= sound_slots[2].priority)) {
    // A currently playing sound has higher prio than the backup slot -> move it there
    sound_slots[2].id = best_id;
    sound_slots[2].priority = best->priority;
    uint8_t tmp = sound_slots[2].sfx_slot;
    sound_slots[2].sfx_slot = best->sfx_slot;
    best->sfx_slot = tmp;
  }

  music_playing = 0;
}

static uint8_t is_playing(uint8_t sound_id)
{
  __auto_type slot = sound_slots;
  for (uint8_t i = 0; i < NUM_SOUND_SLOTS; ++i, ++slot) {
    if (slot->id == sound_id) {
      return 1;
    }
  }
  return 0;
}

static uint8_t stop_slot(struct sound_slot *slot)
{
  // debug_out("stop slot sound id %d", slot->id);
  if (slot->id == 0xff) {
    return 0;
  }

  uint8_t sound_id = slot->id;

  slot->id = 0xff; // will prevent irq from calling update()
  uint8_t was_still_playing = !(slot->flags & SOUND_FLAGS_FINISHED);
  slot->flags &= ~SOUND_FLAGS_FINISHED;
  
  uint8_t ch_mask = slot->flags;

  for (uint8_t ch = 0; ch < 4; ++ch) {
    if (ch_mask & 1) {
      DMA.aud_ch[ch].ctrl &= ~ADMA_CHEN_MASK;
    }
    ch_mask >>= 1;
  }
  //print_slots();
  return was_still_playing;
}

static uint16_t read_be16(void __far *ptr)
{
  uint8_t __far *p8 = ptr;
  uint8_t msb = p8[0];
  uint8_t lsb = p8[1];
  return (msb << 8) | lsb;
}

uint16_t sound_freq_to_timer(uint16_t freq)
{
  static const uint32_t base = (uint32_t)(3579545ULL * 16777215ULL / 40500000ULL);
  return hw_16div32(base, freq);
}

static void set_ch_freq(uint8_t ch, uint16_t freq)
{
  if (ch >= 4) {
    return;
  }
  DMA.aud_ch[ch].freq.lsb16 = sound_freq_to_timer(freq);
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

  sound_stop_channel(ch);
  __auto_type dma_ch = &DMA.aud_ch[ch];
  dma_ch->freq.lsb16          = cfg->timer;
  dma_ch->freq.msb            = 0;
  dma_ch->base_addr.addr16    = LSB16(loop_address);
  dma_ch->base_addr.bank      = BANK(loop_address);
  dma_ch->current_addr.addr16 = LSB16(data);
  dma_ch->current_addr.bank   = BANK(data);
  dma_ch->top_addr            = LSB16(data) + cfg->size;

  sound_set_channel_vol(ch, cfg->vol);

  dma_ch->ctrl                = ADMA_CHEN_MASK | ADMA_SBITS_8 | cfg->flags;

  //debug_out("start channel looped %d base %lx, loop_offset %d, size %d, timer %d, vol %d, taddr %x\n", ch, (uint32_t)data, loop_offset, size, timer, vol, DMA.aud_ch[ch].top_addr);
}

static void handle_deferred_sound_slot(void)
{
  if (sound_slots[2].id == 0xff) {
    // nothing in the backup slot, nothing to do
    return;
  }

  struct sound_slot *slot = NULL;

  // check for free sound slot
  if (sound_slots[0].id == 0xff) {
    slot = &sound_slots[0];
  }
  else if (sound_slots[1].id == 0xff) {
    slot = &sound_slots[1];
  }

  if (!slot) {
    // no slot is free, check which one has the lower priority
    slot = sound_slots[0].priority < sound_slots[1].priority ? &sound_slots[0] : &sound_slots[1];
    if (slot->priority >= sound_slots[2].priority) {
      return;
    }
  }

  // We found a slot we will use for moving the deferred sound to
  // First make sure it is stopped (id is then 0xff), will do nothing if slot is already stopped
  stop_slot(slot);

  // play() will make sure slot 2 is stopped and cleared, so we don't need to take care of that
  play(sound_slots[2].id);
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

void sound_set_channel_vol(uint8_t ch, uint8_t vol)
{
  // MEGA65: LLRR
  // Amiga:  LRRL
  
  if (ch & 1) {
    // Channels 1 and 3 have to swap their native panning, as MEGA65 and Amiga use different defaults there
    DMA.aud_ch_pan_vol[ch] = vol;
  }
  else {
    // Channels 0 and 2 just drive the volume as the MEGA65 native panning is already correct
    DMA.aud_ch[ch].volume = vol;
  }
}

static void start_music(struct music_params *params)
{
  __auto_type data = (int8_t __far *)MUSIC_DATA;

  priv_data.music.params = params;
  priv_data.music.data   = data;

  priv_data.music.ch[0].dataptr_i = FAR_I8_PTR(data) + params->chan1off;
  priv_data.music.ch[1].dataptr_i = FAR_I8_PTR(data) + params->chan2off;
  priv_data.music.ch[2].dataptr_i = FAR_I8_PTR(data) + params->chan3off;
  priv_data.music.ch[3].dataptr_i = FAR_I8_PTR(data) + params->chan4off;

  for (uint8_t i = 0; i < 4; ++i) {
    __auto_type chan = &priv_data.music.ch[i];
    chan->dataptr = chan->dataptr_i;
    chan->volbase = 0;
    chan->volptr  = 0;
    chan->dur     = 0;
    chan->ticks   = 0;
  }
}

static void update_music(void)
{
  static struct channel_config update_cfg;

  uint8_t channels_finished = 0;

  for (uint8_t i = 0; i < 4; ++i) {
    __auto_type chan = &priv_data.music.ch[i];

    if (chan->dur) {
      if (!--chan->dur) {
        sound_stop_channel(i);
      }
      else {
        uint8_t vol = READ_BE16_LSB(chan->volbase + chan->volptr);
        sound_set_channel_vol(i, vol);

        if (++chan->volptr == 0) {
          sound_stop_channel(i);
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
        if (priv_data.music.params->loop) {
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

      update_cfg.timer    = sound_freq_to_timer(freq);
      uint16_t inst       = read_be16(chan->dataptr + 8);
      __auto_type instptr = priv_data.music.data + priv_data.music.params->instoff + (inst << 5);
      chan->volbase       = (uint16_t __far *)(priv_data.music.data + priv_data.music.params->voloff + (read_be16(instptr) << 9));
      chan->volptr        = 0;
      uint8_t ch          = U8(read_be16(chan->dataptr + 6)) & U8(0x03);
      /*debug_out("got ch %u, exp %u", ch, i);
      if (ch != i) {
        fatal_error(ERR_MUSIC_CHANNEL_MISMATCH);
      }*/
      if (chan->dur) {
        sound_stop_channel(i);
      }
      chan->dur = read_be16(chan->dataptr + 4);
      
      update_cfg.vol = READ_BE16_LSB(chan->volbase + chan->volptr);
      ++chan->volptr;

      uint16_t offset        = read_be16(instptr + 0x14);
      update_cfg.loop_offset = read_be16(instptr + 0x16) - offset;
      update_cfg.data        = HUGE_I8_PTR(priv_data.music.data) + priv_data.music.params->sampoff + offset;
      update_cfg.size        = read_be16(instptr + 0x18);
      update_cfg.flags       = ADMA_CHLOOP_MASK;

      start_channel(i, &update_cfg);

      chan->dataptr += 16;
    }
    ++chan->ticks;
  }

  if (channels_finished == 4) {
    sound_slots[0].flags |= SOUND_FLAGS_FINISHED;
    sound_slots[1].flags |= SOUND_FLAGS_FINISHED;
    music_playing = 0;
  }
}

/// @} // sound_private

