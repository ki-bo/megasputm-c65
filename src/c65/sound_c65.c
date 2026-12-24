/* What the SID driver of the C65 (sound.s) needs in C: the sound file in the REC. */

#include "sound_c65.h"
#include "diskio.h"
#include "index.h"
#include "memory.h"
#include "res_cache.h"
#include "resource.h"
#include "util.h"

// sound.s
extern const uint8_t sound_file_dma_bank;
// res_cache.s
extern const uint8_t res_heap_bank;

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
