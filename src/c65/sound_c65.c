/* What the SID driver of the C65 (sound.s) needs in C: the sound file in the REC, and which script or
 * object calls (map_sound_id, sound_sid.c).
 */

#include "sound_c65.h"
#include "diskio.h"
#include "index.h"
#include "memory.h"
#include "res_cache.h"
#include "resource.h"
#include "util.h"
#include "vm.h"

// sound.s
extern const uint8_t sound_file_dma_bank;
// res_cache.s
extern const uint8_t res_heap_bank;
extern uint8_t sound_context_room;
extern uint8_t sound_context_global;
extern uint8_t sound_context_script_id;
extern uint16_t sound_context_object_id;

#pragma clang section text="code_init" rodata="cdata_init" data="data_init" bss="bss_init"

void sound_load(void)
{
  // The file starts with its size, so it loads as a room does. The heap is still empty: its start takes the file for a moment.
  uint16_t size = diskio_start_resource_loading(RES_TYPE_ROOM, ROOM_SID_SOUNDS);
  diskio_continue_resource_loading(HUGE_U8_PTR(RESOURCE_BASE));

  uint32_t src = (uint32_t)res_heap_bank << 16;
  uint32_t dest = (uint32_t)sound_file_dma_bank << 16;
  dma_copy_job(src, dest, size);
}

#pragma clang section text="code_sound_sid" rodata="cdata_sound_sid" data="data_sound_sid" bss="bss_sound_sid"

void sound_script_context(void)
{
  sound_context_room = VAR_DIRECT8(VAR_REAL_SELECTED_ROOM);

  uint8_t slot = active_script_slot;
  if (slot >= NUM_SCRIPT_SLOTS) {
    return; // no script runs: a call without C64SOUND_FLAG_SCRIPT, which does not ask for it
  }
  uint8_t id = vm_state.proc_script_or_object_id[slot];
  sound_context_global = vm_state.proc_type[slot] & PROC_TYPE_GLOBAL;
  sound_context_script_id = id;
  sound_context_object_id = make16(id, vm_state.proc_object_id_msb[slot]);
}
